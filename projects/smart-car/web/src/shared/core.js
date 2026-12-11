// 两个页面共用的工具：DOM、设置存储、三语、主题、提示、分段选择、口令。
// 构建时和页面脚本一起包进同一个函数作用域，STRINGS、BUILD、STORE_KEY 由 build.py 注入。

const $ = (sel, root) => (root || document).querySelector(sel);
const $$ = (sel, root) => Array.from((root || document).querySelectorAll(sel));
const clamp = (v, lo, hi) => Math.min(hi, Math.max(lo, v));

// ---------- 设置 ----------
// schema：{ 名称: { def: 默认值, values?: [可选值], min?, max? } }
// 读到的值不合法（手改过、旧版本留下的）时回退到默认值，不会让页面崩掉。
function createStore(key, schema) {
  const data = {};
  const listeners = [];
  let saved = {};
  try { saved = JSON.parse(localStorage.getItem(key)) || {}; } catch (e) { saved = {}; }
  const valid = (name, v) => {
    const r = schema[name];
    if (!r) return false;
    if (r.values) return r.values.includes(v);
    if (typeof r.def === 'number') return typeof v === 'number' && isFinite(v) && v >= r.min && v <= r.max;
    return typeof v === typeof r.def;
  };
  for (const k in schema) data[k] = valid(k, saved[k]) ? saved[k] : schema[k].def;
  const persist = () => { try { localStorage.setItem(key, JSON.stringify(data)); } catch (e) { /* 隐私模式下可能不可写 */ } };
  return {
    get: k => data[k],
    set(k, v) {
      if (!valid(k, v) || data[k] === v) return;
      data[k] = v;
      persist();
      listeners.forEach(f => f(k, v));
    },
    reset() {
      for (const k in schema) data[k] = schema[k].def;
      persist();
      for (const k in schema) listeners.forEach(f => f(k, data[k]));
    },
    on: f => listeners.push(f),
  };
}

// ---------- 三语 ----------
// STRINGS：{ key: [中文, English, Italiano] }，build.py 会检查每个 key 三种语言齐全。
const LANGS = ['zh', 'en', 'it'];
const LOCALES = { zh: 'zh-CN', en: 'en', it: 'it-IT' };
let langIdx = 0;

function resolveLang(pref) {
  if (LANGS.includes(pref)) return pref;
  for (const l of navigator.languages || [navigator.language || '']) {
    const p = String(l).slice(0, 2).toLowerCase();
    if (LANGS.includes(p)) return p;
  }
  return 'en';
}

function t(key, vars) {
  const e = STRINGS[key];
  let s = e ? e[langIdx] : key;
  if (vars) s = s.replace(/\{(\w+)\}/g, (m, k) => (k in vars ? vars[k] : m));
  return s;
}

function currentLang() { return LANGS[langIdx]; }

// 标记了 data-t / data-t-tip / data-t-ph / data-t-aria 的元素在切换语言时自动更新
function applyLang(lang, root) {
  langIdx = Math.max(0, LANGS.indexOf(lang));
  document.documentElement.lang = LOCALES[lang];
  const r = root || document;
  $$('[data-t]', r).forEach(el => { el.textContent = t(el.dataset.t); });
  $$('[data-t-tip]', r).forEach(el => {
    const s = t(el.dataset.tTip);
    el.setAttribute('aria-label', s);
    el.title = s;
  });
  $$('[data-t-aria]', r).forEach(el => el.setAttribute('aria-label', t(el.dataset.tAria)));
  $$('[data-t-ph]', r).forEach(el => { el.placeholder = t(el.dataset.tPh); });
  document.title = t('title');
}

// ---------- 主题 ----------
const mqLight = matchMedia('(prefers-color-scheme: light)');

function applyTheme(pref, accent) {
  const d = document.documentElement;
  d.dataset.theme = pref === 'light' || pref === 'dark' ? pref : (mqLight.matches ? 'light' : 'dark');
  if (accent && accent !== 'teal') d.dataset.accent = accent; else delete d.dataset.accent;
  const meta = $('meta[name=theme-color]');
  if (meta) meta.content = getComputedStyle(d).getPropertyValue('--bg').trim();
}

// ---------- 轻提示 ----------
function toast(msg, bad) {
  const box = $('#toasts');
  const el = document.createElement('div');
  el.className = bad ? 'toast bad' : 'toast';
  el.textContent = msg;
  box.appendChild(el);
  while (box.children.length > 3) box.firstChild.remove();
  setTimeout(() => el.remove(), bad ? 4000 : 2400);
}

// 屏幕阅读器播报（不显示）
function announce(msg) {
  const el = $('#announce');
  el.textContent = '';
  setTimeout(() => { el.textContent = msg; }, 30);
}

// ---------- 振动（触感反馈） ----------
function vibrate(pattern) {
  if (!navigator.vibrate) return;
  try { navigator.vibrate(pattern); } catch (e) { /* 部分浏览器在没有用户手势时拒绝 */ }
}

// ---------- 滑块：已选部分用强调色填充（CSS 读 --r，0~1） ----------
function fillRange(el) {
  const min = +el.min || 0, max = +el.max || 100;
  el.style.setProperty('--r', ((+el.value - min) / (max - min || 1)).toFixed(4));
}
function setRange(el, v) { el.value = v; fillRange(el); }
document.addEventListener('input', e => { if (e.target.type === 'range') fillRange(e.target); });

// ---------- 分段选择（radiogroup），支持方向键切换 ----------
function bindSeg(el, value, onPick) {
  const btns = $$('[role=radio]', el);
  const render = v => btns.forEach(b => {
    const on = b.dataset.v === String(v);
    b.setAttribute('aria-checked', on);
    b.tabIndex = on || (v == null && b === btns[0]) ? 0 : -1;
  });
  btns.forEach((b, i) => {
    b.addEventListener('click', () => { onPick(b.dataset.v); render(b.dataset.v); });
    b.addEventListener('keydown', e => {
      const d = { ArrowRight: 1, ArrowDown: 1, ArrowLeft: -1, ArrowUp: -1 }[e.key];
      if (!d) return;
      e.preventDefault();
      e.stopPropagation();
      const n = btns[(i + d + btns.length) % btns.length];
      n.focus();
      n.click();
    });
  });
  render(value);
  return render;
}

// 设置面板：<dialog>，点遮罩关闭
function bindDialog(dlg, openBtn, onOpen) {
  openBtn.addEventListener('click', () => {
    if (onOpen) onOpen();
    dlg.showModal();
  });
  $$('[data-close]', dlg).forEach(b => b.addEventListener('click', () => dlg.close()));
  dlg.addEventListener('click', e => { if (e.target === dlg) dlg.close(); });
}

// ---------- 访问口令 ----------
// 链接里带 #token=xxx 时读入并存起来，然后从地址栏抹掉，避免截图或分享时泄露。
function readToken(storage, key) {
  const m = /(?:^#|&)token=([^&]+)/.exec(location.hash);
  if (m) {
    let tok = m[1];
    try { tok = decodeURIComponent(tok); } catch (e) { /* 链接里的 % 不完整：按原样用 */ }
    try { storage.setItem(key, tok); } catch (e) { /* 不可写时只在本次页面内有效 */ }
    window.history.replaceState(null, '', location.pathname + location.search);
    return tok;
  }
  try { return storage.getItem(key) || ''; } catch (e) { return ''; }
}

function saveToken(storage, key, tok) {
  try { if (tok) storage.setItem(key, tok); else storage.removeItem(key); } catch (e) { /* 同上 */ }
}

// 带超时的 fetch，返回 JSON；非 2xx 抛出带 status 的错误
function fetchJson(url, opts, timeoutMs) {
  const ctl = new AbortController();
  const timer = setTimeout(() => ctl.abort(), timeoutMs || 3000);
  return fetch(url, Object.assign({ cache: 'no-store', signal: ctl.signal }, opts))
    // 2xx 却不是 JSON（如被代理或认证页面截走）算失败；非 2xx 的正文可以不是 JSON
    .then(r => r.json().catch(e => { if (r.ok) throw e; return {}; }).then(body => {
      if (!r.ok) {
        const err = new Error(body.error || 'HTTP ' + r.status);
        err.status = r.status;
        err.body = body;
        throw err;
      }
      return body;
    }))
    .finally(() => clearTimeout(timer));
}
