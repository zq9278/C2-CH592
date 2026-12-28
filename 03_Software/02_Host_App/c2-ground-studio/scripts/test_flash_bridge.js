// Offline tests. Intercept every spawned process before loading the bridge.
const cp = require('child_process');
const fs = require('fs');
const assert = require('node:assert/strict');
const {EventEmitter} = require('events');
let calls = [], verifyCode = 0, mismatch = false;
const spawn = cp.spawn;
cp.spawn = (bin, args) => {
  const proc = new EventEmitter();
  proc.stdout = new EventEmitter();
  proc.stderr = new EventEmitter();
  const cfg = args.find(a => a.includes('source '));
  const script = cfg ? fs.readFileSync(cfg.match(/source (.*?)\}/)[1], 'utf8') : '';
  calls.push({args,script});
  const verify = script.includes('C2_FAST_VERIFY_OK');
  const output = verify ? (mismatch ? 'C2_FAST_VERIFY_FAIL' : 'C2_FAST_VERIFY_OK')
    : script.includes('C2_PRE_ERASE_BLANK_OK') ? 'C2_PRE_ERASE_BLANK_OK' : 'C2_STAGE ALL_DONE_SUCCESS';
  process.nextTick(() => {
    proc.stdout.emit('data',Buffer.from(output+'\n'));
    proc.emit('close', verify ? verifyCode : 0);
  });
  return proc;
};
const b = require('../wlink_bridge');
cp.spawn = spawn;
async function run(erase,noRun) {
  calls = [];
  const opts = {chip:'CH59X',speed:'medium',erase,noRun,filePath:b.resolveRamFlasherBin().binPath};
  const result = await b.runFlashWithFallback({opts,binPath:b.BUNDLED_WLINK,probes:[],args:b.buildWlinkArgs('flash',opts)});
  assert.ok(calls.find(c=>c.args.includes('flash')).args.includes('--no-run'));
  const v=calls.find(c=>c.script.includes('C2_FAST_VERIFY_OK'));
  assert.equal(v.script.includes('wlink_reset_resume'),!noRun);
  return result.ok;
}
(async()=>{
  for(const erase of [true,false]){
    verifyCode=0; mismatch=false;
    for(const noRun of [true,false]) assert.equal(await run(erase,noRun),true);
    verifyCode=1;
    assert.equal(await run(erase,false),false);
    assert.equal(calls.length,erase?3:2);
    mismatch=true;
    assert.equal(await run(erase,true),true);
    const s=calls.at(-1).script;
    assert.ok(s.includes('adapter speed 400\n'));
    assert.ok(s.indexOf('set_wlink_speed 4000')>s.indexOf('C2_STAGE ERASE_OK'));
    assert.ok(!s.includes('wlink_reset_resume'));
  }
  console.log('8 offline flash scenarios passed');
})().catch(e=>{console.error(e);process.exitCode=1});
