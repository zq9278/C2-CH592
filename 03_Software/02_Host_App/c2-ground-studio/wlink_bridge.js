const path = require('path');
const fs = require('fs');
const os = require('os');
const crypto = require('crypto');
const { spawn, execFile } = require('child_process');

const ALLOWED_CHIPS = new Set([
  'CH59X', 'CH582', 'CH585', 'CH57X', 'CH570', 'CH586',
  'CH32V003', 'CH32V103', 'CH32V20X', 'CH32V30X', 'CH32X035', 'CH32L103'
]);
const ALLOWED_SPEEDS = new Set(['high', 'medium', 'low']);
const ALLOWED_ERASE_METHODS = new Set(['default', 'power-off', 'pin-rst']);
const ALLOWED_RESET_MODES = new Set(['run', 'quit', 'halt', 'dm']);
const ALLOWED_POWER_CMDS = new Set(['enable3v3', 'disable3v3', 'enable5v', 'disable5v']);
const ALLOWED_FW_EXTS = new Set(['.hex', '.bin', '.elf', '.ihex']);

const REPO_ROOT = path.resolve(__dirname, '..', '..', '..');
const WLINK_EXE_NAME = process.platform === 'win32' ? 'wlink.exe' : 'wlink';
const REPO_WLINK = path.join(REPO_ROOT, '05_Tools', 'wlink', WLINK_EXE_NAME);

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

    const selectorSerial = (vid && pid && serial) ? `${vid}:${pid}:${serial}` : String(index);
    probes.push({
      index,
      vid,
      pid,
      serial,
      mode,
      backend,
      selectorIndex: String(index),
      selectorSerial,
      label: `WCH-Link #${index} (${mode}${serial ? ` · ${serial}` : ''})`,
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

function resolveDeviceFlag(device, probes, pnp) {
  const dev = String(device || '').trim();
  if (!dev || dev === 'auto') return [];

  // Guard against passing VID:PID:SERIAL when native WCHLinkDrv is active
  if (pnp && pnp.driverStatus === 'ok_wch_native' && dev.includes(':')) {
    const match = (probes || []).find(p => p.selectorSerial === dev || p.serial === dev);
    if (match) return ['-d', match.selectorIndex];
    return ['-d', '0'];
  }
  return ['-d', dev];
}

function buildWlinkArgs(action, opts = {}) {
  const chip = ALLOWED_CHIPS.has(String(opts.chip || '').toUpperCase())
    ? String(opts.chip).toUpperCase()
    : 'CH59X';
  const speed = ALLOWED_SPEEDS.has(String(opts.speed || '').toLowerCase())
    ? String(opts.speed).toLowerCase()
    : 'high';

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
      if (opts.erase !== false) args.push('--erase');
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
      return [...devArgs, ...chipArgs, 'reset', mode];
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

module.exports = {
  BUNDLED_WLINK,
  resolveWlinkBin,
  resolveWlinkDriverInf,
  parseWlinkListOutput,
  inspectWindowsWchLinkPnp,
  probeWchLinks,
  buildWlinkArgs,
  classifyProgress,
  diagnoseWlinkFailure,
  inspectFirmwareFile,
  runWlinkCommand
};
