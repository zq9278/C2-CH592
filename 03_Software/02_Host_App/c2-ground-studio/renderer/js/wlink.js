export function setupWlinkFlasher({ showToast }) {
  const $ = (id) => document.getElementById(id);

  let busy = false;
  let lastProbe = null;
  let artifacts = { fc: null, rc: null };
  let customFile = null;

  function appendLog(chunk) {
    const el = $('wlinkLog');
    if (!el) return;
    el.textContent += chunk;
    if (el.textContent.length > 36000) el.textContent = el.textContent.slice(-26000);
    el.scrollTop = el.scrollHeight;
  }

  function setProgress(pct, label, mode = '') {
    const bar = $('wlinkProgBar');
    const txt = $('wlinkProgText');
    if (bar) {
      bar.style.width = `${Math.max(0, Math.min(100, pct))}%`;
      bar.className = 'bar-val' + (mode ? ' ' + mode : '');
    }
    if (txt && label) txt.textContent = label;
  }

  function getCommonOpts() {
    return {
      wlinkPath: ($('inpWlinkPath')?.value || '').trim(),
      device: $('selWlinkProbe')?.value || 'auto',
      probeIdentity: $('selWlinkProbe')?.selectedOptions[0]?.dataset.identity,
      chip: $('selWlinkChip')?.value || 'CH59X',
      speed: $('selWlinkSpeed')?.value || 'medium'
    };
  }

  function setBusy(nextBusy) {
    busy = nextBusy;
    const ids = [
      'selWlinkProbe', 'selWlinkChip', 'selWlinkSpeed', 'chkWlinkErase', 'chkWlinkRun',
      'btnWlinkProbe', 'btnWlinkStatus', 'btnWlinkReset', 'btnWlinkErase',
      'btnWlinkModeRv', 'btnFlashFc', 'btnFlashRc', 'btnFlashCustom',
      'btnWlinkPickFile', 'btnWlinkPickTool', 'btnWlinkErasePower', 'btnWlinkEraseRst',
      'btnWlinkPwr3v3On', 'btnWlinkPwr3v3Off', 'btnWlinkPwr5vOn', 'btnWlinkPwr5vOff'
    ];
    ids.forEach((id) => {
      const el = $(id);
      if (el) el.disabled = busy;
    });
    document.querySelectorAll('.btn-row-flash').forEach((b) => { b.disabled = busy; });
    const cancelBtn = $('btnWlinkCancel');
    if (cancelBtn) cancelBtn.hidden = !busy;
    if (!busy) refreshTargetButtons();
  }

  function refreshTargetButtons() {
    const fcBtn = $('btnFlashFc');
    const rcBtn = $('btnFlashRc');
    const customBtn = $('btnFlashCustom');
    if (fcBtn) fcBtn.disabled = busy || !artifacts.fc?.exists;
    if (rcBtn) rcBtn.disabled = busy || !artifacts.rc?.exists;
    if (customBtn) customBtn.disabled = busy || !($('inpWlinkCustomFile')?.value || '').trim();
  }

  function renderProbeStatus(res) {
    lastProbe = res;
    const chipEl = $('chipWlinkState');
    const uartEl = $('chipWlinkUart');
    const alertEl = $('wlinkAlert');
    const sel = $('selWlinkProbe');
    const modeRvBtn = $('btnWlinkModeRv');
    const verEl = $('wlinkToolVer');

    if (verEl) {
      const srcLabel = res.wlinkSource === 'packaged'
        ? '随包内置'
        : (res.wlinkSource === 'bundled' ? '内置 05_Tools' : res.wlinkSource);
      verEl.textContent = res.wlinkFound
        ? `${res.wlinkVersion || 'wlink'} (${srcLabel})`
        : '未找到 wlink';
    }

    const previous = sel.selectedOptions[0]?.dataset.identity;
    sel.innerHTML = '';

    const probes = res.probes || [];
    const rvProbes = probes.filter((p) => p.mode === 'RV');
    const dapProbes = probes.filter((p) => p.mode === 'DAP');
    const pnp = res.pnp || {};

    if (probes.length === 0) {
      const opt = document.createElement('option');
      opt.value = 'auto';
      opt.textContent = '未检测到 WCH-Link 探针';
      sel.appendChild(opt);
    } else {
      if (probes.length > 1) sel.add(new Option('请选择目标探针', 'auto'));
      for (const p of probes) {
        const opt = new Option(p.label, p.selector);
        opt.dataset.identity = p.identity;
        sel.add(opt);
        if (previous === p.identity) sel.value = p.selector;
      }
    }

    if (uartEl) {
      const ports = pnp.uartPorts || [];
      if (ports.length) {
        uartEl.hidden = false;
        uartEl.className = 'chip cyan';
        uartEl.innerHTML = `<span class="dot"></span>板载串口 ${ports.map((x) => x.port).join(', ')}`;
      } else {
        uartEl.hidden = true;
      }
    }

    if (modeRvBtn) {
      modeRvBtn.hidden = !(dapProbes.length > 0 || pnp.isDap);
    }

    const setAlert = (kind, html) => {
      if (!alertEl) return;
      if (!html) {
        alertEl.hidden = true;
        alertEl.innerHTML = '';
        return;
      }
      alertEl.hidden = false;
      alertEl.className = `wlink-alert ${kind}`;
      alertEl.innerHTML = html;
    };

    if (!res.wlinkFound) {
      chipEl.className = 'chip err';
      chipEl.innerHTML = '<span class="dot"></span>缺少 wlink 工具';
      setAlert('err', `<strong>未找到 wlink.exe</strong>：${res.error || ''}。请在下方「高级设置」指定 <code>wlink.exe</code> 路径，或放入 <code>05_Tools/wlink/wlink.exe</code>。`);
      return;
    }

    if (pnp.driverStatus === 'missing_driver') {
      chipEl.className = 'chip warn';
      chipEl.innerHTML = '<span class="dot"></span>检测到 WCH-Link · 驱动未安装 (代码28)';
      setAlert(
        'warn',
        `<strong>已检测到 WCH-Link 硬件（${probes[0]?.serial ? `SN: ${probes[0].serial}` : 'VID_1A86:PID_8010'}），但 Windows 尚未给调试接口安装驱动（错误代码 28）</strong><br/>` +
        `请点击右侧「一键安装官方驱动」自动安装微软 WHQL 签名的 <code>WCHLinkDrv</code> 驱动，或用 <b>Zadig</b> 选中 <b>WCH-Link (Interface 0)</b>（ID <code>1A86 8010</code>）安装 <b>WinUSB</b> 驱动。` +
        (res.driverInfAvailable ? ` <button type="button" class="btn cyan sm" id="btnWlinkAlertInstallDrv" style="margin-left:8px">一键安装官方驱动</button>` : '')
      );
      const inlineDrvBtn = $('btnWlinkAlertInstallDrv');
      if (inlineDrvBtn) inlineDrvBtn.onclick = installDriverFlow;
      return;
    }

    if (pnp.driverStatus === 'problem') {
      chipEl.className = 'chip err';
      chipEl.innerHTML = '<span class="dot"></span>WCH-Link 设备状态异常';
      setAlert('err', `<strong>设备管理器报错</strong>：${pnp.message}`);
      return;
    }

    if (rvProbes.length > 0) {
      const drvTag = pnp.driverStatus === 'ok_winusb'
        ? 'WinUSB'
        : (pnp.driverStatus === 'ok_wch_native' ? 'WCHLinkDrv' : (pnp.driverService || 'RV 模式'));
      chipEl.className = 'chip ok';
      chipEl.innerHTML = `<span class="dot"></span>WCH-Link 已就绪 (${rvProbes.length} 台 · ${drvTag})`;
      if (rvProbes.length > 1) {
        setAlert('warn', '已连接多只探针，请核对 USB 标识并选择目标板。烧录期间不要拔插探针。');
      } else if (dapProbes.length > 0) {
        setAlert('warn', `检测到 ${dapProbes.length} 台处于 DAP 模式的 WCH-Link，烧录 CH592 请在下拉框选择 RV 模式探针，或点击「切换 RV 模式」。`);
      } else {
        setAlert('', '');
      }
      return;
    }

    if (dapProbes.length > 0) {
      chipEl.className = 'chip warn';
      chipEl.innerHTML = '<span class="dot"></span>检测到 WCH-Link (DAP 模式 · 需切换 RV)';
      setAlert('warn', '<strong>当前 WCH-Link 处于 ARM/DAP 模式（PID 8012，蓝灯常亮）</strong>，无法烧录 CH592 RISC-V。请点击上方「切换 RV 模式」，或按住探针 <code>ModeS</code> 键重新插拔 USB。');
      return;
    }

    chipEl.className = 'chip';
    chipEl.innerHTML = '<span class="dot"></span>未检测到 WCH-Link';
    setAlert('info', '未检测到 WCH-Link / WCH-LinkE。请将 WCH-Link 插入电脑 USB 口，并连接目标板的 <code>J2</code> 4P SWD（<code>3V3 / GND / SWDIO(PB14) / SWDCK(PB15)</code>）后点击「↻ 检测探针」。');
  }

  async function probe(quiet = false) {
    const res = await window.c2.wlink.probe({ wlinkPath: ($('inpWlinkPath')?.value || '').trim() });
    if (res.busy || busy) return res;
    renderProbeStatus(res);
    if (!quiet) {
      if (!res.wlinkFound) showToast('未找到 wlink 工具');
      else if (res.pnp?.driverStatus === 'missing_driver') showToast('已检测到 WCH-Link，请先安装 Windows 驱动 (代码28)');
      else if (res.probes?.length) showToast(`已检测到 ${res.probes.length} 台 WCH-Link`);
      else showToast('未检测到 WCH-Link 探针');
    }
    return res;
  }

  function syncArtifacts(items = []) {
    const pickPreferred = (target) =>
      items.find((it) => it.target === target && it.name.endsWith('.bin') && it.exists) ||
      items.find((it) => it.target === target && it.exists) ||
      items.find((it) => it.target === target && it.name.endsWith('.bin')) ||
      null;

    artifacts.fc = pickPreferred('fc');
    artifacts.rc = pickPreferred('rc');

    const fillMeta = (elId, item) => {
      const el = $(elId);
      if (!el) return;
      if (item && item.exists) {
        el.innerHTML =
          `<b>${item.name}</b> · ${(item.size / 1024).toFixed(1)} KB<br/>` +
          `SHA256: <code>${item.sha256}</code> · ${new Date(item.mtime).toLocaleString()}`;
      } else {
        el.innerHTML = '<span style="color:var(--amber)">尚未构建固件，请先在下方点击「一键重新编译双端固件」</span>';
      }
    };

    fillMeta('fcFlashMeta', artifacts.fc);
    fillMeta('rcFlashMeta', artifacts.rc);
    refreshTargetButtons();
  }

  async function flashFile(filePath, targetLabel) {
    if (busy) return;
    if (!filePath) {
      showToast('请先选择要烧录的固件文件');
      return;
    }

    if (!lastProbe) await probe(true);
    if (busy) return;
    if (lastProbe?.probes?.length > 1 && getCommonOpts().device === 'auto') return showToast('请先选择目标板对应的探针');
    if (lastProbe?.pnp?.driverStatus === 'missing_driver') {
      showToast('WCH-Link 驱动未安装（代码28），请先按黄色提示安装驱动');
    }

    $('wlinkLog').textContent = `=== WCH-Link 烧录任务：${targetLabel || filePath} ===\n`;
    setBusy(true);
    setProgress(10, `正在准备烧录 ${targetLabel || ''}...`);

    const opts = {
      ...getCommonOpts(),
      filePath,
      erase: Boolean($('chkWlinkErase')?.checked),
      noRun: !Boolean($('chkWlinkRun')?.checked)
    };
    let res;
    try { res = await window.c2.wlink.flash(opts); }
    catch (e) { res = { ok:false, error:e.message }; }
    finally { setBusy(false); }
    if (res.canceled) return setProgress(0, '已取消，未确认固件完整性', 'amber');

    if (res.ok) {
      setProgress(100, `烧录成功${res.verified ? ` · 片上校验通过 · ${res.attempts} 次整包写入` : ''}　${targetLabel || filePath}`, 'green');
      showToast(`✅ ${targetLabel || '固件'} 烧录成功!`);
    } else {
      setProgress(0, res.hint || res.error || `烧录失败 (code ${res.code})`, 'amber');
      showToast(`❌ 烧录失败：${res.error || '请查看下方诊断日志'}`);
    }
  }

  async function runSimpleAction(title, invokeFn, opts, successMsg) {
    if (busy) return;
    $('wlinkLog').textContent = `=== ${title} ===\n`;
    setBusy(true);
    let res;
    try { res = await invokeFn(opts); }
    catch (e) { res = { ok:false, error:e.message }; }
    finally { setBusy(false); }
    if (res.canceled) { setProgress(0, '已取消', 'amber'); return res; }
    if (res.ok) {
      setProgress(100, successMsg, 'green');
      showToast(`✅ ${successMsg}`);
    } else {
      setProgress(0, res.hint || res.error || `${title} 失败`, 'amber');
      showToast(`❌ ${res.error || `${title} 失败，请查看日志`}`);
    }
    return res;
  }

  /* ---------------- Wire UI Events ---------------- */
  $('btnWlinkProbe').onclick = () => probe(false);

  $('btnWlinkStatus').onclick = () =>
    runSimpleAction('读取 CH592 芯片与探针状态', window.c2.wlink.status, getCommonOpts(), '已读取芯片状态');

  $('btnWlinkReset').onclick = () =>
    runSimpleAction('复位 CH592 并运行', window.c2.wlink.reset, { ...getCommonOpts(), mode: 'run' }, '已复位目标芯片');

  $('btnWlinkErase').onclick = async () => {
    if (!window.confirm('确认擦除目标 CH592 的 CodeFlash？擦除后需重新烧录固件。')) return;
    await runSimpleAction('擦除 CH592 CodeFlash', window.c2.wlink.erase, { ...getCommonOpts(), method: 'default' }, 'Flash 擦除完成');
  };

  $('btnWlinkErasePower').onclick = async () => {
    if (!window.confirm('确认通过断电方式强制擦除全片 CodeFlash？（需目标板由 WCH-LinkE 3.3V 供电）')) return;
    await runSimpleAction('断电强制擦除 (power-off)', window.c2.wlink.erase, { ...getCommonOpts(), method: 'power-off' }, '断电擦除完成');
  };

  $('btnWlinkEraseRst').onclick = async () => {
    if (!window.confirm('确认通过 RST 引脚强制擦除全片 CodeFlash？（需已接 RST 引脚）')) return;
    await runSimpleAction('RST 引脚强制擦除 (pin-rst)', window.c2.wlink.erase, { ...getCommonOpts(), method: 'pin-rst' }, 'RST 擦除完成');
  };

  $('btnWlinkModeRv').onclick = async () => {
    const res = await runSimpleAction('切换 WCH-Link 至 RISC-V 模式', window.c2.wlink.modeSwitch, { ...getCommonOpts(), targetMode: 'rv' }, '已切换至 RV 模式');
    if (res?.ok) setTimeout(() => probe(true), 1200);
  };

  const wirePowerBtn = (id, powerCmd, label) => {
    const el = $(id);
    if (!el) return;
    el.onclick = () => runSimpleAction(`供电控制 (${label})`, window.c2.wlink.setPower, { ...getCommonOpts(), powerCmd }, `已执行：${label}`);
  };
  wirePowerBtn('btnWlinkPwr3v3On',  'enable3v3',  '开启 3.3V 输出');
  wirePowerBtn('btnWlinkPwr3v3Off', 'disable3v3', '关闭 3.3V 输出');
  wirePowerBtn('btnWlinkPwr5vOn',   'enable5v',   '开启 5V 输出');
  wirePowerBtn('btnWlinkPwr5vOff',  'disable5v',  '关闭 5V 输出');

  $('btnFlashFc').onclick = () => {
    if (!artifacts.fc?.exists) return showToast('飞控固件尚未构建');
    flashFile(artifacts.fc.path, `飞控固件 (${artifacts.fc.name})`);
  };

  $('btnFlashRc').onclick = () => {
    if (!artifacts.rc?.exists) return showToast('遥控器固件尚未构建');
    flashFile(artifacts.rc.path, `遥控器固件 (${artifacts.rc.name})`);
  };

  $('btnWlinkPickFile').onclick = async () => {
    const res = await window.c2.wlink.pickFile();
    if (!res.ok || !res.file) return;
    customFile = res.file;
    $('inpWlinkCustomFile').value = res.file.path;
    refreshTargetButtons();
    showToast(`已选定 ${res.file.name} (${(res.file.size / 1024).toFixed(1)} KB)`);
  };

  $('inpWlinkCustomFile').oninput = () => refreshTargetButtons();

  $('btnFlashCustom').onclick = () => {
    const fp = ($('inpWlinkCustomFile').value || '').trim();
    if (!fp) return showToast('请先选择自定义固件文件');
    flashFile(fp, customFile?.path === fp ? customFile.name : fp.split(/[\\/]/).pop());
  };

  $('btnWlinkPickTool').onclick = async () => {
    const res = await window.c2.wlink.pickTool();
    if (!res.ok) return;
    $('inpWlinkPath').value = res.filePath;
    await probe(false);
  };

  async function installDriverFlow() {
    if (busy) return;
    setBusy(true);
    setProgress(35, '等待 UAC 确认并安装官方 WCH-Link 驱动...');
    const res = await window.c2.wlink.installDriver();
    setBusy(false);
    if (res.ok) {
      setProgress(100, 'WCH-Link 驱动安装成功', 'green');
      showToast('✅ WCH-Link 官方驱动安装完成');
      setTimeout(() => probe(true), 1200);
    } else {
      setProgress(0, res.error || '驱动安装未完成', 'amber');
      showToast(`❌ ${res.error || '驱动安装取消或失败'}`);
    }
  }
  const drvBtn = $('btnWlinkInstallDrv');
  if (drvBtn) drvBtn.onclick = installDriverFlow;

  $('btnWlinkCancel').onclick = async () => {
    await window.c2.wlink.cancel();
  };

  $('btnWlinkLogClear').onclick = () => {
    $('wlinkLog').textContent = '';
    setProgress(0, '就绪');
  };

  window.c2.wlink.onLog((chunk) => appendLog(chunk));
  window.c2.wlink.onProgress((info) => {
    if (!info) return;
    const mode = info.stage === 'done' ? 'green' : (info.stage === 'error' ? 'amber' : '');
    setProgress(info.pct ?? 0, info.label || '', mode);
  });

  return {
    probe,
    syncArtifacts,
    flashArtifact: (item) => {
      if (!item?.exists) return showToast('该固件尚未构建');
      flashFile(item.path, `${item.label || item.name}`);
    }
  };
}
