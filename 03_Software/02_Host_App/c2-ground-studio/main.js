const { app, BrowserWindow, ipcMain, dialog, shell } = require('electron');
const path = require('path');
const fs = require('fs');
const crypto = require('crypto');
const { spawn } = require('child_process');
const wlinkBridge = require('./wlink_bridge');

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
let activeBuildProc = null;
let activeWlinkProc = null;
let wlinkBusy = false;
let serialOpening = false;
let unsafeForFlash = false;
let wlinkCancelRequested = false;

function sendRenderer(channel, payload) {
  if (mainWindow && !mainWindow.isDestroyed()) {
    mainWindow.webContents.send(channel, payload);
  }
}

/* ---------------- Native SerialPort Management ---------------- */
async function closeSerial() {
  if (activePort && activePort.isOpen) {
    await new Promise(res => activePort.close(() => res()));
  }
  activePort = null;
  activeParser = null;
  sendRenderer('serial:status', { connected: false, mode: 'none', port: null, baudRate: 0 });
}

function createWindow() {
  mainWindow = new BrowserWindow({
    show: !process.argv.includes('--smoke-dir'),
    width: 1460,
    height: 920,
    minWidth: 1120,
    minHeight: 720,
    icon: path.join(__dirname, 'assets', 'icon.ico'),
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
    mainWindow.webContents.setBackgroundThrottling(false);
    const outDir = process.argv[smokeIdx + 1];
    fs.mkdirSync(outDir, { recursive: true });
    const errors = [];
    mainWindow.webContents.on('console-message', (_e, level, msg) => {
      if (level >= 2) errors.push(msg);
    });
    mainWindow.webContents.on('render-process-gone', (_e, det) => errors.push('Renderer gone: ' + det.reason));
    mainWindow.webContents.once('did-finish-load', async () => {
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
      sendRenderer('serial:status', { connected:true, mode:'serial', port:'TEST' });
      sendRenderer('serial:line', '$T,' + JSON.stringify({
        t: 100, st: 2, flt: 0, vb: 7800, lq: 100, rx: [0, 4], r: 0, p: 0, y: 0,
        gx: 0, gy: 0, gz: 0, ax: 0, ay: 0, az: -1, rc: [0, 0, 0, 0], m: [0, 0, 0, 0], dt: 140
      }));
      sendRenderer('serial:line', '$R,{"fc":0,"rc":-8,"set":[0,-8]}');
      sendRenderer('serial:line', '$P,{"props_out":1}');
      await wait(120);
      await snap('05b_rc_link.png');
      if (!await run("document.getElementById('rcPowerNow').textContent === '-8 dBm' && document.getElementById('fcPowerNow').textContent === '0 dBm' && !document.getElementById('rfSave').disabled && document.getElementById('rcPower').options.length === 13")) errors.push('Power readback failed');
      if (!await run("document.getElementById('propsOut').getAttribute('aria-pressed') === 'true' && document.getElementById('mDir1').textContent.includes('CCW') && !document.getElementById('mDir3').textContent.includes('CCW')")) errors.push('Props out mapping failed');
      if (!await run("document.getElementById('rcPower').value='9'; document.getElementById('rcPower').dispatchEvent(new Event('change')); document.getElementById('rfApply').textContent.includes('重启')")) errors.push('Missing +9 reboot notice');
      sendRenderer('serial:line', '$P,{"props_out":0}');
      await wait(50);
      if (!await run("document.getElementById('propsIn').getAttribute('aria-pressed') === 'true' && document.getElementById('mDir3').textContent.includes('CCW')")) errors.push('Props in mapping failed');
      if (!await run("document.getElementById('rcNotice').textContent.includes('ARM=0')")) errors.push('Missing ARM status');
      await run("document.querySelector('[data-tab=wireless]').click()");
      sendRenderer('serial:line', '$W,[-54,99,-60,97,0,3,64,64,5002,13000,12,9,0,1,4,0,0]');
      for(let start=0; start<16; start+=4) {
        const row=[start];
        for(let i=start; i<start+4; ++i) row.push(i*2+1,100,i===6?60:i,2);
        sendRenderer('serial:line', '$H,'+JSON.stringify(row));
      }
      await wait(450);
      if (!await run("document.querySelectorAll('#airGrid .avoided').length===1 && document.getElementById('airMetrics').textContent.includes('75.0%') && document.getElementById('airState').textContent==='正常跟踪'")) errors.push('Wireless diagnostics failed');
      await snap('05c_wireless.png');
      await run("document.querySelector('[data-tab=rc]').click()");
      await run("document.getElementById('chkMotorSafety').click(); document.getElementById('btnSeqSpin').click()");
      if (!await run("document.getElementById('chkMotorSafety').checked")) errors.push('Bench unavailable');
      sendRenderer('serial:status', { connected:false, mode:'none' });
      await wait(100);
      if (!await run("document.getElementById('rfSave').disabled && document.getElementById('propsOut').disabled && document.getElementById('btnSeqSpin').disabled && !document.getElementById('chkMotorSafety').checked"))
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
      await snap('06_rc_calibration.png');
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
      await run("document.querySelector('[data-tab=\"fw\"]').click()");
      await wait(1600);
      await snap('07_fw_wchlink.png');
      const wlinkUiOk = await run("Boolean(document.getElementById('btnFlashFc') && document.getElementById('btnWlinkProbe') && document.getElementById('wlinkLog'))");
      if (!wlinkUiOk) errors.push('WCH-Link flashing UI controls missing');
      if (await run("document.querySelectorAll('#selWlinkProbe option').length > 2 && document.getElementById('selWlinkProbe').value !== 'auto'")) errors.push('Ambiguous probe selected');
      if (!await run("document.getElementById('fcFlashMeta').textContent.includes('c2_fc_ch592f.bin') && document.getElementById('rcFlashMeta').textContent.includes('c2_rc_ch592x.bin')")) errors.push('Built-in firmware missing');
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
  if (activeWlinkProc) { try { activeWlinkProc.kill(); } catch {} }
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
  if (serialOpening || wlinkBusy) return { ok: false, error: '串口或探针任务正在执行' };
  if (!portPath) return { ok: false, error: '未指定串口' };
  if (!SerialPort) return { ok: false, error: 'Native serialport unavailable' };
  serialOpening = true;
  await closeSerial();
  return new Promise((resolve) => {
    const port = new SerialPort({ path: portPath, baudRate: baudRate || 115200, autoOpen: false });
    port.open((err) => {
      if (err) {
        resolve({ ok: false, error: err.message });
        return;
      }
      activePort = port;
      unsafeForFlash = false;
      activeParser = port.pipe(new ReadlineParser({ delimiter: '\n' }));
      activeParser.on('data', (line) => {
        if (activePort === port && line.startsWith('$T,')) {
          try {
            const t = JSON.parse(line.slice(3));
            unsafeForFlash = t.st === 3 || t.st === 4 || t.m?.some(d => d > 0);
          } catch {}
        }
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
  }).finally(() => { serialOpening = false; });
});

ipcMain.handle('serial:disconnect', async () => {
  await closeSerial();
  return { ok: true };
});

ipcMain.handle('serial:send', async (_ev, cmd) => {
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
const DEV_FW_DIR = path.resolve(__dirname, '..', '..', '01_Firmware');
const DEV_BUILD_DIR = path.join(DEV_FW_DIR, 'build');

function resolveFirmwarePaths() {
  const packagedDir = process.resourcesPath
    ? path.join(process.resourcesPath, 'firmware')
    : null;

  if (app.isPackaged) {
    // A sibling firmware folder can belong to another air rate. Keep
    // default flashing tied to this executable. Custom files use the picker.
    const dir = packagedDir || path.join(__dirname, 'firmware');
    return { packaged: true, canBuild: false, fwDir: dir, buildDir: dir, source: 'packaged' };
  }

  const canBuild = fs.existsSync(path.join(DEV_FW_DIR, 'CMakeLists.txt'));
  return { packaged: false, canBuild, fwDir: DEV_FW_DIR, buildDir: DEV_BUILD_DIR, source: 'workspace' };
}

ipcMain.handle('fw:scan', async () => {
  const ctx = resolveFirmwarePaths();
  const files = [
    { name: 'c2_fc_ch592f.hex', target: 'fc', chip: 'CH592F', label: '飞控固件 (HEX)' },
    { name: 'c2_fc_ch592f.bin', target: 'fc', chip: 'CH592F', label: '飞控固件 (BIN)' },
    { name: 'c2_rc_ch592x.hex', target: 'rc', chip: 'CH592X', label: '遥控器固件 (HEX)' },
    { name: 'c2_rc_ch592x.bin', target: 'rc', chip: 'CH592X', label: '遥控器固件 (BIN)' }
  ];
  const items = files.map(spec => {
    const full = path.join(ctx.buildDir, spec.name);
    if (!fs.existsSync(full)) return { ...spec, exists: false };
    const st = fs.statSync(full);
    const buf = fs.readFileSync(full);
    const sha256 = crypto.createHash('sha256').update(buf).digest('hex').slice(0, 16);
    return { ...spec, exists: true, path: full, size: st.size, mtime: st.mtime.toISOString(), sha256 };
  });
  let manifest = null;
  const manifestPath = path.join(ctx.buildDir, 'manifest.json');
  if (fs.existsSync(manifestPath)) {
    try { manifest = JSON.parse(fs.readFileSync(manifestPath, 'utf-8')); } catch {}
  }
  return { ...ctx, manifest, items };
});

ipcMain.handle('fw:openBuildDir', async () => {
  const ctx = resolveFirmwarePaths();
  if (fs.existsSync(ctx.buildDir)) {
    await shell.openPath(ctx.buildDir);
    return { ok: true };
  }
  if (fs.existsSync(ctx.fwDir)) {
    await shell.openPath(ctx.fwDir);
    return { ok: true };
  }
  return { ok: false, error: '固件目录不存在' };
});

ipcMain.handle('fw:build', async (_ev, { toolchainDir }) => {
  const ctx = resolveFirmwarePaths();
  if (!ctx.canBuild) return { ok: false, code: 1, error: '当前为独立发布版，仅附带最新编译好的固件，不支持源码重编译' };
  if (wlinkBusy || activeBuildProc) return { ok: false, error: '烧录或编译任务正在执行' };
  const args = ['--build', 'build'];
  const cachePath = path.join(ctx.buildDir, 'CMakeCache.txt');
  let staleCache = false;
  if (fs.existsSync(cachePath)) {
    const cacheTxt = fs.readFileSync(cachePath, 'utf-8');
    const m = cacheTxt.match(/^CMAKE_C_COMPILER:FILEPATH=(.+)$/m);
    if (m && m[1] && !fs.existsSync(m[1].trim())) staleCache = true;
  }
  if (staleCache) {
    try { fs.rmSync(cachePath, { force: true }); fs.rmSync(path.join(ctx.buildDir, 'CMakeFiles'), { recursive: true, force: true }); } catch {}
  }
  const needConfig = staleCache || !fs.existsSync(path.join(ctx.buildDir, 'build.ninja'));
  const tcTrim = (toolchainDir || '').trim();
  const childEnv = tcTrim
    ? { ...process.env, PATH: `${tcTrim}${path.delimiter}${process.env.PATH || ''}` }
    : process.env;

  const runStep = (cmd, cmdArgs) => new Promise((resolve) => {
    sendRenderer('fw:log', `$ ${cmd} ${cmdArgs.join(' ')}\n`);
    const p = spawn(cmd, cmdArgs, { cwd: ctx.fwDir, shell: false, env: childEnv });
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

/* ---------------- WCH-Link / WCH-LinkE SWD Flashing IPC ---------------- */
const WLINK_ACTION_LABELS = {
  status: '读取芯片与探针信息...',
  flash: '正在通过 WCH-Link 烧录固件...',
  erase: '正在擦除 CH592 CodeFlash...',
  reset: '正在复位目标芯片...',
  modeSwitch: '正在切换 WCH-Link 工作模式...',
  setPower: '正在设置 WCH-Link 供电输出...'
};

async function runWlinkAction(action, opts = {}) {
  if (wlinkBusy || serialOpening) {
    return { ok: false, error: '当前有 WCH-Link 任务正在执行，请等待完成或点击取消' };
  }
  if (activeBuildProc && action === 'flash') {
    return { ok: false, error: '固件正在编译中，请等待编译完成后再烧录' };
  }

  wlinkBusy = true;
  wlinkCancelRequested = false;
  try {
    return await performWlinkAction(action, opts);
  } catch (err) {
    return { ok: false, error: err.message };
  } finally {
    activeWlinkProc = null;
    wlinkBusy = false;
  }
}

async function performWlinkAction(action, opts) {
  const resolved = wlinkBridge.resolveWlinkBin(opts.wlinkPath);
  if (!resolved.found) {
    return { ok: false, error: resolved.error };
  }

  const lastWlinkProbe = await wlinkBridge.probeWchLinks(opts.wlinkPath);
  if (wlinkCancelRequested) return { ok: false, canceled: true, error: '已取消' };
  if (action !== 'modeSwitch' || lastWlinkProbe.probes.length) {
    const target = wlinkBridge.selectProbe(lastWlinkProbe.probes, opts.device, opts.probeIdentity);
    opts = { ...opts, device: target.selector, probeIdentity: target.identity };
  }

  if (action === 'flash' && /^c2_(fc_ch592f|rc_ch592x)\./i.test(path.basename(opts.filePath || '')) &&
      opts.chip && opts.chip !== 'CH59X') {
    return { ok: false, error: '双端固件只支持 CH59X，请检查目标系列' };
  }
  let args;
  try {
    args = wlinkBridge.buildWlinkArgs(action, {
      ...opts,
      probes: lastWlinkProbe?.probes || [],
      pnp: lastWlinkProbe?.pnp || null
    });
  } catch (err) {
    return { ok: false, error: err.message };
  }

  // Safely stop & release live UART port before flashing/erasing/resetting target hardware
  if (['flash', 'erase', 'reset'].includes(action) && activePort && activePort.isOpen) {
    if (unsafeForFlash) return { ok: false, error: '飞控已解锁或电机有输出，请先锁定、停转' };
    const port = activePort;
    await new Promise((resolve, reject) => port.write('stop\n', err => {
      if (err) return reject(err);
      port.drain(e => e ? reject(e) : resolve());
    }));
    if (unsafeForFlash) return { ok: false, error: '飞控尚未锁定，请停止输出后重试' };
    await closeSerial();
    sendRenderer('wlink:log', '[安全] 已自动发送 stop 并断开串口，避免烧录/复位过程冲突。\n');
  }

  if (wlinkCancelRequested) return { ok: false, canceled: true, error: '已取消' };
  sendRenderer('wlink:progress', {
    active: true,
    action,
    stage: 'start',
    pct: 8,
    label: WLINK_ACTION_LABELS[action] || '正在执行 WCH-Link 命令...'
  });

  const commonRunOpts = {
    binPath: resolved.binPath,
    args,
    onProcess: (proc) => { activeWlinkProc = proc; },
    onLog: (chunk) => sendRenderer('wlink:log', chunk),
    onProgress: (p) => sendRenderer('wlink:progress', { active: true, action, ...p })
  };

  const res = action === 'flash'
    ? await wlinkBridge.runWholeFlash({
        ...commonRunOpts,
        opts,
        probes: lastWlinkProbe?.probes || [],
        pnp: lastWlinkProbe?.pnp || null,
        isCanceled: () => wlinkCancelRequested
      })
    : (action === 'reset'
      ? await wlinkBridge.runResetWithTriggerCleanup({
          ...commonRunOpts,
          opts,
          probes: lastWlinkProbe?.probes || []
        })
      : await wlinkBridge.runWlinkCommand(commonRunOpts));

  activeWlinkProc = null;

  if ((wlinkCancelRequested && !res.ok) || res.canceled) return { ...res, ok: false, canceled: true, error: '已取消' };
  let hint = '';
  if (!res.ok) {
    // Refresh PnP info if failed so driver diagnosis is up-to-date
    const freshPnp = await wlinkBridge.inspectWindowsWchLinkPnp();
    hint = res.error || wlinkBridge.diagnoseWlinkFailure(res.output, freshPnp);
    if (res.error && /整包写入未完成/.test(res.error)) {
      hint = wlinkBridge.diagnoseWlinkFailure(res.output, freshPnp) || res.error;
    }
    if (hint) {
      sendRenderer('wlink:log', `\n[诊断建议] ${hint}\n`);
    }
  }

  sendRenderer('wlink:progress', {
    active: false,
    action,
    stage: res.ok ? 'done' : 'error',
    pct: res.ok ? 100 : 0,
    label: res.ok ? '操作完成' : (hint || `操作失败 (exit ${res.code})`)
  });

  return { ...res, hint };
}

ipcMain.handle('wlink:probe', async (_ev, opts = {}) => {
  if (wlinkBusy) return { busy: true };
  return wlinkBridge.probeWchLinks(opts.wlinkPath);
});

ipcMain.handle('wlink:status',     (_ev, opts) => runWlinkAction('status', opts));
ipcMain.handle('wlink:flash',      (_ev, opts) => runWlinkAction('flash', opts));
ipcMain.handle('wlink:erase',      (_ev, opts) => runWlinkAction('erase', opts));
ipcMain.handle('wlink:reset',      (_ev, opts) => runWlinkAction('reset', opts));
ipcMain.handle('wlink:modeSwitch', (_ev, opts) => runWlinkAction('modeSwitch', opts));
ipcMain.handle('wlink:setPower',   (_ev, opts) => runWlinkAction('setPower', opts));

ipcMain.handle('wlink:cancel', async () => {
  if (!wlinkBusy) return { ok: false, error: '当前没有正在执行的烧录任务' };
  try {
    wlinkCancelRequested = true;
    if (activeWlinkProc?.exitCode === null) activeWlinkProc.kill();
    sendRenderer('wlink:log', '\n[已取消] 用户中止了 WCH-Link 操作。\n');
    sendRenderer('wlink:progress', { active: true, action: 'cancel', stage: 'canceling', pct: 0, label: '正在取消…' });
    return { ok: true };
  } catch (err) {
    return { ok: false, error: err.message };
  }
});

ipcMain.handle('wlink:pickFile', async () => {
  const ctx = resolveFirmwarePaths();
  const res = await dialog.showOpenDialog(mainWindow, {
    title: '选择 CH592 固件文件 (.hex / .bin / .elf)',
    defaultPath: fs.existsSync(ctx.buildDir) ? ctx.buildDir : ctx.fwDir,
    properties: ['openFile'],
    filters: [
      { name: 'CH592 固件 (*.hex, *.bin, *.elf)', extensions: ['hex', 'bin', 'elf', 'ihex'] },
      { name: '所有文件', extensions: ['*'] }
    ]
  });
  if (res.canceled || !res.filePaths.length) return { ok: false, canceled: true };
  return { ok: true, file: wlinkBridge.inspectFirmwareFile(res.filePaths[0]) };
});

ipcMain.handle('wlink:installDriver', async () => {
  if (process.platform !== 'win32') {
    return { ok: false, error: '仅 Windows 需要安装 WCH-Link 驱动' };
  }
  const infPath = wlinkBridge.resolveWlinkDriverInf();
  if (!infPath) {
    return { ok: false, error: '未找到内置 WCHLinkWDM.INF 驱动包' };
  }
  sendRenderer('wlink:log', `=== 正在通过 Windows UAC 安装官方 WHQL 签名 WCH-Link 驱动 ===\nINF: ${infPath}\n`);
  const escaped = infPath.replace(/'/g, "''");
  const psCmd = `$p = Start-Process -FilePath 'pnputil.exe' -ArgumentList @('/add-driver', '"${escaped}"', '/install') -Verb RunAs -Wait -PassThru; exit $p.ExitCode`;
  return new Promise((resolve) => {
    const proc = spawn('powershell.exe', ['-NoProfile', '-NonInteractive', '-Command', psCmd], { windowsHide: true });
    let errText = '';
    proc.stderr.on('data', d => { errText += d.toString(); });
    proc.on('close', (code) => {
      // pnputil returns 0 (installed) or 259 (already up-to-date) or 3010 (reboot required)
      const ok = code === 0 || code === 259 || code === 3010;
      sendRenderer('wlink:log', ok
        ? `[驱动] 安装完成 (pnputil exit=${code})，正在重新检测探针...\n`
        : `[驱动] 安装未完成 (exit=${code}) ${errText.trim()}\n`);
      resolve({ ok, code, error: ok ? null : (errText.trim() || `安装取消或失败 (code ${code})`) });
    });
  });
});

ipcMain.handle('wlink:pickTool', async () => {
  const res = await dialog.showOpenDialog(mainWindow, {
    title: '选择 wlink 可执行文件',
    defaultPath: path.dirname(wlinkBridge.BUNDLED_WLINK),
    properties: ['openFile'],
    filters: process.platform === 'win32'
      ? [{ name: '可执行文件 (*.exe)', extensions: ['exe'] }, { name: '所有文件', extensions: ['*'] }]
      : [{ name: '所有文件', extensions: ['*'] }]
  });
  if (res.canceled || !res.filePaths.length) return { ok: false, canceled: true };
  return { ok: true, filePath: res.filePaths[0] };
});
