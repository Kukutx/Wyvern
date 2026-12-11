// ---------- 手动驾驶 ----------
// 按住方向键（屏幕上的或键盘 WASD/方向键）时每 100ms 发一次 api/drive，每条只管 0.4 秒；
// 松手发 x=y=0 停车。页面卡住或断网时车会自己停。AI 或地图路线在执行时网关会拒绝（409）。
const DRIVE_EVERY_MS = 100;
const DIRS = {
  ul: [-1, 1], up: [0, 1], ur: [1, 1],
  left: [-1, 0], right: [1, 0],
  dl: [-1, -1], down: [0, -1], dr: [1, -1],
};
const DRIVE_KEYS = {
  KeyW: 'up', ArrowUp: 'up', KeyS: 'down', ArrowDown: 'down',
  KeyA: 'left', ArrowLeft: 'left', KeyD: 'right', ArrowRight: 'right',
};
const pointerDir = new Map();   // 屏幕按钮：指针 id → 方向
const keysDown = new Set();
let driveTimer = 0;
let driveInFlight = false;
let driveRefused = false;
let driveWasMoving = false;
let driveBlocked = false;      // 上一条回复里前方是否有障碍，刚挡住时振动一下

function driveVector() {
  let x = 0;
  let y = 0;
  pointerDir.forEach(d => { x += DIRS[d][0]; y += DIRS[d][1]; });
  keysDown.forEach(k => { const d = DIRS[DRIVE_KEYS[k]]; x += d[0]; y += d[1]; });
  x = clamp(x, -1, 1);
  y = clamp(y, -1, 1);
  // 原地转向用满量程；边走边转时转向减半，弧线更好控制
  return [Math.round(x * (y ? 50 : 100)), y * 100];
}

function renderDrivePad() {
  const active = new Set(pointerDir.values());
  keysDown.forEach(k => active.add(DRIVE_KEYS[k]));
  $$('#drivePad [data-dir]').forEach(b => b.classList.toggle('on', active.has(b.dataset.dir)));
}

function driveTick() {
  const [x, y] = driveVector();
  const moving = x !== 0 || y !== 0;
  if (!moving) {
    clearInterval(driveTimer);
    driveTimer = 0;
    driveRefused = false;
    if (driveWasMoving) {
      driveWasMoving = false;
      api('api/drive', { x: 0, y: 0, speed: S.get('driveSpeed') }, 1500).catch(() => api('api/stop', {}, 1500).catch(() => {}));
    }
    return;
  }
  if (driveInFlight || driveRefused) return;
  driveInFlight = true;
  driveWasMoving = true;
  api('api/drive', { x, y, speed: S.get('driveSpeed') }, 1500).then(r => {
    if (!r || !r.status) return;
    if (r.status.blocked && !driveBlocked) buzz([70, 50, 70]);
    driveBlocked = !!r.status.blocked;
    renderStatus(Object.assign({}, lastStatus || {}, { status: r.status }));
  }, err => {
    const code = err.body && err.body.code;
    if (code === 'busy') {
      driveRefused = true;
      toast(t('err_busy'), true);
    }
  }).finally(() => { driveInFlight = false; });
}

function driveUpdate() {
  renderDrivePad();
  if (!driveTimer) {
    driveTick();
    driveTimer = setInterval(driveTick, DRIVE_EVERY_MS);
  }
}

function driveReleaseAll() {
  if (!pointerDir.size && !keysDown.size) return;
  pointerDir.clear();
  keysDown.clear();
  driveUpdate();
}

$$('#drivePad [data-dir]').forEach(b => {
  b.addEventListener('pointerdown', e => {
    e.preventDefault();
    b.setPointerCapture(e.pointerId);
    pointerDir.set(e.pointerId, b.dataset.dir);
    buzz(8);
    driveUpdate();
  });
  const up = e => { if (pointerDir.delete(e.pointerId)) driveUpdate(); };
  b.addEventListener('pointerup', up);
  b.addEventListener('pointercancel', up);
  b.addEventListener('lostpointercapture', up);
  b.addEventListener('contextmenu', e => e.preventDefault());
});
$('#driveStop').addEventListener('click', () => { driveReleaseAll(); emergencyStop(); });

// 键盘：焦点不在输入框、设置没打开、驾驶面板显示时才响应
const typing = () => {
  const a = document.activeElement;
  if (!a) return false;
  // 分段选择（radiogroup）用方向键切换选项，不能同时开车
  // 地图有焦点时方向键移动光标，WASD 也不开车
  return a.tagName === 'TEXTAREA' || a.tagName === 'INPUT' || a.tagName === 'SELECT' || a.isContentEditable ||
    !!a.closest('[role=radiogroup]') || (a.id === 'map' && a.matches(':focus-visible'));
};
addEventListener('keydown', e => {
  if (!DRIVE_KEYS[e.code] || e.altKey || e.ctrlKey || e.metaKey || typing() || $('#settings').open || $('#driveCard').hidden) return;
  e.preventDefault();
  // 按住不放时的自动重复不算新按下：急停清掉按键后，要松开再按才会重新开
  if (e.repeat || keysDown.has(e.code)) return;
  keysDown.add(e.code);
  driveUpdate();
});
addEventListener('keyup', e => { if (keysDown.delete(e.code)) driveUpdate(); });
addEventListener('blur', driveReleaseAll);
document.addEventListener('visibilitychange', () => { if (document.hidden) driveReleaseAll(); });

const driveSeg = bindSeg($('#driveSpeed'), String(S.get('driveSpeed')), v => S.set('driveSpeed', +v));
S.on(k => { if (k === 'driveSpeed') driveSeg(String(S.get('driveSpeed'))); });

hooks.info.push(i => {
  // 老版本网关没有 api/drive；用户也可以在设置里隐藏
  $('#driveCard').hidden = !i.drive_lease_ms || !S.get('showDrive');
  if ($('#driveCard').hidden) driveReleaseAll();
});
hooks.status.push(s => {
  // AI 或路线在执行时按钮变灰，提示现在不能手动开
  const locked = !!s.task;
  $('#drivePad').classList.toggle('locked', locked);
  $('#driveNote').hidden = !locked;
  $('#driveHint').hidden = locked;
});
