// Compare repeated WCH-Link reads with the selected FC image. No flash writes.
// Bench only: disconnect motors. The target is reset and left halted.
const fs = require('node:fs');
const path = require('node:path');
const {spawnSync} = require('node:child_process');
const b = require('../wlink_bridge');
const out = fs.mkdtempSync(path.join(require('node:os').tmpdir(),'c2-link-'));
const image = fs.readFileSync(process.argv[2] || path.resolve(__dirname,'../release_stage/firmware/c2_fc_ch592f.bin'));
const expected = image.subarray(1024,5120);
if(expected.length !== 4096) throw Error('Expected FC binary starting at 0');
function exec(args){
 const r=spawnSync(b.resolveWlinkBin().binPath,args,{encoding:'utf8',timeout:10000,windowsHide:true});
 if(r.status!==0) throw Error(r.stderr||r.error||'wlink failed');
 return r.stdout+r.stderr;
}
const probes=b.parseWlinkListOutput(exec(['list']));
if(probes.length!==1 || probes[0].mode!=='RV') throw Error('Connect exactly one RV probe');
const base=['--chip','CH59X','--no-detach'];
const info=exec([...base,'--speed','low','reset','halt']);
if(!info.includes('CH592')) throw Error(info);
console.log(out);
const report=[];
for(const speed of ['low','medium']){
 for(let i=0;i<6;i++){
  const file=path.join(out,speed+i+'.bin');
  exec([...base,'--speed',speed,'dump','0x400','4096','-o',file]);
  const data=fs.readFileSync(file);
  if(data.length!==expected.length) throw Error('Incomplete dump');
  const offsets=[];
  for(let j=0;j<data.length;j+=4) if(data.readUInt32LE(j)!==expected.readUInt32LE(j)) offsets.push(j+1024);
  report.push({speed,i,badWords:offsets.length,offsets,sha256:b.inspectFirmwareFile(file).sha256});
 }
 const group=report.filter(r=>r.speed===speed);
 console.log(speed,'matches',group.filter(r=>!r.badWords).length,'/6, distinct samples',new Set(group.map(r=>r.sha256)).size);
}
fs.writeFileSync(path.join(out,'report.json'),JSON.stringify(report,null,2));
