const { app, BrowserWindow, ipcMain, dialog, shell } = require('electron');
const path = require('path');
const fs = require('fs');
const crypto = require('crypto');
const { spawn } = require('child_process');

let SerialPort = null;
let ReadlineParser = null;
try {
  const sp = require('serialport');
  SerialPort = sp.SerialPort;
  ReadlineParser = require('@serialport/parser-readline').ReadlineParser;
} catch (err) {
  console.warn('[SerialPort] Native serialport load warning:', err.message);
}

let mainWindow = null;
let activePort = null;
let activeParser = null;
let simTimer = null;
let activeBuildProc = null;

/* ---------------- Built-in Realistic 25Hz Physics Flight Simulator (Demo / Bench Mode) ---------------- */
const sim = {
  running: false,
  t0: 0,
  state: 2, // DISARMED
  faults: 0,
  vbat_mv: 8240,
  lq: 99,
  roll: 0,
  pitch: 0,
  yaw: 0,
  gx: 0, gy: 0, gz: 0,
  rc: [0, 0, 0, 0],
  motors: [0, 0, 0, 0],
  motorTest: [0, 0, 0, 0],
  motorTestExpire: 0,
  stream: true,
  pid: {
    rp: 1.65, ri: 1.20, rd: 0.022,
    pp: 1.75, pi: 1.25, pd: 0.024,
    yp: 2.80, yi: 1.80, akp: 4.50,
    align: 7, idle: 120, vcomp: 1, props_out: 0, glpf: 100
  }
};

function sendRenderer(channel, payload) {
  if (mainWindow && !mainWindow.isDestroyed()) {
    mainWindow.webContents.send(channel, payload);
  }
}

function simEmitPid() {
  sendRenderer('serial:line', '$P,' + JSON.stringify(sim.pid));
}

function simHandleCommand(rawCmd) {
  const line = String(rawCmd || '').trim();
  if (!line) return;

  if (line === 'help') {
    sendRenderer('serial:line', '# [SIM] C2-FC20-CH592 V2.0 (BMI270, WS2812=NOSE, M1=FL M2=RL M3=FR M4=RR)');
    sendRenderer('serial:line', '# [SIM] Cmds: status | get | set <k> <v> | motor <1..4> <0..500> | stop | cal_gyro | cal_level | bind | save | defaults | arm | disarm | reboot');
  } else if (line === 'get') {
    simEmitPid();
  } else if (line === 'status') {
    sendRenderer('serial:line', `# [SIM] state=${sim.state} faults=0x${sim.faults.toString(16).padStart(2, '0')} imu=BMI270(800Hz) vbat=${Math.round(sim.vbat_mv)}mV lq=${sim.lq}% loop=142us/1250us`);
  } else if (line === 'arm') {
    sim.state = 3;
    sim.motorTest = [0, 0, 0, 0];
    sendRenderer('serial:line', '# [SIM] ARMED (Virtual Flight Active)');
  } else if (line === 'disarm') {
    sim.state = 2;
    sendRenderer('serial:line', '# [SIM] DISARMED');
  } else if (line === 'cal_gyro') {
    sim.state = 1;
    sendRenderer('serial:line', '# [SIM] OK cal_gyro started');
    setTimeout(() => { if (sim.running) { sim.state = 2; sendRenderer('serial:line', '# [SIM] Gyro bias calibration complete'); } }, 900);
  } else if (line === 'cal_level') {
    sim.state = 1;
    sendRenderer('serial:line', '# [SIM] OK cal_level started (keep flat)');
    setTimeout(() => { if (sim.running) { sim.state = 2; sendRenderer('serial:line', '# [SIM] Level accel trim saved to DataFlash'); } }, 900);
  } else if (line === 'bind') {
    sendRenderer('serial:line', '# [SIM] OK RF bind mode active (Ch2 2404MHz)... Paired!');
  } else if (line === 'stop') {
    sim.motorTest = [0, 0, 0, 0];
    sim.motors = [0, 0, 0, 0];
    if (sim.state === 3) sim.state = 2;
    sendRenderer('serial:line', '# [SIM] OK motors stopped');
  } else if (line.startsWith('motor ')) {
    const parts = line.split(/\s+/);
    const idx = parseInt(parts[1], 10);
    const pm = Math.max(0, Math.min(500, parseInt(parts[2], 10) || 0));
    if (idx >= 1 && idx <= 4) {
      if (sim.state !== 2) {
        sendRenderer('serial:line', '# [SIM] ERR motor test denied (disarm first)');
      } else {
        sim.motorTest[idx - 1] = Math.round(pm * 2);
        sim.motorTestExpire = Date.now() + 5000;
        sendRenderer('serial:line', `# [SIM] OK motor M${idx}=${pm}/1000 (5s timeout)`);
      }
    }
  } else if (line.startsWith('set ')) {
    const parts = line.split(/\s+/);
    const k = parts[1];
    const v = parseFloat(parts[2]);
    if (k in sim.pid && !Number.isNaN(v)) {
      sim.pid[k] = v;
      sendRenderer('serial:line', `# [SIM] OK set ${k}=${v}`);
      simEmitPid();
    } else {
      sendRenderer('serial:line', `# [SIM] ERR unknown key '${k}'`);
    }
  } else if (line === 'save') {
    sendRenderer('serial:line', '# [SIM] OK saved to DataFlash (CRC32 verified)');
  } else if (line === 'defaults') {
    sim.pid = {
      rp: 1.65, ri: 1.20, rd: 0.022,
      pp: 1.75, pi: 1.25, pd: 0.024,
      yp: 2.80, yi: 1.80, akp: 4.50,
      align: 7, idle: 120, vcomp: 1, props_out: 0, glpf: 100
    };
    sendRenderer('serial:line', '# [SIM] OK defaults restored');
    simEmitPid();
  } else if (line === 'reboot') {
    sim.state = 1;
    sendRenderer('serial:line', '# [SIM] Rebooting CH592F...');
    setTimeout(() => {
      if (sim.running) {
        sim.state = 2;
        sendRenderer('serial:line', '# [SIM] C2-FC20-CH592 V2.0 Ready | MCU=CH592F@60MHz(LDO+LSI) | IMU=BMI270(800Hz INT2)');
        simEmitPid();
      }
    }, 650);
  } else if (line.startsWith('stream ')) {
    sim.stream = line.endsWith('1');
    sendRenderer('serial:line', `# [SIM] stream=${sim.stream ? 1 : 0}`);
  } else {
    sendRenderer('serial:line', `# [SIM] ERR unknown cmd '${line}'`);
  }
}

function startSimMode() {
  stopSimMode();
  sim.running = true;
  sim.t0 = Date.now();
  sim.state = 3; // Start ARMED in hover demo so 3D props & HUD look awesome immediately!
  sim.vbat_mv = 8180;
  sim.motorTest = [0, 0, 0, 0];

  sendRenderer('serial:status', { connected: true, mode: 'sim', port: 'SIM-C2-FC20', baudRate: 115200 });
  sendRenderer('serial:line', '# [SIM] C2-FC20-CH592 V2.0 物理飞控仿真器已启动 | BMI270 800Hz | WS2812=机头');
  simEmitPid();

  simTimer = setInterval(() => {
    if (!sim.running || !sim.stream) return;
    const now = Date.now();
    const t = (now - sim.t0) / 1000;

    if (sim.motorTestExpire && now > sim.motorTestExpire) {
      sim.motorTest = [0, 0, 0, 0];
      sim.motorTestExpire = 0;
    }

    const armed = sim.state === 3;
    const testActive = sim.motorTest.some(v => v > 0);

    if (armed) {
      /* Dynamic synthetic figure-8 banking flight for rich 3D HUD & FFT harmonics */
      const targetR = 18 * Math.sin(t * 0.9) + 5 * Math.sin(t * 2.3);
      const targetP = 14 * Math.cos(t * 0.7) - 4 * Math.sin(t * 1.9);
      const targetY = (t * 24) % 360 - 180;

      sim.gx = (targetR - sim.roll) * 4.5 + 3.2 * Math.sin(t * 2 * Math.PI * 6.5) + (Math.random() - 0.5) * 3.5;
      sim.gy = (targetP - sim.pitch) * 4.5 + 2.6 * Math.cos(t * 2 * Math.PI * 8.2) + (Math.random() - 0.5) * 3.5;
      sim.gz = 24 + 10 * Math.sin(t * 0.5) + (Math.random() - 0.5) * 2.0;

      sim.roll += (targetR - sim.roll) * 0.18;
      sim.pitch += (targetP - sim.pitch) * 0.18;
      sim.yaw = targetY;

      sim.rc = [
        Math.round(targetR * 25),
        Math.round(targetP * 25),
        Math.round(Math.sin(t * 0.5) * 260),
        Math.round(540 + 110 * Math.sin(t * 0.45))
      ];

      const base = sim.pid.idle + sim.rc[3] * 1.65;
      const mr = sim.rc[0] * 0.35;
      const mp = sim.rc[1] * 0.35;
      const my = sim.rc[2] * 0.25;
      sim.motors = [
        Math.round(Math.max(120, Math.min(2000, base + mr + mp - my))), // M1 FL
        Math.round(Math.max(120, Math.min(2000, base + mr - mp + my))), // M2 RL
        Math.round(Math.max(120, Math.min(2000, base - mr + mp + my))), // M3 FR
        Math.round(Math.max(120, Math.min(2000, base - mr - mp - my)))  // M4 RR
      ];
      sim.vbat_mv = Math.max(6700, sim.vbat_mv - 0.35);
    } else {
      /* Disarmed on bench: gentle settling + motor test vibration if bench-testing */
      sim.roll *= 0.85;
      sim.pitch *= 0.85;
      const vibAmp = testActive ? (Math.max(...sim.motorTest) / 1000) * 18 : 0.4;
      sim.gx = vibAmp * Math.sin(t * 2 * Math.PI * 9.5) + (Math.random() - 0.5) * vibAmp * 0.5;
      sim.gy = vibAmp * Math.cos(t * 2 * Math.PI * 9.5) + (Math.random() - 0.5) * vibAmp * 0.5;
      sim.gz = (Math.random() - 0.5) * vibAmp * 0.3;
      sim.rc = [0, 0, 0, 0];
      sim.motors = testActive ? [...sim.motorTest] : [0, 0, 0, 0];
      sim.vbat_mv = Math.min(8260, sim.vbat_mv + 0.1);
    }

    const rRad = sim.roll * Math.PI / 180;
    const pRad = sim.pitch * Math.PI / 180;
    const ax = Number((Math.sin(pRad) + (Math.random() - 0.5) * 0.02).toFixed(2));
    const ay = Number((-Math.sin(rRad) * Math.cos(pRad) + (Math.random() - 0.5) * 0.02).toFixed(2));
    const az = Number((-Math.cos(rRad) * Math.cos(pRad) + (Math.random() - 0.5) * 0.02).toFixed(2));

    let flt = 0;
    if (sim.vbat_mv < 7000) flt |= (1 << 1);
    if (sim.vbat_mv < 6600) flt |= (1 << 2);
    sim.faults = flt;

    const pkt = {
      t: now - sim.t0,
      st: sim.state,
      flt,
      vb: Math.round(sim.vbat_mv),
      lq: sim.lq,
      r: Number(sim.roll.toFixed(1)),
      p: Number(sim.pitch.toFixed(1)),
      y: Number(sim.yaw.toFixed(1)),
      gx: Number(sim.gx.toFixed(1)),
      gy: Number(sim.gy.toFixed(1)),
      gz: Number(sim.gz.toFixed(1)),
      ax, ay, az,
      rc: sim.rc,
      m: sim.motors,
      dt: Math.round(135 + Math.random() * 18)
    };
    sendRenderer('serial:line', '$T,' + JSON.stringify(pkt));
  }, 40); // 25 Hz matching real firmware
}

function stopSimMode() {
  if (simTimer) {
    clearInterval(simTimer);
    simTimer = null;
  }
  sim.running = false;
}

/* ---------------- Native SerialPort Management ---------------- */
async function closeSerial() {
  stopSimMode();
  if (activePort && activePort.isOpen) {
    await new Promise(res => activePort.close(() => res()));
  }
  activePort = null;
  activeParser = null;
  sendRenderer('serial:status', { connected: false, mode: 'none', port: null, baudRate: 0 });
}

function createWindow() {
  mainWindow = new BrowserWindow({
    width: 1460,
    height: 920,
    minWidth: 1120,
    minHeight: 720,
    backgroundColor: '#070b12',
    frame: false,
    titleBarStyle: 'hidden',
    webPreferences: {
      preload: path.join(__dirname, 'preload.js'),
      contextIsolation: true,
      nodeIntegration: false
    }
  });

  mainWindow.loadFile(path.join(__dirname, 'renderer', 'index.html'));
  if (process.argv.includes('--dev')) {
    mainWindow.webContents.openDevTools({ mode: 'detach' });
  }

  /* Optional automated UI verification mode (`--smoke-dir <dir>`) */
  const smokeIdx = process.argv.indexOf('--smoke-dir');
  if (smokeIdx >= 0 && process.argv[smokeIdx + 1]) {
    const outDir = process.argv[smokeIdx + 1];
    fs.mkdirSync(outDir, { recursive: true });
    const errors = [];
    mainWindow.webContents.on('console-message', (_e, level, msg) => {
      if (level >= 2) errors.push(msg);
    });
    mainWindow.webContents.on('render-process-gone', (_e, det) => errors.push('Renderer gone: ' + det.reason));
    mainWindow.webContents.once('did-finish-load', async () => {
      mainWindow.show();
      mainWindow.focus();
      const wait = (ms) => new Promise(r => setTimeout(r, ms));
      await wait(1800);
      const snap = async (name) => {
        const img = await mainWindow.webContents.capturePage();
        const sz = img.getSize();
        console.log(`[SMOKE] snap ${name}: ${sz.width}x${sz.height}`);
        fs.writeFileSync(path.join(outDir, name), img.toPNG());
      };
      await snap('01_hud_3d.png');
      await mainWindow.webContents.executeJavaScript(`document.querySelector('[data-tab="scope"]').click()`);
      await wait(1100);
      await snap('02_scope_fft.png');
      await mainWindow.webContents.executeJavaScript(`document.querySelector('[data-tab="pid"]').click()`);
      await wait(500);
      await snap('03_pid_lab.png');
      await mainWindow.webContents.executeJavaScript(`document.querySelector('[data-tab="motor"]').click()`);
      await wait(500);
      await snap('04_motor_bench.png');
      await mainWindow.webContents.executeJavaScript(`document.querySelector('[data-tab="rc"]').click()`);
      await wait(500);
      await snap('05_rc_gimbals.png');
      const run = code => mainWindow.webContents.executeJavaScript(code);
      await run("document.getElementById('btnCal').click(); document.getElementById('calDemo').click()");
      await wait(3350);
      await snap('06_rc_calibration.png');
      const covered = await run("document.querySelectorAll('#calRows .complete').length");
      if (covered < 1 || covered >= 4) errors.push('Unexpected calibration preview progress: ' + covered);
      await run("document.getElementById('btnCal').click()");
      // Inject device-format status over the same IPC events, without a real port.
      await run("document.getElementById('btnGlobalEstop').click()");
      await wait(200);
      await run("document.getElementById('chkMotorSafety').click(); document.getElementById('btnSeqSpin').click()");
      if (!await run("document.getElementById('chkMotorSafety').checked")) errors.push('SIM bench unavailable');
      stopSimMode();
      sendRenderer('serial:status', { connected:false, mode:'none' });
      await wait(100);
      if (!await run("document.getElementById('btnSeqSpin').disabled && !document.getElementById('chkMotorSafety').checked"))
        errors.push('Bench not reset on disconnect');
      sendRenderer('serial:status', { connected:true, mode:'serial', port:'TEST' });
      const report = phase => sendRenderer('serial:line', '$C,' + JSON.stringify(
        [phase,15,100,0,[2350,2340,2345,1600],[1600,1600,1600,1600],[3100,3100,3100,3100]]));
      const checkText = async (id, expected) => {
        await wait(100);
        const actual = await run("document.getElementById('" + id + "').textContent");
        if (!actual.includes(expected)) errors.push(id + ' expected ' + expected + ', got ' + actual);
      };
      report(3);
      await checkText('calTitle','可以确认保存');
      sendRenderer('serial:line','$C,[4,15]');
      await checkText('calTitle','可以确认保存');
      await wait(950);
      await checkText('calSource','中断');
      report(5);
      await checkText('calTitle','写入失败');
      report(4);
      await checkText('calTitle','已写入遥控器');
      sendRenderer('serial:status', { connected:false, mode:'none' });
      await checkText('calSource','未连接');
      console.log('[SMOKE] Completed. Console errors:', errors.length, errors);
      app.exit(errors.length ? 1 : 0);
    });
  }
}

app.whenReady().then(() => {
  createWindow();
  app.on('activate', () => {
    if (BrowserWindow.getAllWindows().length === 0) createWindow();
  });
});

app.on('window-all-closed', async () => {
  await closeSerial();
  if (activeBuildProc) { try { activeBuildProc.kill(); } catch {} }
  if (process.platform !== 'darwin') app.quit();
});

/* ---------------- Window Controls IPC ---------------- */
ipcMain.on('win:minimize', () => mainWindow && mainWindow.minimize());
ipcMain.on('win:maximize', () => {
  if (!mainWindow) return;
  mainWindow.isMaximized() ? mainWindow.unmaximize() : mainWindow.maximize();
});
ipcMain.on('win:close', () => mainWindow && mainWindow.close());

/* ---------------- Serial IPC ---------------- */
ipcMain.handle('serial:list', async () => {
  if (!SerialPort) return { ok: false, error: 'serialport module unavailable', ports: [] };
  try {
    const ports = await SerialPort.list();
    return {
      ok: true,
      ports: ports.map(p => ({
        path: p.path,
        manufacturer: p.manufacturer || 'Unknown USB Serial',
        friendlyName: p.friendlyName || p.path,
        vendorId: p.vendorId || '',
        productId: p.productId || ''
      }))
    };
  } catch (err) {
    return { ok: false, error: err.message, ports: [] };
  }
});

ipcMain.handle('serial:connect', async (_ev, { portPath, baudRate }) => {
  await closeSerial();
  if (portPath === 'SIM') {
    startSimMode();
    return { ok: true, mode: 'sim' };
  }
  if (!SerialPort) return { ok: false, error: 'Native serialport unavailable' };
  return new Promise((resolve) => {
    const port = new SerialPort({ path: portPath, baudRate: baudRate || 115200, autoOpen: false });
    port.open((err) => {
      if (err) {
        resolve({ ok: false, error: err.message });
        return;
      }
      activePort = port;
      activeParser = port.pipe(new ReadlineParser({ delimiter: '\n' }));
      activeParser.on('data', (line) => {
        sendRenderer('serial:line', String(line).replace(/\r$/, ''));
      });
      port.on('error', (e) => {
        sendRenderer('serial:line', `# [SERIAL ERR] ${e.message}`);
      });
      port.on('close', () => {
        if (activePort === port) {
          activePort = null;
          activeParser = null;
          sendRenderer('serial:status', { connected: false, mode: 'none', port: null, baudRate: 0 });
        }
      });
      sendRenderer('serial:status', { connected: true, mode: 'serial', port: portPath, baudRate: baudRate || 115200 });
      resolve({ ok: true, mode: 'serial' });
    });
  });
});

ipcMain.handle('serial:disconnect', async () => {
  await closeSerial();
  return { ok: true };
});

ipcMain.handle('serial:send', async (_ev, cmd) => {
  if (sim.running) {
    simHandleCommand(cmd);
    return { ok: true };
  }
  if (!activePort || !activePort.isOpen) {
    return { ok: false, error: 'Not connected' };
  }
  return new Promise((resolve) => {
    activePort.write(String(cmd).trim() + '\n', (err) => {
      resolve(err ? { ok: false, error: err.message } : { ok: true });
    });
  });
});

/* ---------------- Native File Save/Load IPC (PID Profiles, Blackbox CSV, Diagnostics) ---------------- */
ipcMain.handle('file:save', async (_ev, { defaultName, filters, content }) => {
  const res = await dialog.showSaveDialog(mainWindow, { defaultPath: defaultName, filters });
  if (res.canceled || !res.filePath) return { ok: false, canceled: true };
  fs.writeFileSync(res.filePath, content, 'utf-8');
  return { ok: true, filePath: res.filePath };
});

ipcMain.handle('file:open', async (_ev, { filters }) => {
  const res = await dialog.showOpenDialog(mainWindow, { properties: ['openFile'], filters });
  if (res.canceled || !res.filePaths.length) return { ok: false, canceled: true };
  const content = fs.readFileSync(res.filePaths[0], 'utf-8');
  return { ok: true, filePath: res.filePaths[0], content };
});

/* ---------------- Firmware Artifact Scanner & CMake Live Builder ---------------- */
const FW_DIR = path.resolve(__dirname, '..', '..', '01_Firmware');
const BUILD_DIR = path.join(FW_DIR, 'build');

ipcMain.handle('fw:scan', async () => {
  const files = ['c2_fc_ch592f.hex', 'c2_fc_ch592f.bin', 'c2_rc_ch592x.hex', 'c2_rc_ch592x.bin'];
  const items = files.map(name => {
    const full = path.join(BUILD_DIR, name);
    if (!fs.existsSync(full)) return { name, exists: false };
    const st = fs.statSync(full);
    const buf = fs.readFileSync(full);
    const sha256 = crypto.createHash('sha256').update(buf).digest('hex').slice(0, 16);
    return { name, exists: true, path: full, size: st.size, mtime: st.mtime.toISOString(), sha256 };
  });
  return { fwDir: FW_DIR, buildDir: BUILD_DIR, items };
});

ipcMain.handle('fw:openBuildDir', async () => {
  if (fs.existsSync(BUILD_DIR)) {
    await shell.openPath(BUILD_DIR);
    return { ok: true };
  }
  await shell.openPath(FW_DIR);
  return { ok: true };
});

ipcMain.handle('fw:build', async (_ev, { toolchainDir }) => {
  if (activeBuildProc) return { ok: false, error: 'Build already running' };
  const args = ['--build', 'build'];
  const needConfig = !fs.existsSync(path.join(BUILD_DIR, 'build.ninja'));

  const runStep = (cmd, cmdArgs) => new Promise((resolve) => {
    sendRenderer('fw:log', `$ ${cmd} ${cmdArgs.join(' ')}\n`);
    const p = spawn(cmd, cmdArgs, { cwd: FW_DIR, shell: false });
    activeBuildProc = p;
    p.stdout.on('data', d => sendRenderer('fw:log', d.toString()));
    p.stderr.on('data', d => sendRenderer('fw:log', d.toString()));
    p.on('error', e => {
      activeBuildProc = null;
      sendRenderer('fw:log', `[ERR] ${e.message}\n`);
      resolve(1);
    });
    p.on('close', code => {
      activeBuildProc = null;
      resolve(code || 0);
    });
  });

  if (needConfig) {
    const cfgArgs = ['-B', 'build', '-G', 'Ninja', '-DCMAKE_TOOLCHAIN_FILE=cmake/ch592_riscv.cmake'];
    if (toolchainDir && toolchainDir.trim()) {
      cfgArgs.push(`-DRISCV_TOOLCHAIN_DIR=${toolchainDir.trim()}`);
    }
    const rc = await runStep('cmake', cfgArgs);
    if (rc !== 0) return { ok: false, code: rc };
  }
  const rc2 = await runStep('cmake', args);
  return { ok: rc2 === 0, code: rc2 };
});
