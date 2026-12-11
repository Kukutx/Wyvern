#pragma once
// 设备自带的网页：仪表盘（/）和网络设置（/setup）。不引用任何外部资源，连热点、没有外网时也能用。
// 仪表盘数据来自 /api/info、/api/now、/api/history，设置页用 /api/config、/api/scan。
// 界面支持中文、英文、意大利语（和仪表盘共用语言选择），跟随系统深色模式。

#include <Arduino.h>

const char kIndexHtml[] PROGMEM = R"HTML(<!doctype html>
<html lang="zh">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<meta name="color-scheme" content="light dark">
<title>env-node</title>
<link rel="icon" href="data:image/svg+xml,%3Csvg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 16 16'%3E%3Cpath d='M8 1a2 2 0 0 0-2 2v6.3a3.5 3.5 0 1 0 4 0V3a2 2 0 0 0-2-2z' fill='%23e4572e'/%3E%3C/svg%3E">
<style>
:root{--bg:#f6f7f9;--fg:#1c2330;--muted:#677184;--card:#fff;--line:#e3e6eb;--t:#e4572e;--h:#2e86de;--p:#8e5cd9;--dew:#13a085;--warn:#b7791f;--err:#c53030}
@media (prefers-color-scheme:dark){:root{--bg:#11151c;--fg:#e6e9ef;--muted:#8f99ab;--card:#1a202a;--line:#2a3240;--t:#ff7a50;--h:#5aa9f0;--p:#b18cf0;--dew:#3cc9a7;--warn:#e0a640;--err:#f06b6b}}
*{box-sizing:border-box}
body{margin:0;background:var(--bg);color:var(--fg);font:15px/1.45 system-ui,-apple-system,"Segoe UI",Roboto,"PingFang SC","Microsoft YaHei",sans-serif}
header,main,footer{max-width:1080px;margin:0 auto;padding:0 16px}
header{display:flex;flex-wrap:wrap;gap:12px;align-items:center;justify-content:space-between;padding-top:18px;padding-bottom:6px}
h1{font-size:20px;margin:0}
.muted{color:var(--muted);font-size:13px}
.ctl{display:flex;gap:8px;flex-wrap:wrap}
.seg{display:inline-flex;border:1px solid var(--line);border-radius:8px;overflow:hidden;background:var(--card)}
.seg button{border:0;background:none;color:var(--muted);padding:6px 10px;font:inherit;font-size:13px;cursor:pointer}
.seg button[aria-pressed=true]{background:var(--fg);color:var(--bg)}
.banner{margin:10px auto 0;max-width:1048px;padding:8px 12px;border-radius:8px;font-size:14px;background:color-mix(in srgb,var(--warn) 15%,transparent);color:var(--warn)}
.banner.err{background:color-mix(in srgb,var(--err) 15%,transparent);color:var(--err)}
.cards{display:grid;grid-template-columns:repeat(auto-fit,minmax(160px,1fr));gap:12px;margin:14px 0}
.card{background:var(--card);border:1px solid var(--line);border-radius:12px;padding:14px 16px;border-top:3px solid var(--c)}
.lbl{color:var(--muted);font-size:13px}
.val{font-size:32px;font-weight:600;font-variant-numeric:tabular-nums;letter-spacing:-.5px;margin:2px 0}
.unit{font-size:15px;font-weight:400;color:var(--muted);margin-left:4px}
.mm{font-size:12px;color:var(--muted);font-variant-numeric:tabular-nums;min-height:1.4em}
.charts{display:grid;gap:12px;margin-bottom:16px}
figure{margin:0;background:var(--card);border:1px solid var(--line);border-radius:12px;padding:12px 12px 6px}
figcaption{font-size:13px;color:var(--muted);margin:0 4px 4px}
.plot{position:relative;height:170px;touch-action:pan-y}
.plot svg{display:block;width:100%;height:100%}
.plot text{fill:var(--muted);font-size:11px;font-variant-numeric:tabular-nums}
.grid{stroke:var(--line);stroke-width:1}
.empty{display:flex;height:100%;align-items:center;justify-content:center;color:var(--muted);font-size:13px}
.tip{position:absolute;top:4px;pointer-events:none;background:var(--fg);color:var(--bg);font-size:12px;padding:3px 7px;border-radius:6px;white-space:nowrap;transform:translateX(-50%);font-variant-numeric:tabular-nums}
footer{display:flex;flex-wrap:wrap;gap:8px 16px;justify-content:space-between;color:var(--muted);font-size:13px;padding-bottom:24px}
a{color:inherit}
[hidden]{display:none!important}
</style>
</head>
<body>
<header>
  <div><h1 id="title"></h1><div id="node" class="muted"></div></div>
  <div class="ctl"><div id="ranges" class="seg"></div><div id="langs" class="seg"></div></div>
</header>
<div id="banner" class="banner" role="status" hidden></div>
<main>
  <section class="cards">
    <article class="card" data-k="t" style="--c:var(--t)"><div class="lbl"></div><div class="val"><span class="num">--</span><span class="unit">&deg;C</span></div><div class="mm"></div></article>
    <article class="card" data-k="h" style="--c:var(--h)"><div class="lbl"></div><div class="val"><span class="num">--</span><span class="unit">%</span></div><div class="mm"></div></article>
    <article class="card" data-k="p" style="--c:var(--p)"><div class="lbl"></div><div class="val"><span class="num">--</span><span class="unit">hPa</span></div><div class="mm"></div></article>
    <article class="card" data-k="dew" style="--c:var(--dew)"><div class="lbl"></div><div class="val"><span class="num">--</span><span class="unit">&deg;C</span></div><div class="mm"></div></article>
  </section>
  <section class="charts">
    <figure data-k="t"><figcaption></figcaption><div class="plot"></div></figure>
    <figure data-k="h"><figcaption></figcaption><div class="plot"></div></figure>
    <figure data-k="p"><figcaption></figcaption><div class="plot"></div></figure>
  </section>
</main>
<footer>
  <span id="status"></span>
  <nav><a href="/api/now">JSON</a> &middot; <a id="csv" href="/api/history.csv"></a> &middot; <a href="/metrics">Prometheus</a> &middot; <a id="setup" href="/setup"></a></nav>
</footer>
<script>
(function () {
  'use strict';
  var L = {
    zh: {title: '环境数据', t: '温度', h: '湿度', p: '气压', dew: '露点', min: '最低', max: '最高',
      stale: '数据已有一段时间没有更新', offline: '连接不上设备，正在重试', sensor: '传感器读数失败，请检查接线',
      noData: '暂无数据', csv: '下载 CSV', setup: '设置', uptime: '已运行', ap: '热点模式', mqttOn: 'MQTT 已连接',
      mqttOff: 'MQTT 未连接', r60: '1 小时', r360: '6 小时', r1440: '24 小时', d: ' 天 ', hr: ' 小时 ', mi: ' 分钟'},
    en: {title: 'Environment', t: 'Temperature', h: 'Humidity', p: 'Pressure', dew: 'Dew point', min: 'Min', max: 'Max',
      stale: 'No new readings for a while', offline: 'Cannot reach the device, retrying', sensor: 'Sensor read failed, check the wiring',
      noData: 'No data yet', csv: 'Download CSV', setup: 'Settings', uptime: 'Up', ap: 'Hotspot mode', mqttOn: 'MQTT connected',
      mqttOff: 'MQTT disconnected', r60: '1 h', r360: '6 h', r1440: '24 h', d: 'd ', hr: 'h ', mi: 'm'},
    it: {title: 'Ambiente', t: 'Temperatura', h: 'Umidità', p: 'Pressione', dew: 'Punto di rugiada', min: 'Min', max: 'Max',
      stale: 'Nessuna lettura recente', offline: 'Dispositivo non raggiungibile, nuovo tentativo in corso', sensor: 'Lettura del sensore non riuscita, controlla i collegamenti',
      noData: 'Ancora nessun dato', csv: 'Scarica CSV', setup: 'Impostazioni', uptime: 'Attivo da', ap: 'Modalità hotspot', mqttOn: 'MQTT connesso',
      mqttOff: 'MQTT non connesso', r60: '1 ora', r360: '6 ore', r1440: '24 ore', d: 'g ', hr: 'h ', mi: 'min'}
  };
  var LOCALE = {zh: 'zh-CN', en: 'en-GB', it: 'it-IT'};
  var RANGES = [60, 360, 1440];
  var DEC = {t: 1, h: 1, p: 1, dew: 1};
  var UNIT = {t: '°C', h: '%', p: ' hPa', dew: '°C'};

  function stored(key) { try { return localStorage.getItem(key); } catch (e) { return null; } }
  function store(key, v) { try { localStorage.setItem(key, v); } catch (e) {} }

  var lang = stored('lang') || (navigator.language || 'en').slice(0, 2);
  if (!L[lang]) lang = 'en';
  var minutes = +stored('minutes');
  if (RANGES.indexOf(minutes) < 0) minutes = 360;

  var info = null, now = null, hist = null, histAt = 0, fails = 0, fmtCache = {};

  function $(s, root) { return (root || document).querySelector(s); }
  function $$(s) { return Array.prototype.slice.call(document.querySelectorAll(s)); }
  function tr(k) { return L[lang][k]; }
  function num(v, d) {
    if (v === null || v === undefined) return '--';
    var key = lang + d;
    if (!fmtCache[key]) fmtCache[key] = new Intl.NumberFormat(LOCALE[lang], {minimumFractionDigits: d, maximumFractionDigits: d});
    return fmtCache[key].format(v);
  }
  function clock(ms) {
    return new Date(ms).toLocaleTimeString(LOCALE[lang], {hour: '2-digit', minute: '2-digit'});
  }
  function duration(s) {
    var d = Math.floor(s / 86400), h = Math.floor(s % 86400 / 3600), m = Math.floor(s % 3600 / 60);
    return (d ? d + tr('d') : '') + (d || h ? h + tr('hr') : '') + m + tr('mi');
  }
  function get(url) {
    var ctl = window.AbortController ? new AbortController() : null;
    var timer = setTimeout(function () { if (ctl) ctl.abort(); }, 5000);
    return fetch(url, {cache: 'no-store', signal: ctl ? ctl.signal : undefined}).then(function (r) {
      clearTimeout(timer);
      if (!r.ok) throw new Error(r.status);
      return r.json();
    }, function (e) { clearTimeout(timer); throw e; });
  }
  function hasPressure() { return !info || info.pressure; }

  function buttons(root, items, active, onPick) {
    root.innerHTML = '';
    items.forEach(function (it) {
      var b = document.createElement('button');
      b.type = 'button';
      b.textContent = it.label;
      b.setAttribute('aria-pressed', String(it.value === active));
      b.onclick = function () { onPick(it.value); };
      root.appendChild(b);
    });
  }

  function renderStatic() {
    document.documentElement.lang = lang;
    $('#title').textContent = tr('title');
    document.title = tr('title') + (info ? ' · ' + info.node : '');
    $('#node').textContent = info ? info.node + ' · ' + info.sensor.toUpperCase() + ' · v' + info.fw : '';
    $$('[data-k]').forEach(function (el) {
      var k = el.getAttribute('data-k');
      var label = $('.lbl', el) || $('figcaption', el);
      label.textContent = tr(k) + (el.tagName === 'FIGURE' ? ' (' + UNIT[k].trim() + ')' : '');
      if (k === 'p') el.hidden = !hasPressure();
    });
    buttons($('#ranges'), RANGES.map(function (m) { return {value: m, label: tr('r' + m)}; }), minutes, function (m) {
      minutes = m;
      store('minutes', m);
      renderStatic();
      pollHistory();
    });
    buttons($('#langs'), [{value: 'zh', label: '中'}, {value: 'en', label: 'EN'}, {value: 'it', label: 'IT'}], lang, function (l) {
      lang = l;
      store('lang', l);
      renderStatic();
      renderNow();
      renderHistory();
    });
    $('#csv').textContent = tr('csv');
    $('#setup').textContent = tr('setup');
  }

  function renderNow() {
    $$('.card').forEach(function (el) {
      var k = el.getAttribute('data-k');
      $('.num', el).textContent = num(now ? now[k] : null, DEC[k]);
    });
    var banner = $('#banner'), msg = '', err = false;
    if (fails >= 2) { msg = tr('offline'); err = true; }
    else if (now && !now.ok) { msg = tr('sensor'); err = true; }
    else if (now && info && now.age_s > info.sample_s * 3 + 5) { msg = tr('stale'); }
    banner.textContent = msg;
    banner.hidden = !msg;
    banner.className = 'banner' + (err ? ' err' : '');
    var parts = [];
    if (now) {
      parts.push(tr('uptime') + ' ' + duration(now.uptime_s));
      parts.push(now.rssi !== null ? 'Wi-Fi ' + now.rssi + ' dBm' : tr('ap'));
    }
    if (info) parts.push(info.mqtt ? tr('mqttOn') : tr('mqttOff'));
    $('#status').textContent = parts.join(' · ');
  }

  function renderHistory() {
    var t1 = histAt || Date.now(), t0 = t1 - minutes * 60000;
    var times = [];
    if (hist) {
      for (var i = 0; i < hist.count; i++) {
        times.push(histAt - hist.age_s * 1000 - (hist.count - 1 - i) * hist.bucket_s * 1000);
      }
    }
    ['t', 'h', 'p'].forEach(function (k) {
      var vals = hist ? hist[k] : [];
      var lo = Infinity, hi = -Infinity;
      vals.forEach(function (v, i) {
        if (v !== null && times[i] >= t0) { lo = Math.min(lo, v); hi = Math.max(hi, v); }
      });
      var mm = $('.card[data-k="' + k + '"] .mm');
      mm.textContent = lo === Infinity ? '' : tr('min') + ' ' + num(lo, DEC[k]) + ' · ' + tr('max') + ' ' + num(hi, DEC[k]);
      draw($('figure[data-k="' + k + '"] .plot'), k, times, vals, t0, t1, lo, hi);
    });
  }

  function draw(el, k, times, vals, t0, t1, lo, hi) {
    if (lo === Infinity) {
      el.innerHTML = '<div class="empty">' + tr('noData') + '</div>';
      el.onpointermove = el.onpointerleave = null;
      return;
    }
    var W = Math.max(280, el.clientWidth), H = el.clientHeight || 170, l = 46, r = 10, t = 10, b = 22;
    if (hi - lo < 1) { var mid = (hi + lo) / 2; lo = mid - 0.5; hi = mid + 0.5; }
    var pad = (hi - lo) * 0.12, y0 = lo - pad, y1 = hi + pad;
    function X(v) { return l + (v - t0) / (t1 - t0) * (W - l - r); }
    function Y(v) { return t + (y1 - v) / (y1 - y0) * (H - t - b); }
    var line = '', area = '', seg = [];
    function flush() {
      if (!seg.length) return;
      var pts = seg.join('L');
      line += 'M' + pts + (seg.length === 1 ? 'h0.1' : '');
      if (seg.length > 1) area += 'M' + seg[0].split(',')[0] + ',' + (H - b) + 'L' + pts + 'L' + seg[seg.length - 1].split(',')[0] + ',' + (H - b) + 'Z';
      seg = [];
    }
    vals.forEach(function (v, i) {
      if (times[i] < t0) return;
      if (v === null) { flush(); return; }
      seg.push(X(times[i]).toFixed(1) + ',' + Y(v).toFixed(1));
    });
    flush();
    var color = 'var(--' + k + ')', d = DEC[k], svg = '';
    [hi, (hi + lo) / 2, lo].forEach(function (v) {
      var y = Y(v).toFixed(1);
      svg += '<line class="grid" x1="' + l + '" x2="' + (W - r) + '" y1="' + y + '" y2="' + y + '"/>';
      svg += '<text x="' + (l - 6) + '" y="' + y + '" dy="4" text-anchor="end">' + num(v, d) + '</text>';
    });
    [[t0, 'start'], [(t0 + t1) / 2, 'middle'], [t1, 'end']].forEach(function (p) {
      svg += '<text x="' + X(p[0]).toFixed(1) + '" y="' + (H - 6) + '" text-anchor="' + p[1] + '">' + clock(p[0]) + '</text>';
    });
    svg += '<path d="' + area + '" fill="' + color + '" fill-opacity=".12"/>';
    svg += '<path d="' + line + '" fill="none" stroke="' + color + '" stroke-width="2" stroke-linejoin="round" stroke-linecap="round"/>';
    svg += '<g class="cursor" hidden><line y1="' + t + '" y2="' + (H - b) + '" stroke="' + color + '" stroke-dasharray="3 3"/><circle r="4" fill="' + color + '"/></g>';
    el.innerHTML = '<svg viewBox="0 0 ' + W + ' ' + H + '" aria-hidden="true">' + svg + '</svg><div class="tip" hidden></div>';
    var cursor = $('.cursor', el), tip = $('.tip', el), svgEl = $('svg', el);
    el.onpointermove = function (e) {
      var rect = svgEl.getBoundingClientRect();
      var x = (e.clientX - rect.left) * W / rect.width, at = t0 + (x - l) / (W - l - r) * (t1 - t0);
      var best = -1, bestDist = Infinity;
      for (var i = 0; i < vals.length; i++) {
        if (vals[i] === null || times[i] < t0) continue;
        var dist = Math.abs(times[i] - at);
        if (dist < bestDist) { bestDist = dist; best = i; }
      }
      if (best < 0) return;
      var cx = X(times[best]), cy = Y(vals[best]);
      cursor.hidden = false;
      cursor.querySelector('line').setAttribute('x1', cx);
      cursor.querySelector('line').setAttribute('x2', cx);
      cursor.querySelector('circle').setAttribute('cx', cx);
      cursor.querySelector('circle').setAttribute('cy', cy);
      tip.hidden = false;
      tip.textContent = clock(times[best]) + ' · ' + num(vals[best], d) + UNIT[k];
      var px = cx * rect.width / W;
      tip.style.left = Math.min(Math.max(px, 50), rect.width - 50) + 'px';
    };
    el.onpointerleave = function () { cursor.hidden = true; tip.hidden = true; };
  }

  function pollInfo() {
    return get('/api/info').then(function (j) { info = j; renderStatic(); renderNow(); }, function () {});
  }
  function pollNow() {
    if (document.hidden) return;
    get('/api/now').then(function (j) { now = j; fails = 0; renderNow(); }, function () { fails++; renderNow(); });
  }
  function pollHistory() {
    if (document.hidden) return;
    get('/api/history?minutes=' + minutes).then(function (j) { hist = j; histAt = Date.now(); renderHistory(); }, function () {});
  }

  var resizeTimer = 0;
  window.addEventListener('resize', function () { clearTimeout(resizeTimer); resizeTimer = setTimeout(renderHistory, 150); });
  document.addEventListener('visibilitychange', function () { if (!document.hidden) { pollNow(); pollHistory(); } });

  renderStatic();
  renderNow();
  renderHistory();
  pollInfo().then(function () { pollNow(); pollHistory(); });
  setInterval(pollNow, 5000);
  setInterval(pollHistory, 60000);
  setInterval(pollInfo, 30000);
})();
</script>
</body>
</html>
)HTML";

const char kSetupHtml[] PROGMEM = R"HTML(<!doctype html>
<html lang="zh">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<meta name="color-scheme" content="light dark">
<title>env-node</title>
<style>
:root{--bg:#f6f7f9;--fg:#1c2330;--muted:#677184;--card:#fff;--line:#e3e6eb;--acc:#2e86de;--on-acc:#fff;--ok:#13a085;--warn:#b7791f;--err:#c53030}
@media (prefers-color-scheme:dark){:root{--bg:#11151c;--fg:#e6e9ef;--muted:#8f99ab;--card:#1a202a;--line:#2a3240;--acc:#5aa9f0;--on-acc:#0b1220;--ok:#3cc9a7;--warn:#e0a640;--err:#f06b6b}}
*{box-sizing:border-box}
body{margin:0;background:var(--bg);color:var(--fg);font:15px/1.45 system-ui,-apple-system,"Segoe UI",Roboto,"PingFang SC","Microsoft YaHei",sans-serif}
header,main{max-width:560px;margin:0 auto;padding:0 16px}
header{display:flex;gap:12px;align-items:center;justify-content:space-between;padding-top:18px;padding-bottom:6px}
h1{font-size:20px;margin:0}
.muted{color:var(--muted);font-size:13px}
.seg{display:inline-flex;border:1px solid var(--line);border-radius:8px;overflow:hidden;background:var(--card)}
.seg button{border:0;background:none;color:var(--muted);padding:6px 10px;font:inherit;font-size:13px;cursor:pointer}
.seg button[aria-pressed=true]{background:var(--fg);color:var(--bg)}
form,.note{background:var(--card);border:1px solid var(--line);border-radius:12px;padding:16px;margin:14px 0}
fieldset{border:0;margin:0 0 6px;padding:0}
legend{font-weight:600;margin-bottom:6px;padding:0}
label{display:block;font-size:13px;color:var(--muted);margin:10px 0 4px}
input{width:100%;font:inherit;color:var(--fg);background:var(--bg);border:1px solid var(--line);border-radius:8px;padding:8px 10px}
input:focus{outline:2px solid var(--acc);outline-offset:-1px}
input[aria-invalid=true]{border-color:var(--err);outline-color:var(--err)}
.row{display:flex;gap:8px}
.row>input{flex:1}
.row>.port{flex:0 0 96px}
button.btn{font:inherit;border:1px solid var(--line);background:var(--card);color:var(--fg);border-radius:8px;padding:8px 12px;cursor:pointer;white-space:nowrap}
button.primary{background:var(--acc);border-color:var(--acc);color:var(--on-acc);font-weight:600;width:100%;margin-top:16px;padding:10px}
button:disabled{opacity:.6;cursor:default}
ul{list-style:none;margin:8px 0 0;padding:0;max-height:220px;overflow:auto;border:1px solid var(--line);border-radius:8px}
li button{display:flex;width:100%;justify-content:space-between;gap:8px;border:0;border-bottom:1px solid var(--line);background:none;color:var(--fg);font:inherit;padding:8px 10px;cursor:pointer;text-align:left}
li:last-child button{border-bottom:0}
li button:hover{background:var(--bg)}
.bars{color:var(--muted);font-size:12px;white-space:nowrap;font-variant-numeric:tabular-nums}
details{margin-top:10px}
summary{cursor:pointer;font-weight:600}
.hint{font-size:12px;color:var(--muted);margin-top:4px}
.err{color:var(--err);font-size:13px;margin-top:4px}
.msg{padding:10px 12px;border-radius:8px;font-size:14px}
.msg.ok{background:color-mix(in srgb,var(--ok) 15%,transparent);color:var(--ok)}
.msg.warn{background:color-mix(in srgb,var(--warn) 15%,transparent);color:var(--warn)}
.msg.bad{background:color-mix(in srgb,var(--err) 15%,transparent);color:var(--err)}
a{color:inherit}
[hidden]{display:none!important}
</style>
</head>
<body>
<header>
  <div><h1 id="title"></h1><a id="back" class="muted" href="/"></a></div>
  <div id="langs" class="seg"></div>
</header>
<main>
  <div id="note" class="msg" role="status" hidden></div>
  <form id="f" novalidate hidden>
    <fieldset>
      <legend id="lWifi"></legend>
      <label for="ssid" id="lSsid"></label>
      <div class="row"><input id="ssid" name="ssid" maxlength="32" autocomplete="off" autocapitalize="off" spellcheck="false"><button type="button" class="btn" id="scan"></button></div>
      <ul id="nets" hidden></ul>
      <div class="err" data-for="ssid" hidden></div>
      <label for="pass" id="lPass"></label>
      <div class="row"><input id="pass" name="pass" type="password" maxlength="64" autocomplete="new-password"><button type="button" class="btn" id="show"></button></div>
      <div class="hint" id="hPass"></div>
      <div class="err" data-for="pass" hidden></div>
    </fieldset>
    <details id="mqttBox">
      <summary id="lMqtt"></summary>
      <label for="mqtt_host" id="lHost"></label>
      <div class="row"><input id="mqtt_host" name="mqtt_host" maxlength="63" autocomplete="off" autocapitalize="off" spellcheck="false" placeholder="192.168.1.10"><input id="mqtt_port" name="mqtt_port" class="port" inputmode="numeric" maxlength="5" placeholder="1883"></div>
      <div class="hint" id="hHost"></div>
      <div class="err" data-for="mqtt_host" hidden></div>
      <div class="err" data-for="mqtt_port" hidden></div>
      <label for="mqtt_user" id="lUser"></label>
      <input id="mqtt_user" name="mqtt_user" maxlength="64" autocomplete="off" autocapitalize="off" spellcheck="false">
      <div class="err" data-for="mqtt_user" hidden></div>
      <label for="mqtt_pass" id="lMpass"></label>
      <input id="mqtt_pass" name="mqtt_pass" type="password" maxlength="64" autocomplete="new-password">
      <div class="hint" id="hMpass"></div>
      <div class="err" data-for="mqtt_pass" hidden></div>
    </details>
    <details>
      <summary id="lDevice"></summary>
      <label for="name" id="lName"></label>
      <input id="name" name="name" maxlength="24" autocomplete="off" autocapitalize="off" spellcheck="false">
      <div class="hint" id="hName"></div>
      <div class="err" data-for="name" hidden></div>
    </details>
    <button class="btn primary" id="save" type="submit"></button>
  </form>
</main>
<script>
(function () {
  'use strict';
  var L = {
    zh: {title: '网络设置', back: '← 返回仪表盘', wifi: 'Wi-Fi', ssid: '网络名称', scan: '扫描', scanning: '扫描中…',
      none: '附近没有找到 Wi-Fi', pass: '密码', show: '显示', hide: '隐藏', keep: '已保存密码，留空表示不改',
      passHint: '开放网络留空', mqtt: 'MQTT（可选）', host: '服务器地址和端口', hostHint: '留空表示不用 MQTT',
      user: '用户名', mpass: '密码', device: '设备', name: '节点名称', nameHint: '用于局域网地址和 Home Assistant 里的设备名',
      save: '保存并重启', saving: '正在保存…', loading: '正在读取设置…',
      saved: '已保存，设备正在重启。手机或电脑切回原来的 Wi-Fi 后，打开 {url}；打不开时在路由器里查看它的 IP。',
      hotspot: '为了安全，只有连上设备热点时才能修改设置。热点在连不上 Wi-Fi 一段时间后自动打开，也可以在串口输入 setup 打开。另一种办法是在 secrets.h 里设置 OTA_PASSWORD，之后在局域网里用用户名 admin 和这个口令登录。',
      auth: '需要登录：用户名 admin，口令是 OTA_PASSWORD。', fail: '连接设备失败，请刷新页面重试。',
      saveFail: '设置没能写入闪存，请重试。', fixField: '请修改标红的项目。',
      e_ssid: '网络名称最长 32 个字节；填了密码就要填名称。', e_pass: '密码要 8 到 63 个英文字符，或 64 位十六进制。',
      e_mqtt_host: '只能用字母、数字、点和连字符，比如 192.168.1.10 或 homeassistant.local。', e_mqtt_port: '端口是 1 到 65535 的数字。',
      e_mqtt_user: '只能用英文字符，最长 64 个。', e_mqtt_pass: '只能用英文字符，最长 64 个。', e_name: '1 到 24 个英文字符，至少含一个字母或数字。'},
    en: {title: 'Network settings', back: '← Back to dashboard', wifi: 'Wi-Fi', ssid: 'Network name', scan: 'Scan', scanning: 'Scanning…',
      none: 'No Wi-Fi networks found nearby', pass: 'Password', show: 'Show', hide: 'Hide', keep: 'A password is saved; leave blank to keep it',
      passHint: 'Leave blank for an open network', mqtt: 'MQTT (optional)', host: 'Server address and port', hostHint: 'Leave blank to turn MQTT off',
      user: 'Username', mpass: 'Password', device: 'Device', name: 'Node name', nameHint: 'Used for the local address and the Home Assistant device name',
      save: 'Save and restart', saving: 'Saving…', loading: 'Loading settings…',
      saved: 'Saved. The device is restarting. Switch your phone or computer back to your Wi-Fi and open {url}; if that does not load, look up its IP in your router.',
      hotspot: 'For security, settings can only be changed while connected to the device hotspot. The hotspot turns on by itself when Wi-Fi has been unreachable for a while, or when you type setup on the serial console. Alternatively, set OTA_PASSWORD in secrets.h and sign in on your network with the username admin and that password.',
      auth: 'Sign-in required: username admin, password OTA_PASSWORD.', fail: 'Could not reach the device. Reload the page and try again.',
      saveFail: 'The settings could not be written to flash. Please try again.', fixField: 'Please correct the highlighted fields.',
      e_ssid: 'The network name can be up to 32 bytes, and it is required when a password is set.', e_pass: 'The password must be 8 to 63 ASCII characters, or 64 hex digits.',
      e_mqtt_host: 'Use letters, digits, dots and hyphens only, for example 192.168.1.10 or homeassistant.local.', e_mqtt_port: 'The port must be a number from 1 to 65535.',
      e_mqtt_user: 'ASCII characters only, up to 64.', e_mqtt_pass: 'ASCII characters only, up to 64.', e_name: '1 to 24 ASCII characters, with at least one letter or digit.'},
    it: {title: 'Impostazioni di rete', back: '← Torna al pannello', wifi: 'Wi-Fi', ssid: 'Nome della rete', scan: 'Cerca', scanning: 'Ricerca…',
      none: 'Nessuna rete Wi-Fi trovata nelle vicinanze', pass: 'Password', show: 'Mostra', hide: 'Nascondi', keep: 'Password già salvata: lascia vuoto per non cambiarla',
      passHint: 'Lascia vuoto per una rete aperta', mqtt: 'MQTT (facoltativo)', host: 'Indirizzo e porta del server', hostHint: 'Lascia vuoto per non usare MQTT',
      user: 'Nome utente', mpass: 'Password', device: 'Dispositivo', name: 'Nome del nodo', nameHint: "Usato per l'indirizzo in rete locale e come nome del dispositivo in Home Assistant",
      save: 'Salva e riavvia', saving: 'Salvataggio…', loading: 'Lettura delle impostazioni…',
      saved: 'Salvato. Il dispositivo si sta riavviando. Ricollega il telefono o il computer alla tua rete Wi-Fi e apri {url}; se non si apre, cerca il suo IP nel router.',
      hotspot: "Per sicurezza le impostazioni si possono cambiare solo da connessi all'hotspot del dispositivo. L'hotspot si attiva da solo quando il Wi-Fi resta irraggiungibile per un po', oppure scrivendo setup sulla console seriale. In alternativa imposta OTA_PASSWORD in secrets.h e accedi dalla tua rete con nome utente admin e quella password.",
      auth: 'Accesso richiesto: nome utente admin, password OTA_PASSWORD.', fail: 'Impossibile raggiungere il dispositivo. Ricarica la pagina e riprova.',
      saveFail: 'Non è stato possibile scrivere le impostazioni nella memoria flash. Riprova.', fixField: 'Correggi i campi evidenziati.',
      e_ssid: 'Il nome della rete può avere al massimo 32 byte ed è obbligatorio se imposti una password.', e_pass: 'La password deve avere da 8 a 63 caratteri ASCII oppure 64 cifre esadecimali.',
      e_mqtt_host: 'Usa solo lettere, cifre, punti e trattini, per esempio 192.168.1.10 o homeassistant.local.', e_mqtt_port: 'La porta deve essere un numero da 1 a 65535.',
      e_mqtt_user: 'Solo caratteri ASCII, al massimo 64.', e_mqtt_pass: 'Solo caratteri ASCII, al massimo 64.', e_name: 'Da 1 a 24 caratteri ASCII, con almeno una lettera o una cifra.'}
  };
  var HDR = {'X-Wyvern': '1'};
  function stored(k) { try { return localStorage.getItem(k); } catch (e) { return null; } }
  function store(k, v) { try { localStorage.setItem(k, v); } catch (e) {} }
  var lang = stored('lang') || (navigator.language || 'en').slice(0, 2);
  if (!L[lang]) lang = 'en';
  var cfg = null, noteKey = 'loading', noteKind = 'warn', noteUrl = '', errField = '', nets = null, scanning = false, scanTimer = 0;

  function $(s) { return document.querySelector(s); }
  function tr(k) { return L[lang][k]; }
  function text(sel, k) { $(sel).textContent = tr(k); }

  function note(k, kind, url) { noteKey = k; noteKind = kind; noteUrl = url || ''; render(); }

  function render() {
    document.documentElement.lang = lang;
    document.title = tr('title') + ' · env-node';
    text('#title', 'title'); text('#back', 'back'); text('#lWifi', 'wifi'); text('#lSsid', 'ssid');
    text('#lPass', 'pass'); text('#lMqtt', 'mqtt'); text('#lHost', 'host'); text('#hHost', 'hostHint');
    text('#lUser', 'user'); text('#lMpass', 'mpass'); text('#lDevice', 'device'); text('#lName', 'name');
    text('#hName', 'nameHint'); text('#save', 'save');
    $('#scan').textContent = tr(scanning ? 'scanning' : 'scan');
    $('#show').textContent = tr($('#pass').type === 'password' ? 'show' : 'hide');
    var sameSsid = cfg && $('#ssid').value === cfg.ssid;
    $('#hPass').textContent = tr(cfg && cfg.has_pass && sameSsid ? 'keep' : 'passHint');
    $('#pass').placeholder = cfg && cfg.has_pass && sameSsid ? '••••••••' : '';
    var sameUser = cfg && $('#mqtt_user').value === cfg.mqtt_user;
    $('#hMpass').textContent = cfg && cfg.has_mqtt_pass && sameUser ? tr('keep') : '';
    $('#mqtt_pass').placeholder = cfg && cfg.has_mqtt_pass && sameUser ? '••••••••' : '';
    Array.prototype.forEach.call(document.querySelectorAll('.err'), function (el) {
      var f = el.getAttribute('data-for');
      el.hidden = f !== errField;
      if (f === errField) el.textContent = tr('e_' + f);
    });
    Array.prototype.forEach.call(document.querySelectorAll('input'), function (el) {
      el.setAttribute('aria-invalid', el.name === errField ? 'true' : 'false');
    });
    var n = $('#note');
    n.hidden = !noteKey;
    if (noteKey) { n.textContent = tr(noteKey).replace('{url}', noteUrl); n.className = 'msg ' + noteKind; }
    renderNets();
    var seg = $('#langs');
    seg.textContent = '';
    [['zh', '中'], ['en', 'EN'], ['it', 'IT']].forEach(function (o) {
      var b = document.createElement('button');
      b.type = 'button'; b.textContent = o[1]; b.setAttribute('aria-pressed', o[0] === lang ? 'true' : 'false');
      b.onclick = function () { lang = o[0]; store('lang', lang); render(); };
      seg.appendChild(b);
    });
  }

  function bars(rssi) { return rssi >= -55 ? '▂▄▆█' : rssi >= -67 ? '▂▄▆' : rssi >= -78 ? '▂▄' : '▂'; }

  function renderNets() {
    var ul = $('#nets');
    ul.hidden = nets === null;
    if (nets === null) return;
    ul.textContent = '';
    if (!nets.length && !scanning) {
      var li0 = document.createElement('li');
      li0.className = 'muted'; li0.style.padding = '8px 10px'; li0.textContent = tr('none');
      ul.appendChild(li0);
    }
    nets.forEach(function (w) {
      var li = document.createElement('li'), b = document.createElement('button'), s = document.createElement('span');
      b.type = 'button';
      s.textContent = w.ssid;
      var m = document.createElement('span');
      m.className = 'bars'; m.textContent = (w.open ? '' : '🔒 ') + bars(w.rssi) + ' ' + w.rssi + ' dBm';
      b.appendChild(s); b.appendChild(m);
      b.onclick = function () { $('#ssid').value = w.ssid; nets = null; $('#pass').focus(); render(); };
      li.appendChild(b); ul.appendChild(li);
    });
  }

  // 扫描在设备上后台进行，每秒问一次直到完成
  function scan(refresh) {
    clearTimeout(scanTimer);
    scanning = true;
    render();
    fetch('/api/scan' + (refresh ? '?refresh=1' : ''), {headers: HDR, cache: 'no-store'})
      .then(function (r) { return r.json(); })
      .then(function (j) {
        nets = j.networks || [];
        scanning = !!j.scanning;
        if (scanning) scanTimer = setTimeout(function () { scan(false); }, 1000);
        render();
      })
      .catch(function () { scanning = false; render(); });
  }

  function fill(c) {
    cfg = c;
    ['ssid', 'mqtt_host', 'mqtt_user', 'name'].forEach(function (k) { $('#' + k).value = c[k] || ''; });
    $('#mqtt_port').value = c.mqtt_port || 1883;
    $('#mqttBox').open = !!c.mqtt_host;
    $('#f').hidden = false;
  }

  function load() {
    fetch('/api/config', {headers: HDR, cache: 'no-store'})
      .then(function (r) {
        if (r.status === 403) { note('hotspot', 'warn'); return null; }
        if (r.status === 401) { note('auth', 'warn'); return null; }
        if (!r.ok) throw new Error(r.status);
        return r.json();
      })
      .then(function (c) {
        if (!c) return;
        fill(c); note('', '');
        if (c.via_ap) scan(false);
      })
      .catch(function () { note('fail', 'bad'); });
  }

  $('#f').addEventListener('input', function (e) {
    if (e.target.name === errField) errField = '';
    render();
  });
  $('#scan').onclick = function () { scan(true); };
  $('#show').onclick = function () {
    var p = $('#pass');
    p.type = p.type === 'password' ? 'text' : 'password';
    render();
  };
  $('#f').onsubmit = function (e) {
    e.preventDefault();
    var body = new URLSearchParams();
    ['ssid', 'pass', 'mqtt_host', 'mqtt_port', 'mqtt_user', 'mqtt_pass', 'name'].forEach(function (k) {
      var v = $('#' + k).value;
      if (k === 'mqtt_host' || k === 'mqtt_port' || k === 'name') v = v.trim();  // Wi-Fi 名称和密码原样提交，空格也可能是其中一部分
      if (k === 'mqtt_port' && !v) v = '1883';
      body.append(k, v);
    });
    var btn = $('#save');
    btn.disabled = true; btn.textContent = tr('saving');
    fetch('/api/config', {method: 'POST', headers: {'X-Wyvern': '1', 'Content-Type': 'text/plain;charset=UTF-8'}, body: body.toString()})
      .then(function (r) { return r.json().then(function (j) { return {status: r.status, j: j}; }); })
      .then(function (x) {
        btn.disabled = false;
        if (x.j.ok) { $('#f').hidden = true; note('saved', 'ok', x.j.url); return; }
        if (x.status === 400) {
          errField = x.j.field || '';
          if (errField === 'mqtt_host' || errField === 'mqtt_port' || errField === 'mqtt_user' || errField === 'mqtt_pass') $('#mqttBox').open = true;
          if (errField === 'name') $('#name').closest('details').open = true;
          note('fixField', 'bad');
          var el = $('#' + errField);
          if (el) el.focus();
          return;
        }
        note(x.status === 403 ? 'hotspot' : x.status === 401 ? 'auth' : 'saveFail', 'bad');
      })
      .catch(function () { btn.disabled = false; note('fail', 'bad'); });
  };

  render();
  load();
})();
</script>
</body>
</html>
)HTML";
