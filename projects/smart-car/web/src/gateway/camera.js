// ---------- 摄像头 ----------
// 图片要带口令头，所以用 fetch 取回再转成 blob 地址。
// “实时画面”打开时一张接一张地取（上一张回来再取下一张，最快每 250ms 一张），页面隐藏时暂停。
const CAM_MIN_MS = 250;
const CAM_TIMEOUT_MS = 6000;
let camUrl = '';
let camBusy = false;
let camTimer = 0;

function refreshCam(quiet) {
  if (!info.camera || camBusy) return Promise.resolve();
  camBusy = true;
  const headers = token ? { 'X-Token': token } : {};
  const ctl = new AbortController();
  const timer = setTimeout(() => ctl.abort(), CAM_TIMEOUT_MS);
  return fetch('api/camera', { cache: 'no-store', headers, signal: ctl.signal }).then(r => {
    if (!r.ok) throw new Error(r.status);
    return r.blob();
  }).then(b => {
    if (camUrl) URL.revokeObjectURL(camUrl);
    camUrl = URL.createObjectURL(b);
    const img = $('#cam');
    img.src = camUrl;
    img.alt = t('cameraAlt');
    img.hidden = false;
  }, () => {
    if (!quiet) toast(t('cameraFail'), true);
  }).finally(() => { clearTimeout(timer); camBusy = false; });
}

function camLoop() {
  clearTimeout(camTimer);
  if (!S.get('camLive') || !info.camera || document.hidden) return;
  const t0 = performance.now();
  refreshCam(true).then(() => {
    camTimer = setTimeout(camLoop, Math.max(0, CAM_MIN_MS - (performance.now() - t0)));
  });
}

$('#camBtn').addEventListener('click', () => refreshCam());
$('#optLive').checked = S.get('camLive');
$('#optLive').addEventListener('change', e => S.set('camLive', e.target.checked));
S.on(k => {
  if (k !== 'camLive') return;
  $('#optLive').checked = S.get('camLive');
  $('#camBtn').hidden = S.get('camLive');
  camLoop();
});
document.addEventListener('visibilitychange', camLoop);

hooks.info.push(i => {
  $('#camCard').hidden = !i.camera;
  $('#camBtn').hidden = S.get('camLive');
  if (i.camera && !camUrl) refreshCam(true);
  camLoop();
});
