// ---------- 地图：位置、轨迹、建图栅格、地点、路线 ----------
// 坐标都是运动坐标（起点或上次归零处为原点、车头朝上为 +y），和 go_to / navigate_to 一致。
// api/map 每 2 秒取一次：建图栅格（只含探过的范围）、记住的地点、导航规划的路线；模拟器另给墙、家具、物体。
// 点地图添加途经点，按住拖动画路线，点“出发”后网关依次走过去（能建图时自动绕开障碍）。
const canvas = $('#map');
const MAP_POLL_MS = 2000;
const ROUTE_STEP_CM = 12;        // 拖动时每隔多少厘米取一个点
const ROUTE_SIMPLIFY_CM = 6;     // 化简拖动轨迹的容差
const TAP_PX = 6;                // 指针移动小于这个距离算点按
const HOLD_MS = 300;             // 触屏上按住这么久再拖才是画线；直接拖是滚动页面
const COORD_MAX = 500;           // 和网关的 MAX_NAV_CM 一致
let trail = [];
let lastPose = null;
let lastDist = null;
let route = [];                  // 规划中的途经点
let job = null;                  // 网关返回的任务进度 {kind, targets, done, total, state, detail, place}
let drawing = null;              // 正在拖动画的线
let view = null;                 // 视野 {cx, cy, half}，只扩不缩，清除轨迹时重置
let mapData = null;              // api/map 的结果
let gridImg = null;              // 栅格渲染成的离屏画布
let gridKey = '';                // 上次渲染的栅格（内容没变就不重画）
let cursor = null;               // 键盘操作地图时的十字光标（地图坐标）
let shownPose = null;            // 画出来的小车位置：两次状态之间平滑过渡
let poseAnim = 0;
let mapOnScreen = true;
let mapTimer = 0;

const maxPoints = () => +info.max_path_points || 20;
const routeBusy = () => !!(lastStatus && lastStatus.task);

// 颜色都来自 CSS 变量；画布要 rgb 数值时借一个 1×1 画布把任意 CSS 颜色转成 [r, g, b]
let cssCache = null;
const col = n => (cssCache || (cssCache = getComputedStyle(document.documentElement))).getPropertyValue(n).trim();
const probeCtx = document.createElement('canvas').getContext('2d', { willReadFrequently: true });
function rgbOf(color) {
  probeCtx.clearRect(0, 0, 1, 1);
  probeCtx.fillStyle = color;
  probeCtx.fillRect(0, 0, 1, 1);
  return Array.from(probeCtx.getImageData(0, 0, 1, 1).data.slice(0, 3));
}
// 场景物体自带颜色（浅米色的墙之类），在浅色主题的底色上可能看不清：
// 对比度不到 3:1 时一点点往前景色拉近，够了就停，尽量保留原来的色相
const luminance = rgb => rgb.map(v => (v /= 255) <= 0.03928 ? v / 12.92 : ((v + 0.055) / 1.055) ** 2.4)
  .reduce((s, v, i) => s + v * [0.2126, 0.7152, 0.0722][i], 0);
const contrast = (a, b) => { const x = luminance(a), y = luminance(b); return (Math.max(x, y) + 0.05) / (Math.min(x, y) + 0.05); };
const legibleCache = new Map();
function legible(color) {
  const bg = col('--surface-2'), key = color + bg;
  if (!legibleCache.has(key)) {
    const c = rgbOf(color), back = rgbOf(bg), fg = rgbOf(col('--fg'));
    let mix = c;
    for (let k = 0.1; k <= 1 && contrast(mix, back) < 3; k += 0.1) mix = c.map((v, i) => Math.round(v + (fg[i] - v) * k));
    legibleCache.set(key, mix === c ? color : `rgb(${mix.join(',')})`);
  }
  return legibleCache.get(key);
}

function worldBox() {
  const s = mapData && mapData.world && mapData.world.surfaces;
  if (!s || !s.length) return null;
  const xs = s.flatMap(w => [w[0], w[2]]);
  const ys = s.flatMap(w => [w[1], w[3]]);
  return [Math.min(...xs), Math.min(...ys), Math.max(...xs), Math.max(...ys)];
}

// 只有用键盘（Tab）选中地图时才进入键盘模式；鼠标点地图也会让它获得焦点，但不算
const mapKeyboard = () => document.activeElement === canvas && canvas.matches(':focus-visible');

function extent() {
  const pts = trail.concat(route.map(([x, y]) => ({ x, y })));
  if (cursor && mapKeyboard()) pts.push({ x: cursor[0], y: cursor[1] });
  if (job && job.state === 'run') job.targets.forEach(([x, y]) => pts.push({ x, y }));
  if (lastPose) pts.push(lastPose);
  if (mapData) {
    mapData.places.forEach(p => pts.push(p));
    const g = mapData.grid;
    if (g) pts.push({ x: g.x0, y: g.y0 }, { x: g.x0 + g.w * g.res, y: g.y0 + g.h * g.res });
  }
  const wb = worldBox();
  if (wb) pts.push({ x: wb[0], y: wb[1] }, { x: wb[2], y: wb[3] });
  if (!pts.length) return { cx: 0, cy: 0, half: 100 };
  const xs = pts.map(p => p.x);
  const ys = pts.map(p => p.y);
  const lo = [Math.min(...xs), Math.min(...ys)];
  const hi = [Math.max(...xs), Math.max(...ys)];
  const pad = wb ? 0 : 20;
  const fits = view && lo[0] >= view.cx - view.half + pad && hi[0] <= view.cx + view.half - pad &&
    lo[1] >= view.cy - view.half + pad && hi[1] <= view.cy + view.half - pad;
  if (!fits) {
    const span = Math.max(hi[0] - lo[0], hi[1] - lo[1]) / 2;
    view = { cx: (lo[0] + hi[0]) / 2, cy: (lo[1] + hi[1]) / 2, half: Math.max(100, wb ? span * 1.06 : span * 1.25 + 40) };
  }
  return view;
}

function geometry() {
  const dpr = window.devicePixelRatio || 1;
  const W = Math.round(canvas.clientWidth * dpr);
  const e = extent();
  const scale = W / 2 / e.half;
  return {
    dpr, W, scale, e,
    X: x => W / 2 + (x - e.cx) * scale,
    Y: y => W / 2 - (y - e.cy) * scale,
    // 指针坐标（CSS 像素，相对画布）→ 地图坐标
    toMap: (px, py) => [e.cx + (px * dpr - W / 2) / scale, e.cy - (py * dpr - W / 2) / scale],
  };
}

function addPose(p, d) {
  const prev = trail[trail.length - 1];
  if (!prev || Math.hypot(p.x - prev.x, p.y - prev.y) > 1) trail.push({ x: p.x, y: p.y });
  if (trail.length > 800) trail.shift();
  lastPose = p;
  lastDist = d;
  $('#pose').textContent = t('pose', { x: num(p.x), y: num(p.y), h: num(p.heading) });
  animatePose();
}

// 小车位置的过渡动画：状态每 0.3~0.6 秒来一次，中间按时间插值，车在地图上连续移动而不是一跳一跳。
// 系统设置了“减少动态效果”、跳得太远（重置位置、校正）或地图没显示时直接到位。
const POSE_ANIM_MS = 280;
const reducedMotion = matchMedia('(prefers-reduced-motion: reduce)');
function animatePose() {
  cancelAnimationFrame(poseAnim);
  const to = lastPose;
  const from = shownPose;
  if (!from || reducedMotion.matches || $('#mapCard').hidden || document.hidden || !mapOnScreen ||
      Math.hypot(to.x - from.x, to.y - from.y) > 80) {
    shownPose = to;
    return;
  }
  const dh = ((to.heading - from.heading) % 360 + 540) % 360 - 180;    // 走短的那一边
  const t0 = performance.now();
  const frame = now => {
    const k = Math.min(1, (now - t0) / POSE_ANIM_MS);
    const e = 1 - (1 - k) * (1 - k);
    shownPose = k >= 1 ? to : {
      x: from.x + (to.x - from.x) * e,
      y: from.y + (to.y - from.y) * e,
      heading: (from.heading + dh * e + 360) % 360,
    };
    drawMap();
    if (k < 1) poseAnim = requestAnimationFrame(frame);
  };
  poseAnim = requestAnimationFrame(frame);
}

// 栅格：每格一个有符号字节，>occ 是障碍，<-occ 是空地，其余没探过（透明）
function renderGrid(force) {
  const g = mapData && mapData.grid;
  if (!g) { gridImg = null; gridKey = ''; return; }
  const key = [g.x0, g.y0, g.w, g.h, g.cells].join();
  if (key === gridKey && gridImg && !force) return;
  gridKey = key;
  const raw = atob(g.cells);
  const off = document.createElement('canvas');
  off.width = g.w;
  off.height = g.h;
  const ctx = off.getContext('2d');
  const img = ctx.createImageData(g.w, g.h);
  const occ = rgbOf(col('--map-occ'));
  const free = rgbOf(col('--map-free'));
  for (let j = 0; j < g.h; j++) {
    for (let i = 0; i < g.w; i++) {
      let v = raw.charCodeAt(j * g.w + i);
      if (v > 127) v -= 256;
      const c = v > g.occ ? occ : v < -g.occ ? free : null;
      if (!c) continue;
      const k = ((g.h - 1 - j) * g.w + i) * 4;   // 画布的行从上往下，地图的 y 从下往上
      img.data[k] = c[0];
      img.data[k + 1] = c[1];
      img.data[k + 2] = c[2];
      img.data[k + 3] = Math.min(255, 90 + Math.abs(v) * 1.3);
    }
  }
  ctx.putImageData(img, 0, 0);
  gridImg = off;
}

function polyline(ctx, pts, X, Y) {
  ctx.beginPath();
  pts.forEach(([x, y], i) => (i ? ctx.lineTo(X(x), Y(y)) : ctx.moveTo(X(x), Y(y))));
}

function dot(ctx, g, x, y, r, fill, label) {
  ctx.beginPath();
  ctx.arc(g.X(x), g.Y(y), r * g.dpr, 0, Math.PI * 2);
  ctx.fillStyle = fill;
  ctx.fill();
  if (label != null) {
    ctx.fillStyle = col('--accent-fg');
    ctx.font = `600 ${10 * g.dpr}px ${col('--font')}`;
    ctx.textAlign = 'center';
    ctx.textBaseline = 'middle';
    ctx.fillText(String(label), g.X(x), g.Y(y) + 0.5 * g.dpr);
  }
}

// lift：标签再往上抬多少地图厘米（圆柱按半径抬，免得字压在圆圈上）
function tag(ctx, g, x, y, text, color, lift = 0) {
  ctx.font = `600 ${11 * g.dpr}px ${col('--font')}`;
  ctx.textAlign = 'center';
  ctx.textBaseline = 'bottom';
  ctx.lineWidth = 3 * g.dpr;
  ctx.strokeStyle = col('--surface-2');
  // 靠边的标签整体挪回画布内，长译名也不会被截掉
  const half = ctx.measureText(text).width / 2 + 3 * g.dpr;
  const tx = Math.min(Math.max(g.X(x), half), ctx.canvas.width - half);
  const ty = Math.max(g.Y(y) - lift * g.scale - 7 * g.dpr, 14 * g.dpr);
  ctx.strokeText(text, tx, ty);
  ctx.fillStyle = color;
  ctx.fillText(text, tx, ty);
}

function drawMap() {
  if ($('#mapCard').hidden || !canvas.clientWidth || !mapOnScreen) return;
  const pose = shownPose || lastPose;     // 画车用动画中的位置
  const g = geometry();
  const { X, Y, dpr, W, scale } = g;
  if (canvas.width !== W) { canvas.width = W; canvas.height = W; }
  const ctx = canvas.getContext('2d');
  ctx.setTransform(1, 0, 0, 1, 0, 0);
  ctx.clearRect(0, 0, W, W);
  ctx.lineJoin = 'round';
  ctx.lineCap = 'round';
  // 建图栅格
  if (gridImg) {
    const gd = mapData.grid;
    ctx.imageSmoothingEnabled = false;
    ctx.drawImage(gridImg, X(gd.x0), Y(gd.y0 + gd.h * gd.res), gd.w * gd.res * scale, gd.h * gd.res * scale);
  }
  // 网格：视野大时放宽间距
  const step = g.e.half > 400 ? 100 : 50;
  ctx.strokeStyle = col('--line');
  ctx.lineWidth = dpr;
  ctx.globalAlpha = 0.45;
  ctx.beginPath();
  for (let v = Math.floor((g.e.cx - g.e.half) / step) * step; v <= g.e.cx + g.e.half; v += step) { ctx.moveTo(X(v), 0); ctx.lineTo(X(v), W); }
  for (let v = Math.floor((g.e.cy - g.e.half) / step) * step; v <= g.e.cy + g.e.half; v += step) { ctx.moveTo(0, Y(v)); ctx.lineTo(W, Y(v)); }
  ctx.stroke();
  ctx.globalAlpha = 1;
  // 模拟器：循迹黑线、墙和家具（按场景里的颜色）、有名字的物体
  const world = mapData && mapData.world;
  if (world) {
    if (world.line.length > 1) {
      ctx.strokeStyle = col('--dim');
      ctx.globalAlpha = 0.6;
      ctx.lineWidth = 2 * scale;
      polyline(ctx, world.line, X, Y);
      ctx.stroke();
      ctx.globalAlpha = 1;
    }
    ctx.lineWidth = 3 * dpr;
    world.surfaces.forEach(([x1, y1, x2, y2, color]) => {
      ctx.strokeStyle = color ? legible(color) : col('--fg');
      ctx.beginPath();
      ctx.moveTo(X(x1), Y(y1));
      ctx.lineTo(X(x2), Y(y2));
      ctx.stroke();
    });
    world.objects.forEach(o => tag(ctx, g, o.x, o.y, STRINGS['obj_' + o.name] ? t('obj_' + o.name) : o.name, col('--dim'), o.r || 0));
  }
  // 走过的轨迹
  if (trail.length > 1) {
    ctx.strokeStyle = col('--accent');
    ctx.globalAlpha = 0.45;
    ctx.lineWidth = 2 * dpr;
    // 轨迹最后一点跟着车走，动画过程中线不会跑到车前面去
    polyline(ctx, trail.slice(0, -1).map(p => [p.x, p.y]).concat(pose ? [[pose.x, pose.y]] : []), X, Y);
    ctx.stroke();
    ctx.globalAlpha = 1;
  }
  // 导航规划的绕障路线（执行中才画）
  const navPath = routeBusy() && mapData && mapData.nav_path.length > 1;
  if (navPath) {
    ctx.setLineDash([2 * dpr, 4 * dpr]);
    ctx.strokeStyle = col('--accent-ink');
    ctx.lineWidth = 2 * dpr;
    polyline(ctx, mapData.nav_path, X, Y);
    ctx.stroke();
    ctx.setLineDash([]);
  }
  // 记住的地点
  if (mapData) {
    mapData.places.forEach(p => {
      const s = 6 * dpr;
      ctx.fillStyle = col('--ok');
      ctx.beginPath();
      ctx.moveTo(X(p.x), Y(p.y) - s);
      ctx.lineTo(X(p.x) + s, Y(p.y));
      ctx.lineTo(X(p.x), Y(p.y) + s);
      ctx.lineTo(X(p.x) - s, Y(p.y));
      ctx.closePath();
      ctx.fill();
      tag(ctx, g, p.x, p.y, p.name, col('--ok'));
    });
  }
  // 正在执行的路线：已到达的点变淡，下一个点放大
  if (job && job.state === 'run' && job.targets.length) {
    const rest = job.targets.slice(job.done);
    if (pose && rest.length && !navPath) {
      ctx.strokeStyle = col('--accent-ink');
      ctx.lineWidth = 2.5 * dpr;
      polyline(ctx, [[pose.x, pose.y], ...rest], X, Y);
      ctx.stroke();
    }
    job.targets.forEach(([x, y], i) => {
      ctx.globalAlpha = i < job.done ? 0.35 : 1;
      dot(ctx, g, x, y, i === job.done ? 7 : 5, col('--accent'));
    });
    ctx.globalAlpha = 1;
  }
  // 规划中的路线：虚线 + 编号
  const plan = drawing && drawing.drag ? route.concat(drawing.pts) : route;
  if (plan.length) {
    ctx.setLineDash([6 * dpr, 5 * dpr]);
    ctx.strokeStyle = col('--accent-ink');
    ctx.lineWidth = 2 * dpr;
    polyline(ctx, pose ? [[pose.x, pose.y], ...plan] : plan, X, Y);
    ctx.stroke();
    ctx.setLineDash([]);
    route.forEach(([x, y], i) => dot(ctx, g, x, y, 8, col('--accent'), i + 1));
  }
  // 键盘光标：地图有焦点时显示
  if (cursor && mapKeyboard()) {
    const cx = X(cursor[0]);
    const cy = Y(cursor[1]);
    const s = 10 * dpr;
    ctx.strokeStyle = col('--accent-ink');
    ctx.lineWidth = 2 * dpr;
    ctx.beginPath();
    ctx.moveTo(cx - s, cy);
    ctx.lineTo(cx + s, cy);
    ctx.moveTo(cx, cy - s);
    ctx.lineTo(cx, cy + s);
    ctx.stroke();
  }
  if (!pose) return;
  // 超声波测距线
  const h = pose.heading * Math.PI / 180;
  const fx = Math.sin(h);
  const fy = Math.cos(h);
  if (lastDist != null) {
    ctx.setLineDash([4 * dpr, 4 * dpr]);
    ctx.strokeStyle = col(lastDist < (+info.obstacle_cm || 20) ? '--danger' : '--warn');
    ctx.lineWidth = 1.5 * dpr;
    ctx.beginPath();
    ctx.moveTo(X(pose.x), Y(pose.y));
    ctx.lineTo(X(pose.x + fx * lastDist), Y(pose.y + fy * lastDist));
    ctx.stroke();
    ctx.setLineDash([]);
  }
  // 小车：箭头形，尖端朝车头；按屏幕像素定大小，视野再大也看得清
  const r = 9 * dpr / scale;
  const px = pose.x;
  const py = pose.y;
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

// ---------- 地图数据 ----------
function loadMap() {
  clearTimeout(mapTimer);
  if ($('#mapCard').hidden || document.hidden || !info.max_path_points) return;
  api('api/map', undefined, 4000).then(m => {
    mapData = m;
    renderGrid();
    renderPlaces();
    drawMap();
  }, () => {}).finally(() => { mapTimer = setTimeout(loadMap, MAP_POLL_MS); });
}
document.addEventListener('visibilitychange', loadMap);

function renderPlaces() {
  const box = $('#places');
  const places = (mapData && mapData.places) || [];
  box.hidden = !places.length;
  const key = currentLang() + '\n' + places.map(p => p.name).join('\n');
  if (box.dataset.key === key) return;
  box.dataset.key = key;
  box.textContent = '';
  box.append(el('span', 'label', t('places')));
  // 按钮上只写地点名（各语言不用处理冠词、格），完整说法放在无障碍名称和提示里
  places.forEach(p => {
    const b = el('button', 'chip', p.name);
    b.type = 'button';
    b.title = t('goPlace', { name: p.name });
    b.setAttribute('aria-label', b.title);
    b.disabled = routeBusy();
    b.addEventListener('click', () => startJob('api/place', { name: p.name }));
    box.append(b);
  });
}

// ---------- 路线规划 ----------
// Ramer–Douglas–Peucker：拖动画出的密集点化简成少量拐点
function simplify(pts, eps) {
  if (pts.length < 3) return pts;
  const [ax, ay] = pts[0];
  const [bx, by] = pts[pts.length - 1];
  const len = Math.hypot(bx - ax, by - ay) || 1;
  let best = -1;
  let far = 0;
  for (let i = 1; i < pts.length - 1; i++) {
    const d = Math.abs((bx - ax) * (ay - pts[i][1]) - (ax - pts[i][0]) * (by - ay)) / len;
    if (d > far) { far = d; best = i; }
  }
  if (far <= eps) return [pts[0], pts[pts.length - 1]];
  return simplify(pts.slice(0, best + 1), eps).slice(0, -1).concat(simplify(pts.slice(best), eps));
}

function clampPoint([x, y]) {
  const wb = worldBox();
  if (wb) return [clamp(x, wb[0] + 12, wb[2] - 12), clamp(y, wb[1] + 12, wb[3] - 12)];
  return [clamp(x, -COORD_MAX, COORD_MAX), clamp(y, -COORD_MAX, COORD_MAX)];
}

function addPoints(pts) {
  const room = maxPoints() - route.length;
  if (pts.length > room) toast(t('routeFull', { n: maxPoints() }), true);
  route = route.concat(pts.slice(0, Math.max(0, room)).map(p => clampPoint(p).map(v => Math.round(v * 10) / 10)));
  renderRoute();
}

// “1 个途经点”和“3 个途经点”在英语、意大利语里单复数不同
const pointsText = n => t(n === 1 ? 'routePoint1' : 'routePoints', { n });

function renderRoute() {
  const runningNow = job && job.state === 'run';
  // 路线或去地点进行中时，“出发”变成“停车”
  const go = $('#routeGo');
  go.disabled = runningNow ? false : !route.length || routeBusy();
  go.classList.toggle('primary', !runningNow);
  go.classList.toggle('danger', !!runningNow);
  const goText = t(runningNow ? 'driveStop' : 'routeGo');
  if (go.textContent !== goText) go.textContent = goText;
  $('#routeUndo').disabled = !route.length;
  $('#routeClear').disabled = !route.length;
  $$('#places .chip').forEach(c => { c.disabled = routeBusy(); });
  let text;
  if (runningNow && job.kind === 'place') text = t('placeRun', { name: job.place });
  else if (runningNow) text = t('routeRun', { d: job.done, n: job.total });
  else if (route.length) text = pointsText(route.length);
  else text = t(info.navigation ? 'mapHintNav' : 'mapHint');
  if ($('#routeInfo').textContent !== text) $('#routeInfo').textContent = text;
  drawMap();
}

function startJob(path, body) {
  $('#routeGo').disabled = true;
  return api(path, body, 5000).then(r => {
    job = r.job;
    if (path === 'api/path') route = [];
    if (lastStatus) lastStatus.task = job.kind;
    renderRoute();
    schedulePoll(0);
    loadMap();
  }, err => {
    const code = err.body && err.body.code;
    toast(code && STRINGS['err_' + code] ? t('err_' + code) : t('err_network'), true);
    renderRoute();
  });
}

function pointerPos(e) {
  const r = canvas.getBoundingClientRect();
  return [e.clientX - r.left, e.clientY - r.top];
}

// 鼠标、手写笔：点按加途经点，拖动画线。
// 触屏：点按加途经点；直接拖是滚动页面，按住片刻（振动一下）再拖才是画线。地图放大时页面不滚动，直接拖就画线。
canvas.addEventListener('pointerdown', e => {
  if (e.button !== 0 || !lastPose || drawing) return;
  const touch = e.pointerType === 'touch' && !$('#mapCard').classList.contains('expanded');
  if (!touch) {
    e.preventDefault();
    canvas.setPointerCapture(e.pointerId);
  }
  const p = pointerPos(e);
  drawing = { id: e.pointerId, start: p, drag: false, armed: !touch, timer: 0, pts: [geometry().toMap(...p)] };
  if (touch) {
    const d = drawing;
    d.timer = setTimeout(() => { if (drawing === d) { d.armed = true; buzz(10); } }, HOLD_MS);
  }
});
// 已经按住进入画线时，不让页面跟着滚动
canvas.addEventListener('touchmove', e => { if (drawing && drawing.armed) e.preventDefault(); }, { passive: false });
canvas.addEventListener('contextmenu', e => e.preventDefault());
canvas.addEventListener('pointermove', e => {
  if (!drawing || drawing.id !== e.pointerId) return;
  const p = pointerPos(e);
  if (!drawing.drag && Math.hypot(p[0] - drawing.start[0], p[1] - drawing.start[1]) < TAP_PX) return;
  if (!drawing.armed) {          // 触屏上没按住就拖：是在滚动，不算点按也不画线
    clearTimeout(drawing.timer);
    drawing = null;
    return;
  }
  drawing.drag = true;
  const m = geometry().toMap(...p);
  const last = drawing.pts[drawing.pts.length - 1];
  if (Math.hypot(m[0] - last[0], m[1] - last[1]) >= ROUTE_STEP_CM) {
    drawing.pts.push(m);
    drawMap();
  }
});
const finishDrawing = e => {
  if (!drawing || drawing.id !== e.pointerId) return;
  const d = drawing;
  drawing = null;
  clearTimeout(d.timer);
  if (e.type === 'pointercancel') { drawMap(); return; }
  if (!d.drag) { addPoints([d.pts[0]]); return; }
  d.pts.push(geometry().toMap(...pointerPos(e)));
  let eps = ROUTE_SIMPLIFY_CM;
  let pts = simplify(d.pts, eps);
  // 点太多就放宽容差，直到放得下
  while (pts.length > maxPoints() - route.length && eps < 200) { eps *= 1.6; pts = simplify(d.pts, eps); }
  // 从车旁边开始拖时，起点不用单独去一趟
  if (lastPose && !route.length && Math.hypot(pts[0][0] - lastPose.x, pts[0][1] - lastPose.y) < 15) pts = pts.slice(1);
  addPoints(pts);
};
canvas.addEventListener('pointerup', finishDrawing);
canvas.addEventListener('pointercancel', finishDrawing);

// 放大地图：铺满顶栏以下的区域，方便在手机上画路线
function setMapBig(on) {
  const card = $('#mapCard');
  if (on) {
    window.scrollTo(0, 0);       // 顶栏不吸顶：先滚回顶部，让急停按钮露在放大的地图上面
    document.documentElement.style.setProperty('--top-h', Math.ceil($('.top').getBoundingClientRect().bottom + 8) + 'px');
  }
  card.classList.toggle('expanded', on);
  document.documentElement.classList.toggle('map-big', on);
  const btn = $('#mapBig');
  btn.setAttribute('aria-pressed', String(on));
  btn.querySelector('use').setAttribute('href', on ? '#i-shrink' : '#i-expand');
  view = null;
  drawMap();
  if (!on) card.scrollIntoView({ block: 'nearest' });
}
$('#mapBig').addEventListener('click', () => setMapBig(!$('#mapCard').classList.contains('expanded')));

// 键盘：地图获得焦点后方向键移动十字光标（按住 Shift 步子大些），Enter 或空格在光标处加途经点，Backspace 撤销
const CURSOR_STEP_CM = 10;
canvas.addEventListener('focus', () => {
  if (!cursor && lastPose) cursor = [lastPose.x, lastPose.y];
  drawMap();
});
canvas.addEventListener('blur', () => drawMap());
canvas.addEventListener('keydown', e => {
  if (e.altKey || e.ctrlKey || e.metaKey) return;
  const step = CURSOR_STEP_CM * (e.shiftKey ? 5 : 1);
  const move = { ArrowUp: [0, step], ArrowDown: [0, -step], ArrowLeft: [-step, 0], ArrowRight: [step, 0] }[e.key];
  if (move) {
    const c = cursor || (lastPose ? [lastPose.x, lastPose.y] : [0, 0]);
    cursor = clampPoint([c[0] + move[0], c[1] + move[1]]);
    announce(t('mapCursor', { x: num(cursor[0]), y: num(cursor[1]) }));
    drawMap();
  } else if (e.key === 'Enter' || e.key === ' ') {
    if (cursor && lastPose) {
      addPoints([cursor]);
      announce(pointsText(route.length));
    } else {
      announce(t('mapNoPose'));
    }
  } else if (e.key === 'Backspace' && route.length) {
    route.pop();
    renderRoute();
    announce(pointsText(route.length));
  } else {
    return;
  }
  e.preventDefault();
  e.stopPropagation();
});

$('#routeUndo').addEventListener('click', () => { route.pop(); renderRoute(); });
$('#routeClear').addEventListener('click', () => { route = []; renderRoute(); });
$('#routeGo').addEventListener('click', () => {
  if (job && job.state === 'run') emergencyStop();
  else if (route.length) startJob('api/path', { points: route });
});
$('#clearTrail').addEventListener('click', () => {
  trail = lastPose ? [{ x: lastPose.x, y: lastPose.y }] : [];
  view = null;
  drawMap();
});

// 任务结束时提示一次结果
function jobFinished(j) {
  const msgs = {
    done: j.kind === 'place' ? t('placeDone', { name: j.place }) : t('routeDone'),
    blocked: t('routeBlocked'), aborted: t('routeAborted'), unreachable: t('routeUnreachable'),
  };
  const msg = msgs[j.state] || t('routeFailed', { e: j.detail || '' });
  const bad = j.state === 'blocked' || j.state === 'unreachable' || j.state === 'failed';
  buzz(bad ? [70, 50, 70] : 30);
  toast(msg, bad);
  announce(msg);
  loadMap();
}

hooks.status.push(s => {
  const wasHidden = $('#mapCard').hidden;
  $('#mapCard').hidden = !s.pose || !S.get('showMap');
  if ($('#mapCard').hidden && $('#mapCard').classList.contains('expanded')) setMapBig(false);
  if (s.pose) {
    addPose(s.pose, s.status ? s.status.distance_cm : null);
    $('#mapTitle').textContent = t(info.sim ? 'mapSim' : { odometry: 'mapOdo' }[s.pose.source] || 'mapEst');
    $('#mapWarn').hidden = s.pose.reliable !== false;
  }
  if (s.job) {
    const was = job;
    job = s.job;
    if (was && was.state === 'run' && job.state !== 'run') jobFinished(job);
  }
  if (wasHidden && !$('#mapCard').hidden) loadMap();
  renderRoute();
});
hooks.info.push(() => { view = null; loadMap(); renderRoute(); });
hooks.theme.push(() => { cssCache = null; renderGrid(true); drawMap(); });
hooks.lang.push(() => { renderPlaces(); renderRoute(); drawMap(); });   // 画布上的物体名也换语言
hooks.reset.push(() => { cancelAnimationFrame(poseAnim); trail = []; view = null; shownPose = null; drawMap(); });
if (window.ResizeObserver) new ResizeObserver(() => drawMap()).observe(canvas);
// 地图滚出屏幕（手机上常在下面）时不画、不做动画，回到屏幕里再补画一次
if (window.IntersectionObserver) {
  new IntersectionObserver(es => {
    mapOnScreen = es[es.length - 1].isIntersecting;
    if (mapOnScreen) drawMap();
  }).observe(canvas);
}
