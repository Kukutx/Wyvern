#pragma once
// 设备自带的仪表盘页面。不引用任何外部资源，连热点、没有外网时也能用。
// 数据来自 /api/info、/api/now、/api/history；界面支持中文、英文、意大利语，跟随系统深色模式。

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
  <nav><a href="/api/now">JSON</a> &middot; <a id="csv" href="/api/history.csv"></a> &middot; <a href="/metrics">Prometheus</a></nav>
</footer>
<script>
(function () {
  'use strict';
  var L = {
    zh: {title: '环境数据', t: '温度', h: '湿度', p: '气压', dew: '露点', min: '最低', max: '最高',
      stale: '数据已有一段时间没有更新', offline: '连接不上设备，正在重试', sensor: '传感器读数失败，请检查接线',
      noData: '暂无数据', csv: '下载 CSV', uptime: '已运行', ap: '热点模式', mqttOn: 'MQTT 已连接',
      mqttOff: 'MQTT 未连接', r60: '1 小时', r360: '6 小时', r1440: '24 小时', d: ' 天 ', hr: ' 小时 ', mi: ' 分钟'},
    en: {title: 'Environment', t: 'Temperature', h: 'Humidity', p: 'Pressure', dew: 'Dew point', min: 'Min', max: 'Max',
      stale: 'No new readings for a while', offline: 'Cannot reach the device, retrying', sensor: 'Sensor read failed, check the wiring',
      noData: 'No data yet', csv: 'Download CSV', uptime: 'Up', ap: 'Hotspot mode', mqttOn: 'MQTT connected',
      mqttOff: 'MQTT disconnected', r60: '1 h', r360: '6 h', r1440: '24 h', d: 'd ', hr: 'h ', mi: 'm'},
    it: {title: 'Ambiente', t: 'Temperatura', h: 'Umidità', p: 'Pressione', dew: 'Punto di rugiada', min: 'Min', max: 'Max',
      stale: 'Nessuna lettura recente', offline: 'Dispositivo non raggiungibile, nuovo tentativo in corso', sensor: 'Lettura del sensore non riuscita, controlla i collegamenti',
      noData: 'Ancora nessun dato', csv: 'Scarica CSV', uptime: 'Attivo da', ap: 'Modalità hotspot', mqttOn: 'MQTT connesso',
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
