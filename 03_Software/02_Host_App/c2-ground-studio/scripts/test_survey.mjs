import assert from 'node:assert/strict';
import {survey} from '../renderer/js/link-survey.mjs';
const sample=(k,up=-65,ack=-67,retry=11,crc=1)=>({
  v:[up,100,ack,97,0,2,0,0,5000,7000,k*retry,k,0,0,k*crc,0,0],time:k*1000,pwm:k===2
});
const group=(...p)=>Array.from({length:8},(_,k)=>sample(k,...p));
const a=survey(group());
assert(a.ready && a.pwm && a.crc===1 && a.retry===11);
assert.equal(survey(group(-76,-69),a).du,-11);
assert.equal(survey(group(-76,-69),a).dd,-2);
assert.equal(survey(group(-82,-69)).message,'接收信号偏弱');
assert.equal(survey(group(-60,-62,50,20)).message,'错包和重发偏多，疑似干扰');
const rows=group();
rows[7].v[3]=255;
assert(!survey(rows).ready);
rows[7].v[4]=4;
assert.equal(survey(rows),null);
rows.push(sample(8));
assert(!survey(rows).ready);
assert(!survey([...group(),sample(12)]).ready);
const reset=group();
reset[7].v[10]=0;
assert.equal(survey(reset).retry,null);
console.log('PASS: survey baselines, loss, attenuation, interference, stale windows, reset');
