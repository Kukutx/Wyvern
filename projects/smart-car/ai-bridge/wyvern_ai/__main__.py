"""命令行入口。

  wyvern-ai chat        命令行对话（Ctrl+C 急停）
  wyvern-ai web         网页界面，支持语音输入
  wyvern-ai say "..."   执行一句指令后退出
  wyvern-ai status      查看小车状态和能力
  wyvern-ai look        用摄像头拍一张照片存到文件
  wyvern-ai calibrate   标定直行速度和转向角速度（没有码盘时需要）
  wyvern-ai map         查看地图和记住的地点，--explore 秒数 先自动探索，--out 存成图片
  wyvern-ai replay 文件  回放记录：时间线、--svg 画轨迹、--rerun 在模拟器里重放
  wyvern-ai worlds      列出模拟器场景，--export 名称 导出成 JSON 改着用

通用参数：--car URL|sim  --provider claude|openai  --model 名称  --camera URL|none
          --world 场景  --map 文件|none  --record 文件或目录
"""

from __future__ import annotations

import argparse
import json
import sys
import threading
from pathlib import Path

from . import world as worlds
from .car import CarError
from .motion import Calibration
from .runtime import Runtime, Settings, build, describe_event
from .sim import SimCar


def _print_event(e) -> None:
    print(f"  · {describe_event(e)}", flush=True)


def _run_chat(rt: Runtime, text: str) -> str:
    """在后台线程里跑模型，主线程留给 Ctrl+C：按下即急停。"""
    out: dict = {}

    def work() -> None:
        try:
            out["reply"] = rt.ai.chat(text)
        except Exception as e:  # noqa: BLE001 - 命令行里把任何异常都报出来
            out["reply"] = f"出错：{e}"

    t = threading.Thread(target=work, daemon=True)
    t.start()
    while t.is_alive():
        try:
            t.join(0.1)
        except KeyboardInterrupt:
            print("\n  · 急停", flush=True)
            try:
                rt.motion.emergency_stop()
            except CarError as e:
                print(f"  · 停车指令发送失败：{e}")
    return out.get("reply", "")


def _pose_line(rt: Runtime) -> str:
    if not isinstance(rt.car, SimCar):
        return ""
    p = rt.car.pose()
    return f"  [模拟器] 位置 ({p['x']}, {p['y']}) cm，朝向 {p['heading']}°"


def cmd_chat(rt: Runtime) -> None:
    print(f"已连接 {rt.settings.car}，模型 {rt.settings.provider}/{rt.ai.model}。")
    print("输入指令，例如“前进 50 厘米然后右转”。空行退出，Ctrl+C 急停，/reset 清空对话。")
    while True:
        try:
            text = input("> ").strip()
        except (EOFError, KeyboardInterrupt):
            print()
            break
        if not text:
            break
        if text == "/reset":
            rt.ai.reset()
            print("  · 已清空对话")
            continue
        reply = _run_chat(rt, text)
        print(reply)
        if line := _pose_line(rt):
            print(line)


def cmd_say(rt: Runtime, text: str) -> None:
    print(_run_chat(rt, text))
    if line := _pose_line(rt):
        print(line)


_FEATURE_NAMES = {"ultrasonic": "超声波", "encoders": "码盘", "battery": "电池检测", "servo": "舵机",
                  "line": "循迹", "ws": "WebSocket"}


def cmd_status(rt: Runtime) -> None:
    info = rt.motion.info
    st = rt.car.status()
    feats = "、".join(n for k, n in _FEATURE_NAMES.items() if info.has(k)) or "无"
    cam = "有" if rt.toolbox.camera else "无"
    print(f"固件 {info.fw}{'（仿真）' if info.sim else ''}  模块：{feats}  摄像头：{cam}")
    d = "--" if st.distance_cm is None else f"{st.distance_cm:.1f} cm"
    print(f"前方距离：{d}  左轮 {st.left}  右轮 {st.right}  拦截：{'是' if st.blocked else '否'}  IP：{st.ip or '-'}")
    if st.battery_v is not None:
        print(f"电池：{st.battery_v:.2f} V（{st.battery_level}）")
    if st.odometry:
        x, y, h = st.odometry
        print(f"里程计：({x}, {y}) cm，朝向 {h}°")


def cmd_map(rt: Runtime, out: str, explore: float) -> None:
    from .skills import NavigationSkill

    nav = next((sk.nav for sk in rt.toolbox.skills if isinstance(sk, NavigationSkill)), None)
    if nav is None:
        sys.exit("这个网关没有加载导航模块")
    if explore:
        if not nav.can_sense:
            sys.exit("小车没有超声波，没法探索建图")
        r = nav.explore(explore)
        print(f"探索结束：{r.result}{'，' + r.detail if r.detail else ''}，走了 {r.extra.get('rounds', 0)} 轮")
    info = nav.summary()
    print(f"已探明空地 {info['free_m2']} m²，障碍格 {info['obstacle_cells']} 个"
          + (f"，范围 x {info['explored_box_cm']['x']} y {info['explored_box_cm']['y']} cm"
             if "explored_box_cm" in info else ""))
    places = info["places"]
    print("记住的地点：" + ("、".join(f"{k} ({v['x_cm']}, {v['y_cm']})" for k, v in places.items()) or "（没有）"))
    print(f"地图文件：{nav.path or '（不保存，--map 文件名 可以存下来）'}")
    if out:
        with open(out, "wb") as f:
            f.write(nav.image().data)
        print(f"已保存 {out}")


def cmd_worlds(export: str) -> None:
    if export:
        try:
            print(json.dumps(worlds.load(export).to_dict(), ensure_ascii=False, indent=2))
        except ValueError as e:
            sys.exit(str(e))
        return
    for name in worlds.BUILTIN:
        w = worlds.load(name)
        print(f"{name:12} {w.description}")
    print("\n用法：--car sim --world 名称，或 --world 自己的场景.json（格式见 --export）")


def cmd_replay(path: str, svg: str, again: bool, world: str) -> None:
    from . import telemetry
    from .car import FakeClock
    from .runtime import sim_toolbox
    from .tools import ToolEvent

    try:
        events = telemetry.load(Path(path))
    except (OSError, ValueError) as e:
        sys.exit(f"读不了记录文件：{e}")
    head = events[0]
    for line in telemetry.timeline(events, lambda n, a, r: describe_event(ToolEvent(n, a, r))):
        print(line)
    scene = world or head.get("world") or "room"
    if svg:
        try:
            w = worlds.load(scene) if head.get("world") or world else None
        except ValueError as e:
            sys.exit(str(e))
        with open(svg, "w", encoding="utf-8") as f:
            f.write(telemetry.render_svg(events, w.segments() if w else None, w.line if w else None))
        print(f"轨迹已保存 {svg}")
    if again:
        try:
            car, box = sim_toolbox(scene, FakeClock())
        except ValueError as e:
            sys.exit(str(e))
        print(f"\n在模拟器（场景 {scene}）里重放：")
        for line in telemetry.rerun(events, box, car.pose).lines():
            print(line)


def cmd_look(rt: Runtime, out: str) -> None:
    if rt.toolbox.camera is None:
        sys.exit("没有摄像头：用 --camera 指定 ESP32-CAM 地址（例如 http://wyvern-cam.local）")
    img = rt.toolbox.camera.capture()
    path = out or ("look.png" if img.media_type == "image/png" else "look.jpg")
    with open(path, "wb") as f:
        f.write(img.data)
    print(f"已保存 {path}（{len(img.data) // 1024} KB）")


def _ask_number(prompt: str, lo: float, hi: float) -> float:
    while True:
        raw = input(prompt).strip()
        try:
            v = float(raw)
        except ValueError:
            print("请输入数字")
            continue
        if lo <= v <= hi:
            return v
        print(f"请输入 {lo:g} 到 {hi:g} 之间的数")


def cmd_calibrate(rt: Runtime, seconds: float) -> None:
    calib = Calibration.load(rt.settings.calibration)
    ms = int(seconds * 1000)
    if rt.motion.closed_loop:
        print("这辆车有码盘，move/turn 走固件闭环，不依赖这份标定；标定值只用于估算每轮的行驶时间。")
    print(f"标定使用速度档 {calib.speed}。请把车放在平坦空地上，前方留出 2 米以上。")
    input(f"按回车：车将直行 {seconds:g} 秒 … ")
    rt.motion.run(0, 100, calib.speed, ms)
    cm = _ask_number("用卷尺量一下车走了多少厘米：", 1, 2000)
    input(f"按回车：车将原地右转 {seconds:g} 秒 … ")
    rt.motion.run(100, 0, calib.speed, ms)
    deg = _ask_number("估计转了多少度（一整圈 = 360）：", 1, 7200)
    calib = Calibration(calib.speed, round(cm / seconds, 1), round(deg / seconds, 1))
    calib.save(rt.settings.calibration)
    print(f"已保存到 {rt.settings.calibration}：{calib.cm_per_s} cm/s，{calib.deg_per_s} °/s")


def _seconds(raw: str) -> float:
    try:
        v = float(raw)
    except ValueError:
        raise argparse.ArgumentTypeError("要填数字") from None
    if not 0.5 <= v <= 10:
        raise argparse.ArgumentTypeError("要在 0.5 到 10 秒之间")
    return v


def main(argv: list[str] | None = None) -> None:
    defaults = Settings()
    common = argparse.ArgumentParser(add_help=False)
    common.add_argument("--car", default=defaults.car, help="小车地址，或 sim 使用内置模拟器（默认读 WYVERN_CAR_URL）")
    common.add_argument("--token", default=defaults.token,
                        help="固件里设置的 API_TOKEN（建议用环境变量 WYVERN_CAR_TOKEN：命令行参数别人用 ps 能看到）")
    common.add_argument("--provider", default=defaults.provider, choices=["claude", "openai", "ollama", "local"],
                        help="claude = 云端 Claude；openai/ollama/local = OpenAI 兼容接口（默认本地 Ollama）")
    common.add_argument("--model", default=defaults.model, help="模型名，留空用默认")
    common.add_argument("--base-url", default=defaults.base_url, help="OpenAI 兼容接口地址，默认 http://localhost:11434/v1")
    common.add_argument("--effort", default=defaults.effort, help="Claude 的 effort：low/medium/high，默认 low")
    common.add_argument("--camera", default=defaults.camera,
                        help="摄像头地址（ESP32-CAM），none 关闭；模拟器默认自带（默认读 WYVERN_CAMERA_URL）")
    common.add_argument("--world", default=defaults.world,
                        help="模拟器场景：room / living-room / maze，或 JSON 文件（默认读 WYVERN_SIM_WORLD）")
    common.add_argument("--map", default=defaults.map,
                        help="地图和地点存放的文件，none 不保存；默认真车 wyvern-map.json、模拟器不保存")
    common.add_argument("--record", default=defaults.record,
                        help="把对话和动作记到这个文件（或目录），之后用 replay 回放（默认读 WYVERN_RECORD）")

    parser = argparse.ArgumentParser(prog="wyvern-ai", description="用自然语言控制 Wyvern 智能小车")
    sub = parser.add_subparsers(dest="cmd", required=True)
    sub.add_parser("chat", parents=[common], help="命令行对话")
    p_web = sub.add_parser("web", parents=[common], help="网页界面")
    p_web.add_argument("--host", default="127.0.0.1")
    p_web.add_argument("--port", type=int, default=8765)
    p_say = sub.add_parser("say", parents=[common], help="执行一句指令")
    p_say.add_argument("text")
    sub.add_parser("status", parents=[common], help="查看小车状态和能力")
    p_map = sub.add_parser("map", parents=[common], help="查看地图和地点，可先自动探索")
    p_map.add_argument("--out", default="", help="把地图存成 PNG")
    p_map.add_argument("--explore", type=float, default=0.0, metavar="秒", help="先自动探索这么多秒（不用模型）")
    p_replay = sub.add_parser("replay", help="回放 --record 记下的文件")
    p_replay.add_argument("file")
    p_replay.add_argument("--svg", default="", help="把轨迹画成 SVG")
    p_replay.add_argument("--rerun", action="store_true", help="不调模型，把工具调用在模拟器里重放并对比结果")
    p_replay.add_argument("--world", default="", help="重放用的场景，默认用记录里的")
    p_worlds = sub.add_parser("worlds", help="列出模拟器场景")
    p_worlds.add_argument("--export", default="", metavar="名称", help="把一个场景导出成 JSON")
    sub.add_parser("mcp", parents=[common],
                   help="作为 MCP 服务器运行（stdio），让 Claude Desktop 等 MCP 客户端直接控车")
    p_look = sub.add_parser("look", parents=[common], help="拍一张照片")
    p_look.add_argument("--out", default="", help="保存路径，默认 look.jpg / look.png")
    p_cal = sub.add_parser("calibrate", parents=[common], help="标定速度")
    p_cal.add_argument("--seconds", type=_seconds, default=2.0, help="每段测量跑多少秒，0.5..10，默认 2")

    args = parser.parse_args(argv)
    if args.cmd in ("worlds", "replay"):
        if args.cmd == "worlds":
            cmd_worlds(args.export)
        else:
            cmd_replay(args.file, args.svg, args.rerun, args.world)
        return
    settings = Settings(
        car=args.car, token=args.token, provider=args.provider, model=args.model,
        base_url=args.base_url, effort=args.effort, calibration=defaults.calibration,
        api_key=defaults.api_key, camera=args.camera, camera_token=defaults.camera_token,
        world=args.world, map=args.map, record=args.record,
    )
    needs_model = args.cmd in ("chat", "web", "say")
    try:
        rt = build(settings, with_provider=needs_model, on_event=_print_event if args.cmd != "web" else None)
    except ValueError as e:          # 地址写错、标定文件损坏等配置问题：给一句能照着改的话，不打印调用栈
        sys.exit(str(e))

    try:
        if args.cmd == "chat":
            cmd_chat(rt)
        elif args.cmd == "web":
            from .web import serve

            serve(rt, args.host, args.port)
        elif args.cmd == "say":
            cmd_say(rt, args.text)
        elif args.cmd == "status":
            cmd_status(rt)
        elif args.cmd == "look":
            cmd_look(rt, args.out)
        elif args.cmd == "calibrate":
            cmd_calibrate(rt, args.seconds)
        elif args.cmd == "map":
            cmd_map(rt, args.out, args.explore)
        elif args.cmd == "mcp":
            from .mcp_server import serve as serve_mcp

            serve_mcp(rt)
    except CarError as e:
        sys.exit(f"小车通信失败：{e}")
    finally:
        if args.cmd in ("chat", "say", "calibrate", "map"):
            try:
                rt.car.stop()
            except CarError:
                pass


if __name__ == "__main__":
    main()
