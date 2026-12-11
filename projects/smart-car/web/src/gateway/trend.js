// ---------- 前方距离走势 ----------
// 状态卡里的小折线：最近 30 秒的超声波读数。线用次要色；当前值的点平时用强调色，
// 近了和大数字一样变成警告色、危险色；虚线是避障阈值。
// 两次读数隔得太久（离线）就断开不连；读数停了以后当前值的点也去掉，免得把旧读数当成现在的。
// 间隔上限要大于轮询最慢的情况：页面隐藏时 3 秒一次，单次请求最长 4 秒。
const TREND_WINDOW_MS = 30000;
const TREND_GAP_MS = 5000;
const TREND_FULL_CM = 200;          // 纵轴上限，更远的读数贴着顶画
const trendCanvas = $('#distTrend');
let trendPts = [];                  // [时间, 距离或 null]
let trendCss = null;
let trendStale = 0;
const trendCol = n => (trendCss || (trendCss = getComputedStyle(document.documentElement))).getPropertyValue(n).trim();

function drawTrend() {
  const c = trendCanvas;
  if (!c.clientWidth) return;
  const dpr = window.devicePixelRatio || 1;
  const W = Math.round(c.clientWidth * dpr);
  const H = Math.round(c.clientHeight * dpr);
  if (c.width !== W || c.height !== H) { c.width = W; c.height = H; }
  const ctx = c.getContext('2d');
  ctx.clearRect(0, 0, W, H);
  const now = performance.now();
  const pad = 4 * dpr;
  const X = ts => pad + (W - 2 * pad) * (1 - (now - ts) / TREND_WINDOW_MS);
  const Y = d => H - pad - (H - 2 * pad) * Math.min(d, TREND_FULL_CM) / TREND_FULL_CM;
  const obst = +info.obstacle_cm || 20;
  ctx.setLineDash([3 * dpr, 3 * dpr]);
  ctx.strokeStyle = trendCol('--danger');
  ctx.globalAlpha = 0.5;
  ctx.lineWidth = 1 * dpr;
  ctx.beginPath();
  ctx.moveTo(pad, Y(obst));
  ctx.lineTo(W - pad, Y(obst));
  ctx.stroke();
  ctx.setLineDash([]);
  ctx.globalAlpha = 1;
  // 折线：一段一段画，中间断了就另起一段
  ctx.strokeStyle = trendCol('--dim');
  ctx.lineWidth = 2 * dpr;
  ctx.lineJoin = 'round';
  ctx.beginPath();
  let prev = null;
  trendPts.forEach(([ts, d]) => {
    if (d == null) { prev = null; return; }
    if (prev && ts - prev < TREND_GAP_MS) ctx.lineTo(X(ts), Y(d));
    else ctx.moveTo(X(ts), Y(d));
    prev = ts;
  });
  ctx.stroke();
  const last = trendPts[trendPts.length - 1];
  if (last && last[1] != null && now - last[0] < TREND_GAP_MS) {
    const d = last[1];
    ctx.fillStyle = trendCol(d < obst ? '--danger' : d < obst * 2.5 ? '--warn' : '--accent');
    ctx.strokeStyle = trendCol('--surface');
    ctx.lineWidth = 2 * dpr;
    ctx.beginPath();
    ctx.arc(X(last[0]), Y(d), 4 * dpr, 0, Math.PI * 2);
    ctx.fill();
    ctx.stroke();
  }
}

hooks.status.push(s => {
  const d = s.status && s.status.distance_cm;
  const now = performance.now();
  trendPts.push([now, typeof d === 'number' && isFinite(d) ? d : null]);
  while (trendPts.length && now - trendPts[0][0] > TREND_WINDOW_MS + TREND_GAP_MS) trendPts.shift();
  drawTrend();
  clearTimeout(trendStale);
  trendStale = setTimeout(drawTrend, TREND_GAP_MS + 100);
});
hooks.theme.push(() => { trendCss = null; drawTrend(); });
hooks.lang.push(() => { trendCanvas.title = t('distTrend'); });
if (window.ResizeObserver) new ResizeObserver(() => drawTrend()).observe(trendCanvas);
