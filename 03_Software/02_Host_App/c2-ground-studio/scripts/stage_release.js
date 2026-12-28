const fs = require('fs');
const path = require('path');
const crypto = require('crypto');
const { execSync } = require('child_process');

const APP_DIR = path.resolve(__dirname, '..');
const REPO_ROOT = path.resolve(APP_DIR, '..', '..', '..');
const FW_BUILD_DIR = path.join(REPO_ROOT, '03_Software', '01_Firmware', 'build');
const WLINK_DIR = path.join(REPO_ROOT, '05_Tools', 'wlink');
const OPENOCD_BIN_DIR = path.join(REPO_ROOT, '05_Tools', 'openocd-wch', 'openocd-wch', 'bin');
const STAGE_DIR = path.join(APP_DIR, 'release_stage');
const STAGE_FW_DIR = path.join(STAGE_DIR, 'firmware');
const STAGE_WLINK_DIR = path.join(STAGE_DIR, 'tools', 'wlink');
const STAGE_RF_DIR = path.join(STAGE_WLINK_DIR, 'ram_flasher');
const STAGE_DRV_DIR = path.join(STAGE_WLINK_DIR, 'driver');
const STAGE_OCD_DIR = path.join(STAGE_DIR, 'tools', 'openocd');

const LATEST_FW_FILES = [
  { name: 'c2_fc_ch592f.hex', target: 'fc', chip: 'CH592F', format: 'ihex' },
  { name: 'c2_fc_ch592f.bin', target: 'fc', chip: 'CH592F', format: 'bin' },
  { name: 'c2_rc_ch592x.hex', target: 'rc', chip: 'CH592X', format: 'ihex' },
  { name: 'c2_rc_ch592x.bin', target: 'rc', chip: 'CH592X', format: 'bin' }
];

const DRIVER_FILES = [
  'WCHLinkWDM.INF',
  'WCHLinkWDM.CAT',
  'WCHLinkW64.sys',
  'WCHLinkM64.sys',
  'WCHLinkWDM.sys',
  'WCHLinkDll.dll'
];

function sha256File(filePath) {
  return crypto.createHash('sha256').update(fs.readFileSync(filePath)).digest('hex');
}

function getFwGitCommit() {
  try {
    return execSync('git log -n 1 --format=%h -- 03_Software/01_Firmware', {
      cwd: REPO_ROOT,
      encoding: 'utf-8'
    }).trim();
  } catch {
    return '';
  }
}

fs.rmSync(STAGE_DIR, { recursive: true, force: true });
fs.mkdirSync(STAGE_FW_DIR, { recursive: true });
fs.mkdirSync(STAGE_RF_DIR, { recursive: true });
fs.mkdirSync(STAGE_DRV_DIR, { recursive: true });
fs.mkdirSync(STAGE_OCD_DIR, { recursive: true });

const manifestFiles = [];
for (const spec of LATEST_FW_FILES) {
  const src = path.join(FW_BUILD_DIR, spec.name);
  if (!fs.existsSync(src)) {
    throw new Error(`Missing latest firmware artifact: ${src}`);
  }
  const dst = path.join(STAGE_FW_DIR, spec.name);
  fs.copyFileSync(src, dst);
  const st = fs.statSync(src);
  // Preserve original firmware build timestamp
  fs.utimesSync(dst, st.atime, st.mtime);
  manifestFiles.push({
    ...spec,
    size: st.size,
    mtime: st.mtime.toISOString(),
    sha256: sha256File(dst)
  });
}

const manifest = {
  schema: 1,
  packagedAt: new Date().toISOString(),
  gitCommit: getFwGitCommit(),
  note: 'Only latest compiled CH592F (FC) and CH592X (Remote) firmware binaries are bundled.',
  files: manifestFiles
};
fs.writeFileSync(path.join(STAGE_FW_DIR, 'manifest.json'), JSON.stringify(manifest, null, 2) + '\n', 'utf-8');

const wlinkExeSrc = path.join(WLINK_DIR, process.platform === 'win32' ? 'wlink.exe' : 'wlink');
if (!fs.existsSync(wlinkExeSrc)) {
  throw new Error(`Missing wlink binary: ${wlinkExeSrc}`);
}
fs.copyFileSync(wlinkExeSrc, path.join(STAGE_WLINK_DIR, path.basename(wlinkExeSrc)));

for (const f of DRIVER_FILES) {
  const src = path.join(WLINK_DIR, 'driver', f);
  if (fs.existsSync(src)) {
    fs.copyFileSync(src, path.join(STAGE_DRV_DIR, f));
  }
}

const ramFlasherSrc = path.join(WLINK_DIR, 'ram_flasher', 'ch592_ram_flasher.bin');
if (fs.existsSync(ramFlasherSrc)) {
  fs.copyFileSync(ramFlasherSrc, path.join(STAGE_RF_DIR, 'ch592_ram_flasher.bin'));
}

const OPENOCD_FILES = [
  'openocd.exe',
  'wch-riscv.cfg',
  'libusb-1.0.dll',
  'libusb0.dll',
  'libhidapi-0.dll',
  'libjaylink-0.dll',
  'libgcc_s_sjlj-1.dll'
];
for (const f of OPENOCD_FILES) {
  const src = path.join(OPENOCD_BIN_DIR, f);
  if (fs.existsSync(src)) {
    fs.copyFileSync(src, path.join(STAGE_OCD_DIR, f));
  }
}
const wlinkDllSrc = path.join(WLINK_DIR, 'driver', 'WCHLinkDll.dll');
if (fs.existsSync(wlinkDllSrc)) {
  fs.copyFileSync(wlinkDllSrc, path.join(STAGE_OCD_DIR, 'WCHLinkDll.dll'));
}

console.log('[stage_release] Staged ONLY latest firmware + wlink runtime into:', STAGE_DIR);
for (const f of manifestFiles) {
  console.log(`  - ${f.name} (${f.size} B, sha256=${f.sha256.slice(0, 16)}, mtime=${f.mtime})`);
}
