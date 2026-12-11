#pragma once
// 手机遥控页面。ESP32 在 / 返回这一页，手机浏览器打开即可，不用装 App。
// 控制指令格式（文本）："x,y,速度档,避障开关"，例如 "0,100,70,1"
//   x/y：摇杆 -100..100（右、前为正）；速度档 0..100；避障 1 开 0 关
// 只在摇杆推动时发指令（含 100ms 心跳），松手发一次停车后就不再发，
// 这样页面开着也不会覆盖 AI 网关发来的动作指令。
// 优先走 WebSocket（81 端口）；连不上时自动改用 HTTP GET drive?c=...（Velxio 仿真就是这种情况）。
// 所有 HTTP 地址都用相对路径，这样经过 Velxio 的网关代理也能用。

#include <Arduino.h>

static const char INDEX_HTML[] PROGMEM = R"HTML(<!DOCTYPE html>
<html lang="zh-CN">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,maximum-scale=1,user-scalable=no">
<meta name="mobile-web-app-capable" content="yes">
<meta name="apple-mobile-web-app-capable" content="yes">
<title>Wyvern 小车</title>
<style>
  :root { --bg:#111418; --panel:#1b2027; --fg:#e8eaed; --dim:#8a919a; --accent:#3fb6a8; --warn:#e5534b; }
  * { box-sizing:border-box; -webkit-tap-highlight-color:transparent; }
  html,body { margin:0; height:100%; background:var(--bg); color:var(--fg);
    font-family:-apple-system,"PingFang SC","Microsoft YaHei",sans-serif; overscroll-behavior:none; }
  body { display:flex; flex-direction:column; user-select:none; -webkit-user-select:none; touch-action:none; }
  header { display:flex; justify-content:space-between; align-items:center; padding:12px 16px; font-size:15px; }
  #link { font-size:13px; color:var(--dim); }
  #link.ok { color:var(--accent); }
  #stats { display:flex; gap:10px; padding:0 16px; }
  .card { flex:1; background:var(--panel); border-radius:10px; padding:10px 12px; }
  .card small { color:var(--dim); font-size:12px; display:block; }
  .card b { font-size:20px; font-weight:600; }
  .card.alert b { color:var(--warn); }
  #pad { flex:1; display:flex; align-items:center; justify-content:center; }
  #joy { width:min(78vw,52vh); height:min(78vw,52vh); border-radius:50%; background:var(--panel);
    position:relative; border:2px solid #2a313a; }
  #knob { position:absolute; width:34%; height:34%; left:33%; top:33%; border-radius:50%;
    background:var(--accent); opacity:.9; pointer-events:none; }
  footer { padding:8px 16px 20px; display:flex; flex-direction:column; gap:12px; }
  .row { display:flex; align-items:center; gap:12px; font-size:14px; }
  .row label { width:64px; color:var(--dim); }
  input[type=range] { flex:1; accent-color:var(--accent); height:28px; }
  .toggle { margin-left:auto; padding:8px 14px; border-radius:8px; border:1px solid #2a313a;
    background:var(--panel); color:var(--fg); font-size:14px; }
  .toggle.on { border-color:var(--accent); color:var(--accent); }
  #stop { width:100%; padding:14px; border:0; border-radius:10px; background:var(--warn); color:#fff;
    font-size:17px; font-weight:600; }
</style>
</head>
<body>
<header><span>Wyvern 小车</span><span id="link">连接中…</span></header>
<div id="stats">
  <div class="card"><small>左轮 / 右轮</small><b id="wheels">0 / 0</b></div>
  <div class="card" id="distCard"><small>前方距离</small><b id="dist">--</b></div>
</div>
<div id="pad"><div id="joy"><div id="knob"></div></div></div>
<footer>
  <div class="row"><label>速度</label><input id="speed" type="range" min="20" max="100" value="70"><span id="speedVal">70%</span></div>
  <div class="row"><label>避障</label><span id="obsHint" style="color:var(--dim);font-size:13px">前方过近时禁止前进</span>
    <button id="obs" class="toggle on">已开启</button></div>
  <button id="stop">停车</button>
</footer>
<script>
(() => {
  const $ = id => document.getElementById(id);
  const joy = $('joy'), knob = $('knob');
  const state = { x: 0, y: 0, s: 70, o: 1 };
  let ws = null, wsOk = false, httpBusy = false, lastSent = '', lastSentAt = 0, lastPoll = 0;

  // ---------- 连接 ----------
  function connectWs() {
    try { ws = new WebSocket('ws://' + location.hostname + ':81/'); }
    catch (e) { ws = null; return; }
    ws.onopen = () => { wsOk = true; setLink(true, 'WebSocket'); };
    ws.onclose = () => { wsOk = false; setLink(false); setTimeout(connectWs, 1500); };
    ws.onerror = () => { try { ws.close(); } catch (e) {} };
    ws.onmessage = ev => showStatus(ev.data);
  }
  function setLink(ok, how) {
    $('link').textContent = ok ? '已连接 · ' + how : '未连接';
    $('link').className = ok ? 'ok' : '';
  }
  function cmd() { return [state.x, state.y, state.s, state.o].join(','); }

  function send(force) {
    const c = cmd(), now = Date.now();
    const moving = state.x !== 0 || state.y !== 0;
    if (!moving && !force) { pollStatus(now); return; }
    // 内容变化时最快 30ms 一发；不变时每 100ms 发一次心跳，供小车判断连接是否还在
    if (!force && c === lastSent && now - lastSentAt < 100) return;
    if (!force && c !== lastSent && now - lastSentAt < 30) return;
    if (wsOk && ws.readyState === 1) {
      ws.send(c);
    } else {
      if (httpBusy) return;
      httpBusy = true;
      fetch('drive?c=' + encodeURIComponent(c), { cache: 'no-store', headers: { 'X-Wyvern': '1' } })
        .then(r => r.text()).then(t => { showStatus(t); setLink(true, 'HTTP'); })
        .catch(() => setLink(false))
        .finally(() => { httpBusy = false; });
    }
    lastSent = c; lastSentAt = now;
  }
  setInterval(send, 20);

  // 空闲时不发指令；HTTP 模式下改为定时拉取状态（WebSocket 模式由小车主动推送）
  function pollStatus(now) {
    if (wsOk || httpBusy || now - lastPoll < 300) return;
    lastPoll = now; httpBusy = true;
    fetch('status', { cache: 'no-store' })
      .then(r => r.text()).then(t => { showStatus(t); setLink(true, 'HTTP'); })
      .catch(() => setLink(false))
      .finally(() => { httpBusy = false; });
  }

  function showStatus(text) {
    let st; try { st = JSON.parse(text); } catch (e) { return; }
    $('wheels').textContent = st.l + ' / ' + st.r;
    $('dist').textContent = st.d < 0 ? '--' : st.d.toFixed(0) + ' cm';
    $('distCard').className = st.b ? 'card alert' : 'card';
  }

  // ---------- 摇杆 ----------
  let activeId = null;
  function moveTo(cx, cy) {
    const r = joy.getBoundingClientRect();
    const R = r.width / 2;
    let dx = cx - (r.left + R), dy = cy - (r.top + R);
    const max = R * 0.66, len = Math.hypot(dx, dy);
    if (len > max) { dx = dx * max / len; dy = dy * max / len; }
    knob.style.transform = 'translate(' + dx + 'px,' + dy + 'px)';
    state.x = Math.round(dx / max * 100);
    state.y = Math.round(-dy / max * 100);
  }
  function release() {
    activeId = null; state.x = 0; state.y = 0;
    knob.style.transform = 'translate(0,0)';
    httpBusy = false;  // 停车指令不排队，直接发
    send(true);
  }
  joy.addEventListener('pointerdown', e => {
    activeId = e.pointerId; joy.setPointerCapture(e.pointerId); moveTo(e.clientX, e.clientY); send(true);
  });
  joy.addEventListener('pointermove', e => { if (e.pointerId === activeId) moveTo(e.clientX, e.clientY); });
  ['pointerup', 'pointercancel', 'lostpointercapture'].forEach(t =>
    joy.addEventListener(t, e => { if (e.pointerId === activeId) release(); }));

  // ---------- 键盘（电脑上调试用：方向键或 WASD） ----------
  const keys = new Set();
  function fromKeys() {
    if (activeId !== null) return;
    state.y = (keys.has('up') ? 100 : 0) - (keys.has('down') ? 100 : 0);
    state.x = (keys.has('right') ? 100 : 0) - (keys.has('left') ? 100 : 0);
    if (!state.x && !state.y) send(true);
  }
  const keyMap = { ArrowUp:'up', w:'up', ArrowDown:'down', s:'down', ArrowLeft:'left', a:'left', ArrowRight:'right', d:'right' };
  addEventListener('keydown', e => { const k = keyMap[e.key]; if (k) { keys.add(k); fromKeys(); e.preventDefault(); } });
  addEventListener('keyup', e => { const k = keyMap[e.key]; if (k) { keys.delete(k); fromKeys(); } });

  // ---------- 其他控件 ----------
  $('speed').addEventListener('input', e => { state.s = +e.target.value; $('speedVal').textContent = state.s + '%'; });
  $('obs').addEventListener('click', e => {
    state.o = state.o ? 0 : 1;
    e.target.textContent = state.o ? '已开启' : '已关闭';
    e.target.className = state.o ? 'toggle on' : 'toggle';
  });
  $('stop').addEventListener('click', release);
  // 切到后台或锁屏时立即停车
  document.addEventListener('visibilitychange', () => { if (document.hidden) release(); });

  connectWs();
})();
</script>
</body>
</html>
)HTML";
