"""AI 网关的网页界面：打字或说话下指令，带急停按钮。只用标准库。

默认只监听 127.0.0.1：语音输入依赖浏览器的安全上下文，localhost 满足，局域网 IP 的 http 页面不满足。
用 --host 0.0.0.0 可以让手机访问（只能打字）。
"""

from __future__ import annotations

import json
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

from .car import CarError
from .runtime import Runtime, describe_event

PAGE = r"""<!DOCTYPE html>
<html lang="zh-CN">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Wyvern AI 网关</title>
<style>
  :root { --bg:#111418; --panel:#1b2027; --fg:#e8eaed; --dim:#8a919a; --accent:#3fb6a8; --warn:#e5534b; }
  * { box-sizing:border-box; }
  body { margin:0; background:var(--bg); color:var(--fg); font-family:-apple-system,"PingFang SC","Microsoft YaHei",sans-serif;
    display:flex; flex-direction:column; height:100vh; }
  header { display:flex; justify-content:space-between; align-items:center; padding:12px 16px; gap:12px; }
  header small { color:var(--dim); }
  #log { flex:1; overflow-y:auto; padding:8px 16px; display:flex; flex-direction:column; gap:8px; }
  .msg { max-width:80%; padding:8px 12px; border-radius:10px; line-height:1.5; white-space:pre-wrap; }
  .me { align-self:flex-end; background:#24434a; }
  .ai { align-self:flex-start; background:var(--panel); }
  .act { align-self:flex-start; color:var(--dim); font-size:13px; padding:0 4px; }
  footer { padding:12px 16px 20px; display:flex; gap:8px; flex-wrap:wrap; }
  #text { flex:1; min-width:200px; padding:12px; border-radius:10px; border:1px solid #2a313a; background:var(--panel); color:var(--fg); font-size:16px; }
  button, select { padding:12px 14px; border-radius:10px; border:1px solid #2a313a; background:var(--panel); color:var(--fg); font-size:15px; }
  #stop { background:var(--warn); border:0; color:#fff; font-weight:600; }
  #mic.on { border-color:var(--accent); color:var(--accent); }
  #status { font-size:13px; color:var(--dim); }
</style>
</head>
<body>
<header>
  <div><b>Wyvern AI 网关</b> <small id="info"></small></div>
  <div id="status">--</div>
</header>
<div id="log"></div>
<footer>
  <input id="text" placeholder="例如：前进 50 厘米然后右转 90 度" autocomplete="off">
  <select id="lang" title="语音识别语言"><option value="zh-CN">中文</option><option value="en-US">English</option><option value="it-IT">Italiano</option></select>
  <button id="mic" title="按一下开始说话">🎤</button>
  <button id="send">发送</button>
  <button id="reset" title="清空对话记忆">新对话</button>
  <button id="stop">急停</button>
</footer>
<script>
(() => {
  const $ = id => document.getElementById(id);
  const log = $('log');
  let busy = false;

  function add(cls, text) {
    const d = document.createElement('div');
    d.className = 'msg ' + cls; d.textContent = text;
    log.appendChild(d); log.scrollTop = log.scrollHeight;
  }

  async function send() {
    const text = $('text').value.trim();
    if (!text || busy) return;
    $('text').value = ''; add('me', text);
    busy = true; $('send').textContent = '执行中…';
    try {
      const r = await fetch('api/chat', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ text }) });
      const data = await r.json();
      (data.actions || []).forEach(a => add('act', '· ' + a));
      add('ai', data.reply || data.error || '（无回复）');
    } catch (e) { add('ai', '网关连接失败：' + e); }
    busy = false; $('send').textContent = '发送';
  }

  $('send').onclick = send;
  $('text').addEventListener('keydown', e => { if (e.key === 'Enter') send(); });
  $('stop').onclick = () => fetch('api/stop', { method: 'POST' }).then(() => add('act', '· 已急停'));
  $('reset').onclick = () => fetch('api/reset', { method: 'POST' }).then(() => { log.innerHTML = ''; });

  // 语音输入：Chrome / Edge 的 Web Speech API，需要 localhost 或 https
  const SR = window.SpeechRecognition || window.webkitSpeechRecognition;
  if (!SR || !window.isSecureContext) { $('mic').disabled = true; $('mic').title = '当前浏览器或地址不支持语音输入'; }
  $('mic').onclick = () => {
    const rec = new SR(); rec.lang = $('lang').value; rec.interimResults = false;
    $('mic').classList.add('on');
    rec.onresult = e => { $('text').value = e.results[0][0].transcript; send(); };
    rec.onend = () => $('mic').classList.remove('on');
    rec.start();
  };

  async function poll() {
    try {
      const s = await (await fetch('api/status')).json();
      $('info').textContent = s.provider + ' · ' + s.model + ' · ' + s.car;
      if (s.error) { $('status').textContent = s.error; }
      else {
        const c = s.status; const d = c.distance_cm == null ? '--' : c.distance_cm + ' cm';
        $('status').textContent = '前方 ' + d + (c.blocked ? ' · 被拦截' : '') + (c.moving ? ' · 行驶中' : '') +
          (s.pose ? ' · 位置 (' + s.pose.x + ', ' + s.pose.y + ') 朝向 ' + s.pose.heading + '°' : '');
      }
    } catch (e) { $('status').textContent = '网关未响应'; }
    setTimeout(poll, 500);
  }
  poll();
})();
</script>
</body>
</html>
"""  # noqa: E501 内嵌网页，长行是 CSS/HTML


# 每个响应都带上：不许被别的网站用 iframe 嵌入（防点击劫持：嵌入后点按钮发出的请求是同源的，
# Origin 校验挡不住）、不猜内容类型、不带 Referer、不缓存状态和对话
SECURITY_HEADERS = (
    ("X-Frame-Options", "DENY"),
    ("Content-Security-Policy", "frame-ancestors 'none'"),
    ("X-Content-Type-Options", "nosniff"),
    ("Referrer-Policy", "no-referrer"),
    ("Cache-Control", "no-store"),
)


def make_handler(rt: Runtime):
    chat_lock = threading.Lock()

    class Handler(BaseHTTPRequestHandler):
        def log_message(self, fmt, *args):  # 安静一点，只在出错时打印
            pass

        def end_headers(self) -> None:
            for name, value in SECURITY_HEADERS:
                self.send_header(name, value)
            super().end_headers()

        def _json(self, code: int, data: dict) -> None:
            body = json.dumps(data, ensure_ascii=False).encode("utf-8")
            self.send_response(code)
            self.send_header("Content-Type", "application/json; charset=utf-8")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def do_GET(self):
            if self.path in ("/", "/index.html"):
                body = PAGE.encode("utf-8")
                self.send_response(200)
                self.send_header("Content-Type", "text/html; charset=utf-8")
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)
            elif self.path == "/api/status":
                s = rt.settings
                info = {"provider": s.provider, "model": getattr(rt.provider, "model", ""), "car": s.car}
                try:
                    info["status"] = rt.car.status().to_dict()
                except CarError as e:
                    info["error"] = str(e)
                if rt.is_sim:
                    info["pose"] = rt.car.pose()
                self._json(200, info)
            else:
                self._json(404, {"error": "not found"})

        def do_POST(self):
            if self.path == "/api/stop":
                try:
                    st = rt.motion.emergency_stop()
                    self._json(200, {"ok": True, "status": st.to_dict()})
                except CarError as e:
                    self._json(502, {"ok": False, "error": str(e)})
            elif self.path == "/api/reset":
                rt.provider.reset()
                self._json(200, {"ok": True})
            elif self.path == "/api/chat":
                length = int(self.headers.get("Content-Length", 0))
                try:
                    text = json.loads(self.rfile.read(length) or b"{}").get("text", "").strip()
                except json.JSONDecodeError:
                    text = ""
                if not text:
                    self._json(400, {"error": "空指令"})
                    return
                if not chat_lock.acquire(blocking=False):
                    self._json(409, {"error": "上一条指令还在执行"})
                    return
                try:
                    reply = rt.provider.chat(text)
                    actions = [describe_event(e) for e in rt.toolbox.events]
                    self._json(200, {"reply": reply, "actions": actions})
                finally:
                    chat_lock.release()
            else:
                self._json(404, {"error": "not found"})

    return Handler


def serve(rt: Runtime, host: str = "127.0.0.1", port: int = 8765) -> None:
    server = ThreadingHTTPServer((host, port), make_handler(rt))
    shown = "localhost" if host in ("127.0.0.1", "0.0.0.0") else host  # noqa: S104 只是比较地址，不是绑定
    print(f"AI 网关已启动：http://{shown}:{port}  （Ctrl+C 退出）")
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        try:
            rt.motion.emergency_stop()
        except CarError:
            pass
        server.server_close()
