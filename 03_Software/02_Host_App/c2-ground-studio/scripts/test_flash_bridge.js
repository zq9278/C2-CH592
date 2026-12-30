/* No USB access. Intercept both list and spawn before loading the bridge. */
const cp = require('child_process');
const fs = require('fs');
const os = require('os');
const path = require('path');
const assert = require('node:assert/strict');
const { EventEmitter } = require('events');
const listing = [0,1].map(i => '<WCH-Link#' + i + ' WCHLinkDriver device> ID 1a86:8010 (Serial DEV' + i + ') (RV mode)').join('\n');
let calls, mode, canceled, lists;
const { spawn, execFile } = cp;
cp.execFile = (bin, args, opts, cb) => {
  assert.deepEqual(args, ['list']);
  const changed = mode === 'swap' && ++lists === 2;
  cb(null, changed ? listing.replace('DEV1', 'DEV2') : listing, '');
};
cp.spawn = (bin, args, opts) => {
  const proc = new EventEmitter();
  proc.stdout = new EventEmitter();
  proc.stderr = new EventEmitter();
  const cfg = opts.env.C2_STAGE_CFG;
  const script = cfg ? fs.readFileSync(cfg, 'utf8') : '';
  let stage = 'flash';
  if (script) {
    assert.ok(script.includes('wlink_set_index 1'));
    assert.ok(!script.includes('C2_STAGE ALL_DONE_SUCCESS'));
    stage = script.includes('C2_FAST_VERIFY_OK') ? 'verify' :
      script.includes('C2_PRE_ERASE_BLANK_OK') ? 'erase' : 'halt';
    if (stage !== 'verify') assert.ok(!script.includes('wlink_reset_resume'));
  } else {
    assert.ok(args.includes('flash') && args.includes('--no-run') && !args.includes('--erase'));
    assert.equal(args[args.indexOf('-d') + 1], '1');
    assert.deepEqual(fs.readFileSync(args.at(-1)), image);
  }
  const first = !calls.some(c => c.stage === stage);
  calls.push({stage, args, script});
  let code = 0;
  let out = {verify:'C2_FAST_VERIFY_OK 123', erase:'C2_PRE_ERASE_BLANK_OK',halt:'C2_CLEAN_RESET_OK',flash:'Flash done'}[stage];
  if (stage === 'flash' && (mode === 'write' || (mode === 'transient' && first))) {
    code = 1; out = 'fastprogram [41, 01, 01, 05]';
  }
  if (stage === 'verify' && (mode === 'verify' || (mode === 'mismatch' && first))) {
    code = 1; out = 'C2_FAST_VERIFY_FAIL';
  }
  if (mode === 'bad-' + stage) { out = 'interrupted'; code = 1; }
  if (mode === 'cancel-' + stage) canceled = true;
  process.nextTick(() => { proc.stdout.emit('data',Buffer.from(out+'\n')); proc.emit('close',code); });
  return proc;
};
const b = require('../wlink_bridge');
Object.assign(cp, { spawn, execFile });
const probes = b.parseWlinkListOutput(listing);
const image = Buffer.from([1,2,3,4,5,6,7,8]);
const tmp = fs.mkdtempSync(path.join(os.tmpdir(),'c2-test-'));
const filePath = path.join(tmp,'c2_fc_ch592f.bin');
fs.writeFileSync(filePath, image);
let count=0;
async function check(name, ok, expected, changes = {}) {
  calls=[]; canceled=false; mode=name; lists=0;
  const opts = {chip:'CH59X',speed:'medium',filePath,device:'1',probeIdentity:probes[1].identity,...changes};
  const res = await b.runWholeFlash({opts,binPath:b.BUNDLED_WLINK,probes,isCanceled:()=>canceled});
  assert.equal(res.ok,ok,name + ' ' + res.error);
  assert.equal(calls.map(c=>c.stage).join(' '),expected,name);
  if (ok) {
    assert.ok(res.verified);
    assert.equal(calls.at(-1).script.includes('wlink_reset_resume'),!opts.noRun);
  }
  if (res.attempts === 2) assert.ok(calls.filter(c=>c.stage==='flash').at(-1).args.includes('low'));
  if (name.startsWith('cancel')) assert.ok(res.canceled);
  count++;
}
(async()=>{
  await check('normal',true,'halt flash verify');
  await check('paused',true,'halt flash verify',{noRun:true});
  await check('erase',true,'erase flash verify',{erase:true});
  await check('bad-erase',false,'erase',{erase:true});
  await check('bad-halt',false,'halt');
  await check('bad-verify',false,'halt flash verify');
  await check('verify',false,'halt flash verify halt flash verify');
  await check('mismatch',true,'halt flash verify halt flash verify');
  await check('write',false,'halt flash halt flash');
  await check('transient',true,'halt flash halt flash verify');
  await check('cancel-halt',false,'halt');
  await check('cancel-flash',false,'halt flash');
  await check('swap',false,'halt');
  await check('ambiguous',false,'',{device:'auto'});
  await check('wrong',false,'',{probeIdentity:'DEV2'});
  await check('oversize',false,'',{address:'0x6fffc'});
  const hex=path.join(tmp,'bad.hex');
  fs.writeFileSync(hex,':0400000001020304F2\n');
  await check('truncated',false,'',{filePath:hex});
  fs.writeFileSync(hex,':0400000001020304F3\n:00000001FF\n');
  await check('bad-checksum',false,'',{filePath:hex});
  assert.throws(()=>b.loadFirmwareImageAsBin(filePath,'xyz'));
  console.log(count + ' offline flash scenarios passed');
})().catch(e=>{console.error(e);process.exitCode=1}).finally(()=>{
  for (const name of [filePath,path.join(tmp,'bad.hex')]) fs.rmSync(name,{force:true});
  fs.rmdirSync(tmp);
});
