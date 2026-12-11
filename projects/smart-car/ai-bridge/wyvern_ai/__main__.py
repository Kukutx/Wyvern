"""命令行入口。

  wyvern-ai chat        命令行对话（Ctrl+C 急停）
  wyvern-ai web         网页界面，支持语音输入
  wyvern-ai say "..."   执行一句指令后退出
  wyvern-ai status      查看小车状态
  wyvern-ai calibrate   标定直行速度和转向角速度

通用参数：--car URL|sim  --provider claude|openai  --model 名称
"""

from __future__ import annotations

import argparse
import sys
import threading

from .car import CarError
from .motion import Calibration
from .runtime import Runtime, Settings, build, describe_event


def _print_event(e) -> None:
    print(f"  · {describe_event(e)}", flush=True)


def _run_chat(rt: Runtime, text: str) -> str:
    """在后台线程里跑模型，主线程留给 Ctrl+C：按下即急停。"""
    out: dict = {}

    def work() -> None:
        try:
            out["reply"] = rt.provider.chat(text)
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
    if not rt.is_sim:
        return ""
    p = rt.car.pose()
    return f"  [模拟器] 位置 ({p['x']}, {p['y']}) cm，朝向 {p['heading']}°"


def cmd_chat(rt: Runtime) -> None:
    print(f"已连接 {rt.settings.car}，模型 {rt.settings.provider}/{rt.provider.model}。")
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
            rt.provider.reset()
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


def cmd_status(rt: Runtime) -> None:
    st = rt.car.status()
    d = "--" if st.distance_cm is None else f"{st.distance_cm:.1f} cm"
    print(f"前方距离：{d}  左轮 {st.left}  右轮 {st.right}  拦截：{'是' if st.blocked else '否'}  IP：{st.ip or '-'}")


def _ask_number(prompt: str) -> float:
    while True:
        raw = input(prompt).strip()
        try:
            return float(raw)
        except ValueError:
            print("请输入数字")


def cmd_calibrate(rt: Runtime, seconds: float) -> None:
    calib = Calibration.load(rt.settings.calibration)
    ms = int(seconds * 1000)
    print(f"标定使用速度档 {calib.speed}。请把车放在平坦空地上，前方留出 2 米以上。")
    input(f"按回车：车将直行 {seconds:g} 秒 … ")
    rt.motion.run(0, 100, calib.speed, ms)
    cm = _ask_number("用卷尺量一下车走了多少厘米：")
    input(f"按回车：车将原地右转 {seconds:g} 秒 … ")
    rt.motion.run(100, 0, calib.speed, ms)
    deg = _ask_number("估计转了多少度（一整圈 = 360）：")
    calib.cm_per_s = round(cm / seconds, 1)
    calib.deg_per_s = round(deg / seconds, 1)
    calib.save(rt.settings.calibration)
    print(f"已保存到 {rt.settings.calibration}：{calib.cm_per_s} cm/s，{calib.deg_per_s} °/s")


def main(argv: list[str] | None = None) -> None:
    defaults = Settings()
    common = argparse.ArgumentParser(add_help=False)
    common.add_argument("--car", default=defaults.car, help="小车地址，或 sim 使用内置模拟器（默认读 WYVERN_CAR_URL）")
    common.add_argument("--token", default=defaults.token, help="固件里设置的 API_TOKEN")
    common.add_argument("--provider", default=defaults.provider, choices=["claude", "openai", "ollama", "local"],
                        help="claude = 云端 Claude；openai/ollama/local = OpenAI 兼容接口（默认本地 Ollama）")
    common.add_argument("--model", default=defaults.model, help="模型名，留空用默认")
    common.add_argument("--base-url", default=defaults.base_url, help="OpenAI 兼容接口地址，默认 http://localhost:11434/v1")
    common.add_argument("--effort", default=defaults.effort, help="Claude 的 effort：low/medium/high，默认 low")

    parser = argparse.ArgumentParser(prog="wyvern-ai", description="用自然语言控制 Wyvern 智能小车")
    sub = parser.add_subparsers(dest="cmd", required=True)
    sub.add_parser("chat", parents=[common], help="命令行对话")
    p_web = sub.add_parser("web", parents=[common], help="网页界面")
    p_web.add_argument("--host", default="127.0.0.1")
    p_web.add_argument("--port", type=int, default=8765)
    p_say = sub.add_parser("say", parents=[common], help="执行一句指令")
    p_say.add_argument("text")
    sub.add_parser("status", parents=[common], help="查看小车状态")
    p_cal = sub.add_parser("calibrate", parents=[common], help="标定速度")
    p_cal.add_argument("--seconds", type=float, default=2.0)

    args = parser.parse_args(argv)
    settings = Settings(
        car=args.car, token=args.token, provider=args.provider, model=args.model,
        base_url=args.base_url, effort=args.effort, calibration=defaults.calibration,
        api_key=defaults.api_key,
    )
    needs_model = args.cmd in ("chat", "web", "say")
    rt = build(settings, with_provider=needs_model, on_event=_print_event if args.cmd != "web" else None)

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
        elif args.cmd == "calibrate":
            cmd_calibrate(rt, args.seconds)
    except CarError as e:
        sys.exit(f"小车通信失败：{e}")
    finally:
        if args.cmd in ("chat", "say", "calibrate"):
            try:
                rt.car.stop()
            except CarError:
                pass


if __name__ == "__main__":
    main()
