// Samples are snapshots of cumulative counters, not per-frame events.
// Use a contiguous window only. Gaps, reboot and remote resets start a new one.
export function survey(history, ref) {
  const last = history.at(-1);
  if (!last || last.v[4]===4) return null;
  const points = [last];
  for (let i=history.length-2;i>=0;--i) {
    const p=history[i], next=points[0];
    if (last.time-p.time>10500 || next.time-p.time>2200 || p.v[4]===4 ||
        [10,11,12,14,15].some(j=>p.v[j]>next.v[j]) || p.v[12]!==next.v[12]) break;
    points.unshift(p);
  }
  const seconds=(last.time-points[0].time)/1000;
  const rate = k => seconds>=1.5 ? (last.v[k]-points[0].v[k])/seconds : null;
  const median = k => {
    const a=points.slice(-5).map(p=>p.v[k]).sort((a,b)=>a-b);
    return a[Math.floor(a.length/2)];
  };
  const up=median(0);
  const down=points.slice(-5).every(p=>p.v[3]!==255 && p.v[2]>-128) ? median(2) : null;
  const ready=points.length>=4 && seconds>=2.5 && up>-128 && down!==null;
  const du=ready && ref ? up-ref.up : null;
  const dd=ready && ref ? down-ref.down : null;
  const crc=rate(14), retry=rate(10);
  const pwm=points.some(p=>p.pwm);
  let tone='warn', message='采集中';
  if (last.v[4]>=2 || rate(15)>0) message='出现控制包长间隔';
  else if (last.v[3]===255) message='应答缺失';
  else if (points.length>=4) {
    if (up<=-80 || (down!==null && down<=-80)) message='接收信号偏弱';
    else if (du!==null && Math.min(du,dd)<=-10) message='信号较参考下降';
    else if (crc>=10 && retry>=30) message='错包和重发偏多，疑似干扰';
    else if (retry>=40 || median(1)<90 || median(3)<80) message='检查回传与丢包';
    else { tone='ok'; message='近期链路平稳'; }
  }
  return {up,down,du,dd,ready,seconds,crc,retry,pwm,message,tone};
}
