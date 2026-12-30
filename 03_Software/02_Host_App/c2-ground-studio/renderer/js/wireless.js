import { survey } from './link-survey.mjs';
// Protocol v3. The FC owns counters. Sample only while the diagnostics page is visible.
const $ = id => document.getElementById(id);
const pct = n => n >= 0 && n <= 100 ? n + '%' : '—';
const ms = us => us > 0 ? (us / 1000).toFixed(2) + ' ms' : '—';
const strength = v => v > -128 ? v + ' dBm' : '—';
const stageNames = ['正常跟踪', '加强跟踪', '指令衰减', '请求回平', '遥控失联'];
const labels = ['上行 LQ · RSSI','回传 LQ · RSSI','相邻有效包间隔','最长有效包间隔','跨信道重发补回率','失联次数'];
export function setupWireless(state) {
  const metrics = labels.map(label => {
    const cell = document.createElement('div');
    cell.innerHTML = '<span></span><strong></strong><small></small>';
    cell.firstChild.textContent = label;
    $('airMetrics').append(cell);
    return cell;
  });
  const tiles = Array.from({ length:16 }, () => {
    const box = document.createElement('div');
    box.innerHTML = '<span></span><strong></strong><small></small>';
    $('airGrid').append(box);
    return box;
  });
  let snapshot, channels = [], history = [], request = -Infinity, lastClock;
  let reference=null, phy='', nextInfo=0;
  const mark=$('airMark');
  mark.onclick=()=>{
    const s=survey(history);
    if (!s?.ready || !snapshot || performance.now()-snapshot.time>2200 || !state.connected) return;
    reference={up:s.up,down:s.down,label:snapshot.label};
    render();
  };
  function reset() {
    reference=null; phy=''; nextInfo=0;
    snapshot = null;
    channels = [];
    history = [];
    lastClock = undefined;
    request = -Infinity;
    render();
  }
  function plot(now) {
    const cv = $('airHistory');
    if (!cv.clientWidth) return;
    const width = cv.clientWidth, h = cv.clientHeight, ratio = window.devicePixelRatio || 1;
    cv.width = width * ratio;
    cv.height = h * ratio;
    const g = cv.getContext('2d');
    g.scale(ratio,ratio);
    g.font = '11px Arial';
    g.fillStyle = '#586c8a';
    const y = lq => 10 + (100-lq)*(h-32)/100;
    for (const lq of [0,25,50,75,100]) {
      g.fillText(lq+'%',0,y(lq)+4);
      g.fillStyle='#e6ecf6';
      g.fillRect(38,y(lq),width-48,1);
      g.fillStyle='#586c8a';
    }
    const x = sec => width-12-(width-50)*sec/90;
    for (const sec of [90,60,30,0]) g.fillText(sec ? '-'+sec+' s' : '现在',x(sec)-(sec ? 0 : 22),h-2);
    for (const [i,color] of [[1,'#3455ed'],[3,'#008971']]) {
      let prev;
      g.strokeStyle=g.fillStyle=color;
      g.lineWidth=2;
      g.beginPath();
      for (const pt of history) {
        if (pt.v[i] > 100 || now-pt.time>90000) { prev=null; continue; }
        const px=x((now-pt.time)/1000), py=y(pt.v[i]);
        if (!prev || pt.time-prev.time>2000) g.moveTo(px,py);
        else g.lineTo(px,py);
        g.fillRect(px-1.5,py-1.5,3,3);
        prev=pt;
      }
      g.stroke();
    }
  }
  function render() {
    if (state.activeTab!=='wireless') return;
    const now=performance.now();
    const fresh = snapshot && now-snapshot.time<2300;
    const a=fresh && snapshot.v;
    const stage=a ? a[4] : -1;
    const binding = state.latest.rx?.[0]===3;
    const live = a && stage<4 && !binding;
    const status=$('airState');
    status.textContent = !state.connected ? '未连接' : !a ? '等待诊断数据' : binding ? '对频中' : stageNames[stage];
    status.dataset.tone = !a || binding ? '' : stage>=3 ? 'bad' : stage ? 'warn' : 'ok';
    $('airFresh').textContent = a ? '200 Hz 控制 · '+(phy==='2 Mbps'?'飞控 2 Mbps，与内置 1 Mbps 不同':phy || '速率待确认')+' · 每秒更新　' + snapshot.label :
      '配套固件 1 Mbps · 连接飞控串口后读取实际速率';
    const diag=live ? survey(history,reference) : null;
    mark.disabled=!diag?.ready || !state.connected;
    mark.textContent=reference?'重新记录参考':'记录当前参考';
    $('airCause').textContent=diag?.message || (a && !binding?'无有效控制包':'等待有效数据');
    $('airCause').dataset.tone=diag?.tone || (a && !binding?'bad':'');
    const stats=$('airStats');
    stats.replaceChildren();
    const delta=n=>n==null?'—':(n>0?'+':'')+n+' dB';
    const rate=n=>n==null?'—':n.toFixed(1)+' 次/秒';
    for(const [key,val] of [['上行变化',delta(diag?.du)],['回传变化',delta(diag?.dd)],
                             ['CRC 错误',rate(diag?.crc)],['跨频重发',rate(diag?.retry)],
                             ['窗口内 PWM',diag?(diag.pwm?'有输出':'关闭'):'—']]) {
      const box=document.createElement('span'), num=document.createElement('b');
      num.textContent=val; box.append(key,num); stats.append(box);
    }
    $('airHint').textContent=(reference ?
      '参考 '+reference.label+'　上行 '+reference.up+' / 回传 '+reference.down+' dBm。' :
      '近距离无遮挡时记录双向参考，移动后看变化。')+
      ' 近 '+(diag?diag.seconds.toFixed(0):'—')+' 秒统计，负值表示衰减。错包也可能源于弱信号或供电波动。';
    const map = a ? a[7] : 0;
    const metric = (i, value, note) => {
      metrics[i].children[1].textContent = a ? value : '—';
      metrics[i].children[2].textContent = a ? note : '等待回报';
    };
    if (a) {
      metric(0, live ? pct(a[1]) : '—', live ? strength(a[0]) : '未收到控制包');
      metric(1, live ? pct(a[3]) : '—', live && a[3]!==255 ? strength(a[2]) : '暂无应答');
      metric(2, live ? ms(a[8]) : '—',live ? '包龄 ' + a[5] + ' ms' : '无实时控制');
      metric(3, ms(a[9]), '本次接收会话');
      metric(4, a[10] ? (100*a[11]/a[10]).toFixed(1)+'%' : '—',a[11]+' 补回 / '+a[10]+' 重发');
      metric(5, String(a[12]), '累计超时 ≥ 300 ms');
    } else metrics.forEach((_,i)=>metric(i));
    $('airSummary').textContent = a ?
      '硬件 CRC 错误 '+a[14]+' 次　　控制间隔达到 30 ms 共 '+a[15]+' 次　　达到 100 ms 共 '+a[16]+' 次　　避频表变更 '+a[13]+' 次' :
      '统计从飞控接收会话开始。断开串口后不再显示实时数值。';
    const excluded=map.toString(2).split('1').length-1;
    $('airMap').textContent = !live ? '等待同步' :
      (a[6]===map ? '双端一致' : '同步中')+' · 暂避 '+excluded+' / 16';
    const rows = channels.filter(c=>c && now-c.time<2400).sort((x,y)=>x.id-y.id);
    tiles.forEach((tile,i)=>{
      const c = rows[i];
      const valid = a && c;
      const avoided = valid && live && (map & (1<<c.index));
      const n = valid ? c.ok+c.miss : 0;
      const rate = n ? c.miss/n : 0;
      tile.dataset.tone = !n ? '' : rate>=.35 ? 'bad' : rate>=.1 ? 'warn' : 'ok';
      tile.classList.toggle('avoided',!!avoided);
      tile.children[0].textContent = valid ? 'CH '+String(c.id).padStart(2,'0')+(avoided?' · 暂避':'') : 'CH —';
      tile.children[1].textContent = n ? (rate*100).toFixed(1)+'%' : '—';
      tile.children[2].textContent = valid ? c.miss+'/'+n+'　CRC '+c.crc : '等待信道数据';
      tile.title = valid ? '首发成功 '+c.ok+'，首发缺失 '+c.miss+'，CRC 错误 '+c.crc : '';
    });
    plot(now);
  }
  function accept(line) {
    if (line.startsWith('# air=')) {
      const match=line.match(/^# air=([12])Mbps /);
      if (match) phy=match[1]+' Mbps';
      return;
    }
    let v;
    try { v=JSON.parse(line.slice(3)); } catch { return; }
    if (!Array.isArray(v) || v.length!==17 || !v.every(Number.isSafeInteger)) return;
    const time = performance.now();
    if (line.startsWith('$W,')) {
      if (v[4]<0 || v[4]>4 || v[1]<0 || v[1]>100 || v[3]<0 || (v[3]>100 && v[3]!==255) ||
          v.slice(6).some(x=>x<0) || v[6]>65535 || v[7]>65535) return;
      if (lastClock!==undefined && state.latest.t<lastClock) reset();
      lastClock=state.latest.t;
      if (snapshot && (v[10]<snapshot.v[10] || v[14]<snapshot.v[14])) reference=null;
      snapshot={v,time,pwm:!!state.latest.m?.some(x=>x>0),label:new Date().toLocaleTimeString('zh-CN',{hour12:false})};
      if (state.activeTab==='wireless') {
        history=history.filter(p=>time-p.time<90000).slice(-119);
        history.push(snapshot);
      }
    } else {
      if (![0,4,8,12].includes(v[0]) || v.some(n=>n<0 || n>65535)) return;
      for (let j=1;j<17;j+=4) {
        const [id,ok,miss,crc]=v.slice(j,j+4);
        if (id>36) continue;
        const index=v[0]+(j-1)/4;
        channels[index]={index,id,ok,miss,crc,time};
      }
    }
    if (line.startsWith('$W,') || v[0]===12) render();
  }
  function refresh() {
    if (state.activeTab!=='wireless') return;
    const now=performance.now();
    if (state.connected && state.mode==='serial' && !state.replaying && now-request>=950) {
      request=now;
      if (!phy && now>=nextInfo) {
        nextInfo=now+15000;
        window.c2.serial.send('airinfo');
      }
      window.c2.serial.send('rfdiag');
    }
    if (!snapshot || now-snapshot.time>2200) render();
  }
  setInterval(refresh,250);
  window.addEventListener('resize',render);
  return { accept, refresh, reset };
}
