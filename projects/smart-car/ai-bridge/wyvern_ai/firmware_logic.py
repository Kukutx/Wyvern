"""固件纯逻辑的 Python 版本，供模拟器使用。

唯一真源是固件所用的共享库头文件（仓库根目录 libraries/Wyvern/src/wyvern_diff_drive.h、line_follow.h）；
这里逐行对应移植，tests/test_firmware_parity.py 会编译这些头文件，对全部输入组合比对两边结果，
改一边忘了改另一边会被测出来。
"""

from __future__ import annotations


def _clamp(v: int, lo: int, hi: int) -> int:
    return lo if v < lo else hi if v > hi else v


def _sign(v: int) -> int:
    return (v > 0) - (v < 0)


def _cdiv(a: int, b: int) -> int:
    """C 语言的整数除法：向零取整。"""
    q = abs(a) // abs(b)
    return q if (a >= 0) == (b >= 0) else -q


def apply_deadzone(v: int, deadzone: int) -> int:
    v = _clamp(v, -100, 100)
    if abs(v) <= deadzone:
        return 0
    return _sign(v) * _cdiv((abs(v) - deadzone) * 100, 100 - deadzone)


def pct_to_duty(pct: int, top_duty: int, min_duty: int) -> int:
    if pct == 0:
        return 0
    if top_duty < min_duty:
        top_duty = min_duty
    mag = min_duty + _cdiv(abs(pct) * (top_duty - min_duty) + 50, 100)
    return _sign(pct) * mag


def mix(x: int, y: int, speed_pct: int, deadzone: int, max_duty: int, min_duty: int) -> tuple[int, int]:
    """drive::mix()：摇杆 → 左右轮占空比。"""
    x = apply_deadzone(x, deadzone)
    y = apply_deadzone(y, deadzone)
    left, right = y + x, y - x
    m = max(abs(left), abs(right))
    if m > 100:
        left = _cdiv(left * 100, m)
        right = _cdiv(right * 100, m)
    top = _cdiv(max_duty * _clamp(speed_pct, 0, 100), 100)
    if top == 0:
        return 0, 0
    return pct_to_duty(left, top, min_duty), pct_to_duty(right, top, min_duty)


def block_forward(left: int, right: int, blocked: bool) -> tuple[int, int]:
    """drive::blockForward()：前方有障碍时禁止净前进。"""
    if not blocked or left + right <= 0:
        return left, right
    return min(left, 0), min(right, 0)


def line_steer(left: bool, center: bool, right: bool, last_side: int, turn: int = 60) -> tuple[int, int, int, bool]:
    """lineSteer()：返回 (x, y, last_side, lost)。"""
    if left and not right:
        return -turn, 70, -1, False
    if right and not left:
        return turn, 70, 1, False
    if center or (left and right):
        return 0, 100, last_side, False
    if last_side == 0:
        return 0, 0, 0, True
    return last_side * 100, 0, last_side, True
