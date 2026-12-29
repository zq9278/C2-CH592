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
  const chunk = text.match(/Chunk (\d+) \((0x[\da-f]+)\) failed after \d+ attempts([^\r\n]*)/i);
  if (chunk) {
    const reason = chunk[3].trim();
    const stage = /status=0xee03/i.test(reason) ? 'RAM 数据校验失败'
      : /status=0xee04/i.test(reason) ? 'Flash 写入失败'
      : /status=0xee05/i.test(reason) ? 'Flash 回读校验失败'
      : '分块烧录失败';
    return `第 ${chunk[1]} 块（${chunk[2]}）${stage}。固件不完整，请勿运行。${reason || '请查看分块重试日志。'}`;
  }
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

function parseIntelHexToBinary(hexText) {
  const chunks = [];
  let upperAddr = 0;
  let minAddr = Infinity;
  let maxAddr = 0;

  const lines = String(hexText || '').split(/\r?\n/);
  for (let ln = 0; ln < lines.length; ln++) {
    const line = lines[ln].trim();
    if (!line) continue;
    if (!line.startsWith(':')) {
      throw new Error(`Intel HEX 第 ${ln + 1} 行格式错误`);
    }
    const byteCount = parseInt(line.slice(1, 3), 16);
    const addr16 = parseInt(line.slice(3, 7), 16);
    const recType = parseInt(line.slice(7, 9), 16);
    if (Number.isNaN(byteCount) || Number.isNaN(addr16) || Number.isNaN(recType)) {
      throw new Error(`Intel HEX 第 ${ln + 1} 行解析失败`);
    }
    const rawBytes = Buffer.from(line.slice(1, 9 + byteCount * 2 + 2), 'hex');
    if (rawBytes.length !== byteCount + 5) {
      throw new Error(`Intel HEX 第 ${ln + 1} 行长度不匹配`);
    }
    let sum = 0;
    for (let i = 0; i < rawBytes.length; i++) sum = (sum + rawBytes[i]) & 0xff;
    if (sum !== 0) {
      throw new Error(`Intel HEX 第 ${ln + 1} 行校验和错误`);
    }

    const payload = rawBytes.subarray(4, 4 + byteCount);
    if (recType === 0x00) {
      if (byteCount === 0) continue;
      const absAddr = upperAddr + addr16;
      if (absAddr < minAddr) minAddr = absAddr;
      if (absAddr + byteCount > maxAddr) maxAddr = absAddr + byteCount;
      chunks.push({ addr: absAddr, data: payload });
    } else if (recType === 0x01) {
      break;
    } else if (recType === 0x02) {
      upperAddr = payload.readUInt16BE(0) << 4;
    } else if (recType === 0x04) {
      upperAddr = (payload.readUInt16BE(0) << 16) >>> 0;
    }
  }

  if (!chunks.length || !Number.isFinite(minAddr) || maxAddr <= minAddr) {
    throw new Error('HEX 文件中未包含有效固件数据段');
  }
  const baseAddr = minAddr & ~0x3;
  const totalLen = maxAddr - baseAddr;
  if (baseAddr + totalLen > 0x70000) {
    throw new Error(`固件地址超出 CH592 CodeFlash 448KB 范围 (0x${(baseAddr + totalLen).toString(16)})`);
  }
  const out = Buffer.alloc(totalLen, 0xff);
  for (const c of chunks) {
    c.data.copy(out, c.addr - baseAddr);
  }
  return { startAddr: baseAddr, data: out };
}

function loadFirmwareImageAsBin(filePath, addressOpt) {
  const ext = path.extname(filePath).toLowerCase();
  if (ext === '.bin') {
    const startAddr = parseInt(String(addressOpt || '0x00000000'), 16) >>> 0;
    const data = fs.readFileSync(filePath);
    if (!data.length) throw new Error('BIN 固件文件为空');
    if (startAddr % 4 || startAddr + data.length > 0x70000) throw new Error('BIN 地址须按 4 字节对齐，且不能超出 CH592 CodeFlash 范围');
    return { startAddr, data };
  }
  if (ext === '.hex' || ext === '.ihex') {
    return parseIntelHexToBinary(fs.readFileSync(filePath, 'utf-8'));
  }
  throw new Error(`安全分块回退模式暂不支持 "${ext}" 格式，请使用 .hex 或 .bin`);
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

function buildSafeRamFlasherTcl({ rfBytes, fwStartAddr, fwBytes, noRun, probeIndex, targetSpeedKhz = 4000 }) {
  // WCH-LinkE (wlinke.c) only recognizes 6000, 4000, and 400 kHz for CH59x (passing 2000 leaves wch-riscv.cfg's 6000 active!).
  const initFastKhz = targetSpeedKhz <= 400 ? 400 : (targetSpeedKhz >= 6000 ? 6000 : 4000);
  const tcl = [];
  tcl.push('chip_id CH59x');
  if (typeof probeIndex === 'number' && probeIndex >= 0) {
    tcl.push(`wlink_set_index ${probeIndex}`);
  }
  tcl.push('set base_speed 400');
  tcl.push('set cur_speed 400');
  tcl.push('set total_retries 0');
  tcl.push('set total_repairs 0');
  tcl.push('set chunk_retries 0');
  tcl.push('set link_recovers 0');
  tcl.push('adapter speed 400');
  tcl.push('wch_riscv.cpu.0 configure -work-area-size 0');
  tcl.push('init');
  // QingKe V4C (CH592) does not expose s0 (gdb_regno 8) for progbuf; disabling progbuf
  // skips a doomed DMI round-trip on every memory call and roughly doubles SWD throughput.
  tcl.push('catch {wch_riscv.cpu.0 riscv set_mem_access abstract}');
  tcl.push('catch {reset halt}');
  tcl.push('catch {halt}');
  tcl.push('foreach _ts {0 1 2 3} { catch {reg tselect $_ts; reg tdata1 0x0; reg tdata2 0x0} }');
  tcl.push('proc dmi_clear {} {');
  tcl.push('  catch {wch_riscv.cpu.0 riscv dmi_write 0x18 0x00000000}');
  tcl.push('  catch {wch_riscv.cpu.0 riscv dmi_write 0x16 0x00000700}');
  tcl.push('  sleep 2');
  tcl.push('  catch {halt}');
  tcl.push('}');
  tcl.push('proc set_wlink_speed {khz} {');
  tcl.push('  global cur_speed');
  tcl.push('  if {$cur_speed != $khz} {');
  tcl.push('    if {![catch {adapter speed $khz}]} { set cur_speed $khz }');
  tcl.push('  }');
  tcl.push('}');
  tcl.push('proc safe_wmem {addr words} {');
  tcl.push('  global total_retries total_repairs');
  tcl.push('  for {set t 0} {$t < 6} {incr t} {');
  tcl.push('    if {![catch {wch_riscv.cpu.0 write_memory $addr 32 $words} err]} { return }');
  tcl.push('    incr total_retries');
  tcl.push('    incr total_repairs');
  tcl.push('    dmi_clear');
  tcl.push('  }');
  tcl.push('  error "safe_wmem failed at $addr: $err"');
  tcl.push('}');
  tcl.push('proc safe_rmem32 {addr} {');
  tcl.push('  global total_retries');
  tcl.push('  for {set t 0} {$t < 6} {incr t} {');
  tcl.push('    if {![catch {set v [wch_riscv.cpu.0 read_memory $addr 32 1]} err] && [llength $v] == 1} { return [lindex $v 0] }');
  tcl.push('    incr total_retries');
  tcl.push('    dmi_clear');
  tcl.push('  }');
  tcl.push('  error "safe_rmem32 failed at $addr: $err"');
  tcl.push('}');
  tcl.push(`proc checked_write {addr words} {
    for {set n 0} {$n < 6} {incr n} {
      safe_wmem $addr $words
      if {[catch {set got [wch_riscv.cpu.0 read_memory $addr 32 [llength $words]]}]} { dmi_clear; continue }
      if {[llength $got] != [llength $words]} { dmi_clear; continue }
      set good 1
      foreach x $words y $got {
        if {[expr {$x != $y}]} { set good 0; break }
      }
      if {$good} { return }
    }
    error "RAM readback failed at $addr"
  }`);
  // Write 256-byte (64-word) sub-slices via abstract memory access (ZERO readback overhead;
  // DMI AC_ACCESS_MEMORY catches wire NACKs per 256B slice, and on-chip FNV-1a verifies the whole chunk).
  tcl.push(`proc write_sram_chunk {addr words} {
    set n [llength $words]
    for {set i 0} {$i < $n} {incr i 64} {
      set e [expr {($i + 63 < $n) ? ($i + 63) : ($n - 1)}]
      safe_wmem [expr {$addr + $i * 4}] [lrange $words $i $e]
    }
  }`);
  const rfEntryWordHex = `0x${rfBytes.readUInt32LE(0).toString(16).padStart(8, '0')}`;
  tcl.push('proc run_flasher_status {cmd flash_addr byte_len expected_hash timeout_ms} {');
  tcl.push(`  if {[expr {[safe_rmem32 0x20004000] != ${rfEntryWordHex}}]} { load_ram_flasher }`);
  tcl.push('  catch {wch_riscv.cpu.0 riscv set_ebreakm on}');
  tcl.push('  checked_write 0x20004f00 [list $cmd $flash_addr $byte_len $expected_hash 0xffffffff 0x00000000]');
  tcl.push('  if {[catch {reg pc 0x20004000; resume; wait_halt $timeout_ms} rerr]} {');
  tcl.push('    dmi_clear');
  tcl.push('    error "run_flasher wait_halt failed: $rerr"');
  tcl.push('  }');
  tcl.push('  return [safe_rmem32 0x20004f10]');
  tcl.push('}');
  tcl.push('proc run_flasher {cmd flash_addr byte_len expected_hash timeout_ms} {');
  tcl.push('  set st [run_flasher_status $cmd $flash_addr $byte_len $expected_hash $timeout_ms]');
  tcl.push('  if {[expr {$st != 0}]} {');
  tcl.push('    set chash [safe_rmem32 0x20004f14]');
  tcl.push('    error [format "ram_flasher cmd=%d addr=0x%08x failed: status=0x%08x computed=0x%08x" $cmd $flash_addr $st $chash]');
  tcl.push('  }');
  tcl.push('}');

  tcl.push('echo "C2_STAGE LOADING_RAM_FLASHER"');
  tcl.push('proc load_ram_flasher {} {');
  for (const ln of formatWordsTclBlocks(rfBytes, 0x20004000, 128)) tcl.push(ln.replace('safe_wmem', 'checked_write'));
  tcl.push('}');
  tcl.push('proc recover_sdi_link {} {');
  tcl.push('  global base_speed link_recovers total_retries');
  tcl.push('  incr link_recovers');
  tcl.push('  if {$link_recovers >= 4 && $base_speed > 400} {');
  tcl.push('    set base_speed 400');
  tcl.push('    echo "C2_SPEED_DOWN 400 $total_retries"');
  tcl.push('  }');
  tcl.push('  set_wlink_speed 400');
  tcl.push('  catch {reset halt}');
  tcl.push('  dmi_clear');
  tcl.push('  load_ram_flasher');
  tcl.push('  catch {run_flasher 0 0 0 0 1500}');
  tcl.push('}');
  tcl.push(`proc flash_one_chunk {idx flash_addr byte_len expected_hash words} {
    global cur_speed base_speed chunk_retries total_repairs
    for {set r 0} {$r < 8} {incr r} {
      if {![catch {
        write_sram_chunk 0x20000000 $words
        set st [run_flasher_status 2 $flash_addr $byte_len $expected_hash 5000]
        for {set sp 0} {$sp < 3 && [expr {$st == 0xee030000}]} {incr sp} {
          incr chunk_retries
          write_sram_chunk 0x20000000 $words
          set st [run_flasher_status 2 $flash_addr $byte_len $expected_hash 5000]
        }
        if {[expr {$st != 0}]} {
          set chash [safe_rmem32 0x20004f14]
          error [format "ram_flasher status=0x%08x computed=0x%08x" $st $chash]
        }
      } cerr]} {
        if {$cur_speed < $base_speed} { set_wlink_speed $base_speed }
        return
      }
      incr chunk_retries
      dmi_clear
      if {$r >= 3} {
        catch {recover_sdi_link}
      }
    }
    error "Chunk $idx ($flash_addr) failed after 8 attempts - $cerr"
  }`);

  const eraseStart = fwStartAddr & ~0xfff;
  const eraseEnd = Math.ceil((fwStartAddr + fwBytes.length) / 4096) * 4096;
  const eraseBytes = Math.max(4096, eraseEnd - eraseStart);
  const eraseStartHex = `0x${(eraseStart >>> 0).toString(16).padStart(8, '0')}`;

  tcl.push('set erase_ok 0');
  tcl.push('for {set lr 0} {$lr < 4} {incr lr} {');
  tcl.push('  load_ram_flasher');
  tcl.push(`  if {![catch {run_flasher 1 ${eraseStartHex} ${eraseBytes} 0 12000} eerr]} { set erase_ok 1; break }`);
  tcl.push('  echo "C2_ERASE_RETRY $lr : $eerr"');
  tcl.push('  dmi_clear');
  tcl.push('}');
  tcl.push('if {!$erase_ok} { error "Erase failed after 4 retries" }');
  tcl.push('echo "C2_STAGE ERASE_OK"');

  // CMD=1 switched Fsys to clean 16.0 MHz HSE with BLE/TMR DMA gated off -> safe to run 4000 kHz SWD!
  if (initFastKhz > 400) {
    tcl.push(`set base_speed ${initFastKhz}`);
    tcl.push(`set_wlink_speed ${initFastKhz}`);
    tcl.push('echo "C2_SPEED_UP $cur_speed"');
  }

  // 1024-byte (1KB) chunks via 256B abstract slices minimize retry cost while keeping speed high
  const chunkSz = 1024;
  const numChunks = Math.ceil(fwBytes.length / chunkSz);
  const order = [];
  for (let i = 1; i < numChunks; i++) order.push(i);
  if (numChunks > 0) order.push(0);

  let stepNum = 0;
  for (const idx of order) {
    stepNum++;
    const off = idx * chunkSz;
    const len = Math.min(chunkSz, fwBytes.length - off);
    const padLen = Math.ceil(len / 4) * 4;
    const slice = Buffer.alloc(padLen, 0xff);
    fwBytes.copy(slice, 0, off, off + len);
    const hashHex = fnv1aWordsHex(slice);
    const addrHex = `0x${((fwStartAddr + off) >>> 0).toString(16).padStart(8, '0')}`;

    const chunkWords = [];
    for (let w = 0; w < padLen; w += 4) chunkWords.push(`0x${slice.readUInt32LE(w).toString(16).padStart(8, '0')}`);
    tcl.push(`flash_one_chunk ${idx} ${addrHex} ${padLen} ${hashHex} {${chunkWords.join(' ')}}`);
    tcl.push(`echo "C2_PROGRESS ${stepNum} ${numChunks}"`);
  }

  // RV32IMAC code from scripts/verify_flash.S. Read Flash locally to avoid
  // relying on a long, potentially corrupted debug-port upload.
  const verifier = Buffer.from('7370043037550020130505f00c415041b7a61c81938656dc37070001130737199c41bd8eb386e6029105711675fa14c5029001a0', 'hex');
  const full = Buffer.alloc(Math.ceil(fwBytes.length / 4) * 4, 0xff);
  fwBytes.copy(full);
  const expected = fnv1aWordsHex(full);
  for (const ln of formatWordsTclBlocks(verifier, 0x20003000)) tcl.push(ln.replace('safe_wmem', 'checked_write'));
  tcl.push(`set verified 0
    for {set n 0} {$n < 4} {incr n} {
      checked_write 0x20004f00 {${fwStartAddr} ${full.length} 0}
      if {[catch {resume 0x20003000; wait_halt 1500} verr]} {
        echo "C2_VERIFY_RETRY $verr"
        dmi_clear
        catch {wait_halt 1000}
        continue
      }
      set actual [safe_rmem32 0x20004f08]
      if {[expr {$actual == ${expected}}]} {set verified 1; break}
    }
    if {!$verified} {error "Flash verify failed expected=${expected} actual=$actual"}
    echo "C2_VERIFY $actual"
    echo "C2_REPAIRS $total_repairs $chunk_retries"`);
  tcl.push('foreach _ts {0 1 2 3} { catch {reg tselect $_ts; reg tdata1 0x0; reg tdata2 0x0} }');
  if (!noRun) {
    tcl.push('echo "C2_STAGE RESET_AND_RUN"');
    tcl.push('wlink_reset_resume');
  }
  tcl.push('echo "C2_STAGE ALL_DONE_SUCCESS"');
  // The outer OpenOCD command shuts down after source returns.
  return { tclText: tcl.join('\n') + '\n', numChunks, eraseBytes, initFastKhz };
}

function runSafeChunkFlashViaOpenOcd({ opts, probes, onLog, onProgress, onProcess }) {
  return new Promise((resolve) => {
    const ocd = resolveOpenOcdRuntime();
    const rf = resolveRamFlasherBin();
    if (!ocd.found) {
      resolve({ ok: false, code: 1, output: `[ERR] 未找到 OpenOCD 回退运行时: ${ocd.exePath}\n`, error: '缺少 OpenOCD 运行时' });
      return;
    }
    if (!rf.found) {
      resolve({ ok: false, code: 1, output: `[ERR] 未找到片上 RAM 烧录器: ${rf.binPath}\n`, error: '缺少 ch592_ram_flasher.bin' });
      return;
    }

    let fwImg;
    try {
      fwImg = loadFirmwareImageAsBin(opts.filePath, opts.address);
    } catch (err) {
      const msg = `[ERR] 固件解析失败: ${err.message}\n`;
      if (onLog) onLog(msg);
      resolve({ ok: false, code: 1, output: msg, error: err.message });
      return;
    }

    let probeIndex = -1;
    const dev = String(opts.device || '').trim();
    if (/^\d+$/.test(dev)) {
      probeIndex = parseInt(dev, 10);
    } else if (dev && dev !== 'auto') {
      const match = (probes || []).find(p => p.selectorSerial === dev || p.serial === dev);
      if (match) probeIndex = match.index;
    }

    const reqSpeed = String(opts.speed || 'medium').toLowerCase();
    const targetSpeedKhz = Number(opts.targetSpeedKhz) > 0
      ? Number(opts.targetSpeedKhz)
      : (reqSpeed === 'low' ? 400 : (reqSpeed === 'high' ? 6000 : 4000));
    const rfBytes = fs.readFileSync(rf.binPath);
    const { tclText, numChunks, eraseBytes, initFastKhz } = buildSafeRamFlasherTcl({
      rfBytes,
      fwStartAddr: fwImg.startAddr,
      fwBytes: fwImg.data,
      noRun: opts.noRun === true,
      probeIndex,
      targetSpeedKhz
    });

    const tmpCfg = path.join(os.tmpdir(), `c2_ch592_safe_flash_${process.pid}_${Date.now()}.cfg`);
    fs.writeFileSync(tmpCfg, tclText, 'ascii');
    const tmpCfgFwd = tmpCfg.replace(/\\/g, '/');

    const driverDir = resolveWlinkDriverInf() ? path.dirname(resolveWlinkDriverInf()) : '';
    const childPath = [ocd.dir, driverDir, process.env.PATH || ''].filter(Boolean).join(path.delimiter);
    // Disable GDB/Telnet/Tcl ports so flash worker never conflicts with active debug sessions on :3333
    // and always shuts down cleanly even if a script error occurs.
    const ocdArgs = [
      '-c', 'gdb_port disabled; tcl_port disabled; telnet_port disabled',
      '-f', ocd.cfgPath,
      '-c', `if {[catch {source ${tmpCfgFwd}} serr]} { echo "Error: $serr"; shutdown error }`,
      '-c', 'shutdown'
    ];

    let combined = '';
    let allDone = false;
    const speedDesc = initFastKhz > 400 ? `${initFastKhz}kHz->400kHz 自适应` : '400kHz';
    const banner =
      `\n[分块烧录] OpenOCD (${speedDesc}) + 片上 FNV-1a / libISP592 双校验 (${fwImg.data.length} B, ${numChunks} 块, 擦除 ${eraseBytes} B)\n` +
      `$ ${path.basename(ocd.exePath)} -f wch-riscv.cfg -c "source ${path.basename(tmpCfg)}"\n`;
    combined += banner;
    if (onLog) onLog(banner);
    if (onProgress) {
      onProgress({ stage: 'fallback_init', pct: 18, label: `正在加载片上 RAM 烧录器 (${speedDesc})...` });
    }

    const proc = spawn(ocd.exePath, ocdArgs, {
      cwd: ocd.dir,
      shell: false,
      windowsHide: true,
      env: { ...process.env, PATH: childPath }
    });
    if (onProcess) onProcess(proc);

    let lineBuf = '';
    const handleData = (buf) => {
      const text = buf.toString('utf-8').replace(/\x1b\[[0-9;]*[A-Za-z]/g, '');
      combined += text;
      lineBuf += text;
      const parts = lineBuf.split(/\r?\n/);
      lineBuf = parts.pop() || '';

      for (const line of parts) {
        const s = line.trim();
        if (!s) continue;
        if (s.startsWith('C2_PROGRESS ')) {
          const m = s.match(/^C2_PROGRESS\s+(\d+)\s+(\d+)/);
          if (m) {
            const cur = parseInt(m[1], 10);
            const tot = Math.max(1, parseInt(m[2], 10));
            const ratio = cur / tot;
            const pct = Math.round(28 + ratio * 66);
            if (onProgress) {
              onProgress({
                stage: 'flash_safe',
                pct,
                label: `安全分块烧录与片上双校验 ${cur}/${tot} (${Math.round(ratio * 100)}%)...`
              });
            }
            if (cur === 1 || cur % 16 === 0 || cur === tot) {
              if (onLog) onLog(`[校验写入] ${cur}/${tot} KB (${Math.round(ratio * 100)}%) 已通过 FNV-1a + Flash 回读校验\n`);
            }
          }
          continue;
        }
        if (s === 'C2_STAGE LOADING_RAM_FLASHER') {
          if (onLog) onLog('[阶段 1/3] 正在向 CH592 SRAM 0x20004000 注入 libISP592 烧录内核...\n');
          if (onProgress) onProgress({ stage: 'ram_loader', pct: 22, label: '正在加载片上烧录内核...' });
          continue;
        }
        if (s === 'C2_STAGE ERASE_OK') {
          if (onLog) onLog(`[阶段 2/3] CodeFlash 解锁与 ${eraseBytes} B 扇区擦除完成，开始分块写入...\n`);
          if (onProgress) onProgress({ stage: 'erase_done', pct: 28, label: 'Flash 解锁与擦除完成，正在分块写入...' });
          continue;
        }
        if (s === 'C2_STAGE RESET_AND_RUN') {
          if (onLog) onLog('[阶段 3/3] 全片双校验通过，正在复位并运行新固件...\n');
          if (onProgress) onProgress({ stage: 'reset', pct: 97, label: '全片双校验通过，正在复位启动...' });
          continue;
        }
        if (s === 'C2_STAGE ALL_DONE_SUCCESS') {
          allDone = true;
          continue;
        }
        if (s.startsWith('C2_SPEED_UP ')) {
          const khz = s.split(/\s+/)[1] || '4000';
          if (onLog) onLog(`[高速通道] 已提速至 ${khz} kHz 进行分块传输...\n`);
          continue;
        }
        if (s.startsWith('C2_SPEED_DOWN ')) {
          const partsSpd = s.split(/\s+/);
          const khz = partsSpd[1] || '400';
          if (onLog) onLog(`[自适应降速] 多次重试，切换至 ${khz} kHz\n`);
          continue;
        }
        if (s.startsWith('C2_RETRY ')) {
          if (onLog) onLog(`[整块重传] ${s.slice(9)}\n`);
          continue;
        }
        if (s.startsWith('C2_REPAIRS ')) {
          const m = s.match(/^C2_REPAIRS\s+(\d+)\s+(\d+)/);
          if (m && onLog) {
            const rep = parseInt(m[1], 10);
            const cret = parseInt(m[2], 10);
            if (rep > 0 || cret > 0) {
              onLog(`[传输自愈] 已静默重传 ${rep} 个 256B 子帧 / ${cret} 个数据块，全片校验 100% 一致\n`);
            }
          }
          continue;
        }
        // Forward key OpenOCD info/errors without noisy internal warnings during safe_wmem retries
        if (/^(C2_VERIFY|Info : WCH-Link|Info : clock speed|Error: ram_flasher|Error: Chunk|Error: RAM|Error: Flash|Error: Erase failed)/i.test(s)) {
          if (onLog) onLog(`${s}\n`);
        }
      }
    };

    proc.stdout.on('data', handleData);
    proc.stderr.on('data', handleData);
    proc.on('error', (err) => {
      try { fs.rmSync(tmpCfg, { force: true }); } catch {}
      const msg = `[ERR] 启动 OpenOCD 失败: ${err.message}\n`;
      combined += msg;
      if (onLog) onLog(msg);
      resolve({ ok: false, code: 1, output: combined, error: err.message });
    });
    proc.on('close', (code, signal) => {
      try { fs.rmSync(tmpCfg, { force: true }); } catch {}
      const ok = code === 0 && allDone;
      if (ok && onLog) onLog('[完成] 烧录与整段 Flash 校验通过。\n');
      resolve({
        ok,
        code: ok ? 0 : (typeof code === 'number' && code !== 0 ? code : 1),
        signal: signal || null,
        output: combined,
        usedSafeFallback: true
      });
    });
  });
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
    // Crucial: reset & resume onto the now-blank Flash so dcsr/clocks return to pristine blank-chip state for wlink!
    'wlink_reset_resume',
    'echo "C2_PRE_ERASE_BLANK_OK"'
  );
  return { tclText: tcl.join('\n') + '\n', eraseBytes };
}

function runFastPreEraseViaOpenOcd({ opts, probes, fwImg, onLog, onProgress, onProcess }) {
  return new Promise((resolve) => {
    const ocd = resolveOpenOcdRuntime();
    const rf = resolveRamFlasherBin();
    if (!ocd.found || !rf.found) {
      resolve({ ok: false, output: '' });
      return;
    }

    let probeIndex = -1;
    const dev = String(opts.device || '').trim();
    if (/^\d+$/.test(dev)) {
      probeIndex = parseInt(dev, 10);
    } else if (dev && dev !== 'auto') {
      const match = (probes || []).find(p => p.selectorSerial === dev || p.serial === dev);
      if (match) probeIndex = match.index;
    }

    const rfBytes = fs.readFileSync(rf.binPath);
    const { tclText, eraseBytes } = buildPreEraseOnlyTcl({
      rfBytes,
      fwStartAddr: fwImg.startAddr,
      fwLength: fwImg.data.length,
      probeIndex
    });

    const tmpCfg = path.join(os.tmpdir(), `c2_ch592_pre_erase_${process.pid}_${Date.now()}.cfg`);
    fs.writeFileSync(tmpCfg, tclText, 'ascii');
    const tmpCfgFwd = tmpCfg.replace(/\\/g, '/');
    const driverDir = resolveWlinkDriverInf() ? path.dirname(resolveWlinkDriverInf()) : '';
    const childPath = [ocd.dir, driverDir, process.env.PATH || ''].filter(Boolean).join(path.delimiter);
    const ocdArgs = [
      '-c', 'gdb_port disabled; tcl_port disabled; telnet_port disabled',
      '-f', ocd.cfgPath,
      '-c', `if {[catch {source ${tmpCfgFwd}} serr]} { echo "Error: $serr"; shutdown error }`,
      '-c', 'shutdown'
    ];

    if (onProgress) {
      onProgress({ stage: 'pre_erase', pct: 22, label: `正在执行 CH592 4KB 对齐高速预擦除 (${eraseBytes} B)...` });
    }
    if (onLog) {
      onLog(`[高速预擦除] 正在通过 libISP592 解锁并按 4KB 扇区对齐擦除 (${eraseBytes} B)...\n`);
    }

    let out = '';
    const proc = spawn(ocd.exePath, ocdArgs, {
      cwd: ocd.dir,
      shell: false,
      windowsHide: true,
      env: { ...process.env, PATH: childPath }
    });
    if (onProcess) onProcess(proc);
    proc.stdout.on('data', b => { out += b.toString('utf-8'); });
    proc.stderr.on('data', b => { out += b.toString('utf-8'); });
    proc.on('error', () => {
      try { fs.rmSync(tmpCfg, { force: true }); } catch {}
      resolve({ ok: false, output: out });
    });
    proc.on('close', (code) => {
      try { fs.rmSync(tmpCfg, { force: true }); } catch {}
      const ok = code === 0 && out.includes('C2_PRE_ERASE_BLANK_OK');
      if (ok && onLog) onLog('[高速预擦除] 扇区擦除与状态机复位完成，启动 6MHz/4MHz 原生快烧...\n');
      resolve({ ok, output: out });
    });
  });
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

function runVerifyAndBootViaOpenOcd({ opts, probes, fwImg, onLog, onProgress, onProcess }) {
  return new Promise((resolve) => {
    const ocd = resolveOpenOcdRuntime();
    if (!ocd.found) {
      resolve({ ok: true, skipped: true, output: '' });
      return;
    }

    let probeIndex = -1;
    const dev = String(opts?.device || '').trim();
    if (/^\d+$/.test(dev)) {
      probeIndex = parseInt(dev, 10);
    } else if (dev && dev !== 'auto') {
      const match = (probes || []).find(p => p.selectorSerial === dev || p.serial === dev);
      if (match) probeIndex = match.index;
    }

    const tclText = buildVerifyAndBootTcl({
      fwStartAddr: fwImg.startAddr,
      fwBytes: fwImg.data,
      noRun: opts?.noRun === true,
      probeIndex
    });

    const tmpCfg = path.join(os.tmpdir(), `c2_ch592_verify_${process.pid}_${Date.now()}.cfg`);
    fs.writeFileSync(tmpCfg, tclText, 'ascii');
    const tmpCfgFwd = tmpCfg.replace(/\\/g, '/');
    const driverDir = resolveWlinkDriverInf() ? path.dirname(resolveWlinkDriverInf()) : '';
    const childPath = [ocd.dir, driverDir, process.env.PATH || ''].filter(Boolean).join(path.delimiter);
    const ocdArgs = [
      '-c', 'gdb_port disabled; tcl_port disabled; telnet_port disabled',
      '-f', ocd.cfgPath,
      '-c', `if {[catch {source ${tmpCfgFwd}} serr]} { echo "Error: $serr"; shutdown error }`,
      '-c', 'shutdown'
    ];

    if (onProgress) {
      onProgress({ stage: 'verify', pct: 93, label: '正在执行片上 FNV-1a 全量 Flash 校验与断点清理...' });
    }

    let out = '';
    const proc = spawn(ocd.exePath, ocdArgs, {
      cwd: ocd.dir,
      shell: false,
      windowsHide: true,
      env: { ...process.env, PATH: childPath }
    });
    if (onProcess) onProcess(proc);
    proc.stdout.on('data', b => { out += b.toString('utf-8'); });
    proc.stderr.on('data', b => { out += b.toString('utf-8'); });
    proc.on('error', () => {
      try { fs.rmSync(tmpCfg, { force: true }); } catch {}
      resolve({ ok: false, output: out });
    });
    proc.on('close', (code) => {
      try { fs.rmSync(tmpCfg, { force: true }); } catch {}
      const ok = code === 0 && out.includes('C2_FAST_VERIFY_OK');
      const mismatch = out.includes('C2_FAST_VERIFY_FAIL');
      if (ok && onLog) {
        onLog(opts.noRun ? '[全片校验] 固件一致，保持暂停。\n' : '[全片校验] 固件一致，已复位启动。\n');
      } else if (mismatch && onLog) {
        onLog('[校验拦截] 检测到 wlink 原生快写存在 Flash 丢字/位偏移，自动转入片上双校验安全烧录修复...\n');
      }
      resolve({ ok, mismatch, output: out });
    });
  });
}

function runResetWithTriggerCleanup({ binPath, args, opts, probes, onLog, onProgress, onProcess }) {
  const chip = String(opts?.chip || 'CH59X').toUpperCase();
  const mode = String(opts?.mode || 'run').toLowerCase();
  const ocd = resolveOpenOcdRuntime();
  if (chip !== 'CH59X' || mode !== 'run' || !ocd.found) {
    return runWlinkCommand({ binPath, args, onLog, onProgress, onProcess });
  }

  return new Promise((resolve) => {
    let probeIndex = -1;
    const dev = String(opts?.device || '').trim();
    if (/^\d+$/.test(dev)) {
      probeIndex = parseInt(dev, 10);
    } else if (dev && dev !== 'auto') {
      const match = (probes || []).find(p => p.selectorSerial === dev || p.serial === dev);
      if (match) probeIndex = match.index;
    }

    const tcl = ['chip_id CH59x'];
    if (probeIndex >= 0) tcl.push(`wlink_set_index ${probeIndex}`);
    tcl.push(
      'adapter speed 400',
      'init',
      'catch {halt}',
      'foreach _ts {0 1 2 3} { catch {reg tselect $_ts; reg tdata1 0x0; reg tdata2 0x0} }',
      'wlink_reset_resume',
      'echo "C2_CLEAN_RESET_OK"'
    );

    const tmpCfg = path.join(os.tmpdir(), `c2_ch592_reset_${process.pid}_${Date.now()}.cfg`);
    fs.writeFileSync(tmpCfg, tcl.join('\n') + '\n', 'ascii');
    const tmpCfgFwd = tmpCfg.replace(/\\/g, '/');
    const driverDir = resolveWlinkDriverInf() ? path.dirname(resolveWlinkDriverInf()) : '';
    const childPath = [ocd.dir, driverDir, process.env.PATH || ''].filter(Boolean).join(path.delimiter);
    const ocdArgs = [
      '-c', 'gdb_port disabled; tcl_port disabled; telnet_port disabled',
      '-f', ocd.cfgPath,
      '-c', `if {[catch {source ${tmpCfgFwd}} serr]} { echo "Error: $serr"; shutdown error }`,
      '-c', 'shutdown'
    ];

    let out = '';
    const proc = spawn(ocd.exePath, ocdArgs, {
      cwd: ocd.dir,
      shell: false,
      windowsHide: true,
      env: { ...process.env, PATH: childPath }
    });
    if (onProcess) onProcess(proc);
    proc.stdout.on('data', b => { out += b.toString('utf-8'); });
    proc.stderr.on('data', b => { out += b.toString('utf-8'); });
    proc.on('error', () => {
      try { fs.rmSync(tmpCfg, { force: true }); } catch {}
      runWlinkCommand({ binPath, args, onLog, onProgress, onProcess }).then(resolve);
    });
    proc.on('close', () => {
      try { fs.rmSync(tmpCfg, { force: true }); } catch {}
      if (out.includes('C2_CLEAN_RESET_OK')) {
        const msg = '[复位运行] 已清理硬件调试触发器 (tselect 0..3) 并复位启动 CH592。\n';
        if (onLog) onLog(msg);
        resolve({ ok: true, code: 0, output: out + msg });
      } else {
        runWlinkCommand({ binPath, args, onLog, onProgress, onProcess }).then(resolve);
      }
    });
  });
}

function delayMs(ms) {
  return new Promise(resolve => setTimeout(resolve, ms));
}

async function runFlashWithFallback({ binPath, args, opts, probes, pnp, onLog, onProgress, onProcess, isCanceled }) {
  const chip = String(opts?.chip || 'CH59X').toUpperCase();
  const reqSpeed = String(opts?.speed || 'high').toLowerCase();
  const wantPreErase = opts?.erase === true;
  const ocd = resolveOpenOcdRuntime();
  const rf = resolveRamFlasherBin();
  let combinedPre = '';

  let fwImg = null;
  if (chip === 'CH59X' && /\.(bin|hex|ihex)$/i.test(String(opts?.filePath || ''))) {
    try {
      fwImg = loadFirmwareImageAsBin(opts.filePath, opts.address);
    } catch (err) {
      return { ok: false, code: 1, output: err.message, error: err.message };
    }
  }

  // Case A: User explicitly checked "烧录前擦除" (opts.erase === true):
  // Run 4KB-aligned libISP592 pre-erase first -> wlink fast write -> MANDATORY on-chip FNV-1a full-Flash verify.
  if (wantPreErase && fwImg && ocd.found && rf.found) {
    const trySpeeds = reqSpeed === 'low' ? ['low'] : (reqSpeed === 'medium' ? ['medium'] : ['high', 'medium']);
    let lastFastRes = null;

    for (let i = 0; i < trySpeeds.length; i++) {
      if (isCanceled && isCanceled()) {
        return { ok: false, code: 1, output: '[已取消]\n', canceled: true };
      }
      const spd = trySpeeds[i];
      const pre = await runFastPreEraseViaOpenOcd({ opts, probes, fwImg, onLog, onProgress, onProcess });
      combinedPre += pre.output + '\n';
      if (!pre.ok) break;
      if (isCanceled && isCanceled()) {
        return { ok: false, code: 1, output: '[已取消]\n', canceled: true };
      }

      await delayMs(120);
      const spdArgs = buildWlinkArgs('flash', { ...opts, noRun: true, erase: false, speed: spd, probes, pnp });
      const fRes = await runWlinkCommand({ binPath, args: spdArgs, onLog, onProgress, onProcess });
      lastFastRes = fRes;
      if (fRes.ok) {
        await delayMs(80);
        if (isCanceled?.()) return { ok: false, code: 1, canceled: true, output: combinedPre };
        const vRes = await runVerifyAndBootViaOpenOcd({ opts, probes, fwImg, onLog, onProgress, onProcess });
        combinedPre += vRes.output + '\n';
        if (vRes.ok) {
          return { ...fRes, output: `${combinedPre}${fRes.output}` };
        }
        if (!vRes.mismatch) return { ok: false, code: 1, output: combinedPre };
        break;
      }
      if (/No WCH-Link|probe not found|could not determine driver|DAP mode|8012/i.test(fRes.output)) {
        return fRes;
      }
      if (i + 1 < trySpeeds.length && onLog) {
        onLog(`[高速切换] ${spd === 'high' ? '6MHz' : spd} 检测到信号抖动，切换至 4MHz 重试...\n`);
      }
      await delayMs(120);
    }

    if (isCanceled && isCanceled()) {
      return lastFastRes || { ok: false, code: 1, output: '[已取消]\n', canceled: true };
    }
    await delayMs(150);
    const fbRes = await runSafeChunkFlashViaOpenOcd({ opts, probes, onLog, onProgress, onProcess });
    return {
      ...fbRes,
      output: `${combinedPre}${lastFastRes ? lastFastRes.output + '\n' : ''}${fbRes.output}`
    };
  }

  // Case B: Default ("烧录前擦除" OFF, opts.erase === false):
  // CH592F flight-controller images always hit 0x55 / silent word-shift with native wlink,
  // so skip the doomed attempt and go straight to the verified on-chip chunk flasher (saves 2~10 s).
  const isFcImage = /c2_fc_ch592f/i.test(String(opts?.filePath || '')) || opts?.forceSafe === true;
  if (chip === 'CH59X' && isFcImage && fwImg && ocd.found && rf.found) {
    if (onLog) onLog('[智能写入] 识别为飞控 CH592F 固件，直接使用片上 libISP592 双校验烧录（保留 DataFlash 校准参数）...\n');
    return runSafeChunkFlashViaOpenOcd({ opts, probes, onLog, onProgress, onProcess });
  }
  // Do NOT pre-erase upfront. Attempt direct wlink flash first; if it succeeds, verify full Flash via on-chip FNV-1a.
  // If direct wlink hits CH592F non-blank 0x55 (in ~170ms) or fails FNV-1a verify, automatically switch to the
  // 4MHz on-chip libISP592 double-verified chunk flasher (which only erases the firmware range and preserves DataFlash).
  // Only the verifier may release the target when verification is available.
  const writeArgs = fwImg && ocd.found
    ? buildWlinkArgs('flash', { ...opts, noRun: true, probes, pnp })
    : args;
  const fastRes = await runWlinkCommand({ binPath, args: writeArgs, onLog, onProgress, onProcess });
  if (fastRes.ok) {
    if (fwImg && ocd.found) {
      await delayMs(80);
      if (isCanceled?.()) return { ok: false, code: 1, canceled: true, output: fastRes.output };
      const vRes = await runVerifyAndBootViaOpenOcd({ opts, probes, fwImg, onLog, onProgress, onProcess });
      combinedPre += vRes.output + '\n';
      if (vRes.ok) {
        return { ...fastRes, output: `${combinedPre}${fastRes.output}` };
      }
      if (!vRes.mismatch) return { ok: false, code: 1, output: combinedPre + fastRes.output };
    } else {
      return { ...fastRes, output: `${combinedPre}${fastRes.output}` };
    }
  }
  if (isCanceled && isCanceled()) return { ok: false, code: 1, canceled: true, output: combinedPre + fastRes.output };

  const shouldFallback =
    chip === 'CH59X' &&
    (fastRes.ok || /0x55|protocol error|Failed to write|timeout/i.test(fastRes.output)) &&
    !/No WCH-Link|probe not found|could not determine driver|DAP mode|8012/i.test(fastRes.output);

  if (!shouldFallback || !ocd.found || !rf.found) {
    return fastRes.ok ? { ok: false, code: 1, output: combinedPre + fastRes.output } : fastRes;
  }

  if (!fastRes.ok && onLog) {
    onLog('[智能写入] CH592F 需通过片上 libISP592 解锁扇区写入（仅更新固件区，保留 DataFlash 校准参数），启动 4MHz 双校验烧录...\n');
  }
  await delayMs(120);
  const fbRes = await runSafeChunkFlashViaOpenOcd({
    opts,
    probes,
    onLog,
    onProgress,
    onProcess
  });
  return {
    ...fbRes,
    output: `${combinedPre}${fastRes.output}\n${fbRes.output}`
  };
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
  runSafeChunkFlashViaOpenOcd,
  runResetWithTriggerCleanup,
  runFlashWithFallback
};
