#!/usr/bin/env python3
"""开发用的假固件：不需要 ESP32，就能在电脑或手机浏览器里调试遥控页面。

- 页面每次请求都从 web/src/ 现场构建，改完源码刷新即可看到。
- 接口和固件一致：/drive、/status、/api/status、/api/drive、/api/line、/api/stop、/api/info，外加 WebSocket。
  模拟器读状态时总会为循迹续期（固件只在带 X-Wyvern 头读 /api/status 时续期）。
- 小车用 ai-bridge 里的模拟器（3m × 3m 房间，离墙 20cm 拦截前进，带电池、码盘、循迹线），AI 网关也能直接连它：
      wyvern-ai web --car http://localhost:8080
- 可以模拟弱网（--latency、--loss）、口令（--token）和“家庭网络未设口令”（--forbid）。

用法：
    python web/dev_server.py                     # 浏览器打开终端里打印的地址
    python web/dev_server.py --host 0.0.0.0      # 手机在同一网络里访问
    python web/dev_server.py --latency 300 --loss 10 --no-ws   # 模拟 Velxio 网关那样的慢速 HTTP

只用标准库。
"""

from __future__ import annotations

import argparse
import base64
import hashlib
import hmac
import json
import random
import re
import socket
import struct
import sys
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import parse_qs, urlsplit

WEB = Path(__file__).resolve().parent
sys.path.insert(0, str(WEB))
sys.path.insert(0, str(WEB.parent / "ai-bridge"))

import build  # noqa: E402

from wyvern_ai.sim import SimCar  # noqa: E402

FAILSAFE_MS = 500        # 与固件 config.h 一致
API_MAX_MS = 5000
STATUS_PERIOD_MS = 200
CMD_RE = re.compile(r"^(-?\d{1,3}),(-?\d{1,3}),(\d{1,3}),([01])$")


class FakeCar:
    """固件行为的最小复刻：指令解析、状态 JSON、口令和错误码。"""

    def __init__(self, token: str = "", forbid: bool = False, latency_ms: int = 0, loss: float = 0.0,
                 battery: float | None = None):
        self.sim = SimCar()
        if battery is not None:
            self.sim.battery_v = battery
        self.token = token
        self.forbid = forbid
        self.latency_ms = latency_ms
        self.loss = loss
        self.ws = False                   # 有没有开 WebSocket，写进 /api/info 的 features.ws
        self.commands: list[str] = []     # 收到的控制指令，测试用
        self.stops = 0                    # /api/stop 调用次数
        self.lock = threading.Lock()

    def parse(self, c: str) -> tuple[int, int, int, bool] | None:
        m = CMD_RE.match(c or "")
        if not m:
            return None
        x, y, sp, av = (int(g) for g in m.groups())
        if not (-100 <= x <= 100 and -100 <= y <= 100 and 0 <= sp <= 100):
            return None
        return x, y, sp, av == 1

    def command(self, c: str, hold_ms: int = FAILSAFE_MS) -> bool:
        parsed = self.parse(c)
        if parsed is None:
            return False
        x, y, sp, av = parsed
        with self.lock:
            self.commands.append(c)
        if x == 0 and y == 0:
            self.sim.stop()
        else:
            self.sim.drive(x, y, sp, hold_ms, av)
        return True

    def status(self) -> dict:
        """按固件 statusJson() 的格式输出。"""
        return self.status_of(self.sim.status())

    def status_of(self, s) -> dict:
        out: dict = {
            "l": s.left, "r": s.right,
            "d": -1 if s.distance_cm is None else round(s.distance_cm, 1),
            "b": 1 if s.blocked else 0, "rem": s.remaining_ms, "ip": "dev", "mode": s.mode,
        }
        if s.goal:
            out["goal"] = {"k": s.goal.kind, "st": s.goal.state, "p": round(s.goal.progress * 1000)}
        if s.odometry:
            out["odo"] = [round(v, 1) for v in s.odometry]
        if s.battery_v is not None:
            out["bat"] = round(s.battery_v, 2)
            out["batl"] = s.battery_level
        if s.scanning:
            out["scan"] = 1
        if s.line_state:
            out["line"] = {"st": s.line_state, "s": s.line_sensors}
        return out

    def info(self) -> dict:
        """按固件 infoJson() 的格式输出。"""
        i = self.sim.info()
        features = {k: int(v) for k, v in i.features.items()}
        features["ws"] = int(self.ws)
        return {"fw": "dev", "sim": 0, "features": features, "limits": dict(i.limits), "geometry": dict(i.geometry)}

    def token_ok(self, given: str) -> bool:
        return not self.token or hmac.compare_digest(given.encode(), self.token.encode())


def make_http_handler(car: FakeCar):
    class Handler(BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.1"

        def log_message(self, fmt, *args):
            pass

        def _send(self, code: int, body: bytes, ctype: str) -> None:
            self.send_response(code)
            self.send_header("Content-Type", ctype)
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Cache-Control", "no-cache")
            self.end_headers()
            self.wfile.write(body)

        def _text(self, code: int, text: str) -> None:
            self._send(code, text.encode(), "text/plain; charset=utf-8")

        def _json(self, data: dict) -> None:
            self._send(200, json.dumps(data).encode(), "application/json")

        def do_GET(self):
            u = urlsplit(self.path)
            q = {k: v[0] for k, v in parse_qs(u.query).items()}
            path = u.path
            if car.latency_ms:
                time.sleep(car.latency_ms / 1000)
            if car.loss and path != "/" and random.random() < car.loss:  # noqa: S311 模拟丢包，不涉及安全
                self.close_connection = True   # 模拟丢包：不回应直接断开
                return
            if path in ("/", "/index.html"):
                try:
                    html = build.render("car")
                except build.BuildError as e:
                    self._text(500, f"构建失败：{e}")
                    return
                self._send(200, html.encode("utf-8"), "text/html; charset=utf-8")
                return
            if path == "/api/stop":       # 与固件一致：停车不要口令也不要 X-Wyvern
                car.sim.stop()
                car.stops += 1
                self._json(car.status())
                return
            if path in ("/status", "/api/status"):
                self._json(car.status())
                return
            if path == "/api/info":
                self._json(car.info())
                return
            if path in ("/drive", "/api/drive", "/api/line"):
                if self.headers.get("X-Wyvern") != "1":
                    self._text(403, "missing X-Wyvern")
                    return
                if not car.token_ok(q.get("token", "") or self.headers.get("X-Token", "")):
                    self._text(401, "bad token" if q.get("token") else "token required")
                    return
                if car.forbid:
                    self._text(403, "set API_TOKEN to control over home network")
                    return
                if path == "/api/line":
                    if not car.sim.features.get("line"):
                        self._text(501, "line sensors disabled")
                        return
                    with car.lock:
                        car.commands.append("line")
                    self._json(car.status_of(car.sim.line(int(q.get("speed", 50)), int(q.get("ms", 20000)))))
                    return
                if path == "/drive":
                    ok = car.command(q.get("c", ""))
                else:
                    ms = max(0, min(API_MAX_MS, int(q.get("ms", FAILSAFE_MS))))
                    ok = car.command(f"{q.get('x', 0)},{q.get('y', 0)},{q.get('speed', 70)},{q.get('avoid', 1)}", ms)
                if not ok:
                    self._text(400, "bad command")
                    return
                self._json(car.status())
                return
            self._text(404, "not found")

    return Handler


# ---------------------------------------------------------------------------
# 最小 WebSocket 服务（RFC 6455，只支持文本帧），对应固件 81 端口
# ---------------------------------------------------------------------------

WS_GUID = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"


class WsServer:
    def __init__(self, car: FakeCar, host: str, port: int):
        self.car = car
        self.sock = socket.create_server((host, port))
        self.port = self.sock.getsockname()[1]
        self.clients = 0
        self._stop = threading.Event()

    def serve_forever(self) -> None:
        self.sock.settimeout(0.5)
        while not self._stop.is_set():
            try:
                conn, _ = self.sock.accept()
            except (TimeoutError, OSError):
                continue
            threading.Thread(target=self._client, args=(conn,), daemon=True).start()

    def shutdown(self) -> None:
        self._stop.set()
        self.sock.close()

    @staticmethod
    def _frame(payload: bytes, opcode: int = 1) -> bytes:
        n = len(payload)
        head = bytes([0x80 | opcode, n]) if n < 126 else bytes([0x80 | opcode, 126]) + struct.pack(">H", n)
        return head + payload

    def _client(self, conn: socket.socket) -> None:
        conn.settimeout(10)
        data = b""
        try:
            while b"\r\n\r\n" not in data:
                chunk = conn.recv(2048)
                if not chunk:
                    return
                data += chunk
        except OSError:
            return
        request, _, rest = data.partition(b"\r\n\r\n")
        lines = request.decode("latin-1").split("\r\n")
        headers = {k.strip().lower(): v.strip() for k, _, v in (ln.partition(":") for ln in lines[1:])}
        target = lines[0].split(" ")[1] if " " in lines[0] else "/"
        q = {k: v[0] for k, v in parse_qs(urlsplit(target).query).items()}
        key = headers.get("sec-websocket-key", "")
        accept = base64.b64encode(hashlib.sha1((key + WS_GUID).encode(), usedforsecurity=False).digest()).decode()
        send_lock = threading.Lock()

        def send(payload: bytes, opcode: int = 1) -> None:
            with send_lock:
                conn.sendall(self._frame(payload, opcode))

        try:
            conn.sendall(("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                          f"Sec-WebSocket-Accept: {accept}\r\n\r\n").encode())
            if not self.car.token_ok(q.get("token", "")):
                send(json.dumps({"error": "bad token"}).encode())
                send(b"", 8)
                return
        except OSError:
            return

        alive = threading.Event()
        alive.set()
        self.clients += 1

        def pusher() -> None:
            while alive.is_set():
                try:
                    if self.car.latency_ms:
                        time.sleep(self.car.latency_ms / 1000)
                    send(json.dumps(self.car.status()).encode())
                except OSError:
                    break
                time.sleep(STATUS_PERIOD_MS / 1000)

        threading.Thread(target=pusher, daemon=True).start()
        buf = rest
        conn.settimeout(None)
        try:
            while True:
                while len(buf) < 2:
                    chunk = conn.recv(4096)
                    if not chunk:
                        return
                    buf += chunk
                opcode = buf[0] & 0x0F
                masked = buf[1] & 0x80
                n = buf[1] & 0x7F
                pos = 2
                if n == 126:
                    while len(buf) < 4:
                        chunk = conn.recv(4096)
                        if not chunk:
                            return
                        buf += chunk
                    n = struct.unpack(">H", buf[2:4])[0]
                    pos = 4
                elif n == 127:
                    return   # 页面不会发这么大的帧
                need = pos + (4 if masked else 0) + n
                while len(buf) < need:
                    chunk = conn.recv(4096)
                    if not chunk:
                        return
                    buf += chunk
                mask = buf[pos:pos + 4] if masked else b"\0\0\0\0"
                start = pos + (4 if masked else 0)
                payload = bytes(b ^ mask[i % 4] for i, b in enumerate(buf[start:start + n]))
                buf = buf[start + n:]
                if opcode == 8:
                    return
                if opcode == 9:
                    send(payload, 10)
                elif opcode == 1:
                    self.car.command(payload.decode("utf-8", "replace"))
        except OSError:
            return
        finally:
            alive.clear()
            self.clients -= 1
            self.car.sim.stop()     # 与固件一致：WebSocket 断开立即停车
            try:
                conn.close()
            except OSError:
                pass


def start(host: str = "127.0.0.1", http_port: int = 8080, ws_port: int | None = 8081, **opts):
    """启动假固件，返回 (FakeCar, http 服务, ws 服务或 None)。测试也用它。"""
    car = FakeCar(**opts)
    httpd = ThreadingHTTPServer((host, http_port), make_http_handler(car))
    threading.Thread(target=httpd.serve_forever, daemon=True).start()
    wsd = None
    if ws_port is not None:
        wsd = WsServer(car, host, ws_port)
        car.ws = True
        threading.Thread(target=wsd.serve_forever, daemon=True).start()
    return car, httpd, wsd


def main() -> None:
    ap = argparse.ArgumentParser(description="遥控页面的开发服务器（假固件 + 模拟器）")
    ap.add_argument("--host", default="127.0.0.1", help="0.0.0.0 允许手机访问")
    ap.add_argument("--port", type=int, default=8080)
    ap.add_argument("--ws-port", type=int, default=8081)
    ap.add_argument("--no-ws", action="store_true", help="不开 WebSocket，页面只能走 HTTP（同 Velxio）")
    ap.add_argument("--latency", type=int, default=0, help="每个请求额外延迟（毫秒）")
    ap.add_argument("--loss", type=float, default=0, help="丢包率（百分比）")
    ap.add_argument("--token", default="", help="要求口令，模拟家庭网络访问")
    ap.add_argument("--forbid", action="store_true", help="控制接口返回 403，模拟家庭网络里固件没设口令")
    ap.add_argument("--battery", type=float, help="状态里带上电池电压，例如 7.4")
    args = ap.parse_args()
    _, httpd, wsd = start(
        args.host, args.port, None if args.no_ws else args.ws_port,
        token=args.token, forbid=args.forbid, latency_ms=args.latency, loss=args.loss / 100, battery=args.battery,
    )
    shown = "localhost" if args.host in ("127.0.0.1", "0.0.0.0") else args.host  # noqa: S104 只是比较地址
    query = f"?ws={wsd.port}" if wsd else "?ws=0"
    frag = f"#token={args.token}" if args.token else ""
    print(f"遥控页面：http://{shown}:{args.port}/{query}{frag}")
    token_arg = f" --token {args.token}" if args.token else ""
    print(f"AI 网关可连：wyvern-ai web --car http://{shown}:{args.port}{token_arg}")
    print("Ctrl+C 退出")
    try:
        while True:
            time.sleep(3600)
    except KeyboardInterrupt:
        httpd.shutdown()
        if wsd:
            wsd.shutdown()


if __name__ == "__main__":
    main()
