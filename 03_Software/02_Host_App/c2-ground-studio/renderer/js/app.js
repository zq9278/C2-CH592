import { setupWireless } from './wireless.js';
import { setupRadio } from './radio.js';
import { setupCalibration } from './calibration.js';
import { setupWlinkFlasher } from './wlink.js';
import { QuadScene3D } from './scene3d.js';
import {
  drawPfd, drawScope, computeFftMagnitude, drawFft,
  drawBoardMap, drawGimbals, drawRateCurve
} from './charts.js';

const STATES = ['INIT', 'CALIB', 'DISARMED', 'ARMED', 'FAILSAFE', 'CRASH_LOCK', 'FAULT'];
const FAULTS = [
  [0, 'IMU故障'], [1, '2S低电预警'], [2, '2S严重低电'], [3, '倾角>25°禁解锁'],
  [4, '油门未归零'], [5, '翻机停桨锁存'], [6, '无遥控信号'], [7, '陀螺未校准']
];

const PID_SCHEMA = [
  { key: 'rp',  label: 'Roll Rate Kp',   min: 0.2,  max: 5.0,   step: 0.05 },
  { key: 'ri',  label: 'Roll Rate Ki',   min: 0.0,  max: 4.0,   step: 0.05 },
  { key: 'rd',  label: 'Roll Rate Kd',   min: 0.0,  max: 0.12,  step: 0.002 },
  { key: 'pp',  label: 'Pitch Rate Kp',  min: 0.2,  max: 5.0,   step: 0.05 },
  { key: 'pi',  label: 'Pitch Rate Ki',  min: 0.0,  max: 4.0,   step: 0.05 },
  { key: 'pd',  label: 'Pitch Rate Kd',  min: 0.0,  max: 0.12,  step: 0.002 },
  { key: 'yp',  label: 'Yaw Rate Kp',    min: 0.5,  max: 6.0,   step: 0.05 },
  { key: 'yi',  label: 'Yaw Rate Ki',    min: 0.0,  max: 4.0,   step: 0.05 },
  { key: 'akp', label: '自稳外环 Angle Kp', min: 1.0, max: 10.0, step: 0.1 }
];

const FILTER_SCHEMA = [
  { key: 'glpf', label: '陀螺 Biquad LPF (Hz)', min: 30, max: 220, step: 5 },
  { key: 'idle', label: '怠速 PWM (0..400)',    min: 0,  max: 400, step: 10 }
];

const PID_PRESETS = {
  indoor: { rp: 1.40, ri: 1.00, rd: 0.018, pp: 1.45, pi: 1.05, pd: 0.020, yp: 2.40, yi: 1.50, akp: 3.8, glpf: 90,  idle: 110 },
  sport:  { rp: 1.75, ri: 1.25, rd: 0.024, pp: 1.85, pi: 1.30, pd: 0.026, yp: 2.90, yi: 1.90, akp: 5.0, glpf: 110, idle: 125 },
  acro:   { rp: 2.20, ri: 1.50, rd: 0.032, pp: 2.30, pi: 1.55, pd: 0.034, yp: 3.40, yi: 2.20, akp: 5.8, glpf: 130, idle: 140 }
};

/* ---------------- Global App State ---------------- */
const state = {
  connected: false,
  mode: 'none', // 'serial' | 'none'
  activeTab: 'hud',
  scopePaused: false,
  recording: false,
  replaying: false,
  blackbox: [],
  cliHistory: [],
  cliHistIdx: -1,
  rxCountSec: 0,
  rxHz: 0,
  latest: {
    t: 0, st: 2, flt: 0, vb: 0, lq: 0,
    r: 0, p: 0, y: 0, gx: 0, gy: 0, gz: 0, ax: 0, ay: 0, az: -1,
    rc: [0, 0, 0, 0], m: [0, 0, 0, 0], dt: 0
  },
  fcParams: {
    rp: 1.65, ri: 1.20, rd: 0.022, pp: 1.75, pi: 1.25, pd: 0.024,
    yp: 2.80, yi: 1.80, akp: 4.50, align: 7, idle: 120, vcomp: 1, props_out: 0, glpf: 100
  },
  draftParams: {},
  hist: { gx: [], gy: [], gz: [], ax: [], ay: [], az: [], r: [], p: [], y: [], m1: [], m2: [], m3: [], m4: [] },
  histMax: 300,
  lastFlt: -1,
  displayAtt: { r: 0, p: 0, y: 0 },
  lastAnimMs: 0,
  seqTimer: null
};
state.draftParams = { ...state.fcParams };

const $ = (id) => document.getElementById(id);

const calibration=setupCalibration();
const wlink = setupWlinkFlasher({ showToast });
let staleTimer;
let liveState = null;
const wireless = setupWireless(state);
const radio = setupRadio({ state, live: () => liveState, calibrating: () => calibration.active(), notify: showToast });
function invalidateTelemetry(message) {
  liveState = null;
  radio.render();
  state.lastFlt = -1;
  if ($('chkMotorSafety').checked) {
    resetMotorControls();
    if (state.connected) window.c2.serial.send('stop');
  }
  clearTimeout(staleTimer);
  $('rcMonitor').classList.add('stale');
  $('rcNotice').classList.remove('normal');
  $('rcNotice').textContent=message;
  $('hudFaultSummary').textContent=message;
  $('hudFaultBadges').replaceChildren();
  document.querySelectorAll('.gate-item').forEach(el=>el.className='gate-item');
  for (const [id,label] of Object.entries({chipState:'等待遥测',chipVbat:'2S 电压　—',chipLq:'链路　—',chipLoop:'控制环　—'})) {
    $(id).className='chip';
    $(id).textContent=label;
  }
}

function showToast(msg) {
  const el = $('toast');
  el.textContent = msg;
  el.classList.add('show');
  clearTimeout(el._t);
  el._t = setTimeout(() => el.classList.remove('show'), 2400);
}

function cliAppend(line) {
  const term = $('cliTerm');
  term.textContent += line + '\n';
  if (term.textContent.length > 28000) term.textContent = term.textContent.slice(-20000);
  term.scrollTop = term.scrollHeight;
}

window.appCmd = async function appCmd(cmd) {
  if (!state.connected) {
    showToast('请先连接飞控串口');
    return;
  }
  await window.c2.serial.send(cmd);
  if (!cmd.startsWith('motor ')) cliAppend('> ' + cmd);
};

/* ---------------- Initialize Three.js 3D Viewport ---------------- */
const quad3d = new QuadScene3D($('vp3d'));

/* ---------------- Build PID & Filter Lab UI ---------------- */
function buildParamSliders() {
  const mkRow = (item, container) => {
    const row = document.createElement('div');
    row.className = 'pid-row';
    row.id = `row_${item.key}`;
    row.innerHTML = `
      <label>${item.label}</label>
      <input type="range" id="rng_${item.key}" min="${item.min}" max="${item.max}" step="${item.step}" value="${state.draftParams[item.key]}">
      <input type="number" id="num_${item.key}" min="${item.min}" max="${item.max}" step="${item.step}" value="${state.draftParams[item.key]}">
    `;
    container.appendChild(row);
    const rng = row.querySelector(`#rng_${item.key}`);
    const num = row.querySelector(`#num_${item.key}`);
    const sync = (val) => {
      const f = parseFloat(val);
      if (Number.isNaN(f)) return;
      state.draftParams[item.key] = f;
      rng.value = f;
      num.value = f;
      refreshDirtyHighlights();
    };
    rng.addEventListener('input', () => sync(rng.value));
    num.addEventListener('change', () => sync(num.value));
  };

  const pidC = $('pidControlsContainer');
  PID_SCHEMA.forEach(item => mkRow(item, pidC));

  const fltC = $('filterControlsContainer');
  FILTER_SCHEMA.forEach(item => mkRow(item, fltC));

  /* Boolean toggles for 2S VBAT Comp & Props-Out */
  const toggles = document.createElement('div');
  toggles.style.cssText = 'display:flex;gap:14px;padding:6px 8px;background:var(--surface);border-radius:7px';
  toggles.innerHTML = `
    <label style="cursor:pointer;font-weight:600"><input type="checkbox" id="chkVcomp" checked> 2S 压降推力补偿 (vcomp)</label>
    <label style="cursor:pointer;font-weight:600"><input type="checkbox" id="chkPropsOut"> 电机方案 B（M1 / M4 反转）</label>
  `;
  fltC.appendChild(toggles);
  $('chkVcomp').onchange = () => { state.draftParams.vcomp = $('chkVcomp').checked ? 1 : 0; };
  $('chkPropsOut').onchange = () => { state.draftParams.props_out = $('chkPropsOut').checked ? 1 : 0; updateMotorDirectionLabels(); };
}

function syncDraftToInputs() {
  [...PID_SCHEMA, ...FILTER_SCHEMA].forEach(item => {
    const v = state.draftParams[item.key];
    if (v === undefined) return;
    $(`rng_${item.key}`).value = v;
    $(`num_${item.key}`).value = v;
  });
  $('chkVcomp').checked = !!state.draftParams.vcomp;
  $('chkPropsOut').checked = !!state.draftParams.props_out;
  $('selAlign').value = String(state.draftParams.align ?? 7);
  updateMotorDirectionLabels();
  refreshDirtyHighlights();
}

function refreshDirtyHighlights() {
  [...PID_SCHEMA, ...FILTER_SCHEMA].forEach(item => {
    const row = $(`row_${item.key}`);
    const dirty = Math.abs((state.draftParams[item.key] || 0) - (state.fcParams[item.key] || 0)) > 1e-5;
    row.classList.toggle('dirty', dirty);
  });
}

function updateMotorDirectionLabels() {
  const po = !!state.fcParams.props_out;
  quad3d.propsOut = po;
  const setDir = (id, cw) => {
    const el = $(id);
    el.textContent = cw ? '正转 ↻ CW' : '反转 ↺ CCW';
    el.className = cw ? 'dir-cw' : 'dir-ccw';
  };
  setDir('mDir1', !po); setDir('mDir2', po); setDir('mDir3', po); setDir('mDir4', !po);
}

async function pushDraftParams(alsoSave) {
  if (!state.connected) { showToast('未连接飞控'); return; }
  const draft = { ...state.draftParams };
  const keys = [...PID_SCHEMA, ...FILTER_SCHEMA].map(item => item.key).concat('align','vcomp','props_out');
  if (keys.some(k => !Number.isFinite(draft[k])) || ![0,1].includes(draft.props_out)) {
    return showToast('参数含无效数值，请检查设置');
  }
  for (const k of keys) {
    if (k === 'props_out' && draft[k] === state.fcParams[k]) continue;
    const response = await window.c2.serial.send(`set ${k} ${draft[k]}`);
    if (!response.ok) return showToast('参数发送中断，请检查串口');
    await new Promise(r => setTimeout(r, 20));
  }
  if (alsoSave) {
    await window.c2.serial.send('save');
    // The save result is reported by radio.onReply after the FC acknowledges it.
  } else {
    showToast('已下发参数，请检查回读（未保存）');
  }
}

/* ---------------- Serial & Telemetry Handling ---------------- */
async function refreshPorts() {
  const res = await window.c2.serial.list();
  const sel = $('selPort');
  const prev = sel.value;
  sel.innerHTML = '';
  if (res.ok && res.ports.length) {
    res.ports.forEach(p => {
      const opt = document.createElement('option');
      opt.value = p.path;
      opt.textContent = `${p.path} — ${p.friendlyName || p.manufacturer}`;
      sel.appendChild(opt);
    });
    if (prev && [...sel.options].some(o => o.value === prev)) {
      sel.value = prev;
    } else {
      const preferred = res.ports.find(p =>
        p.vendorId &&
        !(String(p.vendorId).toLowerCase() === '1a86' && /^801[02]$/i.test(String(p.productId || '')))
      );
      if (preferred) sel.value = preferred.path;
    }
  } else {
    const emptyOpt = document.createElement('option');
    emptyOpt.value = '';
    emptyOpt.textContent = '未检测到串口';
    sel.appendChild(emptyOpt);
  }
}

function pushHist(key, val) {
  const arr = state.hist[key];
  arr.push(val);
  if (arr.length > state.histMax) arr.shift();
}

function handleTelemetry(d) {
  state.latest = d;
  state.rxCountSec++;

  if (!state.scopePaused) {
    pushHist('gx', d.gx || 0); pushHist('gy', d.gy || 0); pushHist('gz', d.gz || 0);
    pushHist('ax', d.ax || 0); pushHist('ay', d.ay || 0); pushHist('az', d.az || -1);
    pushHist('r',  d.r  || 0); pushHist('p',  d.p  || 0); pushHist('y',  d.y  || 0);
    const m = d.m || [0, 0, 0, 0];
    pushHist('m1', m[0]); pushHist('m2', m[1]); pushHist('m3', m[2]); pushHist('m4', m[3]);
  }

  if (state.recording) {
    state.blackbox.push(d);
    $('chipRec').innerHTML = `<span class="dot"></span>REC ${state.blackbox.length} 帧`;
    $('statBbFrames').textContent = `${state.blackbox.length} 帧`;
  }

  /* Update Top Telemetry Strip */
  const stName = STATES[d.st] || `ST_${d.st}`;
  const stChip = $('chipState');
  stChip.className = 'chip ' + (d.st === 3 ? 'ok' : (d.st >= 4 ? 'err' : 'warn'));
  stChip.innerHTML = `<span class="dot"></span>${stName}`;

  const vbV = ((d.vb || 0) / 1000).toFixed(2);
  const vbChip = $('chipVbat');
  vbChip.className = 'chip ' + (d.vb < 6600 && d.vb > 4500 ? 'err' : (d.vb < 7000 && d.vb > 4500 ? 'warn' : 'ok'));
  vbChip.innerHTML = `<span class="dot"></span>2S 电压　${vbV} V`;

  const [arm, age] = Array.isArray(d.rx) ? d.rx : [];
  const binding = arm === 3;
  const noRx = binding || arm === 2 || !!(d.flt & 64);
  const linkText = binding ? '对频中' : noRx ? '遥控失联' : age >= 100 ? '控制中断 · ' + age + ' ms' : age >= 30 ? '控制滞后 · ' + age + ' ms' : '链路　' + (d.lq || 0) + '%';
  $('chipLq').className = 'chip ' + (binding ? 'warn' : noRx ? 'err' : age >= 30 ? 'warn' : d.lq >= 80 ? 'cyan' : 'warn');
  $('chipLq').innerHTML = '<span class="dot"></span>' + linkText;

  const cpuPct = Math.round(((d.dt || 0) / 1250) * 100);
  $('chipLoop').className = 'chip ' + (cpuPct < 55 ? 'ok' : 'warn');
  $('chipLoop').innerHTML = `<span class="dot"></span>控制环 800 Hz　${d.dt || 0} µs`;
  $('statCpu').textContent = `${d.dt || 0} µs (${cpuPct}%)`;

  /* 3D HUD & Motor KPIs */
  quad3d.updateTelemetry(d.r, d.p, d.y, d.m, d.st);
  $('vpHudText').textContent = 'ACC Z　' + (d.az || 0).toFixed(2) + ' g';
  $('angleRoll').textContent = (d.r || 0).toFixed(1) + '°';
  $('anglePitch').textContent = (d.p || 0).toFixed(1) + '°';
  $('angleYaw').textContent = (d.y || 0).toFixed(1) + '°';

  const m = d.m || [0, 0, 0, 0];
  for (let i = 0; i < 4; i++) {
    const pct = Math.round((m[i] / 2000) * 100);
    $(`kpiM${i + 1}`).textContent = `${pct}%`;
    $(`barM${i + 1}`).style.width = `${pct}%`;
    $(`mVal${i + 1}`).textContent = `${m[i]} / 2000`;
  }

  /* RC Bars */
  const rc = d.rc || [0, 0, 0, 0];
  for (let i = 0; i < 3; i++) {
    $(`rcVal${i}`).textContent = rc[i];
    const bar = $(`rcBar${i}`);
    const amount = Math.min(50, Math.abs(rc[i]) / 20);
    bar.style.width = amount + "%";
    bar.style.marginLeft = (rc[i] < 0 ? 50 - amount : 50) + "%";
  }
  $('rcVal3').textContent = rc[3];
  $('rcBar3').style.width = `${rc[3] / 10}%`;

  /* Fault Badges & 5-Gate Arming Checklist */
  const flt = d.flt || 0;
  $('rcMonitor').classList.toggle('stale', noRx);
  const validSwitch = !noRx && (arm === 0 || arm === 1) && Number.isFinite(age);
  $('rcNotice').textContent = binding ? '飞控正在等待对频，通道数据已冻结' :
    noRx ? '无有效遥控输入，通道显示最后一帧。校准时请查看「摇杆校准」。' :
    validSwitch ? '遥控指令　' + (arm ? '解锁请求 · ARM=1' : '锁定 · ARM=0') +
      '　｜　距上个有效控制包 ' + age + ' ms' : '';
  $('rcNotice').classList.toggle('normal', validSwitch && !arm && age < 50);
  clearTimeout(staleTimer);
  staleTimer=setTimeout(()=>invalidateTelemetry('遥测中断，数据已冻结'),1200);
  if (flt !== state.lastFlt) {
    state.lastFlt = flt;
    const fb = $('hudFaultBadges');
    fb.innerHTML = '';
    let faultCnt = 0;
    FAULTS.forEach(([bit, lbl]) => {
      if (flt & (1 << bit)) {
        faultCnt++;
        const s = document.createElement('span');
        s.className = 'chip err';
        s.innerHTML = `<span class="dot"></span>${lbl}`;
        fb.appendChild(s);
      }
    });
    $('hudFaultSummary').textContent = faultCnt ? `${faultCnt} 项告警` : '全部安全检查通过';
  }

  const setGate = (id, pass) => {
    const el = $(id);
    el.className = 'gate-item ' + (pass ? 'pass' : 'fail');
  };
  setGate('gateImu',  !(flt & ((1 << 0) | (1 << 7))));
  setGate('gateRx',   !noRx);
  setGate('gateThr', !noRx && (d.rc?.[3] ?? 1000) <= 50 && !(flt & (1 << 4)));
  setGate('gateTilt', !(flt & (1 << 3)));
  setGate('gateVbat', !(flt & (1 << 2)));

  /* Accel norm & Gyro RMS vibration */
  const aNorm = Math.hypot(d.ax || 0, d.ay || 0, d.az || 0);
  $('statAccNorm').textContent = `${aNorm.toFixed(2)} g`;
  const rms = (arr) => {
    const n = Math.min(arr.length, 40);
    if (n < 2) return 0;
    let sum = 0;
    for (let i = arr.length - n; i < arr.length; i++) sum += arr[i];
    const mean = sum / n;
    let sq = 0;
    for (let i = arr.length - n; i < arr.length; i++) sq += (arr[i] - mean) ** 2;
    return Math.sqrt(sq / n);
  };
  const rx = rms(state.hist.gx), ry = rms(state.hist.gy), rz = rms(state.hist.gz);
  $('statRms').textContent = `${rx.toFixed(1)} / ${ry.toFixed(1)} / ${rz.toFixed(1)} °/s`;
  const vibTot = Math.hypot(rx, ry).toFixed(1);
  for (let i = 1; i <= 4; i++) {
    const sl = document.querySelector(`.m-slider[data-m="${i}"]`);
    $(`mVib${i}`).textContent = Number(sl.value) > 0 ? `震动: ${vibTot} °/s` : '震动: --';
  }
}

/* ---------------- IPC Listeners ---------------- */
window.c2.serial.onStatus((st) => {
  resetMotorControls();
  calibration.reset(st.connected ? st.mode : 'none');
  invalidateTelemetry(st.connected ? '等待遥测' : '未连接，数据已冻结');
  state.connected = st.connected;
  state.mode = st.mode;
  radio.reset();
  wireless.reset();
  const c = $('chipConn');
  if (st.connected) {
    c.className = 'chip ok';
    c.innerHTML = `<span class="dot"></span>${st.port}`;
    $('btnConnect').textContent = '断开';
    $('btnConnect').className = 'btn amber sm';
  } else {
    c.className = 'chip';
    c.innerHTML = '<span class="dot"></span>未连接';
    $('btnConnect').textContent = '连接';
    $('btnConnect').className = 'btn cyan sm';
  }
});

window.c2.serial.onLine((line) => {
  if (line === '# OK estop') showToast('飞控已确认急停，请保持 SW2 上锁并收油门');
  if (line.startsWith('#')) radio.onReply(line);
  if (line.startsWith('$W,') || line.startsWith('$H,') || line.startsWith('# air=')) {
    wireless.accept(line);
    if (state.activeTab === 'cli') cliAppend(line);
  } else if (line.startsWith('$R,')) {
    try {
      radio.onPower(JSON.parse(line.slice(3)));
      if (state.activeTab === 'cli') cliAppend(line);
    }
    catch { cliAppend('# 功率回报格式错误'); }
  } else if (line.startsWith('$C,')) {
    try {
      const data=JSON.parse(line.slice(3));
      if (calibration.accept(data) && $('chkMotorSafety').checked) {
        resetMotorControls();
        window.c2.serial.send('stop');
      }
    }
    catch { cliAppend('# 校准进度格式错误'); }
  } else if (line.startsWith('$T,')) {
    try {
      const packet = JSON.parse(line.slice(3));
      if (!Number.isInteger(packet.st) || !Number.isInteger(packet.flt) ||
          !Array.isArray(packet.rc) || packet.rc.length !== 4 || !packet.rc.every(Number.isFinite)) return;
      liveState = packet.st;
      if (liveState !== 2 && $('chkMotorSafety').checked) resetMotorControls();
      handleTelemetry(packet);
      if ($('chkShowRawT').checked) cliAppend(line);
    } catch {}
  } else if (line.startsWith('$P,')) {
    try {
      const p = JSON.parse(line.slice(3));
      state.fcParams = { ...state.fcParams, ...p };
      state.draftParams = radio.onParams(p)
        ? { ...state.draftParams, props_out: p.props_out }
        : { ...state.fcParams };
      syncDraftToInputs();
      cliAppend('< [同步飞控参数成功]');
    } catch {}
  } else {
    cliAppend(line);
  }
});

window.c2.fw.onLog((chunk) => {
  const el = $('fwBuildLog');
  el.textContent += chunk;
  el.scrollTop = el.scrollHeight;
});

/* ---------------- 60FPS Render Loop ---------------- */
let lastFftMs = 0;
let spectrumHz = 50;
function animLoop(nowMs) {
  if (state.activeTab === 'hud') {
    const dt = Math.max(0, Math.min(0.05, (nowMs - (state.lastAnimMs || nowMs - 16)) / 1000));
    state.lastAnimMs = nowMs;
    const alpha = 1 - Math.exp(-50 * dt);
    const wrapDiff = (a, b) => { let d = a - b; while (d > 180) d -= 360; while (d < -180) d += 360; return d; };
    state.displayAtt.r += ((state.latest.r || 0) - state.displayAtt.r) * alpha;
    state.displayAtt.p += ((state.latest.p || 0) - state.displayAtt.p) * alpha;
    state.displayAtt.y += wrapDiff(state.latest.y || 0, state.displayAtt.y) * alpha;
    quad3d.render(nowMs);
    drawPfd($('cvPfd'), state.displayAtt.r, state.displayAtt.p, state.displayAtt.y, state.latest.vb, state.latest.lq);
  } else if (state.activeTab === 'scope') {
    const grp = $('selScopeGroup').value;
    if (grp === 'gyro') {
      drawScope($('cvScope'), [
        { label: 'Gx', color: '#335bfa', data: state.hist.gx },
        { label: 'Gy', color: '#008b81', data: state.hist.gy },
        { label: 'Gz', color: '#db5260', data: state.hist.gz }
      ], -250, 250, '°/s');
    } else if (grp === 'acc') {
      drawScope($('cvScope'), [
        { label: 'Ax', color: '#335bfa', data: state.hist.ax },
        { label: 'Ay', color: '#008b81', data: state.hist.ay },
        { label: 'Az', color: '#db5260', data: state.hist.az }
      ], -2.5, 2.5, 'g');
    } else if (grp === 'euler') {
      drawScope($('cvScope'), [
        { label: 'Roll',  color: '#335bfa', data: state.hist.r },
        { label: 'Pitch', color: '#008b81', data: state.hist.p },
        { label: 'Yaw',   color: '#db5260', data: state.hist.y }
      ], -180, 180, '°');
    } else {
      drawScope($('cvScope'), [
        { label: 'M1 FL', color: '#db5260', data: state.hist.m1 },
        { label: 'M2 RL', color: '#008b81', data: state.hist.m2 },
        { label: 'M3 FR', color: '#c77100', data: state.hist.m3 },
        { label: 'M4 RR', color: '#703cde', data: state.hist.m4 }
      ], 0, 2000, 'PWM');
    }

    if (nowMs - lastFftMs > 120) {
      lastFftMs = nowMs;
      const magX = computeFftMagnitude(state.hist.gx);
      const magY = computeFftMagnitude(state.hist.gy);
      if (!state.scopePaused && state.rxHz) spectrumHz = state.rxHz;
      drawFft($('cvFft'), magX, magY, spectrumHz, state.fcParams.glpf);
      $('fftPeakTxt').textContent = `陀螺仪 LPF ${state.fcParams.glpf} Hz　·　${Math.min(state.hist.gx.length,128)} / 128 点`;
    }
  } else if (state.activeTab === 'pid') {
    drawRateCurve($('cvRateCurve'), 40, state.draftParams.akp);
  } else if (state.activeTab === 'motor') {
    drawBoardMap($('cvBoardMap'), state.latest.m, state.fcParams.props_out, state.latest.r, state.latest.p);
  } else if (state.activeTab === 'rc') {
    if (!$('rcMonitor').hidden) drawGimbals($('cvGimbals'), state.latest.rc);
  }

  requestAnimationFrame(animLoop);
}

/* RX Packet Rate Counter */
setInterval(() => {
  state.rxHz = state.rxCountSec;
  state.rxCountSec = 0;
  $('chipHz').innerHTML = `<span class="dot"></span>接收　${state.rxHz} Hz`;
}, 1000);

/* ---------------- Event Bindings ---------------- */
function resetMotorControls() {
  clearInterval(state.seqTimer);
  state.seqTimer=null;
  $('chkMotorSafety').checked=false;
  document.querySelectorAll('.m-slider, #mSliderAll').forEach(el=>{
    el.value=0;
    el.disabled=true;
  });
  $('btnSeqSpin').disabled=true;
}

function stopBench() {
  clearInterval(state.seqTimer);
  state.seqTimer=null;
  document.querySelectorAll('.m-slider, #mSliderAll').forEach(el=>el.value=0);
  if (state.connected) window.c2.serial.send('stop');
}

async function stopAllMotors() {
  resetMotorControls();
  if (!state.connected) return showToast('未连接，无法下发急停');
  // Legacy controllers understand stop. Only an explicit emergency action
  // sends the additional disarm command to current firmware.
  const result=await window.c2.serial.send(state.mode==='serial'?'stop\nestop':'stop');
  showToast(result.ok?'已发送急停请求，请确认停桨和上锁状态':'急停发送失败，请检查连接');
}

function wireEvents() {
  /* Frameless Window Buttons */
  $('btnWinMin').onclick   = () => window.c2.win.minimize();
  $('btnWinMax').onclick   = () => window.c2.win.maximize();
  $('btnWinClose').onclick = () => window.c2.win.close();

  /* Workspace Navigation */
  document.querySelectorAll('.nav-item').forEach(item => {
    item.onclick = () => {
      document.querySelectorAll('.nav-item').forEach(n => n.classList.remove('active'));
      document.querySelectorAll('.tab-pane').forEach(p => p.classList.remove('active'));
      item.classList.add('active');
      const tab = item.dataset.tab;
      if (state.activeTab==='motor' && tab!=='motor' && $('chkMotorSafety').checked) {
        stopBench();
        resetMotorControls();
      }
      state.activeTab = tab;
      if (tab === "wireless") wireless.refresh();
      radio.render();
      document.querySelector('.workspace').scrollTop = 0;
      $(`tab-${tab}`).classList.add('active');
      if (tab === 'hud') setTimeout(() => quad3d.resize(), 40);
      if (tab === 'fw') { scanFirmwareArtifacts(); wlink.probe(true); }
    };
  });

  /* Serial Connection */
  $('btnRefreshPorts').onclick = async () => { await refreshPorts(); showToast('串口列表已刷新'); };
  async function endBenchBeforeSwitch() {
    if (!$('chkMotorSafety').checked) return;
    resetMotorControls();
    if (state.connected) await window.c2.serial.send('stop');
  }
  $('btnConnect').onclick = async () => {
    await endBenchBeforeSwitch();
    if (state.connected) {
      await window.c2.serial.disconnect();
      return;
    }
    const portPath = $('selPort').value;
    if (!portPath) {
      showToast('未检测到可用串口，请先连接飞控串口并点击「↻ 扫描」');
      return;
    }
    const baudRate = parseInt($('selBaud').value, 10) || 115200;
    const res = await window.c2.serial.connect(portPath, baudRate);
    if (!res.ok) {
      showToast('连接失败: ' + res.error);
    } else {
      await window.c2.serial.send('get');
      showToast(`已连接 ${portPath}`);
    }
  };

  /* Global delegated data-cmd buttons & CLI chips (strict CSP compliant) */
  document.querySelectorAll('[data-cmd]').forEach(el => {
    el.addEventListener('click', () => window.appCmd(el.dataset.cmd));
  });

  /* Global & Motor Emergency Stop + Spacebar Shortcut */
  $('btnGlobalEstop').onclick = stopAllMotors;
  $('btnMotorEstop').onclick  = stopAllMotors;
  $('btnQuickSave').onclick   = () => window.appCmd('save');
  window.addEventListener('keydown', (e) => {
    if (e.code === 'Space' && !['INPUT', 'TEXTAREA'].includes(document.activeElement.tagName)) {
      e.preventDefault();
      stopAllMotors();
    }
  });

  /* 3D Camera Presets */
  const cameras = document.querySelectorAll('.camera button');
  function markCamera(selected) {
    cameras.forEach(btn => btn.setAttribute('aria-pressed', String(btn === selected)));
  }
  cameras.forEach(btn => {
    btn.onclick = () => {
      quad3d.setCameraPreset(btn.dataset.camera);
      markCamera(btn);
    };
  });
  $('vp3d').addEventListener('mousedown', () => markCamera(null));

  /* Scope & Blackbox CSV Record / Export / Replay */
  $('btnScopePause').onclick = () => {
    state.scopePaused = !state.scopePaused;
    $('btnScopePause').textContent = state.scopePaused ? '▶ 继续波形' : '⏸ 暂停波形';
  };
  $('btnScopeClear').onclick = () => {
    Object.keys(state.hist).forEach(k => { state.hist[k].length = 0; });
  };
  $('btnRecToggle').onclick = () => {
    state.recording = !state.recording;
    if (state.recording) {
      state.blackbox = [];
      $('chipRec').style.display = 'inline-flex';
      $('chipRec').className = 'chip err';
      $('btnRecToggle').textContent = '停止录制';
      showToast('⏺ 开始录制黑匣子遥测帧...');
    } else {
      $('chipRec').className = 'chip ok';
      $('btnRecToggle').textContent = '录制黑匣子';
      showToast(`已录制 ${state.blackbox.length} 帧，可在示波器页导出 CSV`);
    }
  };
  $('btnExportCsv').onclick = async () => {
    if (!state.blackbox.length) { showToast('黑匣子为空，请先点顶部「⏺ 录制黑匣子」'); return; }
    const header = 't_ms,state,faults,vbat_mv,lq,roll,pitch,yaw,gx,gy,gz,ax,ay,az,rc_r,rc_p,rc_y,rc_t,m1,m2,m3,m4,loop_us,rx_code,rx_age_ms\n';
    const rows = state.blackbox.map(d =>
      [d.t, d.st, d.flt, d.vb, d.lq, d.r, d.p, d.y, d.gx, d.gy, d.gz, d.ax, d.ay, d.az,
       ...(d.rc || [0,0,0,0]), ...(d.m || [0,0,0,0]), d.dt, ...(d.rx || ['', ''])].join(',')
    ).join('\n');
    const res = await window.c2.file.save(`c2_blackbox_${Date.now()}.csv`, [{ name: 'CSV', extensions: ['csv'] }], header + rows);
    if (res.ok) showToast('黑匣子已导出: ' + res.filePath);
  };
  $('btnReplayCsv').onclick = async () => {
    const res = await window.c2.file.open([{ name: 'CSV', extensions: ['csv'] }]);
    if (!res.ok) return;
    if (state.mode === 'serial') { showToast('请先断开实机串口，再回放记录'); return; }
    const lines = res.content.trim().split(/\r?\n/).slice(1);
    if (!lines.length) return;
    showToast(`正在回放 ${lines.length} 帧黑匣子数据...`);
    let idx = 0;
    const timer = setInterval(() => {
      if (state.mode === 'serial') { clearInterval(timer); return; }
      if (idx >= lines.length) { clearInterval(timer); showToast('黑匣子回放结束'); return; }
      const fields = lines[idx++].split(',');
      const c = fields.map(Number);
      handleTelemetry({
        t: c[0], st: c[1], flt: c[2], vb: c[3], lq: c[4],
        r: c[5], p: c[6], y: c[7], gx: c[8], gy: c[9], gz: c[10],
        ax: c[11], ay: c[12], az: c[13],
        rc: [c[14], c[15], c[16], c[17]], m: [c[18], c[19], c[20], c[21]], dt: c[22],
        rx: fields[23] && fields[24] ? [c[23], c[24]] : undefined
      });
    }, Math.max(5, Math.min(200, Number(lines[1]?.split(',')[0]) - Number(lines[0].split(',')[0]) || 20)));
  };

  /* PID Lab Actions */
  const applyPreset = (p, name) => {
    state.draftParams = { ...state.draftParams, ...p };
    syncDraftToInputs();
    showToast(`已载入「${name}」预设，请点「下发生效」`);
  };
  $('btnPidIndoor').onclick = () => applyPreset(PID_PRESETS.indoor, '室内稳飞');
  $('btnPidSport').onclick  = () => applyPreset(PID_PRESETS.sport,  '室外运动');
  $('btnPidAcro').onclick   = () => applyPreset(PID_PRESETS.acro,   '激进特技');
  $('btnPidApply').onclick  = () => pushDraftParams(false);
  $('btnPidSave').onclick   = () => pushDraftParams(true);
  $('btnPidExport').onclick = async () => {
    const res = await window.c2.file.save('c2_fc_profile.json', [{ name: 'JSON', extensions: ['json'] }], JSON.stringify(state.draftParams, null, 2));
    if (res.ok) showToast('配置已导出');
  };
  $('btnPidImport').onclick = async () => {
    const res = await window.c2.file.open([{ name: 'JSON', extensions: ['json'] }]);
    if (!res.ok) return;
    try {
      state.draftParams = { ...state.draftParams, ...JSON.parse(res.content) };
      syncDraftToInputs();
      showToast('配置已导入（请点「下发生效」）');
    } catch { showToast('JSON 格式无效'); }
  };

  /* Alignment & Motor Test Bench */
  $('btnApplyAlign').onclick = async () => {
    const al = parseInt($('selAlign').value, 10);
    state.draftParams.align = al;
    await window.appCmd(`set align ${al}`);
    showToast(`IMU align 已设为 ${al}`);
  };
  $('chkMotorSafety').onchange = () => {
    radio.render();
    const en = $('chkMotorSafety').checked;
    if (en && (!state.connected || calibration.active() || liveState!==2)) {
      resetMotorControls();
      return showToast('电机测试需要实时连接、飞控已上锁且未在校准');
    }
    document.querySelectorAll('.m-slider').forEach(s => { s.disabled = !en; if (!en) s.value = 0; });
    $('mSliderAll').disabled = !en;
    $('btnSeqSpin').disabled = !en;
    if (!en) stopBench();
  };
  document.querySelectorAll('.m-slider').forEach(sl => {
    sl.oninput = () => {
      if (!state.connected) return;
      window.c2.serial.send(`motor ${sl.dataset.m} ${sl.value}`);
    };
  });
  $('mSliderAll').oninput = () => {
    const v = $('mSliderAll').value;
    document.querySelectorAll('.m-slider').forEach(s => { s.value = v; });
    if (!state.connected) return;
    for (let i = 1; i <= 4; i++) window.c2.serial.send(`motor ${i} ${v}`);
  };
  $('btnSeqSpin').onclick = () => {
    if (!state.connected) { showToast('请先连接飞控'); return; }
    stopBench();
    let step = 1;
    showToast('开始顺序点动测试: M1(FL) → M2(RL) → M3(FR) → M4(RR)');
    const runOne = () => {
      for (let i = 1; i <= 4; i++) {
        const val = (i === step) ? 160 : 0;
        document.querySelector(`.m-slider[data-m="${i}"]`).value = val;
        window.c2.serial.send(`motor ${i} ${val}`);
      }
      step++;
      if (step > 5) {
        clearInterval(state.seqTimer);
        state.seqTimer = null;
        stopBench();
        showToast('顺序点动测试完成!');
      }
    };
    runOne();
    state.seqTimer = setInterval(runOne, 1100);
  };

  /* Firmware Build Hub */
  $('btnFwScan').onclick = scanFirmwareArtifacts;
  $('btnFwOpenDir').onclick = () => window.c2.fw.openBuildDir();
  $('btnFwBuild').onclick = async () => {
    $('fwBuildLog').textContent = '=== 开始调用 CMake + Ninja 编译双端固件 ===\n';
    $('btnFwBuild').disabled = true;
    const res = await window.c2.fw.build($('inpToolchainDir').value);
    $('btnFwBuild').disabled = false;
    showToast(res.ok ? '✅ 双端固件编译成功!' : `❌ 编译失败 (code ${res.code})`);
    await scanFirmwareArtifacts();
  };

  /* Pro CLI Console */
  const sendCli = async () => {
    const inp = $('cliInput');
    const txt = inp.value.trim();
    if (!txt) return;
    state.cliHistory.unshift(txt);
    state.cliHistIdx = -1;
    inp.value = '';
    await window.appCmd(txt);
  };
  $('btnCliSend').onclick = sendCli;
  $('cliInput').onkeydown = (e) => {
    if (e.key === 'Enter') sendCli();
    else if (e.key === 'ArrowUp') {
      if (state.cliHistIdx + 1 < state.cliHistory.length) {
        $('cliInput').value = state.cliHistory[++state.cliHistIdx];
      }
    } else if (e.key === 'ArrowDown') {
      if (state.cliHistIdx > 0) $('cliInput').value = state.cliHistory[--state.cliHistIdx];
      else { state.cliHistIdx = -1; $('cliInput').value = ''; }
    }
  };
  $('btnCliClear').onclick = () => { $('cliTerm').textContent = ''; };
  $('btnExportDiag').onclick = async () => {
    const diag = {
      exportedAt: new Date().toISOString(),
      target: 'C2-FC20-CH592 V2.0 (BMI270 / WS2812=Nose)',
      connectionMode: state.mode,
      latestTelemetry: state.latest,
      fcParams: state.fcParams,
      cliTail: $('cliTerm').textContent.slice(-4000)
    };
    const res = await window.c2.file.save(`c2_diag_${Date.now()}.json`, [{ name: 'JSON', extensions: ['json'] }], JSON.stringify(diag, null, 2));
    if (res.ok) showToast('诊断报告已导出: ' + res.filePath);
  };
}

async function scanFirmwareArtifacts() {
  const res = await window.c2.fw.scan();
  wlink.syncArtifacts(res.items);

  const canBuild = res.canBuild !== false;
  const buildCtrl = $('fwBuildControls');
  const buildLog = $('fwBuildLog');
  const titleEl = $('fwCardTitle');
  const openBtn = $('btnFwOpenDir');
  const manifestChip = $('chipFwManifest');

  if (buildCtrl) buildCtrl.hidden = !canBuild;
  if (buildLog) buildLog.hidden = !canBuild;
  if (titleEl) {
    titleEl.textContent = canBuild
      ? 'CH592 双端固件编译与产物中心 (CMake + Ninja + riscv-none-embed-gcc)'
      : '随包最新固件清单 (CH592F 飞控 · CH592X 遥控器)';
  }
  if (openBtn) openBtn.textContent = canBuild ? '打开 build 目录' : '打开固件目录';
  if (manifestChip) {
    if (res.packaged && res.manifest?.airMbps) {
      manifestChip.hidden = false;
      manifestChip.textContent = '双端 ' + res.manifest.airMbps + ' Mbps · 默认 +9 dBm';
    } else if (res.manifest && res.manifest.gitCommit) {
      manifestChip.hidden = false;
      manifestChip.textContent = '最新固件 · ' + res.manifest.gitCommit;
    } else if (res.packaged) {
      manifestChip.hidden = false;
      manifestChip.innerHTML = '<span class="dot"></span>随包内置最新固件';
    } else {
      manifestChip.hidden = true;
    }
  }

  const tbody = $('fwTableBody');
  tbody.innerHTML = '';
  res.items.forEach(it => {
    const tr = document.createElement('tr');
    if (it.exists) {
      tr.innerHTML = `
        <td style="color:var(--cyan);font-weight:700">${it.name}</td>
        <td style="color:var(--green)">● READY</td>
        <td>${(it.size / 1024).toFixed(1)} KB (${it.size} B)</td>
        <td>${it.sha256}</td>
        <td>${new Date(it.mtime).toLocaleString()}</td>
        <td><button class="btn cyan sm btn-row-flash">WCH-Link 烧录</button></td>
      `;
      tr.querySelector('.btn-row-flash').onclick = () => wlink.flashArtifact(it);
    } else {
      tr.innerHTML = `<td>${it.name}</td><td style="color:var(--muted)">未构建</td><td>--</td><td>--</td><td>--</td><td style="color:var(--muted)">--</td>`;
    }
    tbody.appendChild(tr);
  });
}

/* ---------------- Boot App ---------------- */
buildParamSliders();
syncDraftToInputs();
wireEvents();
await refreshPorts();
await scanFirmwareArtifacts();
wlink.probe(true);
requestAnimationFrame(animLoop);
