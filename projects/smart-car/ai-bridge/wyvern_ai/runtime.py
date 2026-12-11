"""根据配置组装：小车（真车/模拟器）→ 动作层 → 工具 → 模型。

配置优先级：命令行参数 > 环境变量 > 默认值。
"""

from __future__ import annotations

import os
from dataclasses import dataclass, field
from pathlib import Path

from . import world as worlds
from .camera import Camera, HttpCamera, SimCamera
from .car import Car, Clock, HttpCar, RealClock
from .motion import Calibration, Motion
from .providers import Provider
from .sim import SimCar
from .skills import NavigationSkill, Skill, VisionSkill
from .tools import Toolbox, ToolEvent
from .vision import LABELS, Eye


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
    # 摄像头水平视场角和离地高度，本地颜色识别估算方位和距离用；模拟器摄像头用它自己的参数
    camera_fov: float = field(default_factory=lambda: float(os.environ.get("WYVERN_CAMERA_FOV", "60")))
    camera_height: float = field(default_factory=lambda: float(os.environ.get("WYVERN_CAMERA_HEIGHT_CM", "8")))
    # 地图和记住的地点存在这个文件；none 表示不存（网关重启就忘）。不填：真车存 wyvern-map.json，模拟器不存
    map: str = field(default_factory=lambda: os.environ.get("WYVERN_MAP", ""))
    # 记录对话和动作（JSON Lines），给文件名或目录；空 = 不记录。见 telemetry.py
    record: str = field(default_factory=lambda: os.environ.get("WYVERN_RECORD", ""))
    # 模拟器场景：内置 room / living-room / maze，或 JSON 文件路径（见 world.py）
    world: str = field(default_factory=lambda: os.environ.get("WYVERN_SIM_WORLD", "room"))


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


def make_car(settings: Settings, clock: Clock | None = None) -> Car:
    if settings.car == "sim":
        try:
            return SimCar(clock=clock or RealClock(), world=worlds.load(settings.world))
        except ValueError as e:
            raise SystemExit(str(e)) from None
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


def sim_calibration(car: SimCar, speed: int) -> Calibration:
    """模拟器的速度由它自己的参数决定，标定值直接按模拟器换算，保证“前进 50cm”就是 50cm。"""
    return Calibration(speed=speed, cm_per_s=car.max_cm_per_s * speed / 100,
                       deg_per_s=car.max_deg_per_s * speed / 100)


def sim_toolbox(world: str, clock: Clock | None = None, speed: int = 60) -> tuple[SimCar, Toolbox]:
    """不接模型的模拟器工具箱（回放、离线探索、测试用）。给 FakeClock 时动作瞬间完成。"""
    from .navigation import Navigator

    car = SimCar(clock=clock or RealClock(), world=worlds.load(world))
    motion = Motion(car, sim_calibration(car, speed), clock)
    camera = SimCamera(car)
    skills: list[Skill] = [NavigationSkill(Navigator(motion)), VisionSkill(Eye(camera, camera.fov_deg, camera.cam_h))]
    return car, Toolbox(motion, camera=camera, skills=skills)


def map_path(settings: Settings, is_sim: bool) -> Path | None:
    if settings.map == "none" or (not settings.map and is_sim):
        return None
    return Path(settings.map or "wyvern-map.json")


def make_skills(settings: Settings, motion: Motion, camera: Camera | None) -> list[Skill]:
    from .navigation import MapError, Navigator

    try:
        nav = Navigator(motion, map_path(settings, isinstance(motion.car, SimCar)))
    except MapError as e:
        raise SystemExit(str(e)) from None
    skills: list[Skill] = [NavigationSkill(nav)]
    if isinstance(camera, SimCamera):
        skills.append(VisionSkill(Eye(camera, camera.fov_deg, camera.cam_h)))
    elif camera is not None:
        skills.append(VisionSkill(Eye(camera, settings.camera_fov, settings.camera_height)))
    return skills


def _recording(settings: Settings, car: Car, motion: Motion, on_event):
    """开了记录就返回 (recorder, 包了一层的 on_event)；没开原样返回。"""
    if not settings.record:
        return None, on_event
    from .telemetry import Recorder, default_path

    path = default_path(settings.record)
    settings.record = str(path)
    header: dict = {"car": settings.car, "fw": motion.info.fw}
    if isinstance(car, SimCar):
        header.update(world=settings.world, truth=car.pose())
    rec = Recorder(path, header)

    def record(e: ToolEvent) -> None:
        x, y, h = motion.pose()["xyh"]
        extra: dict = {"pose": {"x": round(x, 1), "y": round(y, 1), "h": round(h, 1)}}
        if isinstance(car, SimCar):
            extra["truth"] = car.pose()
        rec.write("tool", name=e.name, args=e.args, result=e.result, **extra)
        if on_event:
            on_event(e)

    return rec, record


def build(settings: Settings, with_provider: bool = True, on_event=None, clock: Clock | None = None) -> Runtime:
    """clock 只给测试用：传 FakeClock 时模拟器里的动作瞬间完成。"""
    car = make_car(settings, clock)
    calib = Calibration.load(settings.calibration)
    if isinstance(car, SimCar):
        calib = sim_calibration(car, calib.speed)
    motion = Motion(car, calib, clock)
    recorder, on_event = _recording(settings, car, motion, on_event)
    camera = make_camera(settings, car)
    toolbox = Toolbox(motion, on_event=on_event, camera=camera, skills=make_skills(settings, motion, camera))
    rt = Runtime(settings, car, motion, toolbox)
    if with_provider:
        rt.provider = make_provider(settings, toolbox)
        if recorder is not None:
            from .telemetry import RecordingProvider

            rt.provider = RecordingProvider(rt.provider, recorder)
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
    if r.get("result") == "unreachable":
        tail = "（按地图过不去）"
    elif r.get("result") == "not_found":
        tail = "（没找到）"
    if e.name == "look_around":
        return f"原地看一圈，更新地图{tail}"
    if e.name == "navigate_to":
        return f"规划路线前往 ({a.get('x')}, {a.get('y')}){tail}"
    if e.name == "explore":
        return f"自动探索 {a.get('seconds')} 秒{tail}"
    if e.name == "get_map":
        return f"查看地图{tail}"
    if e.name == "clear_map":
        return "清空地图"
    if e.name == "remember_place":
        return f"记住地点「{a.get('name')}」{tail}"
    if e.name == "go_to_place":
        return f"前往「{a.get('name')}」{tail}"
    if e.name == "forget_place":
        return f"删除地点「{a.get('name')}」{tail}"
    if e.name in ("find_object", "approach_object"):
        color = LABELS.get(str(a.get("color", "")).lower(), str(a.get("color")))
        if e.name == "approach_object":
            return f"靠近{color}的东西，停在 {a.get('stop_cm')} cm{tail}"
        if r.get("found"):
            return f"找{color}的东西：方位 {r.get('bearing_deg')}°，约 {r.get('distance_cm')} cm"
        return f"找{color}的东西{tail or '：没看到'}"
    return f"{e.name} {a}{tail}"
