// 小车遥控页。
// 指令格式与固件一致："x,y,速度档,避障"；x、y 为 -100..100（右、前为正），速度 0..100，避障 1/0。
// 只在有输入时发指令：内容变化时最快 30ms 一发，不变时每 100ms 发心跳；松手发一次停车后就不再发，
// 这样页面开着也不会覆盖 AI 网关的动作指令。固件超过 FAILSAFE_MS（500ms）收不到心跳会自己停车。
// 优先走 WebSocket（81 端口），连不上时改用 HTTP；经 Velxio 网关等代理访问时只用 HTTP。

const SEND_MIN_MS = 30;
const HEARTBEAT_MS = 100;
const POLL_MS = 300;
const POLL_DOWN_MS = 1000;
const HTTP_TIMEOUT_MS = 1500;
const WS_STALE_MS = 2500;     // 固件每 200ms 推一次状态，这么久没消息就认为连接已僵死
const DIST_FULL_CM = 200;     // 距离条满格对应的距离
const TOKEN_KEY = 'wyvern.car.token';

const S = createStore(STORE_KEY, {
  lang: { def: 'auto', values: ['auto', 'zh', 'en', 'it'] },
  theme: { def: 'auto', values: ['auto', 'dark', 'light'] },
  accent: { def: 'teal', values: ['teal', 'blue', 'violet', 'amber', 'pink'] },
  layout: { def: 'joystick', values: ['joystick', 'split', 'tank', 'buttons'] },
  floating: { def: false },
  lefty: { def: false },
  steer: { def: 80, min: 30, max: 100 },
  expo: { def: 30, min: 0, max: 100 },
  haptics: { def: true },
  speed: { def: 70, min: 20, max: 100 },
});

// ---------- 地址 ----------
// 相对当前页面目录拼接口地址，经 /api/gateway/<id> 这类代理路径访问时也对（不论末尾有没有斜杠）
const BASE = location.pathname.replace(/[^/]*\.[^/]*$/, '').replace(/\/?$/, '/');
const qs = new URLSearchParams(location.search);
let WS_PORT = qs.has('ws')
  ? (parseInt(qs.get('ws'), 10) || 0)
  : (location.protocol === 'http:' && BASE === '/' && (location.port === '' || location.port === '80') ? 81 : 0);
let token = readToken(localStorage, TOKEN_KEY);

// ---------- 状态 ----------
const app = $('#app');
const ctl = { avoid: true };
let info = {};                 // /api/info（固件提供时）
let st = null;                 // 最近一次状态
let lastSent = '';
let lastSentAt = 0;
let lastMoveAt = -1e9;
let wasMoving = false;
let stopAfterBusy = false;
let wasBlocked = false;
const startAt = performance.now();

// auth：口令缺失或错误（401/429），此时暂停一切请求，免得反复用错口令触发固件的锁定
// forbidden：家庭网络里固件没设口令，只能看不能控（403）
const link = { ws: null, wsOpen: false, wsTries: 0, wsTimer: 0, wsMsgAt: 0, httpBusy: false, httpOkAt: -1e9, pollAt: 0, rtt: 0, auth: false, forbidden: false, infoTried: false };

const buzz = p => { if (S.get('haptics')) vibrate(p); };
const cmd = (x, y) => [x, y, S.get('speed'), ctl.avoid ? 1 : 0].join(',');

// ---------- 连接 ----------
function connectWs() {
  clearTimeout(link.wsTimer);
  if (!WS_PORT || document.hidden || link.ws || link.auth) return;
  let ws;
  try {
    ws = new WebSocket('ws://' + location.hostname + ':' + WS_PORT + '/' + (token ? '?token=' + encodeURIComponent(token) : ''));
  } catch (e) {
    scheduleWs();
    return;
  }
  link.ws = ws;
  ws.onopen = () => { link.wsOpen = true; link.wsTries = 0; link.wsMsgAt = performance.now(); renderLink(); };
  ws.onmessage = ev => {
    link.wsMsgAt = performance.now();
    let msg;
    try { msg = JSON.parse(ev.data); } catch (e) { return; }
    // 鉴权失败时固件先发 {"error": "..."} 再断开
    if (msg && msg.error && msg.l === undefined) { link.auth = true; renderLink(); return; }
    onStatus(msg);
  };
  ws.onclose = () => {
    if (link.ws !== ws) return;
    link.ws = null;
    link.wsOpen = false;
    renderLink();
    if (!link.auth) scheduleWs();
  };
  ws.onerror = () => { try { ws.close(); } catch (e) { /* 已关闭 */ } };
}

function scheduleWs() {
  clearTimeout(link.wsTimer);
  const delay = Math.min(8000, 500 * Math.pow(2, link.wsTries++));
  link.wsTimer = setTimeout(connectWs, delay);
}

function dropWs() {
  const ws = link.ws;
  link.ws = null;
  link.wsOpen = false;
  if (ws) { ws.onclose = null; try { ws.close(); } catch (e) { /* 已关闭 */ } }
}

function wsReady() { return link.wsOpen && link.ws && link.ws.readyState === 1; }

// 所有 HTTP 请求都带 X-Wyvern 头（固件据此拒绝跨站请求）；有口令时附在查询参数里
function httpGet(path, timeout) {
  const url = BASE + path + (token ? (path.includes('?') ? '&' : '?') + 'token=' + encodeURIComponent(token) : '');
  const t0 = performance.now();
  return fetchJson(url, { headers: { 'X-Wyvern': '1' } }, timeout || HTTP_TIMEOUT_MS).then(body => {
    link.rtt = Math.round(performance.now() - t0);
    link.httpOkAt = performance.now();
    link.auth = false;
    if (path.startsWith('drive')) link.forbidden = false;
    if (!link.infoTried) loadInfo();
    return body;
  }, err => {
    if (err.status === 401 || err.status === 429) { link.auth = true; dropWs(); }
    else if (err.status === 403 && path.startsWith('drive')) link.forbidden = true;
    throw err;
  });
}

const INFO_RETRY_MS = 3000;
let infoTimer = 0;

function loadInfo() {
  clearTimeout(infoTimer);
  link.infoTried = true;
  httpGet('api/info', 2500).then(i => {
    info = i || {};
    // 固件明确说没有 WebSocket（仿真模式）时不再尝试连接
    if (info.features && info.features.ws === 0 && !qs.has('ws')) { WS_PORT = 0; dropWs(); clearTimeout(link.wsTimer); }
    renderStatus();
  }, err => {
    // 旧固件没有这个接口（404）就算了；暂时连不上时过一会儿再取（走 WebSocket 时不会有别的 HTTP 请求触发它）
    if (err.status === 404) return;
    infoTimer = setTimeout(() => {
      if (document.hidden || link.auth) link.infoTried = false;   // 回到前台或口令改好后再取
      else loadInfo();
    }, INFO_RETRY_MS);
  });
}

const limit = (k, def) => +((info.limits && info.limits[k]) || info[k]) || def;

function transmit(c, now) {
  if (link.auth) return;
  if (wsReady()) {
    link.ws.send(c);
  } else {
    if (link.httpBusy) return;
    link.httpBusy = true;
    httpGet('drive?c=' + encodeURIComponent(c)).then(onStatus, () => {}).finally(() => {
      link.httpBusy = false;
      if (stopAfterBusy) { stopAfterBusy = false; if (!wasMoving) sendStop(); }
      renderLink();
    });
  }
  lastSent = c;
  lastSentAt = now;
}

// 停车指令必须送达：WebSocket 直接发；HTTP 失败时重试几次，正在发的移动指令回来后再补发一次
function sendStop() {
  const c = cmd(0, 0);
  lastSent = c;
  lastSentAt = performance.now();
  if (wsReady()) { link.ws.send(c); return; }
  if (link.auth) return;
  if (link.httpBusy) stopAfterBusy = true;
  let tries = 3;
  const attempt = () => {
    httpGet('drive?c=' + encodeURIComponent(c)).then(onStatus, () => {
      if (--tries > 0 && !wasMoving) setTimeout(attempt, 150);
    }).finally(renderLink);
  };
  attempt();
}

function poll(now) {
  if (document.hidden || link.httpBusy || link.auth || now - link.pollAt < (now - link.httpOkAt < 2000 ? POLL_MS : POLL_DOWN_MS)) return;
  link.pollAt = now;
  link.httpBusy = true;
  httpGet('status').then(onStatus, () => {}).finally(() => { link.httpBusy = false; renderLink(); });
}

function linkState() {
  const now = performance.now();
  if (link.auth) return 'auth';
  if (wsReady()) return 'ws';
  if (now - link.httpOkAt < 2000) return link.forbidden ? 'forbidden' : 'http';
  return now - startAt < 4000 ? 'connecting' : 'down';
}

let shownLink = '';
function renderLink(force) {
  const s = linkState();
  const text = {
    ws: t('linkWs'),
    http: t('linkHttp', { ms: link.rtt }),
    connecting: t('linkConnecting'),
    down: t('linkDown'),
    auth: t('linkAuth'),
    forbidden: t('linkForbidden'),
  }[s];
  const key = s + text;
  if (key === shownLink && !force) return;
  shownLink = key;
  const pill = $('#link');
  pill.textContent = text;
  pill.title = text;
  pill.dataset.state = { ws: 'ok', http: link.rtt > 300 ? 'warn' : 'ok', connecting: 'busy', down: 'bad', auth: 'bad', forbidden: 'warn' }[s];
  app.classList.toggle('offline', s === 'down' || s === 'auth');
  const banner = $('#banner');
  banner.hidden = s !== 'down' && s !== 'auth' && s !== 'forbidden';
  $('#bannerBtn').hidden = s === 'forbidden';
  if (s === 'forbidden') $('#bannerText').textContent = t('bannerForbidden');
  if (s === 'down') {
    $('#bannerText').textContent = t('bannerDown');
    $('#bannerBtn').textContent = t('retry');
  } else if (s === 'auth') {
    $('#bannerText').textContent = t('bannerAuth');
    $('#bannerBtn').textContent = t('enterToken');
  }
}

$('#bannerBtn').addEventListener('click', () => {
  if (linkState() === 'auth') {
    $('#setBtn').click();
    setTimeout(() => $('#optToken').focus(), 50);
  } else {
    link.wsTries = 0;
    link.pollAt = 0;
    dropWs();
    connectWs();
  }
});

// ---------- 状态显示 ----------
let renderQueued = false;
function onStatus(s) {
  if (!s || typeof s !== 'object') return;
  st = s;
  if (!renderQueued) {
    renderQueued = true;
    requestAnimationFrame(() => { renderQueued = false; renderStatus(); });
  }
}

function renderStatus() {
  if (!st) return;
  const obst = limit('obstacle_cm', 20);
  const d = typeof st.d === 'number' && st.d >= 0 ? st.d : null;
  const tile = $('#distTile');
  $('#dist').textContent = d == null ? '--' : Math.round(d);
  $('#distBar').style.width = (d == null ? 0 : clamp(d / DIST_FULL_CM, 0, 1) * 100) + '%';
  $('#distMark').style.left = clamp(obst / DIST_FULL_CM, 0, 1) * 100 + '%';
  tile.dataset.zone = d == null ? 'none' : d < obst ? 'bad' : d < obst * 2.5 ? 'warn' : 'ok';
  const blocked = !!st.b;
  tile.classList.toggle('alert', blocked);
  if (blocked && !wasBlocked) { buzz([70, 50, 70]); announce(t('blocked')); }
  wasBlocked = blocked;

  const full = +info.max_duty || 255;
  const wheel = (v, bar, label) => {
    const p = Math.round(clamp((+v || 0) / full, -1, 1) * 100);
    bar.style.height = Math.abs(p) / 2 + '%';
    bar.classList.toggle('rev', p < 0);
    label.textContent = p + '%';
    return p;
  };
  const l = wheel(st.l, $('#wl'), $('#wlv'));
  const r = wheel(st.r, $('#wr'), $('#wrv'));
  $('#wheelSr').textContent = t('wheelsSr', { l, r });

  const bat = $('#batTile');
  bat.hidden = typeof st.bat !== 'number';
  if (!bat.hidden) {
    $('#bat').textContent = st.bat.toFixed(1);
    // 固件给了分级就用固件的（阈值在 config.h），否则按 2 节锂电粗略估计
    const lvl = st.batl;
    bat.dataset.zone = lvl === 'critical' ? 'bad' : lvl === 'low' ? 'warn' : lvl === 'ok' ? 'ok' : st.bat < 6.4 ? 'bad' : st.bat < 6.8 ? 'warn' : 'ok';
  }

  // 别人（AI 网关、串口）在控制时提示一下，免得以为车失控
  const tag = $('#remote');
  const remote = (+st.rem || 0) > 0 && !wasMoving && performance.now() - lastMoveAt > 700;
  const mode = typeof st.mode === 'string' && st.mode !== 'manual' ? st.mode : '';
  const goal = st.goal && st.goal.st === 'run' ? st.goal : null;
  let text = '';
  if (goal) text = t('goalRun', { k: STRINGS['goal_' + goal.k] ? t('goal_' + goal.k) : goal.k, p: Math.round((+goal.p || 0) / 10) });
  else if (st.scan) text = t('scanning');
  else if (mode) text = t('mode', { m: STRINGS['mode_' + mode] ? t('mode_' + mode) : mode });
  else if (remote) text = t('remoteActive');
  tag.hidden = !text;
  tag.textContent = text;
  renderLine();
}

// ---------- 循迹（装了循迹传感器时） ----------
// 固件要求调用方每 1.5 秒内带请求头读一次 /api/status 续期，否则自动停；本页开始的循迹每 0.6 秒读一次。
// 推摇杆、按停车都会结束循迹（固件收到移动或停车指令就退出循迹模式）。
const LINE_LEASE_MS = 600;
let lineTimer = 0;
let lineMine = false;
let lastLineSt = '';

function lineLease(on) {
  clearInterval(lineTimer);
  lineTimer = on ? setInterval(() => httpGet('api/status').then(onStatus, () => {}), LINE_LEASE_MS) : 0;
  lineMine = on;
}

function renderLine() {
  const btn = $('#lineBtn');
  btn.hidden = !(info.features && info.features.line);
  const on = st.mode === 'line';
  btn.setAttribute('aria-pressed', String(on));
  const bits = st.line ? +st.line.s || 0 : 0;     // bit2 左、bit1 中、bit0 右
  $$('i', btn).forEach((d, i) => d.classList.toggle('on', !!(bits & (4 >> i))));
  const state = st.line ? String(st.line.st) : '';
  if (lineMine && !on) {
    if (lastLineSt === 'run' && state === 'lost') { toast(t('lineLost'), true); buzz([70, 50, 70]); }
    else if (lastLineSt === 'run' && state === 'done') toast(t('lineDone'));
    lineLease(false);
  }
  lastLineSt = state;
}

$('#lineBtn').addEventListener('click', () => {
  buzz(8);
  if (st && st.mode === 'line') {
    lineLease(false);
    httpGet('api/stop').then(onStatus, () => {});
    return;
  }
  releaseAll();
  const q = 'api/line?speed=' + S.get('speed') + '&ms=' + limit('line_max_ms', 60000);
  httpGet(q).then(s => { lineLease(true); onStatus(s); }, () => toast(t('lineFail'), true));
});

// ---------- 摇杆 ----------
class Stick {
  constructor(el, onUse) {
    this.el = el;
    this.axis = el.dataset.axis;
    this.base = $('.base', el);
    this.knob = $('.knob', el);
    this.id = null;
    this.x = 0;
    this.y = 0;
    this.onUse = onUse;
    el.addEventListener('pointerdown', e => this.down(e));
    el.addEventListener('pointermove', e => { if (e.pointerId === this.id) this.move(e); });
    ['pointerup', 'pointercancel', 'lostpointercapture'].forEach(type =>
      el.addEventListener(type, e => { if (e.pointerId === this.id) this.reset(); }));
    el.addEventListener('contextmenu', e => e.preventDefault());
  }

  get active() { return this.id !== null; }

  down(e) {
    if (this.id !== null || (e.pointerType === 'mouse' && e.button !== 0)) return;
    e.preventDefault();
    this.id = e.pointerId;
    try { this.el.setPointerCapture(e.pointerId); } catch (err) { /* 指针已失效 */ }
    if (this.el.classList.contains('floating')) {
      // 浮动摇杆：底座移到按下的位置（保证整个底座在区域内）
      const z = this.el.getBoundingClientRect();
      const half = this.base.offsetWidth / 2;
      this.el.style.setProperty('--fx', clamp(e.clientX - z.left, half, z.width - half) + 'px');
      this.el.style.setProperty('--fy', clamp(e.clientY - z.top, half, z.height - half) + 'px');
    }
    const b = this.base.getBoundingClientRect();
    const k = this.knob.getBoundingClientRect();
    this.cx = b.left + b.width / 2;
    this.cy = b.top + b.height / 2;
    this.range = Math.max(1, this.axis === 'y' ? (b.height - k.height) / 2 : (b.width - k.width) / 2);
    this.el.classList.add('active');
    this.move(e);
    buzz(8);
    this.onUse();
  }

  move(e) {
    let dx = this.axis === 'y' ? 0 : e.clientX - this.cx;
    let dy = this.axis === 'x' ? 0 : e.clientY - this.cy;
    const len = Math.hypot(dx, dy);
    if (len > this.range) { dx *= this.range / len; dy *= this.range / len; }
    this.knob.style.transform = 'translate(' + dx.toFixed(1) + 'px,' + dy.toFixed(1) + 'px)';
    this.x = dx / this.range;
    this.y = -dy / this.range;
  }

  reset() {
    if (this.id !== null) { try { this.el.releasePointerCapture(this.id); } catch (e) { /* 已释放 */ } }
    this.id = null;
    this.x = 0;
    this.y = 0;
    this.el.classList.remove('active');
    this.knob.style.transform = '';
    this.el.style.removeProperty('--fx');
    this.el.style.removeProperty('--fy');
  }
}

const sticks = {};
[['main', '#stMain'], ['throttle', '#stThrottle'], ['steer', '#stSteer'], ['left', '#stLeft'], ['right', '#stRight']]
  .forEach(([k, sel]) => { sticks[k] = new Stick($(sel), keepAwake); });

// ---------- 方向键（屏幕按钮） ----------
const dirs = new Set();
$$('#dpad button').forEach(b => {
  const dir = b.dataset.dir;
  const on = e => {
    e.preventDefault();
    try { b.setPointerCapture(e.pointerId); } catch (err) { /* 指针已失效 */ }
    dirs.add(dir);
    b.classList.add('on');
    buzz(8);
    keepAwake();
  };
  const off = () => { dirs.delete(dir); b.classList.remove('on'); };
  b.addEventListener('pointerdown', on);
  ['pointerup', 'pointercancel', 'lostpointercapture'].forEach(type => b.addEventListener(type, off));
  b.addEventListener('contextmenu', e => e.preventDefault());
});

// ---------- 键盘 ----------
const keys = new Set();
const KEYMAP = { ArrowUp: 'up', KeyW: 'up', ArrowDown: 'down', KeyS: 'down', ArrowLeft: 'left', KeyA: 'left', ArrowRight: 'right', KeyD: 'right' };
const typing = e => e.target.closest && e.target.closest('input,select,textarea,dialog,[role=radio]');

addEventListener('keydown', e => {
  if (typing(e) || e.ctrlKey || e.metaKey || e.altKey) return;
  const k = KEYMAP[e.code];
  if (k) { keys.add(k); e.preventDefault(); return; }
  if (e.code === 'Space' || e.key === 'Escape') { e.preventDefault(); hardStop(); return; }
  if (e.key === '+' || e.key === '=') setSpeed(S.get('speed') + 10);
  else if (e.key === '-' || e.key === '_') setSpeed(S.get('speed') - 10);
  else if (e.key === '1' || e.key === '2' || e.key === '3') setSpeed([30, 60, 100][+e.key - 1]);
});
addEventListener('keyup', e => { const k = KEYMAP[e.code]; if (k) keys.delete(k); });

const dirVec = set => ({
  x: (set.has('right') ? 1 : 0) - (set.has('left') ? 1 : 0),
  y: (set.has('up') ? 1 : 0) - (set.has('down') ? 1 : 0),
});

// ---------- 手柄（Gamepad API，标准布局） ----------
// 左摇杆或十字键行驶，B 停车，LB / RB 调速
let padIndex = null;
let padPrev = [];
addEventListener('gamepadconnected', e => { padIndex = e.gamepad.index; toast(t('padConnected')); });
addEventListener('gamepaddisconnected', e => { if (e.gamepad.index === padIndex) { padIndex = null; toast(t('padLost')); } });

function readPad() {
  if (padIndex === null || !navigator.getGamepads) return null;
  const gp = navigator.getGamepads()[padIndex];
  if (!gp) return null;
  const pressed = i => !!(gp.buttons[i] && gp.buttons[i].pressed);
  const edge = i => pressed(i) && !padPrev[i];
  if (edge(1)) hardStop();
  if (edge(4)) setSpeed(S.get('speed') - 10);
  if (edge(5)) setSpeed(S.get('speed') + 10);
  padPrev = gp.buttons.map(b => b.pressed);
  const dx = (pressed(15) ? 1 : 0) - (pressed(14) ? 1 : 0);
  const dy = (pressed(12) ? 1 : 0) - (pressed(13) ? 1 : 0);
  if (dx || dy) return { x: dx, y: dy };
  let ax = gp.axes[0] || 0;
  let ay = -(gp.axes[1] || 0);
  const mag = Math.hypot(ax, ay);
  const DZ = 0.15;   // 手柄摇杆普遍有漂移
  if (mag < DZ) return null;
  const k = Math.min(1, (mag - DZ) / (1 - DZ)) / mag;
  ax *= k;
  ay *= k;
  return { x: ax, y: ay };
}

// ---------- 输入 → 指令 ----------
// 多个来源时按优先级取第一个：屏幕控件 > 手柄 > 键盘
function readInput() {
  if (sticks.main.active) return { x: sticks.main.x, y: sticks.main.y };
  if (sticks.throttle.active || sticks.steer.active) return { x: sticks.steer.x, y: sticks.throttle.y };
  if (sticks.left.active || sticks.right.active) return { tank: [sticks.left.y, sticks.right.y] };
  if (dirs.size) return dirVec(dirs);
  const p = readPad();
  if (p) return p;
  if (keys.size) return dirVec(keys);
  return null;
}

// 精细控制曲线：e=0 线性，e 越大中段越平缓、末端仍能到满
const expo = v => { const e = S.get('expo') / 100; return (1 - e) * v + e * v * v * v; };

function shape(inp) {
  if (!inp) return [0, 0];
  let x, y;
  if (inp.tank) {
    // 坦克模式：两条油门分别是左右轮，换算成固件的 x/y（l = y + x，r = y - x）
    const l = expo(inp.tank[0]);
    const r = expo(inp.tank[1]);
    y = (l + r) / 2;
    x = (l - r) / 2;
  } else {
    x = expo(inp.x) * S.get('steer') / 100;
    y = expo(inp.y);
  }
  return [Math.round(clamp(x, -1, 1) * 100), Math.round(clamp(y, -1, 1) * 100)];
}

function tick() {
  const now = performance.now();
  const [x, y] = shape(readInput());
  const moving = x !== 0 || y !== 0;
  if (moving) {
    const c = cmd(x, y);
    const due = c !== lastSent ? now - lastSentAt >= SEND_MIN_MS : now - lastSentAt >= HEARTBEAT_MS;
    if (due) transmit(c, now);
    wasMoving = true;
    lastMoveAt = now;
  } else if (wasMoving) {
    wasMoving = false;
    sendStop();
  } else if (!wsReady()) {
    poll(now);
  }
  // WebSocket 开着但很久没收到推送：多半是信号差导致的半开连接，主动断开重连
  if (wsReady() && now - link.wsMsgAt > WS_STALE_MS) { dropWs(); scheduleWs(); }
  renderLink();
}
setInterval(tick, 20);

// 松开所有输入；如果这个页面正在开车就发一次停车。页面没在开车时不发，免得打断 AI 网关的动作。
function releaseAll() {
  Object.values(sticks).forEach(s => s.reset());
  dirs.clear();
  keys.clear();
  $$('#dpad .on').forEach(b => b.classList.remove('on'));
  if (wasMoving) {
    wasMoving = false;
    sendStop();
  }
}

// 明确的停车操作（停车按钮、空格、手柄 B 键）：不管谁在开，都停
function hardStop() {
  releaseAll();
  sendStop();
  // 停车指令 0,0 不会让固件退出循迹，循迹中要另外调用 /api/stop
  if (lineMine || (st && st.mode === 'line')) {
    lineLease(false);
    httpGet('api/stop').then(onStatus, () => {});
  }
}

$('#stop').addEventListener('click', () => {
  hardStop();
  // 再发一次急停接口：跳过斜坡立即刹车，也会打断 AI 网关正在执行的动作
  httpGet('api/stop').then(onStatus, () => {});
  buzz(30);
});

// 切到后台、锁屏、窗口失焦（按键可能收不到松开事件）时立即停车
document.addEventListener('visibilitychange', () => {
  if (document.hidden) {
    releaseAll();
    if (lineMine) { lineLease(false); httpGet('api/stop').catch(() => {}); }
    return;
  }
  keepAwake();
  link.wsTries = 0;
  connectWs();
  if (!link.infoTried) loadInfo();
});
addEventListener('pagehide', releaseAll);
addEventListener('blur', releaseAll);
addEventListener('online', () => { link.wsTries = 0; connectWs(); });

// ---------- 速度、避障 ----------
const speedSeg = bindSeg($('#speedSeg'), null, v => setSpeed(+v));
function setSpeed(v) { S.set('speed', clamp(Math.round(v / 5) * 5, 20, 100)); }
function renderSpeed() {
  const v = S.get('speed');
  setRange($('#speed'), v);
  $('#speedVal').textContent = v + '%';
  speedSeg([30, 60, 100].includes(v) ? v : null);
}
$('#speed').addEventListener('input', e => setSpeed(+e.target.value));

$('#avoid').addEventListener('change', e => {
  ctl.avoid = e.target.checked;
  renderAvoid();
  if (!ctl.avoid) toast(t('avoidOffToast'), true);
});
function renderAvoid() {
  $('.avoid').classList.toggle('off', !ctl.avoid);
  $('#avoidHint').textContent = t(ctl.avoid ? 'avoidOn' : 'avoidOff');
}

// ---------- 屏幕常亮、全屏 ----------
let wakeLock = null;
function keepAwake() {
  if (!('wakeLock' in navigator) || wakeLock || document.hidden) return;
  navigator.wakeLock.request('screen').then(l => {
    wakeLock = l;
    l.addEventListener('release', () => { wakeLock = null; });
  }, () => { /* 非安全上下文（http）下不可用 */ });
}

const fsBtn = $('#fsBtn');
const root = document.documentElement;
fsBtn.hidden = !root.requestFullscreen || matchMedia('(display-mode: standalone)').matches;
fsBtn.addEventListener('click', () => {
  if (document.fullscreenElement) document.exitFullscreen();
  else root.requestFullscreen({ navigationUI: 'hide' }).catch(() => {});
});
document.addEventListener('fullscreenchange', () => {
  $('use', fsBtn).setAttribute('href', document.fullscreenElement ? '#i-shrink' : '#i-expand');
});

// ---------- 布局 ----------
function applyLayout() {
  const L = S.get('layout');
  app.dataset.layout = L;
  $$('#pad [data-for]').forEach(el => { el.hidden = el.dataset.for !== L; });
  const lefty = S.get('lefty');
  const slots = { split: lefty ? ['#stSteer', '#stThrottle'] : ['#stThrottle', '#stSteer'], tank: ['#stLeft', '#stRight'] }[L];
  $$('#pad .slot1, #pad .slot2').forEach(el => el.classList.remove('slot1', 'slot2'));
  if (slots) { $(slots[0]).classList.add('slot1'); $(slots[1]).classList.add('slot2'); }
  $('#stMain').classList.toggle('floating', S.get('floating'));
  $('#floatField').hidden = L !== 'joystick';
  $('#leftyField').hidden = L !== 'split';
  $('#layoutHint').textContent = t('hint_' + L);
  releaseAll();
}

// ---------- 设置面板 ----------
const dlg = $('#settings');
bindDialog(dlg, $('#setBtn'), () => { releaseAll(); renderAbout(); $('#optToken').value = token; });
const segs = {
  layout: bindSeg($('#layoutSeg'), S.get('layout'), v => S.set('layout', v)),
  theme: bindSeg($('#themeSeg'), S.get('theme'), v => S.set('theme', v)),
  accent: bindSeg($('#accentSeg'), S.get('accent'), v => S.set('accent', v)),
};
const bindSwitch = (sel, key) => {
  const el = $(sel);
  el.checked = S.get(key);
  el.addEventListener('change', () => S.set(key, el.checked));
};
bindSwitch('#optFloating', 'floating');
bindSwitch('#optLefty', 'lefty');
bindSwitch('#optHaptics', 'haptics');
$('#hapticField').hidden = !navigator.vibrate;
const bindRange = (sel, key) => {
  const el = $(sel);
  const out = $('#' + key + 'Val');
  const render = () => { setRange(el, S.get(key)); out.textContent = S.get(key) + '%'; };
  el.addEventListener('input', () => { S.set(key, +el.value); render(); });
  render();
  return render;
};
const ranges = { steer: bindRange('#optSteer', 'steer'), expo: bindRange('#optExpo', 'expo') };
$('#optLang').value = S.get('lang');
$('#optLang').addEventListener('change', e => S.set('lang', e.target.value));

$('#tokenForm').addEventListener('submit', e => {
  e.preventDefault();
  token = $('#optToken').value.trim();
  saveToken(localStorage, TOKEN_KEY, token);
  link.auth = false;
  link.wsTries = 0;
  dropWs();
  connectWs();
  loadInfo();
  toast(t('tokenSaved'));
});

$('#resetBtn').addEventListener('click', () => { S.reset(); toast(t('resetDone')); });

function renderAbout() {
  const rows = [
    [t('aboutLink'), $('#link').textContent],
    [t('aboutIp'), (st && st.ip) || '—'],
  ];
  if (info.fw) rows.push([t('aboutFw'), info.fw]);
  if (info.features) {
    const on = Object.keys(info.features).filter(k => info.features[k]);
    rows.push([t('aboutFeatures'), on.map(k => (STRINGS['feat_' + k] ? t('feat_' + k) : k)).join(', ') || '—']);
  }
  rows.push([t('aboutPage'), BUILD]);
  const dl = $('#about');
  dl.textContent = '';
  rows.forEach(([k, v]) => {
    const dt = document.createElement('dt');
    const dd = document.createElement('dd');
    dt.textContent = k;
    dd.textContent = v;
    dl.append(dt, dd);
  });
}

function refreshTexts() {
  applyLang(resolveLang(S.get('lang')));
  renderLink(true);
  renderAvoid();
  renderStatus();
  $('#layoutHint').textContent = t('hint_' + S.get('layout'));
}

S.on(k => {
  if (k === 'lang') refreshTexts();
  else if (k === 'theme' || k === 'accent') { applyTheme(S.get('theme'), S.get('accent')); segs[k](S.get(k)); }
  else if (k === 'layout' || k === 'floating' || k === 'lefty') {
    applyLayout();
    segs.layout(S.get('layout'));
    $('#optFloating').checked = S.get('floating');
    $('#optLefty').checked = S.get('lefty');
  } else if (k === 'speed') renderSpeed();
  else if (k === 'haptics') $('#optHaptics').checked = S.get('haptics');
  else if (ranges[k]) ranges[k]();
  if (k === 'lang') $('#optLang').value = S.get('lang');
});
mqLight.addEventListener('change', () => applyTheme(S.get('theme'), S.get('accent')));

// ---------- 启动 ----------
applyTheme(S.get('theme'), S.get('accent'));
refreshTexts();
applyLayout();
renderSpeed();
connectWs();
loadInfo();      // 能力（循迹按钮、避障阈值等）不依赖连接方式，开页就取一次
