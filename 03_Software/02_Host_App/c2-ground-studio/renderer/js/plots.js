// Work in CSS pixels, with a HiDPI backing store independent of layout.
export function surface(canvas) {
  const w = canvas.clientWidth, h = canvas.clientHeight;
  const ratio = Math.min(2, window.devicePixelRatio || 1);
  if (canvas.width !== Math.round(w*ratio) || canvas.height !== Math.round(h*ratio)) {
    canvas.width = Math.round(w*ratio);
    canvas.height = Math.round(h*ratio);
  }
  const c = canvas.getContext('2d');
  c.setTransform(ratio,0,0,ratio,0,0);
  c.clearRect(0,0,w,h);
  c.lineCap = c.lineJoin = 'round';
  return {c,w,h};
}

const ink = '#1a3154', muted = '#5c718e', blue = '#335bfa', teal = '#008b81';
const pointers = new WeakMap();
function plot(canvas, lo, hi, xLabel, unit) {
  const {c,w,h} = surface(canvas);
  if (!pointers.has(canvas)) {
    pointers.set(canvas,null);
    canvas.addEventListener('pointermove', e => pointers.set(canvas,e.offsetX));
    canvas.addEventListener('pointerleave', () => pointers.set(canvas,null));
  }
  const left=53, right=w-31, top=49, bottom=h-30;
  const X = f => left+(right-left)*f;
  const Y = v => bottom-(v-lo)/(hi-lo)*(bottom-top);
  const text = (s,x,y,color=muted,align='center',bold=false) => {
    c.textAlign=align;
    c.font=(bold?'600 13px':'12px')+' "Segoe UI", "Microsoft YaHei UI", sans-serif';
    c.fillStyle=color;
    c.fillText(s,x,y);
  };
  function line(x1,y1,x2,y2,color='#dfe6f2') {
    c.strokeStyle=color;
    c.lineWidth=1;
    c.beginPath(); c.moveTo(x1,y1); c.lineTo(x2,y2); c.stroke();
  }
  function point(x,y,color) {
    c.fillStyle=color; c.strokeStyle='white'; c.lineWidth=2;
    c.beginPath(); c.arc(x,y,4.5,0,2*Math.PI); c.fill(); c.stroke();
  }
  const cols = w<650 ? 4 : w<980 ? 6 : 8;
  for (let i=0;i<=cols;i++) {
    const x=X(i/cols);
    line(x,top,x,bottom,'#e6ecf6');
    text(xLabel(i/cols),x,h-10);
  }
  for (let i=0;i<=4;i++) {
    const val=lo+(hi-lo)*i/4, y=Y(val);
    line(left,y,right,y,val===0?'#acbbd3':'#dfe6f2');
    text(+val.toFixed(2),left-10,y+4,muted,'right');
  }
  text(unit,right,25,muted,'right');
  const mouse=pointers.get(canvas);
  const hover=mouse>=left && mouse<=right ? (mouse-left)/(right-left) : null;
  function trace(values,color,xAt,fill=false) {
    if (!values.length) return;
    c.beginPath();
    values.forEach((v,i)=>c.lineTo(xAt(i),Y(v)));
    c.lineWidth=2; c.strokeStyle=color; c.stroke();
    if (fill) {
      c.lineTo(xAt(values.length-1),bottom);
      c.lineTo(xAt(0),bottom);
      const g=c.createLinearGradient(0,top,0,bottom);
      g.addColorStop(0,color+'54'); g.addColorStop(1,color+'05');
      c.fillStyle=g; c.fill();
    }
  }
  function cursor(x) {
    c.setLineDash([4,4]); line(x,top,x,bottom,'#526685'); c.setLineDash([]);
  }
  return {X,Y,text,line,point,hover,trace,cursor,left,right,top,bottom};
}

export function drawScope(canvas,series,yMin,yMax,unit) {
  const n=series[0].data.length;
  if (unit === '°/s') {
    let peak=0;
    for (const s of series) for (const v of s.data) peak=Math.max(peak,Math.abs(v));
    yMax=[10,25,50,100,250,500,1000,2000].find(limit=>peak<=limit*.95) ?? Math.ceil(peak*1.1);
    yMin=-yMax;
  }
  // Expand the nominal range if a real sample would be clipped.
  for (const s of series) for (const v of s.data) {
    yMin=Math.min(yMin,Math.floor(v)); yMax=Math.max(yMax,Math.ceil(v));
  }
  const count=Math.max(1,n-1);
  const p=plot(canvas,yMin,yMax,f=>n>1?Math.round(f*count):'–',unit+'   /   采样点');
  const x=i=>p.X(i/count);
  const index=p.hover===null?n-1:Math.round(p.hover*(n-1));
  if (n && p.hover!==null) p.cursor(x(index));
  series.forEach(({data,label,color},i)=>{
    const start=p.left+i*145;
    p.line(start,21,start+15,21,color);
    p.point(start+7,21,color);
    const val=data[index];
    p.text(label+'   '+(val==null?'—':val.toFixed(2)),start+24,26,color,'left',true);
    p.trace(data,color,x);
    if (val!=null) p.point(x(index),p.Y(val),color);
  });
  if (!n) p.text('等待采样',p.X(.5),(p.top+p.bottom)/2);
  else if (p.hover!==null) p.text('#'+index,p.right-148,25,ink,'right',true);
}

export function drawFft(canvas,magX,magY,fsHz,lpfHz) {
  const bins=magX.length;
  const hz=k=>k*fsHz/(2*bins);
  let peakBin=0,peakVal=0;
  for (let k=6;k<bins;k++) {
    const v=Math.max(magX[k],magY[k]);
    if (v>peakVal) { peakVal=v; peakBin=k; }
  }
  const max=4*Math.ceil(Math.max(1,...magX,...magY)/4);
  const p=plot(canvas,0,max,f=>(f*fsHz/2).toFixed(1), '°/s   /   Hz');
  const x=k=>p.X(k/bins);
  const selected=p.hover===null?peakBin:Math.min(bins-1,Math.round(p.hover*bins));
  if (peakVal || p.hover!==null) {
    p.cursor(x(selected));
    p.text((p.hover===null?'主峰  ':'')+hz(selected).toFixed(2)+' Hz',p.X(.55),26,ink,'center',true);
  }
  [magX,magY].forEach((data,i)=>{
    const color=i?teal:blue;
    p.trace(data,color,x,true);
    p.point(x(selected),p.Y(data[selected]),color);
    p.text((i?'Gy   ':'Gx   ')+data[selected].toFixed(2),p.left+i*91,26,color,'left',true);
  });
  return {peakHz:hz(peakBin),peakVal,lpfHz};
}

export function drawRateCurve(canvas,maxAngleDeg,angleKp) {
  const p=plot(canvas,-100,100,f=>(f*200-100)+'%', '输入 / 输出 %');
  p.line(p.X(0),p.bottom,p.X(1),p.top,'#a2b0c8');
  const curve=Array.from({length:201},(_,i)=>{
    const x=i/100-1;
    return 100*(.7*x+.3*x*x*x);
  });
  p.trace(curve,blue,i=>p.X(i/200));
  p.text('Expo 30%    ·    Kp '+Number(angleKp??4.5).toFixed(1)+'    ·    ±'+maxAngleDeg+'°',p.left,25,ink,'left',true);
  const i=Math.round((p.hover??.75)*200);
  const x=p.X(i/200),y=p.Y(curve[i]);
  p.cursor(x); p.point(x,y,blue);
  p.text(curve[i].toFixed(1)+'%',x+(i>150?-12:12),y+(i>150?19:-14),blue,i>150?'right':'left',true);
}
