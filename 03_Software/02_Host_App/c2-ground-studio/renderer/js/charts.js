/**
 * High-DPI Avionics 2D Renderers for C2 Ground Studio:
 *  - Aviation Primary Flight Display (Artificial Horizon PFD)
 *  - Multi-channel oscilloscope
 *  - Radix-2 Cooley-Tukey FFT Vibration Spectrum Analyzer
 *  - C2-FC20-CH592 V2.0 Top-Down Physical PCB & Motor Map (WS2812 = Nose)
 *  - Dual Mode-2 Virtual Gimbal Sticks
 *  - Stick Rate / Expo Curve Preview
 */

export function drawPfd(canvas, rollDeg, pitchDeg, yawDeg, vbatMv, lqPct) {
  const ctx = canvas.getContext('2d');
  const W = canvas.width, H = canvas.height;
  const cx = W / 2, cy = H / 2;
  ctx.clearRect(0, 0, W, H);

  /* 1. Sky / Ground Artificial Horizon */
  const rollRad = (rollDeg || 0) * Math.PI / 180;
  const pitchPx = Math.max(-90, Math.min(90, (pitchDeg || 0))) * 2.8;

  ctx.save();
  ctx.beginPath();
  ctx.rect(42, 22, W - 84, H - 52);
  ctx.clip();

  ctx.translate(cx, cy);
  ctx.rotate(-rollRad);

  const skyGrad = ctx.createLinearGradient(0, -H, 0, pitchPx);
  skyGrad.addColorStop(0, '#2540bc');
  skyGrad.addColorStop(1, '#519ffe');
  ctx.fillStyle = skyGrad;
  ctx.fillRect(-W, -H, W * 2, H + pitchPx);

  const gndGrad = ctx.createLinearGradient(0, pitchPx, 0, H);
  gndGrad.addColorStop(0, '#986647');
  gndGrad.addColorStop(1, '#402e35');
  ctx.fillStyle = gndGrad;
  ctx.fillRect(-W, pitchPx, W * 2, H);

  /* Horizon line */
  ctx.strokeStyle = '#7cc8ff';
  ctx.lineWidth = 2;
  ctx.beginPath();
  ctx.moveTo(-W, pitchPx);
  ctx.lineTo(W, pitchPx);
  ctx.stroke();

  /* Pitch Ladder (-30..+30 deg) */
  ctx.font = '10px ui-monospace, Consolas, monospace';
  ctx.fillStyle = 'rgba(230,241,255,0.85)';
  ctx.strokeStyle = 'rgba(230,241,255,0.7)';
  ctx.lineWidth = 1.2;
  for (let deg = -30; deg <= 30; deg += 10) {
    if (deg === 0) continue;
    const y = pitchPx - deg * 2.8;
    const half = (deg % 20 === 0) ? 46 : 26;
    ctx.beginPath();
    ctx.moveTo(-half, y); ctx.lineTo(-12, y);
    ctx.moveTo(12, y);    ctx.lineTo(half, y);
    ctx.stroke();
    ctx.textAlign = 'right';
    ctx.fillText(String(deg), -half - 4, y + 3);
    ctx.textAlign = 'left';
    ctx.fillText(String(deg), half + 4, y + 3);
  }
  ctx.restore();

  /* 2. Fixed Aircraft Reticle */
  ctx.strokeStyle = '#ffab00';
  ctx.lineWidth = 2.6;
  ctx.beginPath();
  ctx.moveTo(cx - 42, cy); ctx.lineTo(cx - 12, cy); ctx.lineTo(cx - 12, cy + 8);
  ctx.moveTo(cx + 42, cy); ctx.lineTo(cx + 12, cy); ctx.lineTo(cx + 12, cy + 8);
  ctx.stroke();
  ctx.fillStyle = '#ffab00';
  ctx.beginPath(); ctx.arc(cx, cy, 3, 0, Math.PI * 2); ctx.fill();

  /* 3. Top Roll Bank Arc */
  const arcR = 92;
  ctx.strokeStyle = 'rgba(0,229,255,0.55)';
  ctx.lineWidth = 1.5;
  ctx.beginPath();
  ctx.arc(cx, cy, arcR, -Math.PI * 0.83, -Math.PI * 0.17);
  ctx.stroke();

  const bankAngle = -Math.PI / 2 - Math.max(-1.0, Math.min(1.0, rollRad));
  const bx = cx + Math.cos(bankAngle) * (arcR - 3);
  const by = cy + Math.sin(bankAngle) * (arcR - 3);
  ctx.fillStyle = '#43e0c4';
  ctx.beginPath(); ctx.arc(bx, by, 4, 0, Math.PI * 2); ctx.fill();

  /* 4. Bottom Compass Heading Tape */
  const hdg = ((yawDeg || 0) % 360 + 360) % 360;
  ctx.fillStyle = 'rgba(6, 10, 17, 0.9)';
  ctx.fillRect(42, H - 28, W - 84, 24);
  ctx.strokeStyle = 'rgba(0,229,255,0.35)';
  ctx.strokeRect(42, H - 28, W - 84, 24);
  ctx.font = 'bold 11px ui-monospace, Consolas, monospace';
  ctx.fillStyle = '#7cc8ff';
  ctx.textAlign = 'center';
  const dirs = ['N', 'NE', 'E', 'SE', 'S', 'SW', 'W', 'NW'];
  const card = dirs[Math.round(hdg / 45) % 8];
  ctx.fillText(`HDG ${hdg.toFixed(0).padStart(3, '0')}° (${card})`, cx, H - 12);

  /* 5. Left 2S VBAT Vertical Tape & Right LQ Vertical Tape */
  const drawTape = (x, label, frac, txt, color) => {
    ctx.fillStyle = 'rgba(6,10,17,0.88)';
    ctx.fillRect(x, 22, 34, H - 52);
    ctx.strokeStyle = 'rgba(88,166,255,0.28)';
    ctx.strokeRect(x, 22, 34, H - 52);
    const fh = Math.max(0, Math.min(1, frac)) * (H - 76);
    ctx.fillStyle = color;
    ctx.fillRect(x + 12, H - 36 - fh, 10, fh);
    ctx.fillStyle = '#e6f1ff';
    ctx.font = 'bold 11px ui-monospace, Consolas, monospace';
    ctx.textAlign = 'center';
    ctx.fillText(label, x + 17, 34);
    ctx.fillText(txt, x + 17, H - 12);
  };
  const vFrac = ((vbatMv || 0) - 6400) / (8400 - 6400);
  const vCol = (vbatMv < 6600 && vbatMv > 4500) ? '#ff3b5c' : (vbatMv < 7000 && vbatMv > 4500 ? '#ffab00' : '#43e0c4');
  drawTape(4, '2S', vFrac, `${((vbatMv || 0) / 1000).toFixed(1)}V`, vCol);
  drawTape(W - 38, 'LQ', (lqPct || 0) / 100, `${lqPct || 0}%`, '#7cc8ff');
}

export { drawScope, drawFft, drawRateCurve } from './plots.js';
export { drawGimbals } from './gimbals.js';

/* Radix-2 Cooley-Tukey FFT Magnitude Spectrum (N must be power of 2, e.g. 128) */
export function computeFftMagnitude(samples) {
  const N = 128;
  const re = new Float64Array(N);
  const im = new Float64Array(N);
  const len = samples.length;
  const start = Math.max(0, len - N);
  let mean = 0;
  for (let i = 0; i < N; i++) {
    const v = (start + i < len) ? samples[start + i] : 0;
    mean += v;
  }
  mean /= N;
  for (let i = 0; i < N; i++) {
    const v = ((start + i < len) ? samples[start + i] : 0) - mean;
    const hann = 0.5 * (1 - Math.cos((2 * Math.PI * i) / (N - 1)));
    re[i] = v * hann;
  }

  /* Bit-reversal permutation */
  for (let i = 1, j = 0; i < N; i++) {
    let bit = N >> 1;
    for (; j & bit; bit >>= 1) j ^= bit;
    j ^= bit;
    if (i < j) {
      [re[i], re[j]] = [re[j], re[i]];
      [im[i], im[j]] = [im[j], im[i]];
    }
  }
  /* Butterfly stages */
  for (let size = 2; size <= N; size <<= 1) {
    const half = size >> 1;
    const angStep = (-2 * Math.PI) / size;
    for (let i = 0; i < N; i += size) {
      for (let j = 0; j < half; j++) {
        const ang = angStep * j;
        const wr = Math.cos(ang), wi = Math.sin(ang);
        const tr = wr * re[i + j + half] - wi * im[i + j + half];
        const ti = wr * im[i + j + half] + wi * re[i + j + half];
        re[i + j + half] = re[i + j] - tr;
        im[i + j + half] = im[i + j] - ti;
        re[i + j] += tr;
        im[i + j] += ti;
      }
    }
  }

  const mags = new Float32Array(N / 2);
  for (let k = 0; k < N / 2; k++) {
    mags[k] = Math.hypot(re[k], im[k]) / (N / 2);
  }
  return mags;
}

export function drawBoardMap(canvas, motors, propsOut, rollDeg, pitchDeg) {
  const ctx = canvas.getContext('2d');
  const W = canvas.width, H = canvas.height;
  const cx = W / 2, cy = H / 2 + 6;
  ctx.clearRect(0, 0, W, H);

  /* X Arms */
  for (const r of [77,139]) {
    ctx.beginPath(); ctx.arc(cx,cy,r,0,Math.PI*2);
    ctx.lineWidth=3; ctx.strokeStyle='#334765'; ctx.stroke();
  }
  ctx.strokeStyle = '#485e7e';
  ctx.lineWidth = 8;
  ctx.beginPath();
  ctx.moveTo(cx - 110, cy - 95); ctx.lineTo(cx + 110, cy + 95);
  ctx.moveTo(cx - 110, cy + 95); ctx.lineTo(cx + 110, cy - 95);
  ctx.stroke();

  /* 30x30mm FC PCB Box */
  ctx.fillStyle = '#19334a';
  ctx.strokeStyle = '#43e0c4';
  ctx.lineWidth = 2;
  ctx.beginPath();
  ctx.roundRect(cx - 58, cy - 58, 116, 116, 12);
  ctx.fill(); ctx.stroke();

  /* Antenna on Left (-Y) */
  ctx.fillStyle = '#d4a017';
  ctx.fillRect(cx - 54, cy - 28, 11, 56);
  ctx.fillStyle = '#8b949e';
  ctx.font = '9.5px ui-monospace, Consolas, monospace';
  ctx.textAlign = 'center';
  ctx.fillText('ANT E1', cx - 78, cy + 3);

  /* J9/J10 on Right (+Y) */
  ctx.fillStyle = '#c8d6e5';
  ctx.fillRect(cx + 46, cy - 30, 10, 26);
  ctx.fillRect(cx + 46, cy + 4, 10, 20);
  ctx.fillStyle = '#8b949e';
  ctx.fillText('J9/J10', cx + 80, cy + 3);

  /* WS2812 Nose LED at Top (+X) */
  ctx.fillStyle = '#7cc8ff';
  ctx.shadowColor = '#7cc8ff'; ctx.shadowBlur = 12;
  ctx.fillRect(cx - 8, cy - 52, 16, 10);
  ctx.shadowBlur = 0;

  ctx.fillStyle = '#43e0c4';
  ctx.beginPath();
  ctx.moveTo(cx, cy - 118); ctx.lineTo(cx - 10, cy - 100); ctx.lineTo(cx + 10, cy - 100);
  ctx.closePath(); ctx.fill();
  ctx.font = 'bold 11px ui-monospace, Consolas, monospace';
  ctx.fillText('WS2812 NOSE (+X)', cx, cy - 124);

  /* BMI270 & CH592F labels */
  ctx.fillStyle = '#1b2434';
  ctx.fillRect(cx - 18, cy - 8, 22, 22);
  ctx.fillRect(cx + 10, cy - 20, 18, 14);
  ctx.fillStyle = '#9fc5e8';
  ctx.font = '9px ui-monospace, Consolas, monospace';
  ctx.fillText('592F', cx - 7, cy + 6);
  ctx.fillText('270', cx + 19, cy - 10);

  /* 4 Motors [M1=FL, M2=RL, M3=FR, M4=RR] */
  const mList = [
    { name: 'M1 FL', pin: 'PB4', x: cx - 110, y: cy - 95, cw: !propsOut, d: motors[0] || 0 },
    { name: 'M2 RL', pin: 'PB7', x: cx - 110, y: cy + 95, cw: !!propsOut, d: motors[1] || 0 },
    { name: 'M3 FR', pin: 'PA9', x: cx + 110, y: cy - 95, cw: !!propsOut, d: motors[2] || 0 },
    { name: 'M4 RR', pin: 'PA11',x: cx + 110, y: cy + 95, cw: !propsOut, d: motors[3] || 0 }
  ];

  mList.forEach(m => {
    const frac = Math.min(1, m.d / 2000);
    const col = m.cw ? '#7cc8ff' : '#43e0c4';
    ctx.fillStyle = '#172640';
    ctx.lineWidth = 4;
    ctx.strokeStyle = '#445676';
    ctx.beginPath(); ctx.arc(m.x,m.y,36,0,Math.PI*2); ctx.fill(); ctx.stroke();
    ctx.strokeStyle=col;
    ctx.beginPath(); ctx.arc(m.x,m.y,36,-Math.PI/2,2*Math.PI*frac-Math.PI/2); ctx.stroke();

    ctx.fillStyle = '#e6f1ff';
    ctx.font = 'bold 11px ui-monospace, Consolas, monospace';
    ctx.fillText(m.name, m.x, m.y - 11);
    ctx.fillStyle = col;
    ctx.font = '10px ui-monospace, Consolas, monospace';
    ctx.fillText(m.cw ? '↻ CW' : '↺ CCW', m.x, m.y + 3);
    ctx.fillStyle = '#acbfdc';
    ctx.fillText(`${Math.round(frac * 100)}%`, m.x, m.y + 18);
  });

  ctx.fillStyle = '#acbfdc';
  ctx.font = '11px ui-monospace, Consolas, monospace';
  ctx.fillText(`当前姿态 R:${(rollDeg || 0).toFixed(1)}°  P:${(pitchDeg || 0).toFixed(1)}°`, cx, H - 8);
}
