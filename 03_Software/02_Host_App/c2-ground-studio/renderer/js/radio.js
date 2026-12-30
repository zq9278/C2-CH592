/* Only the flight controller owns persistent RF and yaw settings. */
const levels = [-20,-15,-10,-8,-5,-3,-1,0,1,2,3,4,9];
const $ = id => document.getElementById(id);
const dbm = n => levels.includes(n) ? (n > 0 ? '+' : '') + n + ' dBm' : '—';

export function setupRadio({ state, live, calibrating, notify }) {
  let report = null, received = 0, requested = 0, pending = null, dirty = false;
  let rebooting = false;
  let layout = null, waitingLayout = null, saving = false, deadline, saveDeadline;
  const selects = [$('fcPower'), $('rcPower')];
  for (const select of selects) {
    for (const level of levels) select.add(new Option(dbm(level), String(level)));
    select.value = '9';
    select.onchange = () => { dirty = true; render(); };
  }

  function serial() { return state.connected && state.mode === 'serial'; }
  function safe() {
    const {rx, rc, m} = state.latest;
    return serial() && live() === 2 && !calibrating() && !$('chkMotorSafety').checked &&
      m?.length === 4 && m.every(v => v === 0) &&
      (rx?.[0] === 2 || (rx?.[0] === 0 && rx[1] < 100 && rc[3] <= 50));
  }
  const online = () => state.latest.rx?.[0] === 0 && state.latest.rx[1] < 100;
  const equal = (r, pair) => r && r.fc === pair[0] && r.rc === pair[1] &&
    r.set[0] === pair[0] && r.set[1] === pair[1];

  function needsBoot(pair) {
    return report && ((pair[0] === 9 && report.fc !== 9) || (pair[1] === 9 && report.rc !== 9));
  }
  function render() {
    const editable = safe() && !saving && waitingLayout === null && !pending;
    const fresh = serial() && live() !== null && report && performance.now() - received < 2400;
    const both = fresh && online() && report.rc !== null;
    const synced = both && equal(report, report.set);
    const changed = fresh && selects.some((el,i) => Number(el.value) !== report.set[i]);
    $('fcPowerNow').textContent = dbm(fresh ? report.fc : null);
    $('rcPowerNow').textContent = dbm(both ? report.rc : null);
    const boot = both && needsBoot(selects.map(s => Number(s.value)));
    $('rfApply').textContent = boot || rebooting ? '保存并重启' : '应用功率';
    $('rfStatus').textContent = !serial() ? '连接飞控串口后读取双端档位' :
      rebooting ? '正在重启并等待双端重新确认 · 请保持锁定' :
      live() === null ? '正在等待实时遥测' :
      !safe() ? '请锁定、收油门，退出对频、校准和电机测试' :
      !fresh ? '等待功率回报，请确认已更新双端固件' :
      pending ? '等待双端确认' : !both ? '遥控器未确认 · 可将双端恢复到 0 dBm' :
      boot ? '切回 +9 dBm 会保存全部当前参数并重启，链路将短暂中断' :
      changed ? '已选择新档位，等待应用' : synced ? '双端已确认' : '设置与回报不一致，请检查链路';
    $('rfStatus').classList.toggle('confirmed', !!synced && !changed && editable);
    for (const select of selects) select.disabled = !(editable && both);
    $('rfApply').disabled = !(editable && both && (changed || !synced));
    $('rfReset').disabled = !(editable && fresh);
    $('rfSave').disabled = !(editable && synced && !changed);
    $('propsIn').disabled = $('propsOut').disabled = $('propsSave').disabled =
      !(editable && layout !== null);
    $('propsIn').setAttribute('aria-pressed', String(layout === 0));
    $('propsOut').setAttribute('aria-pressed', String(layout === 1));
    $('propsStatus').textContent = waitingLayout !== null ? '等待确认' :
      layout === null ? '等待飞控回读' : '飞控回报 · ' + (layout ? '方案 B' : '方案 A');
    $('propsStatus').classList.toggle('confirmed', live() !== null && layout !== null);
  }
  function poll(force = false) {
    if (!serial() || live() !== 2 || calibrating() || (!pending && state.activeTab !== 'rc')) return;
    const now = performance.now();
    if (!force && now - requested < (pending ? 220 : 1000)) return;
    requested = now;
    window.c2.serial.send('power');
  }
  function clearPending() {
    clearTimeout(deadline);
    pending = null;
    rebooting = false;
    waitingLayout = null;
    render();
  }
  async function change(cmd) {
    deadline = setTimeout(() => {
      clearPending();
      notify('未收到设备确认，请检查链路和当前回报');
    }, rebooting ? 18000 : 3200);
    render();
    const result = await window.c2.serial.send(cmd);
    if (!result.ok) {
      clearPending();
      notify('发送失败，请检查串口');
    }
  }
  function apply(pair) {
    if (!safe() || pending || !pair.every(n => levels.includes(n))) return;
    pending = pair;
    dirty = false;
    rebooting = !!needsBoot(pair);
    change((rebooting ? 'powerboot ' : 'power ') + pair.join(' '));
  }
  $('rfReset').onclick = () => apply([0,0]);
  $('rfApply').onclick = () => apply(selects.map(s => Number(s.value)));
  for (const [i, id] of ['propsIn','propsOut'].entries()) {
    $(id).onclick = () => {
      if (!safe() || layout === i || waitingLayout !== null) return;
      waitingLayout = i;
      change('set props_out ' + i);
    };
  }
  $('propsSave').onclick = $('rfSave').onclick = async () => {
    if (!safe() || saving || pending || waitingLayout !== null) return;
    saving = true;
    render();
    saveDeadline = setTimeout(() => {
      saving = false;
      render();
      notify('保存未确认，请检查串口');
    }, 2500);
    const result = await window.c2.serial.send('save');
    if (!result.ok) { clearTimeout(saveDeadline); saving = false; render(); notify('保存请求发送失败'); }
  };

  setInterval(() => {
    if (pending || ['rc','motor'].includes(state.activeTab)) { poll(); render(); }
  }, 250);
  return {
    render,
    reset() {
      dirty = saving = false;
      report = layout = null;
      received = requested = 0;
      clearTimeout(saveDeadline);
      clearPending();
    },
    onPower(r) {
      if (!serial() || !Array.isArray(r?.set) || r.set.length !== 2 ||
          !r.set.every(n => levels.includes(n)) ||
          ![r.fc,r.rc].every(n => n === null || levels.includes(n))) return;
      received = performance.now();
      report = r;
      if (!dirty) selects.forEach((s,i) => { if (+s.value !== r.set[i]) s.value = String(r.set[i]); });
      if (pending && equal(r,pending)) {
        const saved = rebooting;
        clearPending();
        notify(saved ? '已保存并重启，双端已确认功率' : '双端功率已确认，保存后下次开机沿用');
      }
      render();
    },
    onParams(p) {
      if (![0,1].includes(p.props_out)) return false;
      const individual = waitingLayout !== null;
      layout = p.props_out;
      if (individual) {
        notify(layout === waitingLayout ? '飞控已确认安装方案，保存后下次开机沿用' : '飞控未切换安装方案');
        clearPending();
      }
      render();
      return individual;
    },
    onReply(line) {
      if (line.startsWith('# ERR power') || line.startsWith('# ERR props_out')) {
        notify('飞控拒绝设置，请核对锁定、油门和测试状态');
        clearPending();
      }
      if (line.startsWith('# OK saved') || line.startsWith('# ERR save') || line.startsWith('# ERR disarm before save')) {
        clearTimeout(saveDeadline);
        saving = false;
        render();
        notify(line.startsWith('# OK') ? '飞控已确认保存全部当前参数' : '保存失败，请检查飞控状态');
      }
    }
  };
}
