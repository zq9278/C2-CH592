const path = require('path');
const fs = require('fs');
const os = require('os');
const crypto = require('crypto');
const { spawn, execFile } = require('child_process');

const ALLOWED_CHIPS = new Set([
  'CH59X', 'CH582', 'CH585', 'CH57X', 'CH570', 'CH586',
  'CH32V003', 'CH32V103', 'CH32V20X', 'CH32V30X', 'CH32X035', 'CH32L103'
]);
const ALLOWED_SPEEDS = new Set(['high', 'medium', '2m', 'low']);
const ALLOWED_ERASE_METHODS = new Set(['default', 'power-off', 'pin-rst']);
const ALLOWED_RESET_MODES = new Set(['run', 'quit', 'halt', 'dm']);
const ALLOWED_POWER_CMDS = new Set(['enable3v3', 'disable3v3', 'enable5v', 'disable5v']);
const ALLOWED_FW_EXTS = new Set(['.hex', '.bin', '.elf', '.ihex']);

const REPO_ROOT = path.resolve(__dirname, '..', '..', '..');
const WLINK_EXE_NAME = process.platform === 'win32' ? 'wlink.exe' : 'wlink';
const OPENOCD_EXE_NAME = process.platform === 'win32' ? 'openocd.exe' : 'openocd';
const REPO_WLINK = path.join(REPO_ROOT, '05_Tools', 'wlink', WLINK_EXE_NAME);
const REPO_RAM_FLASHER = path.join(REPO_ROOT, '05_Tools', 'wlink', 'ram_flasher', 'ch592_ram_flasher.bin');
const REPO_OPENOCD_DIR = path.join(REPO_ROOT, '05_Tools', 'openocd-wch', 'openocd-wch', 'bin');

function getPackagedWlinkCandidates() {
  const list = [];
  if (process.env.PORTABLE_EXECUTABLE_DIR) {
    list.push({
      path: path.join(process.env.PORTABLE_EXECUTABLE_DIR, 'tools', 'wlink', WLINK_EXE_NAME),
      source: 'portable'
    });
  }
  if (process.resourcesPath) {
    list.push({
      path: path.join(process.resourcesPath, 'tools', 'wlink', WLINK_EXE_NAME),
      source: 'packaged'
    });
  }
  return list;
}

function resolveWlinkDriverInf() {
  const candidates = [];
  if (process.env.PORTABLE_EXECUTABLE_DIR) {
    candidates.push(path.join(process.env.PORTABLE_EXECUTABLE_DIR, 'tools', 'wlink', 'driver', 'WCHLinkWDM.INF'));
  }
  if (process.resourcesPath) {
    candidates.push(path.join(process.resourcesPath, 'tools', 'wlink', 'driver', 'WCHLinkWDM.INF'));
  }
  candidates.push(path.join(REPO_ROOT, '05_Tools', 'wlink', 'driver', 'WCHLinkWDM.INF'));
  for (const p of candidates) {
    if (fs.existsSync(p)) return p;
  }
  return null;
}

function resolveRamFlasherBin() {
  const candidates = [];
  if (process.env.PORTABLE_EXECUTABLE_DIR) {
    candidates.push(path.join(process.env.PORTABLE_EXECUTABLE_DIR, 'tools', 'wlink', 'ram_flasher', 'ch592_ram_flasher.bin'));
  }
  if (process.resourcesPath) {
    candidates.push(path.join(process.resourcesPath, 'tools', 'wlink', 'ram_flasher', 'ch592_ram_flasher.bin'));
  }
  candidates.push(REPO_RAM_FLASHER);
  for (const p of candidates) {
    if (fs.existsSync(p)) return { found: true, binPath: p };
  }
  return { found: false, binPath: REPO_RAM_FLASHER };
}

function resolveOpenOcdRuntime() {
  const dirCandidates = [];
  if (process.env.PORTABLE_EXECUTABLE_DIR) {
    dirCandidates.push(path.join(process.env.PORTABLE_EXECUTABLE_DIR, 'tools', 'openocd'));
  }
  if (process.resourcesPath) {
    dirCandidates.push(path.join(process.resourcesPath, 'tools', 'openocd'));
  }
  dirCandidates.push(REPO_OPENOCD_DIR);
  for (const d of dirCandidates) {
    const exe = path.join(d, OPENOCD_EXE_NAME);
    const cfg = path.join(d, 'wch-riscv.cfg');
    if (fs.existsSync(exe) && fs.existsSync(cfg)) {
      return { found: true, dir: d, exePath: exe, cfgPath: cfg };
    }
  }
  return {
    found: false,
    dir: REPO_OPENOCD_DIR,
    exePath: path.join(REPO_OPENOCD_DIR, OPENOCD_EXE_NAME),
    cfgPath: path.join(REPO_OPENOCD_DIR, 'wch-riscv.cfg')
  };
}

const BUNDLED_WLINK = (() => {
  for (const c of getPackagedWlinkCandidates()) {
    if (fs.existsSync(c.path)) return c.path;
  }
  return REPO_WLINK;
})();

function findInPath(exeName) {
  const pathEnv = process.env.PATH || '';
  const dirs = pathEnv.split(path.delimiter).filter(Boolean);
  for (const d of dirs) {
    const candidate = path.join(d, exeName);
    if (fs.existsSync(candidate)) return candidate;
  }
  return null;
}

function resolveWlinkBin(customPath) {
  const custom = String(customPath || '').trim();
  if (custom) {
    const resolved = path.resolve(custom);
    if (fs.existsSync(resolved)) {
      return { found: true, binPath: resolved, source: 'custom' };
    }
    return { found: false, binPath: resolved, source: 'custom', error: `指定的 wlink 路径不存在: ${resolved}` };
  }

  for (const c of getPackagedWlinkCandidates()) {
    if (fs.existsSync(c.path)) {
      return { found: true, binPath: c.path, source: c.source };
    }
  }

  if (fs.existsSync(REPO_WLINK)) {
    return { found: true, binPath: REPO_WLINK, source: 'bundled' };
  }

  const cargoBin = path.join(os.homedir(), '.cargo', 'bin', WLINK_EXE_NAME);
  if (fs.existsSync(cargoBin)) {
    return { found: true, binPath: cargoBin, source: 'cargo' };
  }

  const inPath = findInPath(WLINK_EXE_NAME);
  if (inPath) {
    return { found: true, binPath: inPath, source: 'path' };
  }

  return {
    found: false,
    binPath: BUNDLED_WLINK,
    source: 'missing',
    error: `未找到 wlink 工具（默认位置: ${BUNDLED_WLINK}）`
  };
}

function execQuick(bin, args, timeoutMs = 6000) {
  return new Promise((resolve) => {
    execFile(bin, args, { timeout: timeoutMs, windowsHide: true }, (err, stdout, stderr) => {
      resolve({
        ok: !err,
        code: err && typeof err.code === 'number' ? err.code : (err ? 1 : 0),
        stdout: String(stdout || ''),
        stderr: String(stderr || ''),
        error: err ? err.message : null
      });
    });
  });
}

function parseWlinkListOutput(rawText) {
  const probes = [];
  const lines = String(rawText || '').split(/\r?\n/).map(l => l.trim()).filter(Boolean);
  for (const line of lines) {
    const idxMatch = line.match(/WCH-Link#(\d+)/i);
    const idMatch = line.match(/ID\s+([0-9a-f]{4}):([0-9a-f]{4})/i);
    if (!idxMatch && !idMatch) continue;

    const index = idxMatch ? parseInt(idxMatch[1], 10) : probes.length;
    const vid = idMatch ? idMatch[1].toLowerCase() : '';
    const pid = idMatch ? idMatch[2].toLowerCase() : '';
    const serialMatch = line.match(/Serial\s+([0-9A-Za-z_-]+)/i);
    const serial = serialMatch ? serialMatch[1] : '';

    let mode = 'UNKNOWN';
    if (/\(RV mode\)/i.test(line) || pid === '8010') mode = 'RV';
    else if (/\(DAP mode\)/i.test(line) || pid === '8012') mode = 'DAP';
    else if (vid === '4348' && pid === '55e0') mode = 'IAP';

    const backendMatch = line.match(/<WCH-Link#\d+\s+([^>]+)>/i);
    const backend = backendMatch ? backendMatch[1].trim() : 'usb';

    const usbPath = line.match(/\((\\\\\?\\usb#[^)]+)\)/i)?.[1] || '';
    const identity = serial || usbPath || line;
    const port = usbPath.split('#')[2]?.split('&')[1];
    const selectorSerial = (vid && pid && serial) ? `${vid}:${pid}:${serial}` : String(index);
    probes.push({
      index,
      vid,
      pid,
      serial,
      mode,
      backend,
      selectorIndex: String(index),
      selectorSerial, identity,
      label: `WCH-Link #${index} (${mode}${serial ? ` · ${serial}` : (port ? ' · USB ' + port : '')})`,
      raw: line
    });
  }
  return probes;
}

async function inspectWindowsWchLinkPnp() {
  if (process.platform !== 'win32') {
    return { supported: false, devices: [], driverStatus: 'unknown', uartPorts: [], message: '' };
  }

  const psScript = `
[Console]::OutputEncoding = [System.Text.Encoding]::UTF8
$ErrorActionPreference = 'SilentlyContinue'
$devs = Get-CimInstance Win32_PnPEntity -Filter "PNPDeviceID LIKE '%VID_1A86%PID_801%' OR PNPDeviceID LIKE '%VID_4348%PID_55E0%'"
$out = @()
foreach ($d in $devs) {
  $out += [PSCustomObject]@{
    status       = [string]$d.Status
    class        = [string]$d.PNPClass
    friendlyName = [string]$d.Name
    instanceId   = [string]$d.PNPDeviceID
    problemCode  = if ($null -ne $d.ConfigManagerErrorCode) { [int]$d.ConfigManagerErrorCode } else { 0 }
    service      = [string]$d.Service
  }
}
if ($out.Count -eq 0) { '[]' } else { $out | ConvertTo-Json -Compress -Depth 3 }
`.trim();

  const res = await execQuick('powershell.exe', ['-NoProfile', '-NonInteractive', '-Command', psScript], 8000);
  if (!res.ok) {
    return { supported: true, devices: [], driverStatus: 'unknown', uartPorts: [], message: '' };
  }

  let devices = [];
  try {
    const parsed = JSON.parse(res.stdout.trim() || '[]');
    devices = Array.isArray(parsed) ? parsed : [parsed];
  } catch {
    devices = [];
  }

  const uartPorts = [];
  let linkIfaces = [];
  for (const d of devices) {
    const id = String(d.instanceId || '').toUpperCase();
    const fn = String(d.friendlyName || '');
    if (d.class === 'Ports' || /MI_01/.test(id)) {
      const m = fn.match(/\((COM\d+)\)/i);
      if (m) uartPorts.push({ port: m[1].toUpperCase(), name: fn, status: d.status });
    } else if (/MI_00/.test(id) || (/VID_1A86&PID_801[02]/.test(id) && !/USB Composite/i.test(fn))) {
      linkIfaces.push(d);
    }
  }

  if (linkIfaces.length === 0) {
    return { supported: true, devices, driverStatus: 'none', uartPorts, message: '' };
  }

  const missingDrv = linkIfaces.find(d => d.problemCode === 28 || (d.status !== 'OK' && !d.service));
  if (missingDrv) {
    const isDap = /PID_8012/i.test(missingDrv.instanceId);
    return {
      supported: true,
      devices,
      linkInterfaces: linkIfaces,
      driverStatus: 'missing_driver',
      uartPorts,
      isDap,
      message: `已检测到 WCH-Link 硬件 (${missingDrv.instanceId})，但 Windows 调试接口驱动未安装（代码 ${missingDrv.problemCode || 28}）。请安装沁恒官方 WCH-Link 驱动（WCHLinkDrv），或用 Zadig 选中「WCH-Link (Interface 0)」安装 WinUSB 驱动。`
    };
  }

  const errIface = linkIfaces.find(d => d.status !== 'OK');
  if (errIface) {
    return {
      supported: true,
      devices,
      linkInterfaces: linkIfaces,
      driverStatus: 'problem',
      uartPorts,
      message: `WCH-Link 调试接口状态异常（${errIface.status}, 代码 ${errIface.problemCode}），请重新插拔或检查设备管理器。`
    };
  }

  const svc = String(linkIfaces[0].service || '').toUpperCase();
  const isDap = linkIfaces.some(d => /PID_8012/i.test(d.instanceId));
  let driverStatus = 'ok_other';
  if (svc === 'WINUSB') driverStatus = 'ok_winusb';
  else if (/WCHLINK|CH375/i.test(svc)) driverStatus = 'ok_wch_native';

  return {
    supported: true,
    devices,
    linkInterfaces: linkIfaces,
    driverStatus,
    driverService: svc,
    uartPorts,
    isDap,
    message: ''
  };
}

async function probeWchLinks(customPath) {
  const resolved = resolveWlinkBin(customPath);
  const pnp = await inspectWindowsWchLinkPnp();

  if (!resolved.found) {
    return {
      ok: false,
      wlinkFound: false,
      wlinkBin: resolved.binPath,
      wlinkSource: resolved.source,
      wlinkVersion: '',
      probes: [],
      pnp,
      error: resolved.error
    };
  }

  const [verRes, listRes] = await Promise.all([
    execQuick(resolved.binPath, ['--version'], 4000),
    execQuick(resolved.binPath, ['list'], 5000)
  ]);

  const rawList = [listRes.stdout, listRes.stderr].filter(Boolean).join('\n').trim();
  const probes = parseWlinkListOutput(rawList).map(p => {
    // Native WCHLinkDrv requires numeric index; WinUSB supports stable VID:PID:SERIAL
    const isNativeBackend = /WCHLinkDriver/i.test(p.backend);
    const preferIndex = isNativeBackend || pnp.driverStatus === 'ok_wch_native' || !p.serial;
    return {
      ...p,
      selector: preferIndex ? p.selectorIndex : p.selectorSerial
    };
  });

  return {
    ok: true,
    wlinkFound: true,
    wlinkBin: resolved.binPath,
    wlinkSource: resolved.source,
    wlinkVersion: (verRes.stdout || verRes.stderr || '').trim(),
    driverInfAvailable: Boolean(resolveWlinkDriverInf()),
    probes,
    pnp,
    rawOutput: rawList
  };
}

function selectProbe(probes, device, identity) {
  if (!probes?.length) throw new Error('未检测到 WCH-Link，请重新检测探针');
  const dev = String(device ?? '').trim();
  const auto = !dev || dev === 'auto';
  if (auto && probes.length !== 1) throw new Error('检测到多个 WCH-Link，请先选择目标探针');
  const probe = auto ? probes[0] : probes.find(p =>
    p.selectorIndex === dev || p.selectorSerial === dev || p.serial === dev);
  if (!probe || (identity && identity !== probe.identity)) {
    throw new Error('探针已断开或编号变化，请重新检测并选择，已停止操作');
  }
  return probe;
}

function resolveDeviceFlag(device, probes, pnp) {
  const dev = String(device ?? '').trim();
  if (probes?.length) {
    const probe = selectProbe(probes, dev);
    return ['-d', probe.selector || probe.selectorIndex];
  }
  if (!dev || dev === 'auto') return [];
  if (pnp?.driverStatus === 'ok_wch_native' && dev.includes(':')) throw new Error('无法匹配目标探针');
  return ['-d', dev];
}

function buildWlinkArgs(action, opts = {}) {
  const chip = ALLOWED_CHIPS.has(String(opts.chip || '').toUpperCase())
    ? String(opts.chip).toUpperCase()
    : 'CH59X';
  const rawSpeed = ALLOWED_SPEEDS.has(String(opts.speed || '').toLowerCase())
    ? String(opts.speed).toLowerCase()
    : 'medium';
  // wlink CLI accepts high/medium/low; map '2m' to 'medium' for wlink CLI while OpenOCD uses 2000 kHz
  const speed = rawSpeed === '2m' ? 'medium' : rawSpeed;

  const devArgs = resolveDeviceFlag(opts.device, opts.probes, opts.pnp);
  const chipArgs = ['--chip', chip, '--speed', speed];

  switch (action) {
    case 'status':
      return [...devArgs, ...chipArgs, 'status'];

    case 'flash': {
      const filePath = String(opts.filePath || '').trim();
      if (!filePath) throw new Error('未指定固件文件路径');
      if (!fs.existsSync(filePath)) throw new Error(`固件文件不存在: ${filePath}`);
      const ext = path.extname(filePath).toLowerCase();
      if (!ALLOWED_FW_EXTS.has(ext)) {
        throw new Error(`不支持的固件格式 "${ext}"（仅支持 .hex / .bin / .elf）`);
      }
      const args = [...devArgs, ...chipArgs, 'flash'];
      // On CH59X, `wlink flash` already erases target sectors inside WriteFlashOP,
      // whereas `--erase` invokes whole-chip EraseCodeFlash (0x02) which triggers 0x55 on CH592F.
      if (chip === 'CH59X') {
        if (opts.fullChipErase === true) args.push('--erase');
      } else if (opts.erase !== false) {
        args.push('--erase');
      }
      if (opts.noRun === true) args.push('--no-run');
      if (ext === '.bin') {
        const addr = String(opts.address || '0x00000000').trim();
        if (!/^0x[0-9a-fA-F]{1,8}$/.test(addr)) throw new Error(`无效烧录地址: ${addr}`);
        args.push('--address', addr);
      }
      args.push(filePath);
      return args;
    }

    case 'erase': {
      const method = ALLOWED_ERASE_METHODS.has(opts.method) ? opts.method : 'default';
      return [...devArgs, ...chipArgs, 'erase', '--method', method];
    }

    case 'reset': {
      const mode = ALLOWED_RESET_MODES.has(opts.mode) ? opts.mode : 'run';
      const extra = opts.noDetach === true ? ['--no-detach'] : [];
      return [...devArgs, ...chipArgs, ...extra, 'reset', mode];
    }

    case 'modeSwitch': {
      const flag = opts.targetMode === 'dap' ? '--dap' : '--rv';
      return [...devArgs, 'mode-switch', flag];
    }

    case 'setPower': {
      const cmd = String(opts.powerCmd || '');
      if (!ALLOWED_POWER_CMDS.has(cmd)) throw new Error(`无效供电命令: ${cmd}`);
      return [...devArgs, 'set-power', cmd];
    }

    default:
      throw new Error(`未知 WCH-Link 操作: ${action}`);
  }
}

function classifyProgress(line) {
  const s = String(line || '');
  if (/WCH-Link\s+v/i.test(s)) return { stage: 'probe', pct: 18, label: '已连接 WCH-Link 探针' };
  if (/Attached chip:/i.test(s)) return { stage: 'attach', pct: 32, label: '已识别 CH592 目标芯片' };
  if (/Erase Flash/i.test(s)) return { stage: 'erase', pct: 45, label: '正在擦除 CodeFlash...' };
  if (/Erase done/i.test(s)) return { stage: 'erase_done', pct: 55, label: 'Flash 擦除完成' };
  if (/Flashing\s+\d+\s+bytes/i.test(s)) return { stage: 'flash', pct: 68, label: '正在写入固件至 Flash...' };
  if (/Flash done/i.test(s)) return { stage: 'flash_done', pct: 88, label: 'Flash 写入完成' };
  if (/Now reset|Resume executing/i.test(s)) return { stage: 'reset', pct: 95, label: '正在复位并启动固件...' };
  return null;
}

function diagnoseWlinkFailure(combinedOutput, pnp) {
  const text = String(combinedOutput || '');
  if (/Error: Flash verify failed/i.test(text)) return '整段 Flash 校验不一致，已停止自动启动。请检查调试连接与供电后重新烧录。';
  if (/Error: RAM readback failed/i.test(text)) return '烧录器或命令在 RAM 回读时不一致，请检查调试连接与供电。';
  if (/C2_FAST_VERIFY_FAIL/.test(text)) return '片上校验不一致，未自动启动。请检查接线、供电和探针。';
  if (/fastprogram|\b41[, ]+01[, ]+01[, ]+05\b/i.test(text)) return 'WCH-Link 整包写入失败。请检查接线、供电和调试口，固件未校验前请勿启动。';
  if (/could not determine driver for interface|LIBUSB_ERROR_NOT_SUPPORTED|WinUSB|WCHLinkDrv/i.test(text) ||
      (pnp && pnp.driverStatus === 'missing_driver')) {
    return 'Windows 尚未给 WCH-Link 调试接口（Interface 0, VID_1A86:PID_8010）安装驱动。请安装沁恒官方 WCH-Link 驱动（WCHLinkDrv），或使用 Zadig 选择「WCH-Link (Interface 0)」安装 WinUSB 驱动后再试。';
  }
  if (/DAP mode|8012|switch it back to RV mode/i.test(text)) {
    return '当前 WCH-Link 处于 ARM/DAP 模式（PID 8012）。请先点击「切换至 RV 模式」后再烧录 CH592。';
  }
  if (/multiple|probes attached; refusing to continue/i.test(text)) {
    return '检测到多个 WCH-Link 探针，请在下拉列表中明确选择一个探针后再执行烧录。';
  }
  if (/No WCH-Link|probe not found|cannot open|device not found/i.test(text)) {
    return '未找到可用的 WCH-Link 探针。请检查 USB 连接是否松动，并确认探针处于 RISC-V 模式（蓝灯熄灭）。';
  }
  if (/UnsupportedChip|doesn't support the choosen MCU/i.test(text)) {
    return '当前 WCH-Link 型号或固件版本不支持 CH59X，请使用 WCH-LinkE 并升级探针固件。';
  }
  if (/AttachChip|Failed to attach|Protocol|timeout|NotAttached|riscvchip|Chip not/i.test(text)) {
    return '无法连接 CH592 目标芯片。请排查：① 检查 J2 4P SWD 接线（3V3 / GND / SWDIO→PB14 / SWDCK→PB15）及目标板供电；② 全新 CH592 出厂默认关闭两线调试接口，需先按住 BOOT 接 USB 用 WCHISPTool 开启一次“两线仿真调试接口”；③ 可尝试将速率降至 medium 或 low。';
  }
  if (/Access is denied|being used by another process/i.test(text)) {
    return 'WCH-Link 正被其他程序（如 MounRiver Studio / WCH-LinkUtility / OpenOCD）占用，请关闭后重试。';
  }
  return '';
}

function inspectFirmwareFile(filePath) {
  const st = fs.statSync(filePath);
  const buf = fs.readFileSync(filePath);
  const sha256 = crypto.createHash('sha256').update(buf).digest('hex').slice(0, 16);
  return {
    path: filePath,
    name: path.basename(filePath),
    ext: path.extname(filePath).toLowerCase(),
    size: st.size,
    mtime: st.mtime.toISOString(),
    sha256
  };
}

function runWlinkCommand({ binPath, args, onLog, onProgress, onProcess }) {
  return new Promise((resolve) => {
    let combined = '';
    const cmdLine = `$ ${path.basename(binPath)} ${args.join(' ')}\n`;
    if (onLog) onLog(cmdLine);

    const proc = spawn(binPath, args, {
      cwd: path.dirname(binPath),
      shell: false,
      windowsHide: true,
      timeout: 120000,
      env: { ...process.env, NO_COLOR: '1' }
    });
    if (onProcess) onProcess(proc);

    const handleChunk = (buf) => {
      // Strip ANSI escape codes & normalize \r progress lines cleanly
      const clean = buf.toString('utf-8').replace(/\x1b\[[0-9;]*[A-Za-z]/g, '');
      combined += clean;
      if (onLog) onLog(clean);
      if (onProgress) {
        for (const line of clean.split(/\r?\n/)) {
          const p = classifyProgress(line);
          if (p) onProgress(p);
        }
      }
    };

    proc.stdout.on('data', handleChunk);
    proc.stderr.on('data', handleChunk);
    proc.on('error', (err) => {
      const msg = `[ERR] 启动 wlink 失败: ${err.message}\n`;
      combined += msg;
      if (onLog) onLog(msg);
      resolve({ ok: false, code: 1, output: combined, error: err.message });
    });
    proc.on('close', (code, signal) => {
      resolve({
        ok: code === 0,
        code: typeof code === 'number' ? code : 1,
        signal: signal || null,
        output: combined
      });
    });
  });
}

function parseIntelHexToBinary(hexText) {
  const chunks = [];
  let upperAddr = 0, eof = false;
  let minAddr = Infinity;
  let maxAddr = 0;

  const lines = String(hexText || '').split(/\r?\n/);
  for (let ln = 0; ln < lines.length; ln++) {
    const line = lines[ln].trim();
    if (!line) continue;
    if (eof || !/^:[0-9a-f]+$/i.test(line)) {
      throw new Error(`Intel HEX 第 ${ln + 1} 行格式错误`);
    }
    const byteCount = parseInt(line.slice(1, 3), 16);
    const addr16 = parseInt(line.slice(3, 7), 16);
    const recType = parseInt(line.slice(7, 9), 16);
    if (Number.isNaN(byteCount) || Number.isNaN(addr16) || Number.isNaN(recType)) {
      throw new Error(`Intel HEX 第 ${ln + 1} 行解析失败`);
    }
    const rawBytes = Buffer.from(line.slice(1, 9 + byteCount * 2 + 2), 'hex');
    if (rawBytes.length !== byteCount + 5 || line.length !== 11 + byteCount * 2) {
      throw new Error(`Intel HEX 第 ${ln + 1} 行长度不匹配`);
    }
    let sum = 0;
    for (let i = 0; i < rawBytes.length; i++) sum = (sum + rawBytes[i]) & 0xff;
    if (sum !== 0) {
      throw new Error(`Intel HEX 第 ${ln + 1} 行校验和错误`);
    }

    const payload = rawBytes.subarray(4, 4 + byteCount);
    if (recType && (addr16 || byteCount !== [null, 0, 2, 4, 2, 4][recType])) {
      throw new Error('HEX 记录类型或地址无效');
    }
    if (recType === 0x00) {
      if (byteCount === 0) continue;
      const absAddr = upperAddr + addr16;
      if (absAddr < minAddr) minAddr = absAddr;
      if (absAddr + byteCount > maxAddr) maxAddr = absAddr + byteCount;
      chunks.push({ addr: absAddr, data: payload });
    } else if (recType === 0x01) {
      eof = true;
    } else if (recType === 0x02) {
      upperAddr = payload.readUInt16BE(0) << 4;
    } else if (recType === 0x04) {
      upperAddr = (payload.readUInt16BE(0) << 16) >>> 0;
    }
  }

  if (!eof) throw new Error('HEX 缺少结束记录，文件可能不完整');
  return mergeImage(chunks, minAddr, maxAddr, 0xff);
}

function mergeImage(chunks, minAddr, maxAddr, fill) {
  if (!chunks.length || !Number.isFinite(minAddr) || maxAddr <= minAddr) {
    throw new Error('HEX 文件中未包含有效固件数据段');
  }
  const baseAddr = Math.floor(minAddr / 4) * 4;
  const totalLen = maxAddr - baseAddr;
  if (baseAddr + totalLen > 0x70000) {
    throw new Error(`固件地址超出 CH592 CodeFlash 448KB 范围 (0x${(baseAddr + totalLen).toString(16)})`);
  }
  const out = Buffer.alloc(totalLen, fill);
  let end = baseAddr;
  for (const c of chunks.sort((a,b) => a.addr - b.addr)) {
    if (c.addr < end) throw new Error('固件数据段重叠');
    end = c.addr + c.data.length;
    c.data.copy(out, c.addr - baseAddr);
  }
  return { startAddr: baseAddr, data: out };
}

function loadFirmwareImageAsBin(filePath, addressOpt) {
  const ext = path.extname(filePath).toLowerCase();
  if (ext === '.bin') {
    if (addressOpt && !/^0x[0-9a-f]{1,8}$/i.test(addressOpt)) throw new Error('BIN 地址无效');
    const startAddr = parseInt(String(addressOpt || '0x00000000'), 16) >>> 0;
    const data = fs.readFileSync(filePath);
    if (!data.length) throw new Error('BIN 固件文件为空');
    if (startAddr % 4 || startAddr + data.length > 0x70000) throw new Error('BIN 地址须按 4 字节对齐，且不能超出 CH592 CodeFlash 范围');
    return { startAddr, data };
  }
  if (ext === '.hex' || ext === '.ihex') {
    return parseIntelHexToBinary(fs.readFileSync(filePath, 'utf-8'));
  }
  if (ext === '.elf') {
    // Match objcopy -O binary: physical load addresses, zero-filled holes, no BSS.
    const b = fs.readFileSync(filePath);
    if (b.length < 52 || b.toString('hex', 0, 7) !== '7f454c46010101' ||
        b.readUInt16LE(16) !== 2 || b.readUInt16LE(18) !== 243 || b.readUInt16LE(42) !== 32) {
      throw new Error('需要 RISC-V ELF32 可执行固件');
    }
    const chunks = [];
    const start = b.readUInt32LE(28), count = b.readUInt16LE(44);
    if (start + count * 32 > b.length) throw new Error('ELF 程序头损坏');
    for (let i = 0; i < count; i++) {
      const h = start + i * 32, size = b.readUInt32LE(h + 16);
      if (b.readUInt32LE(h) !== 1 || !size) continue;
      const offset = b.readUInt32LE(h + 4), addr = b.readUInt32LE(h + 12);
      if (offset + size > b.length || size > b.readUInt32LE(h + 20)) throw new Error('ELF 数据段损坏');
      chunks.push({ addr, data: b.subarray(offset, offset + size) });
    }
    return mergeImage(chunks, Math.min(...chunks.map(c => c.addr)),
      Math.max(...chunks.map(c => c.addr + c.data.length)), 0);
  }
  throw new Error('请选择 BIN、HEX 或 ELF 固件');
}

function fnv1aWordsHex(buf) {
  let h = 0x811c9dc5;
  for (let i = 0; i < buf.length; i += 4) {
    const w = buf.readUInt32LE(i);
    h = (h ^ w) >>> 0;
    h = Math.imul(h, 0x01000193) >>> 0;
  }
  return `0x${h.toString(16).padStart(8, '0')}`;
}

function formatWordsTclBlocks(buf, baseAddr, blockBytes = 256) {
  const paddedLen = Math.ceil(buf.length / 4) * 4;
  let aligned = buf;
  if (paddedLen !== buf.length) {
    aligned = Buffer.alloc(paddedLen, 0xff);
    buf.copy(aligned, 0);
  }
  const lines = [];
  for (let off = 0; off < aligned.length; off += blockBytes) {
    const take = Math.min(blockBytes, aligned.length - off);
    const words = [];
    for (let k = 0; k < take; k += 4) {
      words.push(`0x${aligned.readUInt32LE(off + k).toString(16).padStart(8, '0')}`);
    }
    const addrHex = `0x${((baseAddr + off) >>> 0).toString(16).padStart(8, '0')}`;
    lines.push(`  safe_wmem ${addrHex} {${words.join(' ')}}`);
  }
  return lines;
}

function buildPreEraseOnlyTcl({ rfBytes, fwStartAddr, fwLength, probeIndex }) {
  const eraseStart = fwStartAddr & ~0xfff;
  const eraseEnd = Math.ceil((fwStartAddr + fwLength) / 4096) * 4096;
  const eraseBytes = Math.max(4096, eraseEnd - eraseStart);
  const eraseStartHex = `0x${(eraseStart >>> 0).toString(16).padStart(8, '0')}`;

  const tcl = [
    'chip_id CH59x'
  ];
  if (typeof probeIndex === 'number' && probeIndex >= 0) {
    tcl.push(`wlink_set_index ${probeIndex}`);
  }
  tcl.push(
    'adapter speed 400',
    'wch_riscv.cpu.0 configure -work-area-size 0',
    'init',
    'catch {wch_riscv.cpu.0 riscv set_mem_access abstract}',
    'catch {reset halt}',
    'catch {halt}',
    'foreach _ts {0 1 2 3} { catch {reg tselect $_ts; reg tdata1 0x0; reg tdata2 0x0} }',
    'proc dmi_recover {} {',
    '  catch {wch_riscv.cpu.0 riscv dmi_write 0x18 0x00000000}',
    '  catch {wch_riscv.cpu.0 riscv dmi_write 0x16 0x00000700}',
    '  sleep 3',
    '  catch {halt}',
    '}',
    'proc safe_wmem {addr words} {',
    '  for {set t 0} {$t < 15} {incr t} {',
    '    if {![catch {wch_riscv.cpu.0 write_memory $addr 32 $words}]} { return }',
    '    dmi_recover',
    '  }',
    '  error "wmem fail at $addr"',
    '}',
    'proc safe_rmem32 {addr} {',
    '  for {set t 0} {$t < 15} {incr t} {',
    '    if {![catch {set v [wch_riscv.cpu.0 read_memory $addr 32 1]}]} { return [lindex $v 0] }',
    '    dmi_recover',
    '  }',
    '  error "rmem fail at $addr"',
    '}',
    'proc checked_write {addr words} {',
    '  for {set n 0} {$n < 15} {incr n} {',
    '    safe_wmem $addr $words',
    '    dmi_recover',
    '    if {[catch {set got [wch_riscv.cpu.0 read_memory $addr 32 [llength $words]]}]} { dmi_recover; continue }',
    '    if {[llength $got] != [llength $words]} { continue }',
    '    set good 1; foreach x $words y $got { if {$x != $y} {set good 0; break} }',
    '    if {$good} { return }',
    '  }',
    '  error "checked_write fail at $addr"',
    '}',
    'proc load_rf {} {'
  );
  for (const ln of formatWordsTclBlocks(rfBytes, 0x20004000, 128)) {
    tcl.push(ln.replace('safe_wmem', 'checked_write'));
  }
  tcl.push(
    '}',
    'set erase_ok 0',
    'for {set lr 0} {$lr < 5} {incr lr} {',
    '  if {![catch {',
    '    dmi_recover',
    '    load_rf',
    '    catch {wch_riscv.cpu.0 riscv set_ebreakm on}',
    `    checked_write 0x20004f00 [list 1 ${eraseStartHex} ${eraseBytes} 0 0xffffffff 0]`,
    '    reg pc 0x20004000',
    '    resume',
    '    wait_halt 2500',
    '    set st [safe_rmem32 0x20004f10]',
    '    if {$st != 0} { error [format "erase st=0x%08x" $st] }',
    '    set erase_ok 1',
    '  } eerr]} { break }',
    '  catch {reset halt}; dmi_recover',
    '}',
    'if {!$erase_ok} { error "pre-erase failed after 5 attempts" }',
    'foreach _ts {0 1 2 3} { catch {reg tselect $_ts; reg tdata1 0x0; reg tdata2 0x0} }',
    'reset halt',
    'wait_halt 1500',
    'echo "C2_PRE_ERASE_BLANK_OK"'
  );
  return { tclText: tcl.join('\n') + '\n', eraseBytes };
}

function buildVerifyAndBootTcl({ fwStartAddr, fwBytes, noRun, probeIndex }) {
  const verifier = Buffer.from('7370043037550020130505f00c415041b7a61c81938656dc37070001130737199c41bd8eb386e6029105711675fa14c5029001a0', 'hex');
  const full = Buffer.alloc(Math.ceil(fwBytes.length / 4) * 4, 0xff);
  fwBytes.copy(full);
  const expected = fnv1aWordsHex(full);

  const tcl = ['chip_id CH59x'];
  if (typeof probeIndex === 'number' && probeIndex >= 0) {
    tcl.push(`wlink_set_index ${probeIndex}`);
  }
  tcl.push(
    'adapter speed 400',
    'wch_riscv.cpu.0 configure -work-area-size 0',
    'init',
    'catch {wch_riscv.cpu.0 riscv set_mem_access abstract}',
    'catch {halt}',
    'foreach _ts {0 1 2 3} { catch {reg tselect $_ts; reg tdata1 0x0; reg tdata2 0x0} }',
    'proc dmi_recover {} {',
    '  catch {wch_riscv.cpu.0 riscv dmi_write 0x18 0x00000000}',
    '  catch {wch_riscv.cpu.0 riscv dmi_write 0x16 0x00000700}',
    '  sleep 3',
    '  catch {halt}',
    '}',
    'proc safe_wmem {addr words} {',
    '  for {set t 0} {$t < 15} {incr t} {',
    '    if {![catch {wch_riscv.cpu.0 write_memory $addr 32 $words}]} { return }',
    '    dmi_recover',
    '  }',
    '  error "wmem fail at $addr"',
    '}',
    'proc safe_rmem32 {addr} {',
    '  for {set t 0} {$t < 15} {incr t} {',
    '    if {![catch {set v [wch_riscv.cpu.0 read_memory $addr 32 1]}]} { return [lindex $v 0] }',
    '    dmi_recover',
    '  }',
    '  error "rmem fail at $addr"',
    '}',
    'proc checked_write {addr words} {',
    '  for {set n 0} {$n < 15} {incr n} {',
    '    safe_wmem $addr $words',
    '    if {[catch {set got [wch_riscv.cpu.0 read_memory $addr 32 [llength $words]]}]} { dmi_recover; continue }',
    '    if {[llength $got] != [llength $words]} { continue }',
    '    set good 1; foreach x $words y $got { if {$x != $y} {set good 0; break} }',
    '    if {$good} { return }',
    '  }',
    '  error "checked_write fail at $addr"',
    '}'
  );
  for (const ln of formatWordsTclBlocks(verifier, 0x20003000)) {
    tcl.push(ln.replace('safe_wmem', 'checked_write'));
  }
  tcl.push(
    'catch {wch_riscv.cpu.0 riscv set_ebreakm on}',
    'set verified 0',
    'set actual 0x00000000',
    'for {set n 0} {$n < 4} {incr n} {',
    `  checked_write 0x20004f00 {${fwStartAddr} ${full.length} 0}`,
    '  if {[catch {resume 0x20003000; wait_halt 1500} verr]} {',
    '    echo "C2_VERIFY_RETRY $verr"',
    '    dmi_recover',
    '    wait_halt 1000',
    '    if {$n == 3} {error "Verifier execution failed: $verr"}',
    '    continue',
    '  }',
    '  set actual [safe_rmem32 0x20004f08]',
    `  if {$actual == ${expected}} { set verified 1; break }`,
    '}',
    `if {!$verified} { echo "C2_FAST_VERIFY_FAIL expected=${expected} actual=$actual"; error "Fast verify mismatch" }`,
    'foreach _ts {0 1 2 3} { catch {reg tselect $_ts; reg tdata1 0x0; reg tdata2 0x0} }'
  );
  if (!noRun) {
    tcl.push('wlink_reset_resume');
  }
  tcl.push('echo "C2_FAST_VERIFY_OK $actual"');
  return tcl.join('\n') + '\n';
}

const wait = ms => new Promise(resolve => setTimeout(resolve, ms));

async function runOcdStage({ tcl, marker, onProcess }) {
  const ocd = resolveOpenOcdRuntime();
  if (!ocd.found) throw new Error('缺少 OpenOCD 校验工具，已停止操作');
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'c2-ocd-'));
  const cfg = path.join(dir, 'stage.cfg');
  try {
    fs.writeFileSync(cfg, tcl, 'ascii');
    const driver = resolveWlinkDriverInf();
    const env = { ...process.env, C2_STAGE_CFG: cfg.replace(/\\/g, '/'),
      PATH: [ocd.dir, driver && path.dirname(driver), process.env.PATH].filter(Boolean).join(path.delimiter) };
    const args = ['-c', 'gdb_port disabled; tcl_port disabled; telnet_port disabled',
      '-f', ocd.cfgPath, '-c',
      'if {[catch {source $::env(C2_STAGE_CFG)} err]} { echo "C2_STAGE_ERROR $err"; shutdown error }',
      '-c', 'shutdown'];
    return await new Promise(resolve => {
      let output = '';
      const proc = spawn(ocd.exePath, args, { cwd: ocd.dir, windowsHide: true, env, timeout: 30000 });
      onProcess?.(proc);
      const collect = b => { output += b.toString('utf8'); };
      proc.stdout.on('data', collect);
      proc.stderr.on('data', collect);
      proc.on('error', err => { output += err.message; });
      proc.once('close', code => {
        const ok = code === 0 && output.includes(marker) && !/C2_STAGE_ERROR|C2_FAST_VERIFY_FAIL/.test(output);
        resolve({ ok, output, code: ok ? 0 : 1 });
      });
    });
  } finally {
    fs.rmSync(cfg, { force: true });
    fs.rmdirSync(dir);
  }
}

function resetScript(index, run) {
  return [
    'chip_id CH59x', 'wlink_set_index ' + index, 'adapter speed 400',
    'wch_riscv.cpu.0 configure -work-area-size 0', 'init',
    'reset halt', 'wait_halt 1500',
    'foreach _ts {0 1 2 3} { catch {reg tselect $_ts; reg tdata1 0x0; reg tdata2 0x0} }',
    run ? 'wlink_reset_resume' : 'wait_halt 1500',
    'echo "C2_CLEAN_RESET_OK"', ''
  ].join('\n');
}

async function runResetWithTriggerCleanup(job) {
  const { opts, probes, onProcess, onLog } = job;
  if ((opts.chip || 'CH59X') !== 'CH59X' || opts.mode !== 'run' || !resolveOpenOcdRuntime().found) {
    return runWlinkCommand(job);
  }
  const probe = selectProbe(probes, opts.device, opts.probeIdentity);
  const res = await runOcdStage({ tcl: resetScript(probe.index, true), marker: 'C2_CLEAN_RESET_OK', onProcess });
  onLog?.(res.ok ? '[复位运行] 已复位启动 CH592。\n' : res.output);
  return res;
}

async function runWholeFlash(job) {
  const { binPath, opts, probes, onProcess, onProgress, onLog, isCanceled } = job;
  let output = '', dir, filePath, attempts = 0;
  const log = msg => { output += msg; onLog?.(msg); };
  const fail = (error, canceled = false) => {
    log('[' + (canceled ? '取消' : '停止') + '] ' + error + '\n');
    return { ok: false, code: 1, error, canceled, output, attempts };
  };
  try {
    const probe = selectProbe(probes, opts.device, opts.probeIdentity);
    if (probe.mode !== 'RV') return fail('请先切换到 RV 模式');
    if (String(opts.chip || 'CH59X').toUpperCase() !== 'CH59X') return await runWlinkCommand(job);
    const { startAddr, data } = loadFirmwareImageAsBin(opts.filePath, opts.address);
    if (!resolveOpenOcdRuntime().found) return fail('未找到 OpenOCD，无法执行片上校验，未写入');
    // Use one immutable image for the entire job, including retries and verification.
    dir = fs.mkdtempSync(path.join(os.tmpdir(), 'c2-image-'));
    filePath = path.join(dir, 'image.bin');
    fs.writeFileSync(filePath, data);
    const sha = crypto.createHash('sha256').update(data).digest('hex');
    log(`[整包] 探针 #${probe.index} · ${data.length} B @ 0x${startAddr.toString(16)} · SHA-256 ${sha}\n`);
    const checkTarget = async () => {
      if (isCanceled?.()) throw new Error('用户取消');
      const res = await execQuick(binPath, ['list'], 5000);
      if (!res.ok) throw new Error('探针检测失败，已停止操作');
      const now = selectProbe(parseWlinkListOutput(res.stdout + '\n' + res.stderr), probe.selectorIndex, probe.identity);
      if (now.mode !== 'RV') throw new Error('探针已切换模式，已停止操作');
      if (isCanceled?.()) throw new Error('用户取消');
    };
    const stage = async (tcl, marker) => {
      await checkTarget();
      const result = await runOcdStage({ tcl, marker, onProcess });
      if (!result.ok) log(result.output + '\n');
      else output += result.output + '\n';
      if (isCanceled?.()) throw new Error('用户取消');
      return result;
    };
    const index = probe.index;
    const verify = buildVerifyAndBootTcl({ fwStartAddr: startAddr, fwBytes: data,
      noRun: opts.noRun === true, probeIndex: index });
    const first = ['high','medium','low'].includes(opts.speed) ? opts.speed : 'medium';
    const speeds = [first, first === 'high' ? 'medium' : 'low'];
    for (const speed of speeds) {
      attempts++;
      const label = `第 ${attempts}/2 次整包写入 · ${speed}`;
      log('[' + label + '] 低速复位并暂停芯片\n');
      onProgress?.({ stage: 'halt', pct: 12, label: label + ' · 复位暂停' });
      if (attempts === 1 && opts.erase === true) {
        const rf = resolveRamFlasherBin();
        if (!rf.found) return fail('缺少预擦除工具，未写入');
        const { tclText, eraseBytes } = buildPreEraseOnlyTcl({ rfBytes: fs.readFileSync(rf.binPath),
          fwStartAddr: startAddr, fwLength: data.length, probeIndex: index });
        log('[预擦除] 固件所在扇区 ' + eraseBytes + ' B\n');
        if (!(await stage(tclText, 'C2_PRE_ERASE_BLANK_OK')).ok) return fail('预擦除未完成，已停止写入');
      } else if (!(await stage(resetScript(index, false), 'C2_CLEAN_RESET_OK')).ok) {
        return fail('复位暂停失败，未继续写入');
      }
      await wait(120);
      await checkTarget();
      const args = buildWlinkArgs('flash', { ...opts, device: probe.selectorIndex, probes,
        speed, noRun: true, fullChipErase: false, filePath, address: '0x' + startAddr.toString(16) });
      const write = await runWlinkCommand({ binPath, args, onLog, onProgress, onProcess });
      output += write.output + '\n';
      if (isCanceled?.()) return fail('用户取消', true);
      if (write.ok) {
        await wait(80);
        onProgress?.({ stage: 'verify', pct: 93, label: '正在片上校验整个固件' });
        const v = await stage(verify, 'C2_FAST_VERIFY_OK');
        if (v.ok) {
          const sum = v.output.match(/C2_FAST_VERIFY_OK\s+(\S+)/)?.[1] || '';
          log(`[片上校验] 整包一致 ${sum}，${opts.noRun ? '保持暂停' : '已复位启动'}。\n`);
          return { ok: true, code: 0, output, verified: true, attempts, sha256: sha };
        }
        if (!v.output.includes('C2_FAST_VERIFY_FAIL')) return fail('片上校验或复位异常，未确认启动，不重复擦写');
        if (attempts === speeds.length) return fail('片上校验不一致，未自动启动');
        log('[校验不一致] 将重新复位并整包重写一次。\n');
      } else {
        const retryable = /fastprogram|41[, ]+01[, ]+01[, ]+05|0x55|Failed to write|protocol error|timeout/i.test(write.output);
        if (!retryable || attempts === speeds.length) return fail('整包写入未完成，未执行自动启动');
        log('[写入失败] 将重新复位并整包重试一次。\n');
      }
      await wait(180);
    }
  } catch (err) {
    return fail(err.message, !!isCanceled?.());
  } finally {
    if (filePath) fs.rmSync(filePath, { force: true });
    if (dir) fs.rmdirSync(dir);
  }
}

module.exports = {
  BUNDLED_WLINK,
  resolveWlinkBin,
  resolveWlinkDriverInf,
  resolveRamFlasherBin,
  resolveOpenOcdRuntime,
  parseWlinkListOutput,
  inspectWindowsWchLinkPnp,
  probeWchLinks,
  buildWlinkArgs,
  classifyProgress,
  diagnoseWlinkFailure,
  inspectFirmwareFile,
  loadFirmwareImageAsBin,
  runWlinkCommand,
  runResetWithTriggerCleanup,
  selectProbe,
  runWholeFlash
};
