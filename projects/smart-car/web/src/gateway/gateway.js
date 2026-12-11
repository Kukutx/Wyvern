// AI 网关页：打字或说话下指令，实时显示模型执行的每一步、小车状态和模拟器地图。
// 接口（同源，见 ai-bridge/wyvern_ai/web.py）：
//   GET  api/status  小车状态、本轮已执行的步骤、是否正在执行
//   GET  api/info    模型、小车地址、模拟器墙体
//   POST api/chat    {text} → {reply, steps}
//   POST api/stop    急停（不需要口令）
//   POST api/reset   清空对话记忆
// 网关监听局域网地址时需要口令：链接里的 #token= 会被读入，之后放在 X-Token 请求头里。

const TOKEN_KEY = 'wyvern.gateway.token';
const LOG_KEY = 'wyvern.gateway.log';
const LOG_MAX = 120;
const DIST_FULL_CM = 200;

const S = createStore(STORE_KEY, {
  lang: { def: 'auto', values: ['auto', 'zh', 'en', 'it'] },
  theme: { def: 'auto', values: ['auto', 'dark', 'light'] },
  accent: { def: 'teal', values: ['teal', 'blue', 'violet', 'amber', 'pink'] },
  voice: { def: 'auto', values: ['auto', 'zh', 'en', 'it'] },
  autoSend: { def: true },
  showMap: { def: true },
});

let token = readToken(localStorage, TOKEN_KEY);
let info = {};
let busy = false;
let pending = null;            // 正在执行的一轮：{ el, steps }
let lastStatus = null;
let failures = 0;
let authNeeded = false;

const log = $('#log');
const input = $('#text');

// ---------- 请求 ----------
function api(path, body, timeout) {
  const headers = { 'Content-Type': 'application/json' };
  if (token) headers['X-Token'] = token;
  const opts = body === undefined ? { headers } : { method: 'POST', headers, body: JSON.stringify(body) };
  return fetchJson(path, opts, timeout || 5000).catch(err => {
    if (err.status === 401) setAuth(true);
    throw err;
  });
}

function setAuth(on) {
  if (authNeeded === on) return;
  authNeeded = on;
  renderLink();
}

// ---------- 对话记录（刷新页面不丢，点“新对话”清空） ----------
let chatLog = [];
try { chatLog = JSON.parse(sessionStorage.getItem(LOG_KEY)) || []; } catch (e) { chatLog = []; }
const saveHistory = () => {
  chatLog = chatLog.slice(-LOG_MAX);
  try { sessionStorage.setItem(LOG_KEY, JSON.stringify(chatLog)); } catch (e) { /* 存不下就算了 */ }
};

function el(tag, cls, text) {
  const e = document.createElement(tag);
  if (cls) e.className = cls;
  if (text != null) e.textContent = text;
  return e;
}

function scrollDown() { log.scrollTop = log.scrollHeight; }

function addEntry(entry, save) {
  $('#empty').hidden = true;
  if (entry.kind === 'me') log.appendChild(el('div', 'msg me', entry.text));
  else if (entry.kind === 'ai') {
    if (entry.steps && entry.steps.length) log.appendChild(renderSteps(entry.steps));
    log.appendChild(el('div', 'msg ai', entry.text || t('noReply')));
  } else if (entry.kind === 'err') log.appendChild(el('div', 'msg err', entry.text));
  else if (entry.kind === 'note') log.appendChild(renderSteps([{ note: entry.text }]));
  if (save) { chatLog.push(entry); saveHistory(); }
  scrollDown();
}

function renderHistory() {
  $$('.log > :not(#empty)').forEach(n => n.remove());
  $('#empty').hidden = chatLog.length > 0;
  chatLog.forEach(e => addEntry(e, false));
}

// ---------- 步骤文案（后端给结构化步骤，这里按界面语言翻译） ----------
const num = v => {
  const n = Number(v);
  return isFinite(n) ? n.toLocaleString(LOCALES[currentLang()], { maximumFractionDigits: 1 }) : String(v);
};

function stepInfo(s) {
  if (s.note) return { text: s.note, cls: '' };
  const a = s.args || {};
  const r = s.result || {};
  let text;
  switch (s.name) {
    case 'move': text = t(+a.distance_cm < 0 ? 'stepBack' : 'stepMove', { cm: num(Math.abs(+a.distance_cm)) }); break;
    case 'turn': text = t(+a.degrees < 0 ? 'stepLeft' : 'stepRight', { deg: num(Math.abs(+a.degrees)) }); break;
    case 'go_to': text = t('stepGoTo', { x: num(a.x), y: num(a.y) }); break;
    case 'follow_line': text = t('stepLine', { s: num(a.seconds) }); break;
    case 'scan':
      text = t('stepScan', { a: a.from_deg, b: a.to_deg });
      if (r.most_open_angle != null) text += t('stepScanBest', { deg: num(r.most_open_angle) });
      break;
    case 'look': text = t('stepLook'); break;
    case 'get_pose': text = t('stepPose', { x: num(r.x_cm), y: num(r.y_cm), h: num(r.heading_deg) }); break;
    case 'reset_pose': text = t('stepResetPose'); break;
    case 'drive': text = t('stepDrive', { x: a.x, y: a.y, speed: a.speed, ms: a.duration_ms }); break;
    case 'stop': text = t('stepStop'); break;
    case 'wait': text = t('stepWait', { s: num(a.seconds) }); break;
    case 'get_status': {
      const d = r.car && r.car.distance_cm;
      text = t('stepStatus', { d: d == null ? '--' : num(d) });
      break;
    }
    default: text = s.name + ' ' + JSON.stringify(a);
  }
  let cls = '';
  if (r.result === 'blocked') { text += t('stepBlocked'); cls = 'warn'; }
  else if (r.result === 'aborted') { text += t('stepAborted'); cls = 'warn'; }
  else if (r.result === 'lost') { text += t('stepLost'); cls = 'warn'; }
  else if (r.ok === false) { text += t('stepFailed', { e: r.error || r.detail || '' }); cls = 'bad'; }
  return { text, cls };
}

function renderSteps(steps, ul) {
  ul = ul || el('ul', 'steps');
  ul.textContent = '';
  steps.forEach(s => {
    const i = stepInfo(s);
    ul.appendChild(el('li', i.cls, i.text));
  });
  return ul;
}

// ---------- 发送 ----------
function setBusy(on) {
  busy = on;
  $('#send').disabled = on;
  $('#send').classList.toggle('busy', on);
  $$('#chips .chip').forEach(c => { c.disabled = on; });
  if (on) {
    const steps = el('ul', 'steps');
    const typing = el('div', 'typing');
    typing.setAttribute('aria-label', t('thinking'));
    typing.append(el('i'), el('i'), el('i'));
    log.append(steps, typing);
    pending = { steps, typing, looks: 0 };
    scrollDown();
  } else if (pending) {
    pending.steps.remove();
    pending.typing.remove();
    pending = null;
  }
  schedulePoll(0);
}

function send(text) {
  text = (text || '').trim();
  if (!text || busy) return;
  stopVoice();
  input.value = '';
  autosize();
  addEntry({ kind: 'me', text }, true);
  setBusy(true);
  api('api/chat', { text }, 180000).then(data => {
    setBusy(false);
    addEntry({ kind: 'ai', text: data.reply, steps: data.steps || [] }, true);
    if ((data.steps || []).some(s => s.name === 'look')) refreshCam();
  }, err => {
    setBusy(false);
    const code = err.body && err.body.code;
    const msg = code && STRINGS['err_' + code] ? t('err_' + code) : (err.body && err.body.error) || (err.name === 'AbortError' ? t('err_timeout') : t('err_network'));
    addEntry({ kind: 'err', text: msg }, true);
  });
}

$('#composer').addEventListener('submit', e => { e.preventDefault(); send(input.value); });
input.addEventListener('keydown', e => {
  // 中文输入法选词时按回车不发送
  if (e.key === 'Enter' && !e.shiftKey && !e.isComposing && e.keyCode !== 229) {
    e.preventDefault();
    send(input.value);
  }
});
function autosize() {
  input.style.height = 'auto';
  input.style.height = Math.min(input.scrollHeight + 2, 140) + 'px';
}
input.addEventListener('input', () => { input.classList.remove('interim'); autosize(); });
$$('#chips .chip').forEach(c => c.addEventListener('click', () => send(c.textContent)));

// ---------- 急停、新对话 ----------
function emergencyStop() {
  stopVoice();
  api('api/stop', {}, 3000).then(() => {
    toast(t('stopped'));
    announce(t('stopped'));
  }, () => toast(t('stopFailed'), true));
}
$('#stop').addEventListener('click', emergencyStop);
addEventListener('keydown', e => {
  if ($('#settings').open) return;
  if (e.key === 'Escape') { e.preventDefault(); emergencyStop(); }
  else if (e.key === '/' && document.activeElement !== input) { e.preventDefault(); input.focus(); }
});

$('#reset').addEventListener('click', () => {
  api('api/reset', {}).then(() => {
    chatLog = [];
    saveHistory();
    renderHistory();
    trail = [];
    toast(t('resetChat'));
  }, err => toast(err.body && err.body.code === 'busy' ? t('err_busy') : t('err_network'), true));
});

// ---------- 语音输入（Chrome / Edge 的 Web Speech API，需要 localhost 或 https） ----------
const SR = window.SpeechRecognition || window.webkitSpeechRecognition;
const micOk = !!SR && window.isSecureContext;
let rec = null;
$('#mic').disabled = !micOk;
if (!micOk) {
  $('#micNote').hidden = false;
}

function voiceLang() {
  const v = S.get('voice');
  return LOCALES[v === 'auto' ? currentLang() : v];
}

function stopVoice() {
  if (rec) { try { rec.abort(); } catch (e) { /* 已停止 */ } rec = null; }
  $('#mic').setAttribute('aria-pressed', 'false');
}

$('#mic').addEventListener('click', () => {
  if (rec) { rec.stop(); return; }
  rec = new SR();
  rec.lang = voiceLang();
  rec.interimResults = true;
  rec.continuous = false;
  $('#mic').setAttribute('aria-pressed', 'true');
  let finalText = '';
  rec.onresult = e => {
    let interim = '';
    for (let i = e.resultIndex; i < e.results.length; i++) {
      if (e.results[i].isFinal) finalText += e.results[i][0].transcript;
      else interim += e.results[i][0].transcript;
    }
    input.value = finalText + interim;
    input.classList.toggle('interim', !!interim);
    autosize();
  };
  rec.onerror = e => {
    if (e.error === 'not-allowed' || e.error === 'service-not-allowed') toast(t('micDenied'), true);
    else if (e.error !== 'aborted' && e.error !== 'no-speech') toast(t('micError', { e: e.error }), true);
  };
  rec.onend = () => {
    rec = null;
    $('#mic').setAttribute('aria-pressed', 'false');
    input.classList.remove('interim');
    if (finalText.trim()) {
      if (S.get('autoSend')) send(finalText);
      else input.focus();
    }
  };
  try { rec.start(); } catch (e) { stopVoice(); }
});

// ---------- 状态轮询 ----------
let pollTimer = 0;
function schedulePoll(ms) {
  clearTimeout(pollTimer);
  pollTimer = setTimeout(poll, ms);
}

function poll() {
  api('api/status', undefined, 4000).then(s => {
    failures = 0;
    setAuth(false);
    lastStatus = s;
    renderStatus(s);
  }, () => {
    failures++;
    lastStatus = null;
    renderLink();
  }).finally(() => {
    const base = busy ? 300 : 600;
    schedulePoll(document.hidden ? 3000 : failures ? Math.min(5000, base * Math.pow(2, failures)) : base);
  });
}
document.addEventListener('visibilitychange', () => { if (!document.hidden) schedulePoll(0); });

function renderLink() {
  let state, text;
  if (authNeeded) { state = 'bad'; text = t('linkAuth'); }
  else if (failures > 1) { state = 'bad'; text = t('linkDown'); }
  else if (!lastStatus) { state = 'busy'; text = t('linkConnecting'); }
  else if (lastStatus.error) { state = 'warn'; text = t('linkCarDown'); }
  else { state = 'ok'; text = t('linkOk'); }
  const pill = $('#link');
  pill.dataset.state = state;
  pill.textContent = text;
  pill.title = (lastStatus && lastStatus.error) || text;
  const banner = $('#banner');
  banner.hidden = !authNeeded && failures < 2;
  if (authNeeded) { $('#bannerText').textContent = t('bannerAuth'); $('#bannerBtn').textContent = t('enterToken'); }
  else if (failures >= 2) { $('#bannerText').textContent = t('bannerDown'); $('#bannerBtn').textContent = t('retry'); }
}
$('#bannerBtn').addEventListener('click', () => {
  if (authNeeded) { $('#setBtn').click(); setTimeout(() => $('#optToken').focus(), 50); }
  else { failures = 0; schedulePoll(0); }
});

function renderStatus(s) {
  renderLink();
  const c = s.status || {};
  const d = c.distance_cm;
  const panel = $('.panel');
  $('#dist').textContent = d == null ? '--' : Math.round(d);
  $('#distBar').style.width = (d == null ? 0 : clamp(d / DIST_FULL_CM, 0, 1) * 100) + '%';
  const obst = +info.obstacle_cm || 20;
  panel.dataset.zone = d == null ? '' : d < obst ? 'bad' : d < obst * 2.5 ? 'warn' : 'ok';
  $('#moving').hidden = !c.moving;
  $('#blocked').hidden = !c.blocked;
  const wheel = (v, bar, label) => {
    const p = Math.round(clamp((+v || 0) / 255, -1, 1) * 100);
    bar.style.width = Math.abs(p) / 2 + '%';
    bar.classList.toggle('rev', p < 0);
    label.textContent = p + '%';
  };
  wheel(c.left, $('#wl'), $('#wlv'));
  wheel(c.right, $('#wr'), $('#wrv'));
  const bat = $('#bat');
  bat.hidden = c.battery_v == null;
  if (!bat.hidden) {
    bat.textContent = t('batteryV', { v: num(c.battery_v) });
    bat.className = 'badge' + (c.battery_level === 'critical' ? ' bad' : c.battery_level === 'low' ? ' warn' : '');
  }
  const mode = $('#mode');
  mode.hidden = !c.mode || c.mode === 'manual';
  if (!mode.hidden) mode.textContent = STRINGS['mode_' + c.mode] ? t('mode_' + c.mode) : c.mode;
  const goal = $('#goal');
  goal.hidden = !c.goal || c.goal.state !== 'run';
  if (!goal.hidden) goal.textContent = t('goalRun', { k: STRINGS['goal_' + c.goal.kind] ? t('goal_' + c.goal.kind) : c.goal.kind, p: Math.round(c.goal.progress * 100) });
  $('#scan').hidden = !c.scanning;
  if (busy && pending && Array.isArray(s.steps)) {
    renderSteps(s.steps, pending.steps);
    const looks = s.steps.filter(x => x.name === 'look').length;
    if (looks > pending.looks) { pending.looks = looks; refreshCam(); }
    scrollDown();
  }
  if (s.pose) addPose(s.pose, d);
  $('#mapCard').hidden = !s.pose || !S.get('showMap');
}

// ---------- 模拟器地图 ----------
let trail = [];
let lastPose = null;
let lastDist = null;
const canvas = $('#map');

function addPose(p, d) {
  const prev = trail[trail.length - 1];
  if (!prev || Math.hypot(p.x - prev.x, p.y - prev.y) > 1) trail.push({ x: p.x, y: p.y });
  if (trail.length > 800) trail.shift();
  lastPose = p;
  lastDist = d;
  $('#pose').textContent = t('pose', { x: num(p.x), y: num(p.y), h: num(p.heading) });
  drawMap();
}

function drawMap() {
  if (!lastPose || $('#mapCard').hidden && !S.get('showMap')) return;
  const dpr = window.devicePixelRatio || 1;
  const w = canvas.clientWidth;
  if (!w) return;
  if (canvas.width !== Math.round(w * dpr)) { canvas.width = Math.round(w * dpr); canvas.height = Math.round(w * dpr); }
  const ctx = canvas.getContext('2d');
  const css = getComputedStyle(document.documentElement);
  const col = n => css.getPropertyValue(n).trim();
  const walls = info.walls || [[-150, -150, 150, -150], [150, -150, 150, 150], [150, 150, -150, 150], [-150, 150, -150, -150]];
  const line = info.line_path || [];
  let ext = 50;
  walls.forEach(([x1, y1, x2, y2]) => { ext = Math.max(ext, Math.abs(x1), Math.abs(y1), Math.abs(x2), Math.abs(y2)); });
  const scale = (w * dpr) / 2 / (ext * 1.08);
  const cx = (w * dpr) / 2;
  const X = x => cx + x * scale;
  const Y = y => cx - y * scale;
  ctx.setTransform(1, 0, 0, 1, 0, 0);
  ctx.clearRect(0, 0, canvas.width, canvas.height);
  // 50cm 网格
  ctx.strokeStyle = col('--line');
  ctx.lineWidth = dpr;
  ctx.beginPath();
  for (let g = -Math.floor(ext / 50) * 50; g <= ext; g += 50) {
    ctx.moveTo(X(g), 0); ctx.lineTo(X(g), canvas.height);
    ctx.moveTo(0, Y(g)); ctx.lineTo(canvas.width, Y(g));
  }
  ctx.globalAlpha = 0.5;
  ctx.stroke();
  ctx.globalAlpha = 1;
  // 墙
  ctx.strokeStyle = col('--fg');
  ctx.lineWidth = 3 * dpr;
  ctx.beginPath();
  walls.forEach(([x1, y1, x2, y2]) => { ctx.moveTo(X(x1), Y(y1)); ctx.lineTo(X(x2), Y(y2)); });
  ctx.stroke();
  // 循迹用的黑线
  if (line.length > 1) {
    ctx.strokeStyle = col('--dim');
    ctx.globalAlpha = 0.6;
    ctx.lineWidth = 2 * scale;
    ctx.lineJoin = 'round';
    ctx.beginPath();
    line.forEach(([x, y], i) => (i ? ctx.lineTo(X(x), Y(y)) : ctx.moveTo(X(x), Y(y))));
    ctx.stroke();
    ctx.globalAlpha = 1;
  }
  // 轨迹
  if (trail.length > 1) {
    ctx.strokeStyle = col('--accent');
    ctx.globalAlpha = 0.55;
    ctx.lineWidth = 2 * dpr;
    ctx.beginPath();
    trail.forEach((p, i) => (i ? ctx.lineTo(X(p.x), Y(p.y)) : ctx.moveTo(X(p.x), Y(p.y))));
    ctx.stroke();
    ctx.globalAlpha = 1;
  }
  // 超声波测距线
  const h = lastPose.heading * Math.PI / 180;
  const fx = Math.sin(h);
  const fy = Math.cos(h);
  if (lastDist != null) {
    ctx.setLineDash([4 * dpr, 4 * dpr]);
    ctx.strokeStyle = col(lastDist < (+info.obstacle_cm || 20) ? '--danger' : '--warn');
    ctx.lineWidth = 1.5 * dpr;
    ctx.beginPath();
    ctx.moveTo(X(lastPose.x), Y(lastPose.y));
    ctx.lineTo(X(lastPose.x + fx * lastDist), Y(lastPose.y + fy * lastDist));
    ctx.stroke();
    ctx.setLineDash([]);
  }
  // 小车：车身 16cm 的三角形，尖端朝车头
  const r = 10;
  const px = lastPose.x;
  const py = lastPose.y;
  ctx.fillStyle = col('--accent');
  ctx.strokeStyle = col('--bg');
  ctx.lineWidth = 2 * dpr;
  ctx.beginPath();
  ctx.moveTo(X(px + fx * r * 1.4), Y(py + fy * r * 1.4));
  ctx.lineTo(X(px - fx * r + fy * r), Y(py - fy * r - fx * r));
  ctx.lineTo(X(px - fx * r * 0.4), Y(py - fy * r * 0.4));
  ctx.lineTo(X(px - fx * r - fy * r), Y(py - fy * r + fx * r));
  ctx.closePath();
  ctx.fill();
  ctx.stroke();
}
$('#clearTrail').addEventListener('click', () => { trail = lastPose ? [{ x: lastPose.x, y: lastPose.y }] : []; drawMap(); });
if (window.ResizeObserver) new ResizeObserver(drawMap).observe(canvas);

// ---------- 摄像头 ----------
// 图片要带口令头，所以用 fetch 取回再转成 blob 地址
let camUrl = '';
function refreshCam() {
  if (!info.camera) return;
  const headers = token ? { 'X-Token': token } : {};
  fetch('api/camera', { cache: 'no-store', headers }).then(r => {
    if (!r.ok) throw new Error(r.status);
    return r.blob();
  }).then(b => {
    if (camUrl) URL.revokeObjectURL(camUrl);
    camUrl = URL.createObjectURL(b);
    const img = $('#cam');
    img.src = camUrl;
    img.alt = t('cameraAlt');
    img.hidden = false;
  }, () => toast(t('cameraFail'), true));
}
$('#camBtn').addEventListener('click', refreshCam);

// ---------- 网关信息 ----------
function loadInfo() {
  api('api/info', undefined, 4000).then(i => {
    info = i || {};
    // 窄屏只放得下模型名，完整信息放在提示和“关于”里
    const full = [info.provider, info.model, info.car].filter(Boolean).join(' · ');
    $('#model').textContent = info.model || full;
    $('#model').title = full;
    $('#camCard').hidden = !info.camera;
    if (info.camera && !camUrl) refreshCam();
    drawMap();
  }, () => setTimeout(loadInfo, 3000));
}

function renderAbout() {
  const rows = [
    [t('aboutProvider'), info.provider],
    [t('aboutModel'), info.model],
    [t('aboutCar'), info.car],
    [t('aboutFw'), info.car_info && info.car_info.fw !== 'unknown' ? info.car_info.fw : ''],
    [t('aboutServer'), info.version],
    [t('aboutPage'), BUILD],
  ];
  const dl = $('#about');
  dl.textContent = '';
  rows.filter(r => r[1]).forEach(([k, v]) => dl.append(el('dt', '', k), el('dd', '', String(v))));
}

// ---------- 设置 ----------
bindDialog($('#settings'), $('#setBtn'), () => { renderAbout(); $('#optToken').value = token; });
const segs = {
  theme: bindSeg($('#themeSeg'), S.get('theme'), v => S.set('theme', v)),
  accent: bindSeg($('#accentSeg'), S.get('accent'), v => S.set('accent', v)),
};
$('#optLang').value = S.get('lang');
$('#optLang').addEventListener('change', e => S.set('lang', e.target.value));
$('#optVoice').value = S.get('voice');
$('#optVoice').addEventListener('change', e => S.set('voice', e.target.value));
$('#optAutoSend').checked = S.get('autoSend');
$('#optAutoSend').addEventListener('change', e => S.set('autoSend', e.target.checked));
$('#optMap').checked = S.get('showMap');
$('#optMap').addEventListener('change', e => S.set('showMap', e.target.checked));
$('#tokenForm').addEventListener('submit', e => {
  e.preventDefault();
  token = $('#optToken').value.trim();
  saveToken(localStorage, TOKEN_KEY, token);
  authNeeded = false;
  failures = 0;
  loadInfo();
  schedulePoll(0);
  toast(t('tokenSaved'));
});
$('#resetBtn').addEventListener('click', () => { S.reset(); toast(t('resetDone')); });

function refreshTexts() {
  applyLang(resolveLang(S.get('lang')));
  $('#micNote').textContent = t(SR ? 'micInsecure' : 'micUnsupported');
  $('#mic').title = micOk ? t('mic') : $('#micNote').textContent;
  renderLink();
  renderHistory();
}

S.on(k => {
  if (k === 'lang') { refreshTexts(); $('#optLang').value = S.get('lang'); }
  else if (k === 'theme' || k === 'accent') { applyTheme(S.get('theme'), S.get('accent')); segs[k](S.get(k)); drawMap(); }
  else if (k === 'voice') $('#optVoice').value = S.get('voice');
  else if (k === 'autoSend') $('#optAutoSend').checked = S.get('autoSend');
  else if (k === 'showMap') { $('#optMap').checked = S.get('showMap'); if (lastStatus) renderStatus(lastStatus); }
});
mqLight.addEventListener('change', () => { applyTheme(S.get('theme'), S.get('accent')); drawMap(); });

// ---------- 启动 ----------
applyTheme(S.get('theme'), S.get('accent'));
refreshTexts();
loadInfo();
poll();
