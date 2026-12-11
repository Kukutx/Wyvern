// 放在 <head> 里同步执行：在首帧绘制前套用主题和强调色，避免闪一下默认配色。
(function (d) {
  var s;
  try { s = JSON.parse(localStorage.getItem('__STORE__')) || {}; } catch (e) { s = {}; }
  var t = s.theme;
  if (t !== 'light' && t !== 'dark') t = matchMedia('(prefers-color-scheme: light)').matches ? 'light' : 'dark';
  d.setAttribute('data-theme', t);
  if (s.accent && s.accent !== 'teal') d.setAttribute('data-accent', s.accent);
})(document.documentElement);
