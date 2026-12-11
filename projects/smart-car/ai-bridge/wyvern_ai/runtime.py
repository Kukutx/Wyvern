"""根据配置组装：小车（真车/模拟器）→ 动作层 → 工具 → 模型。

配置优先级：命令行参数 > 环境变量 > 默认值。
"""

from __future__ import annotations

import os
from dataclasses import dataclass, field
from pathlib import Path

from .camera import Camera, HttpCamera, SimCamera
from .car import Car, HttpCar
from .motion import Calibration, Motion
from .providers import Provider
from .sim import SimCar
from .tools import Toolbox, ToolEvent


@dataclass
class Settings:
    car: str = field(default_factory=lambda: os.environ.get("WYVERN_CAR_URL", "http://wyvern-car.local"))
    token: str = field(default_factory=lambda: os.environ.get("WYVERN_CAR_TOKEN", ""))
    provider: str = field(default_factory=lambda: os.environ.get("WYVERN_AI_PROVIDER", "claude"))
    model: str = field(default_factory=lambda: os.environ.get("WYVERN_AI_MODEL", ""))
    base_url: str = field(default_factory=lambda: os.environ.get("WYVERN_AI_BASE_URL", ""))
    api_key: str = field(default_factory=lambda: os.environ.get("WYVERN_AI_API_KEY", ""))
    effort: str = field(default_factory=lambda: os.environ.get("WYVERN_AI_EFFORT", "low"))
    # 摄像头地址（ESP32-CAM，如 http://wyvern-cam.local）；模拟器默认自带摄像头，填 none 关闭
    camera: str = field(default_factory=lambda: os.environ.get("WYVERN_CAMERA_URL", ""))
    # 摄像头口令，默认与小车口令相同
    camera_token: str = field(default_factory=lambda: os.environ.get("WYVERN_CAMERA_TOKEN", ""))
    calibration: Path = field(
        default_factory=lambda: Path(os.environ.get("WYVERN_CALIBRATION", "calibration.json"))
    )


@dataclass
class Runtime:
    settings: Settings
    car: Car
    motion: Motion
    toolbox: Toolbox
    provider: Provider | None = None

    @property
    def is_sim(self) -> bool:
        return isinstance(self.car, SimCar)

    @property
    def ai(self) -> Provider:
        """需要模型的命令用这个；build(with_provider=False) 之后调用说明代码写错了。"""
        if self.provider is None:
            raise RuntimeError("没有加载模型：build() 时传了 with_provider=False")
        return self.provider


def make_car(settings: Settings) -> Car:
    if settings.car == "sim":
        return SimCar()
    return HttpCar(settings.car, settings.token)


def make_camera(settings: Settings, car: Car) -> Camera | None:
    if settings.camera == "none":
        return None
    if settings.camera in ("", "sim") and isinstance(car, SimCar):
        return SimCamera(car)
    if settings.camera and settings.camera != "sim":
        return HttpCamera(settings.camera, settings.camera_token or settings.token)
    return None


def make_provider(settings: Settings, toolbox: Toolbox) -> Provider:
    """按需导入，只装了一种 SDK 也能用另一种。"""
    if settings.provider == "claude":
        from .providers.claude import DEFAULT_MODEL, ClaudeProvider

        return ClaudeProvider(toolbox, model=settings.model or DEFAULT_MODEL, effort=settings.effort)
    if settings.provider in ("openai", "ollama", "local"):
        from .providers.openai_compat import DEFAULT_BASE_URL, DEFAULT_MODEL, OpenAICompatProvider

        return OpenAICompatProvider(
            toolbox,
            model=settings.model or DEFAULT_MODEL,
            base_url=settings.base_url or DEFAULT_BASE_URL,
            api_key=settings.api_key,
        )
    raise SystemExit(f"未知的模型来源：{settings.provider}（可选 claude / openai）")


def build(settings: Settings, with_provider: bool = True, on_event=None) -> Runtime:
    car = make_car(settings)
    calib = Calibration.load(settings.calibration)
    if isinstance(car, SimCar):
        # 模拟器的速度由它自己的参数决定，标定值直接按模拟器换算，保证“前进 50cm”就是 50cm
        calib = Calibration(
            speed=calib.speed,
            cm_per_s=car.max_cm_per_s * calib.speed / 100,
            deg_per_s=car.max_deg_per_s * calib.speed / 100,
        )
    motion = Motion(car, calib)
    toolbox = Toolbox(motion, on_event=on_event, camera=make_camera(settings, car))
    rt = Runtime(settings, car, motion, toolbox)
    if with_provider:
        rt.provider = make_provider(settings, toolbox)
    return rt


def describe_event(e: ToolEvent) -> str:
    """把一次工具调用写成一行人能读的中文。"""
    r = e.result
    tail = ""
    if r.get("result") == "blocked":
        tail = "（前方有障碍，已停）"
    elif r.get("result") == "aborted":
        tail = "（已手动停车）"
    elif r.get("result") == "lost":
        tail = "（丢线，已停）"
    elif not r.get("ok", True):
        tail = f"（失败：{r.get('error') or r.get('detail', '')}）"
    a = e.args
    if e.name == "move":
        return f"直行 {a.get('distance_cm')} cm{tail}"
    if e.name == "turn":
        d = float(a.get("degrees", 0))
        return f"{'右' if d >= 0 else '左'}转 {abs(d):g}°{tail}"
    if e.name == "go_to":
        return f"前往 ({a.get('x')}, {a.get('y')}){tail}"
    if e.name == "drive":
        return f"摇杆 x={a.get('x')} y={a.get('y')} 速度 {a.get('speed')} 持续 {a.get('duration_ms')}ms{tail}"
    if e.name == "follow_line":
        return f"循迹 {a.get('seconds')} 秒{tail}"
    if e.name == "scan":
        best = r.get("most_open_angle")
        best_text = f"，最空旷 {best}°" if best is not None else ""
        return f"扫描 {a.get('from_deg')}°~{a.get('to_deg')}°{best_text}{tail}"
    if e.name == "look":
        return f"拍照{tail}"
    if e.name == "stop":
        return "停车"
    if e.name == "get_status":
        car = r.get("car", {})
        d = car.get("distance_cm")
        return f"读取状态：前方 {'--' if d is None else f'{d} cm'}"
    if e.name in ("get_pose", "reset_pose"):
        prefix = "位置已归零" if e.name == "reset_pose" else "读取位置"
        return f"{prefix}：({r.get('x_cm')}, {r.get('y_cm')}) 朝向 {r.get('heading_deg')}°{tail}"
    if e.name == "wait":
        return f"等待 {a.get('seconds')} 秒{tail}"
    return f"{e.name} {a}{tail}"
