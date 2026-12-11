"""AI 网关的网页界面和接口：打字或说话下指令，实时显示执行步骤，带急停。只用标准库。

页面是 wyvern_ai/static/gateway.html，由 projects/smart-car/web/build.py 从 web/src/gateway/ 生成。

接口：
    GET  /             页面
    GET  /manifest.webmanifest  “安装为应用”用的清单（不需要口令）
    GET  /api/info     模型、小车、模拟器墙体等静态信息
    GET  /api/status   小车状态 + 本轮已执行的步骤（busy=true 时页面据此实时显示进度）
    GET  /api/camera   摄像头拍一张（有摄像头时；模拟器自带一个）
    GET  /api/map      地图快照：建图栅格、记住的地点、导航路线；模拟器另给墙、家具、物体（都在运动坐标里）
    POST /api/chat     {"text": "..."} → {"reply", "steps", "actions"}
    POST /api/drive    {"x", "y", "speed"} 手动驾驶一小段（0.4 秒），x=y=0 停车；页面按住方向键时每 0.1 秒发一次
    POST /api/path     {"points": [[x, y], ...], "speed"?} 按地图路线依次走（能建图用 navigate_to 绕障，否则 go_to；
                       后台执行，进度见 /api/status 的 job）
    POST /api/place    {"name": "..."} 回到记住的地点（后台执行）
    POST /api/stop     急停（不需要口令，任何能访问到网关的人都可以停车）
    POST /api/reset    清空对话记忆

AI 对话、地图路线、手动驾驶同一时间只有一方能控制小车，见 pilot.py。

安全：
- 默认只监听 127.0.0.1。语音输入依赖浏览器的安全上下文，localhost 满足，局域网 IP 的 http 页面不满足。
- 监听非回环地址（如 --host 0.0.0.0 让手机访问）时必须带口令：环境变量 WYVERN_WEB_TOKEN，
  没设置就自动生成，并在终端打印带口令的链接。页面从链接的 #token= 读入，之后放在 X-Token 请求头里。
- 校验 Host 头（防 DNS 重绑定）；POST 必须是 application/json 且 Origin 与 Host 一致（防跨站请求），
  跨站网页的 JSON 请求会先发预检，这里不应答 OPTIONS，浏览器就不会把请求发出来。
"""

from __future__ import annotations

import base64
import hashlib
import hmac
import ipaddress
import json
import os
import re
import secrets
import socket
import sys
import threading
from dataclasses import asdict
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from importlib import resources
from urllib.parse import urlsplit

from . import __version__
from .car import CarError, CarStatus
from .pilot import DRIVE_LEASE_MS, MAX_PATH_POINTS, Pilot, PilotBusy
from .runtime import Runtime, describe_event
from .sim import SimCar

MAX_BODY = 16 * 1024
MAX_TEXT = 500

# 每个响应都带上：不许被别的网站用 iframe 嵌入（防点击劫持：嵌入后点按钮发出的请求是同源的，
# Origin 校验挡不住）、不猜内容类型、不带 Referer、不缓存状态和对话。
# 页面本身另有一条完整的 CSP（content_security_policy），浏览器两条都执行，取交集。
SECURITY_HEADERS = (
    ("X-Frame-Options", "DENY"),
    ("Content-Security-Policy", "frame-ancestors 'none'"),
    ("X-Content-Type-Options", "nosniff"),
    ("Referrer-Policy", "no-referrer"),
    ("Cache-Control", "no-store"),
)

FALLBACK_PAGE = (
    "<!DOCTYPE html><meta charset=utf-8><title>Wyvern AI</title>"
    "<p>页面文件 wyvern_ai/static/gateway.html 不存在。请运行 python projects/smart-car/web/build.py 生成。</p>"
)


def load_page() -> str:
    try:
        return resources.files(__package__).joinpath("static/gateway.html").read_text(encoding="utf-8")
    except (FileNotFoundError, ModuleNotFoundError, OSError):
        return FALLBACK_PAGE


def content_security_policy(page: str) -> str:
    """只允许页面自带的内联脚本和样式（按内容哈希），其他来源一律禁止。"""

    def hashes(tag: str) -> str:
        found = re.findall(rf"<{tag}>(.*?)</{tag}>", page, flags=re.S)
        if not found:
            return "'none'"
        return " ".join(
            "'sha256-" + base64.b64encode(hashlib.sha256(s.encode("utf-8")).digest()).decode() + "'" for s in found
        )

    return (
        "default-src 'none'; "
        f"script-src {hashes('script')}; style-src {hashes('style')}; "
        "img-src data: blob:; connect-src 'self'; manifest-src 'self'; "
        "base-uri 'none'; form-action 'none'; frame-ancestors 'none'"
    )


def web_manifest(page: str) -> bytes:
    """“安装为应用”用的清单。名称、图标、主题色都取自页面本身，唯一来源仍是 web/build.py。"""
    title = re.search(r"<title>([^<]+)</title>", page)
    icon = re.search(r'<link rel="icon" href="([^"]+)"', page)
    color = re.search(r'<meta name="theme-color" content="([^"]+)"', page)
    data: dict = {
        "name": title.group(1) if title else "Wyvern AI",
        "short_name": "Wyvern",
        "start_url": "./",
        "scope": "./",
        "display": "standalone",
        "background_color": color.group(1) if color else "#0d1117",
        "theme_color": color.group(1) if color else "#0d1117",
    }
    if icon:
        data["icons"] = [{"src": icon.group(1), "sizes": "any", "type": "image/svg+xml", "purpose": "any"}]
    return json.dumps(data, ensure_ascii=False).encode("utf-8")


def int_in(v: object, lo: int, hi: int) -> int | None:
    """JSON 里的整数并且在 [lo, hi] 内才返回；布尔值、小数、Infinity 都不算。"""
    if isinstance(v, bool) or not isinstance(v, int) or not lo <= v <= hi:
        return None
    return v


def is_loopback(host: str) -> bool:
    if host in ("localhost", ""):
        return True
    try:
        return ipaddress.ip_address(host).is_loopback
    except ValueError:
        return False


def host_allowed(hostname: str, extra: frozenset[str]) -> bool:
    """Host 头里的主机名必须是 IP、localhost、.local（mDNS）或显式允许的名字。

    DNS 重绑定攻击时浏览器发的是攻击者的域名，这里会拒绝。
    """
    if not hostname:
        return False
    hostname = hostname.lower().rstrip(".")
    if hostname == "localhost" or hostname.endswith((".localhost", ".local")) or hostname in extra:
        return True
    try:
        ipaddress.ip_address(hostname)
        return True
    except ValueError:
        return False


def ui_status(st: CarStatus) -> dict:
    """页面用的完整状态（CarStatus.to_dict 是给模型看的精简版，没有轮速等字段）。"""
    out = asdict(st)
    if st.distance_cm is not None:
        out["distance_cm"] = round(st.distance_cm, 1)
    out["moving"] = st.left != 0 or st.right != 0
    return out


def step_dict(e) -> dict:
    """工具调用 → 页面用的结构化步骤（页面按界面语言自己写文案）。"""
    return {"name": e.name, "args": e.args, "result": e.result}


def make_handler(rt: Runtime, token: str = "", extra_hosts: frozenset[str] = frozenset()):
    chat_lock = threading.Lock()
    pilot = Pilot(rt, chat_lock)
    page = load_page()
    page_bytes = page.encode("utf-8")
    csp = content_security_policy(page)
    manifest_bytes = web_manifest(page)

    class Handler(BaseHTTPRequestHandler):
        server_version = "wyvern-ai"
        sys_version = ""

        def log_message(self, fmt, *args):  # 安静一点，只在出错时打印
            pass

        # ---------- 响应 ----------
        # 安全头在 end_headers 里统一补上；某个响应自己已经给了同名头（页面的完整 CSP）就不再重复
        _sent_headers: set[str] | None = None

        def send_response(self, code: int, message: str | None = None) -> None:
            self._sent_headers = set()
            super().send_response(code, message)

        def send_header(self, keyword: str, value: str) -> None:
            if self._sent_headers is not None:
                self._sent_headers.add(keyword.lower())
            super().send_header(keyword, value)

        def end_headers(self) -> None:
            sent = self._sent_headers or set()
            for name, value in SECURITY_HEADERS:
                if name.lower() not in sent:
                    super().send_header(name, value)
            super().end_headers()

        def _send(self, code: int, body: bytes, ctype: str, extra: dict | None = None) -> None:
            self.send_response(code)
            self.send_header("Content-Type", ctype)
            self.send_header("Content-Length", str(len(body)))
            for k, v in (extra or {}).items():
                self.send_header(k, v)
            self.end_headers()
            if self.command != "HEAD":
                self.wfile.write(body)

        def _json(self, code: int, data: dict) -> None:
            self._send(code, json.dumps(data, ensure_ascii=False).encode("utf-8"), "application/json; charset=utf-8")

        def _error(self, code: int, err: str, msg: str) -> None:
            self._json(code, {"ok": False, "code": err, "error": msg})

        # ---------- 校验 ----------
        def _path(self) -> str:
            return urlsplit(self.path).path

        def _host_ok(self) -> bool:
            host = self.headers.get("Host", "")
            try:
                hostname = urlsplit("//" + host).hostname or ""
            except ValueError:
                return False
            return host_allowed(hostname, extra_hosts)

        def _origin_ok(self) -> bool:
            origin = self.headers.get("Origin")
            if origin is None:
                return True   # 非浏览器客户端（curl、脚本）不带 Origin
            try:
                o = urlsplit(origin)
            except ValueError:
                return False
            return bool(o.netloc) and o.netloc.lower() == self.headers.get("Host", "").lower()

        def _token_ok(self) -> bool:
            if not token:
                return True
            return hmac.compare_digest(self.headers.get("X-Token", "").encode(), token.encode())

        def _guard(self, *, need_token: bool = True) -> bool:
            if not self._host_ok():
                self._error(403, "bad_host", "Host 不在允许范围内")
                return False
            if need_token and not self._token_ok():
                self._error(401, "unauthorized", "需要访问口令（X-Token）")
                return False
            return True

        def _read_json(self) -> dict | None:
            """读取 JSON 请求体；出错时已经回了错误响应，返回 None。"""
            ctype = self.headers.get("Content-Type", "").split(";")[0].strip().lower()
            if ctype != "application/json":
                self._error(415, "bad_type", "请求体必须是 application/json")
                return None
            raw_len = self.headers.get("Content-Length")
            try:
                length = int(raw_len) if raw_len is not None else -1
            except ValueError:
                length = -1
            if length < 0:
                self._error(400, "bad_length", "缺少或非法的 Content-Length")
                return None
            if length > MAX_BODY:
                self._error(413, "too_large", f"请求体超过 {MAX_BODY} 字节")
                return None
            try:
                data = json.loads(self.rfile.read(length) or b"{}")
            except (json.JSONDecodeError, UnicodeDecodeError):
                self._error(400, "bad_json", "请求体不是合法 JSON")
                return None
            if not isinstance(data, dict):
                self._error(400, "bad_json", "请求体必须是 JSON 对象")
                return None
            return data

        # ---------- GET ----------
        def do_HEAD(self):
            self.do_GET()

        def do_GET(self):
            path = self._path()
            if path in ("/", "/index.html"):
                if not self._guard(need_token=False):
                    return
                self._send(200, page_bytes, "text/html; charset=utf-8", {"Content-Security-Policy": csp})
                return
            if path == "/manifest.webmanifest":
                # 浏览器取清单时不带口令头；里面只有名称和图标
                if self._guard(need_token=False):
                    self._send(200, manifest_bytes, "application/manifest+json")
                return
            if not self._guard():
                return
            if path == "/api/status":
                self._json(200, self._status())
            elif path == "/api/info":
                self._json(200, self._info())
            elif path == "/api/camera":
                self._camera()
            elif path == "/api/map":
                try:
                    self._json(200, pilot.map_view())
                except CarError as e:
                    self._error(502, "car", str(e))
            else:
                self._error(404, "not_found", "not found")

        def _status(self) -> dict:
            s = rt.settings
            busy = chat_lock.locked()
            info: dict = {
                "provider": s.provider,
                "model": getattr(rt.provider, "model", ""),
                "car": s.car,
                "busy": busy,
                # 只在执行中返回本轮步骤；空闲时页面用 /api/chat 的最终结果
                "steps": [step_dict(e) for e in list(rt.toolbox.events)] if busy else [],
            }
            st = None
            try:
                st = rt.car.status()
                info["status"] = ui_status(st)
            except CarError as e:
                info["error"] = str(e)
            try:
                info["pose"] = pilot.pose(st)
            except CarError:
                pass
            info["task"] = pilot.task
            info["manual"] = pilot.manual_active()
            if pilot.job is not None:
                info["job"] = pilot.job.to_dict()
            return info

        def _info(self) -> dict:
            s = rt.settings
            car_info = rt.motion.info
            out: dict = {
                "provider": s.provider,
                "model": getattr(rt.provider, "model", ""),
                "car": s.car,
                "sim": rt.is_sim,
                "version": __version__,
                "token_required": bool(token),
                "max_text": MAX_TEXT,
                "camera": rt.toolbox.camera is not None,
                "obstacle_cm": car_info.limit("obstacle_cm"),
                "car_info": asdict(car_info),
                "drive_lease_ms": DRIVE_LEASE_MS,
                "max_path_points": MAX_PATH_POINTS,
                "navigation": pilot.can_navigate(),
            }
            if isinstance(rt.car, SimCar):
                out["walls"] = [list(w) for w in rt.car.walls]
                out["line_path"] = [list(p) for p in rt.car.line_path]
            return out

        def _camera(self) -> None:
            cam = rt.toolbox.camera
            if cam is None:
                self._error(404, "no_camera", "没有摄像头")
                return
            try:
                img = cam.capture()
            except CarError as e:
                self._error(502, "camera", str(e))
                return
            self._send(200, img.data, img.media_type)

        # ---------- POST ----------
        def do_POST(self):
            path = self._path()
            if path == "/api/stop":
                # 停车永远放行：不要口令、不要求 JSON。只检查 Host，挡住 DNS 重绑定。
                if not self._guard(need_token=False):
                    return
                try:
                    st = rt.motion.emergency_stop()
                    self._json(200, {"ok": True, "status": st.to_dict()})
                except CarError as e:
                    self._error(502, "car", str(e))
                return
            if not self._guard():
                return
            if not self._origin_ok():
                self._error(403, "bad_origin", "跨站请求被拒绝")
                return
            if path == "/api/reset":
                if self._read_json() is None:
                    return
                if not chat_lock.acquire(blocking=False):
                    self._error(409, "busy", "上一条指令还在执行")
                    return
                try:
                    rt.provider.reset()
                finally:
                    chat_lock.release()
                self._json(200, {"ok": True})
            elif path == "/api/chat":
                self._chat()
            elif path == "/api/drive":
                self._drive()
            elif path == "/api/path":
                self._start_job(lambda d: pilot.start_path(d.get("points"), d.get("speed")))
            elif path == "/api/place":
                self._start_job(lambda d: pilot.start_place(d.get("name"), d.get("speed")))
            else:
                self._error(404, "not_found", "not found")

        def _drive(self) -> None:
            data = self._read_json()
            if data is None:
                return
            x, y = int_in(data.get("x"), -100, 100), int_in(data.get("y"), -100, 100)
            speed = int_in(data.get("speed"), 20, 100)
            if x is None or y is None or speed is None:
                self._error(400, "bad_args", "需要整数 x、y（-100..100）和 speed（20..100）")
                return
            try:
                st = pilot.drive(x, y, speed)
            except PilotBusy as e:
                self._error(409, e.code, str(e))
                return
            except CarError as e:
                self._error(502, "car", str(e))
                return
            self._json(200, {"ok": True, "status": ui_status(st)})

        def _start_job(self, start) -> None:
            """地图路线、去地点：参数校验后在后台执行，立即返回 202。"""
            data = self._read_json()
            if data is None:
                return
            speed = data.get("speed")
            if speed is not None and (isinstance(speed, bool) or not isinstance(speed, int)):
                self._error(400, "bad_args", "speed 必须是整数")
                return
            try:
                state = start(data)
            except PilotBusy as e:
                self._error(409, e.code, str(e))
                return
            except ValueError as e:
                self._error(400, "bad_path", str(e))
                return
            except CarError as e:
                self._error(502, "car", str(e))
                return
            self._json(202, {"ok": True, "job": state.to_dict()})

        def _chat(self) -> None:
            data = self._read_json()
            if data is None:
                return
            text = data.get("text", "")
            text = text.strip() if isinstance(text, str) else ""
            if not text:
                self._error(400, "empty", "空指令")
                return
            if len(text) > MAX_TEXT:
                self._error(400, "too_long", f"指令超过 {MAX_TEXT} 字")
                return
            if not chat_lock.acquire(blocking=False):
                self._error(409, "busy", "上一条指令还在执行")
                return
            if pilot.manual_active():          # 拿到锁之后再看：手动驾驶的指令也在锁里发
                chat_lock.release()
                self._error(409, "manual", "正在手动驾驶，松开方向键 1 秒后再发")
                return
            pilot.task = "chat"
            try:
                try:
                    reply = rt.ai.chat(text)
                except Exception as e:  # noqa: BLE001 — 模型、网络、SDK 的任何异常都要先停车
                    print(f"[web] 模型调用失败：{type(e).__name__}: {e}", file=sys.stderr)
                    try:
                        rt.motion.emergency_stop()
                    except CarError:
                        pass
                    self._error(500, "model", f"模型调用失败（{type(e).__name__}），小车已停下")
                    return
                events = list(rt.toolbox.events)
                self._json(200, {
                    "reply": reply,
                    "steps": [step_dict(e) for e in events],
                    "actions": [describe_event(e) for e in events],
                })
            finally:
                pilot.task = None
                chat_lock.release()

        def do_OPTIONS(self):
            # 不支持跨站预检：浏览器收到非 2xx 就不会发出真正的请求
            self._error(405, "no_cors", "不支持跨站请求")

    return Handler


def _lan_ip() -> str | None:
    """本机局域网 IP（UDP connect 不会真的发包）。"""
    try:
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
            s.connect(("192.0.2.1", 9))
            return s.getsockname()[0]
    except OSError:
        return None


# 监听所有网卡的写法（只用来比较，不是绑定）
_ANY_ADDR = ("0.0.0.0", "::", "")  # noqa: S104


def create_server(
    rt: Runtime, host: str = "127.0.0.1", port: int = 8765, token: str | None = None
) -> tuple[ThreadingHTTPServer, str, list[str]]:
    """建好服务（还没开始监听循环），返回服务、实际口令和给人看的访问地址。

    监听本机以外的地址时必须有口令：没传也没设 WYVERN_WEB_TOKEN 就随机生成一个。
    """
    token = token if token is not None else os.environ.get("WYVERN_WEB_TOKEN", "")
    if not token and not is_loopback(host):
        token = secrets.token_urlsafe(18)
    extra = frozenset(h.strip().lower() for h in os.environ.get("WYVERN_WEB_HOSTS", "").split(",") if h.strip())
    if host not in _ANY_ADDR and not is_loopback(host):
        extra |= {host.lower()}
    server = ThreadingHTTPServer((host, port), make_handler(rt, token, extra))
    port = server.server_address[1]
    frag = f"#token={token}" if token else ""
    urls = [f"http://localhost:{port}/{frag}"]
    if not is_loopback(host):
        lan = host if host not in _ANY_ADDR else _lan_ip()
        if lan:
            urls.append(f"http://{lan}:{port}/{frag}")
    return server, token, urls


def serve(rt: Runtime, host: str = "127.0.0.1", port: int = 8765, token: str | None = None) -> None:
    server, token, urls = create_server(rt, host, port, token)
    print(f"AI 网关已启动：{urls[0]}  （Ctrl+C 退出）")
    for url in urls[1:]:
        print(f"手机或其他电脑：{url}")
    if token and not is_loopback(host):
        print("链接里带访问口令，只发给自己的设备。")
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
