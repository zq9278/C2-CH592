// $C reports are emitted only by the remoter's boot wizard via the bound FC.
// This view never sends a flight, storage or configuration command.
const $ = id => document.getElementById(id);
const channels = ['横滚 · ROLL','俯仰 · PITCH','偏航 · YAW','油门 · THR'];

export function validReport(data) {
  if (!Array.isArray(data) || data.length !== 7) return false;
  const [phase,mask,count,arm,raw,low,high] = data;
  const uint = (n,max) => Number.isInteger(n) && n>=0 && n<=max;
  return uint(phase,5) && uint(mask,15) && uint(count,100) && uint(arm,1)
    && [raw,low,high].every(row=>Array.isArray(row) && row.length===4 && row.every(v=>uint(v,4095)))
    && raw.every((v,i)=>low[i]<=v && v<=high[i])
    && (phase<2 || (mask===15 && count===100));
}

export function setupCalibration() {
  let mode='none', report=null, received=0, demoStart=null, saved=false;
  const rows=channels.map(name=>{
    const row=$('calRows').insertRow();
    for (let j=0;j<6;j++) row.insertCell();
    row.cells[0].textContent=name;
    return row;
  });

  function toggle(open) {
    $('rcCal').hidden=!open;
    $('rcMonitor').hidden=open;
    $('btnCal').setAttribute('aria-expanded',String(open));
    $('btnCal').textContent=open?'返回通道':'摇杆校准';
    if (!open && mode==='sim') demoStart=null;
    render();
  }

  function render() {
    if ($('rcCal').hidden) return;
    const sim=mode==='sim';
    const demo=demoStart!==null;
    const expired=report && !saved && !sim && performance.now()-received>800;
    const data=demo ? demoReport(performance.now()-demoStart) : sim || expired ? null : report;
    $('calDemo').hidden=!sim;
    $('calDemo').textContent=demo?'重新演示':'演示流程';
    $('calSource').textContent=sim?'SIM · 仅演示，不写入设备':mode!=='serial'?'未连接飞控':
      expired?'校准数据中断':saved?'遥控器 · 已保存':data?'遥控器 · 实时 ADC':'等待遥控器进入校准';
    let step=-1;
    let title='准备校准　·　油门最低，其余三轴回中';
    let hint='两端需使用支持校准进度的固件并已对频。用 115200 波特率连接飞控。遥控器关机后按住五向键中心 TRIM_OK 开机，红蓝灯交替闪烁时松开两个按键。';
    if (expired) {
      title='没有收到后续进度';
      hint='请检查对频、串口与遥控器指示灯。未收到写入确认，请勿据此判定已保存。';
    }
    if (data) {
      const [phase,mask,count,arm]=data;
      step=[0,1,2,2,3,3][phase];
      [title,hint]=[
        ['静置采样　'+count+'%','油门最低，横滚、俯仰、偏航保持居中。连续稳定 0.5 秒后再推杆。'],
        ['采集四轴行程　'+channels.filter((_,i)=>mask&(1<<i)).length+' / 4','两个摇杆沿边缘慢慢绕满四角，确保每个方向都到达机械限位。未完成的通道请再推一次。'],
        ['回中并收油门','右杆回中，左杆左右居中并拉到底，保持稳定。'],
        ['可以确认保存','保持油门最低、三轴居中。短按遥控器 TRIM_OK 或 SW5，等待写入确认。'],
        [sim?'演示完成':'校准值已写入遥控器','保持 SW2 上锁、油门最低。返回通道页检查三轴回中、方向及油门零点。'],
        ['写入失败，已恢复原配置','保持摇杆归位，短按 TRIM_OK 重试，或长按 SW4 退出。']
      ][phase];
      if (arm && !saved) {
        title='请将 SW2 拨回上锁位';
        hint='解锁开关开启时不能保存校准。';
      }
    }
    $('calTitle').textContent=title;
    $('calHint').textContent=hint;
    [...$('calSteps').children].forEach((li,i)=>{
      li.className=i<step?'past':i===step?'current':'';
    });
    rows.forEach((row,i)=>{
      const done=data && (data[1]&(1<<i));
      const values=data?[data[5][i],data[4][i],data[6][i],data[6][i]-data[5][i],
        done?'已覆盖':data[0]===0?'采样中':'待打满']:['—','—','—','—','待采集'];
      row.classList.toggle('complete',!!done);
      values.forEach((v,j)=>row.cells[j+1].textContent=v);
    });
  }

  $('btnCal').onclick=()=>toggle($('rcCal').hidden);
  $('calDemo').onclick=()=>{ demoStart=performance.now(); render(); };
  setInterval(()=>{
    if (demoStart!==null || (report && !saved && performance.now()-received>800)) render();
  },120);
  return {
    reset(nextMode) {
      mode=nextMode;
      report=demoStart=null;
      saved=false;
      render();
    },
    active() {
      return mode==='serial' && !!report && performance.now()-received<800;
    },
    accept(data) {
      if (mode!=='serial' || !validReport(data)) return;
      const first=!report || performance.now()-received>800 || (saved && data[0]!==4);
      received=performance.now();
      report=data;
      saved=data[0]===4;
      if (first) toggle(true);
      else render();
      return true;
    }
  };
}

function demoReport(ms) {
  const center=[2350,2320,2390,1590];
  const phase=ms<1200?0:ms<5200?1:ms<6400?2:ms<8200?3:4;
  const low=[],high=[],raw=[];
  let mask=0;
  center.forEach((v,i)=>{
    const f=Math.max(0,Math.min(1,(ms-1200-i*750)/1500));
    const start=i===3?0:700;
    low.push(v-Math.round(start*Math.min(1,2*f)));
    high.push(v+Math.round((i===3?1480:720)*Math.max(0,2*f-1)));
    raw.push(f===1?v:f<.5?low[i]:high[i]);
    if (f===1) mask|=1<<i;
  });
  return [phase,mask,Math.min(100,Math.floor(ms/12)),0,raw,low,high];
}
