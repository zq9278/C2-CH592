#!/usr/bin/env node
const path = require('path');
const wb = require(path.resolve(__dirname, '../../03_Software/02_Host_App/c2-ground-studio/wlink_bridge'));

(async () => {
  const repoRoot = path.resolve(__dirname, '../..');
  const argv = process.argv.slice(2);
  const eraseFlag = argv.includes('--erase');
  const posArgs = argv.filter((a) => !a.startsWith('--'));
  const fwArg = posArgs[0] || path.join(repoRoot, '03_Software/01_Firmware/build/c2_fc_ch592f.hex');
  const fwPath = path.resolve(fwArg);
  const probe = await wb.probeWchLinks();
  if (!probe.ok || !probe.wlinkFound) {
    console.error('[ERR] wlink not found:', probe.error);
    process.exit(1);
  }
  const opts = {
    chip: 'CH59X',
    speed: posArgs[1] || 'medium',
    device: probe.probes[0] ? probe.probes[0].selector : 'auto',
    filePath: fwPath,
    erase: eraseFlag,
    noRun: false
  };
  const args = wb.buildWlinkArgs('flash', { ...opts, probes: probe.probes, pnp: probe.pnp });
  const t0 = Date.now();
  const res = await wb.runFlashWithFallback({
    binPath: probe.wlinkBin,
    args,
    opts,
    probes: probe.probes,
    pnp: probe.pnp,
    onLog: (s) => process.stdout.write(s)
  });
  const dt = ((Date.now() - t0) / 1000).toFixed(2);
  if (!res.ok) {
    console.error(`\n[FAIL] Flash failed after ${dt}s`);
    process.exit(1);
  }
  console.log(`\n[OK] CH592 flash completed in ${dt}s (mode=${res.usedSafeFallback ? 'safe-chunk' : 'turbo-wlink'})`);
})();
