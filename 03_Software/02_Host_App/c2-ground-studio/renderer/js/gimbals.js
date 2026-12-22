import { surface } from './plots.js';

// The gate is square. Keep both axes independent even at full diagonal travel.
export function drawGimbals(canvas, rc=[]) {
  const {c,w,h}=surface(canvas);
  const tau=2*Math.PI;
  const r=Math.min(w*.19,(h-82)/2);
  const cy=h/2;
  function circle(x,y,r,fill,stroke,width=1) {
    c.beginPath(); c.arc(x,y,r,0,tau);
    if (fill) { c.fillStyle=fill; c.fill(); }
    if (stroke) { c.lineWidth=width; c.strokeStyle=stroke; c.stroke(); }
  }
  function gradient(x,y,r,...colors) {
    const g=c.createLinearGradient(x-r*.45,y-r,x+r*.45,y+r);
    colors.forEach((col,i)=>g.addColorStop(i/(colors.length-1),col));
    return g;
  }
  function label(txt,x,y,color='#60718a',size=12) {
    c.font='600 '+size+'px "Segoe UI", "Microsoft YaHei UI", sans-serif';
    c.fillStyle=color; c.textAlign='center'; c.fillText(txt,x,y);
  }
  function stick(cx,x,y,title,axis,accent) {
    const clamp=v=>Math.min(1,Math.max(-1,v));
    const px=cx+r*.57*clamp(x),py=cy-r*.57*clamp(y);
    label(title,cx,25,'#172e50',14);
    label(axis,cx,h-13);
    // Aluminum bezel, recessed socket and engraved marks.
    c.save();
    c.shadowColor='#283c7038'; c.shadowBlur=13; c.shadowOffsetY=6;
    circle(cx,cy,r,gradient(cx,cy,r,'#ffffff','#c5d1e4','#f9fcff'),'#c4d0e1');
    c.restore();
    circle(cx,cy,r*.935,gradient(cx,cy,r,'#667892','#19263e','#445778'));
    const well=c.createRadialGradient(cx,cy+r*.38,0,cx,cy,r*.89);
    well.addColorStop(0,'#40516d'); well.addColorStop(.8,'#1b2840'); well.addColorStop(1,'#0a1427');
    circle(cx,cy,r*.89,well,'#0d1d38',2);
    for (let i=0;i<72;i++) {
      const a=i*tau/72,dx=Math.cos(a),dy=Math.sin(a);
      const len=i%9===0?.735:i%3===0?.776:.817;
      c.beginPath(); c.moveTo(cx+dx*r*len,cy+dy*r*len);
      c.lineTo(cx+dx*r*.85,cy+dy*r*.85);
      c.lineWidth=i%9===0?2:1; c.strokeStyle=i%9===0?'#eef5ff':'#8698b7'; c.stroke();
    }
    for (const s of [.28,.56]) circle(cx,cy,r*s,null,'#ffffff23');
    c.beginPath(); c.moveTo(cx-r*.72,cy); c.lineTo(cx+r*.72,cy);
    c.moveTo(cx,cy-r*.72); c.lineTo(cx,cy+r*.72);
    c.strokeStyle='#b5cfff77'; c.lineWidth=1; c.stroke();
    // Rubber boot plus a metal stem aligned to the measured vector.
    circle(cx,cy,r*.19,'#0d1626','#5a6b83',2);
    const dist=Math.hypot(px-cx,py-cy);
    c.save(); c.translate(cx,cy); c.rotate(Math.atan2(py-cy,px-cx));
    c.fillStyle=gradient(0,0,r*.076,'#596783','#f6fbff','#687896','#283955');
    c.beginPath(); c.roundRect(-r*.07,-r*.08,dist+r*.14,r*.16,r*.07); c.fill(); c.restore();
    const k=r*.19;
    c.save(); c.shadowColor='#01091799'; c.shadowBlur=9; c.shadowOffsetY=5;
    circle(px,py,k,gradient(px,py,k,'#ffffff','#6c7f9c','#f2f6ff'));
    c.restore();
    circle(px,py,k*.84,'#172641',accent,2.5);
    for(let i=0;i<20;i++) circle(px+Math.cos(i*tau/20)*k*.65,py+Math.sin(i*tau/20)*k*.65,1,'#a3b6d2');
    circle(px,py,k*.46,gradient(px,py,k,'#506787','#112034'),'#607595');
    circle(px,py,k*.16,accent);
  }
  stick(w*.255,(rc[2]||0)/1000,(rc[3]||0)/500-1,'左摇杆   ·   JS1','↔  偏航 YAW      ↕  油门 THR','#4edccd');
  stick(w*.745,(rc[0]||0)/1000,(rc[1]||0)/1000,'右摇杆   ·   JS2','↔  横滚 ROLL      ↕  俯仰 PITCH','#82a5ff');
}
