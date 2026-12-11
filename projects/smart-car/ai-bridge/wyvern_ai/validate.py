"""工具参数校验，规则与 tools.py 相同（见 docs/security.md“网关参数策略”）：

- 决定车走多远的量（距离、坐标、时长）超出范围直接报错，告诉模型范围，不悄悄夹到边界；
- 只影响快慢、不改变动作本身的量（速度档）超出范围取最近的边界；
- NaN、无穷、布尔、错误类型一律报错。

错误信息会原样返回给模型，所以要写清楚允许的范围。
"""

from __future__ import annotations

import math
from typing import Any

MIN_SPEED, MAX_SPEED = 20, 100


class ArgError(ValueError):
    """模型给的参数不合法。"""


def to_float(key: str, v: Any) -> float:
    if isinstance(v, bool) or not isinstance(v, int | float | str):
        raise ArgError(f"{key} 应该是数字，收到 {v!r}")
    try:
        x = float(v.strip()) if isinstance(v, str) else float(v)
    except (ValueError, OverflowError):
        raise ArgError(f"{key} 应该是数字，收到 {v!r}") from None
    if not math.isfinite(x):
        raise ArgError(f"{key} 必须是有限的数字，收到 {v!r}")
    return x


def number(args: dict, key: str, lo: float, hi: float, hint: str = "") -> float:
    if args.get(key) is None:
        raise ArgError(f"缺少参数 {key}")
    x = to_float(key, args[key])
    if not lo <= x <= hi:
        raise ArgError(f"{key}={x:g} 超出范围 {lo:g}..{hi:g}" + (f"，{hint}" if hint else ""))
    return x


def speed(args: dict, default: int) -> int:
    if args.get("speed") is None:
        return default
    return round(min(MAX_SPEED, max(MIN_SPEED, to_float("speed", args["speed"]))))


def text(args: dict, key: str, max_len: int = 40) -> str:
    v = args.get(key)
    if not isinstance(v, str) or not v.strip():
        raise ArgError(f"{key} 应该是非空文字")
    v = v.strip()
    if len(v) > max_len:
        raise ArgError(f"{key} 最长 {max_len} 个字")
    if any(ord(c) < 32 for c in v):
        raise ArgError(f"{key} 不能含控制字符")
    return v
