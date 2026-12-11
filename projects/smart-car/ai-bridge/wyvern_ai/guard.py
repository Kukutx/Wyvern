"""网关的通用防护：请求限速、敏感信息脱敏。只用标准库，线程安全。"""

from __future__ import annotations

import re
import threading
import time
from collections.abc import Callable, Iterable


class RateLimiter:
    """令牌桶：平均每分钟 per_minute 次，允许连续突发 burst 次。

    用来限制对大模型的请求次数（防止循环或误操作短时间内耗光额度），也可以给网页接口限流。
    clock 返回单调递增的秒数，测试时可以注入假时钟。
    """

    def __init__(self, per_minute: float, burst: int | None = None,
                 clock: Callable[[], float] = time.monotonic):
        if per_minute <= 0:
            raise ValueError("per_minute 必须大于 0")
        self.rate = per_minute / 60.0
        self.capacity = float(burst if burst is not None else max(1, round(per_minute)))
        if self.capacity < 1:
            raise ValueError("burst 至少为 1")
        self._clock = clock
        self._tokens = self.capacity
        self._last = clock()
        self._lock = threading.Lock()

    def _refill(self) -> None:
        now = self._clock()
        self._tokens = min(self.capacity, self._tokens + max(0.0, now - self._last) * self.rate)
        self._last = now

    def try_acquire(self) -> bool:
        """有余量就扣一次并返回 True，否则返回 False（不阻塞）。"""
        with self._lock:
            self._refill()
            if self._tokens >= 1.0:
                self._tokens -= 1.0
                return True
            return False

    def retry_after(self) -> float:
        """距离下一次可用还要等几秒。"""
        with self._lock:
            self._refill()
            return 0.0 if self._tokens >= 1.0 else (1.0 - self._tokens) / self.rate


# URL 查询串或请求头形式出现的口令：token=xxx、X-Token: xxx、api_key=xxx 等
_SECRET_PARAM = re.compile(r"(?i)\b(token|api[_-]?key|password|secret)(\s*[=:]\s*)([^\s&\"',;]+)")


def redact(text: str, secrets: Iterable[str] = ()) -> str:
    """把文本里的口令换成 ***：先替换已知的口令原文，再抹掉 token=... 这类参数值。

    用在要写进日志、显示在网页、或者发给云端模型的错误信息上。
    """
    out = text
    for s in secrets:
        if s and len(s) >= 4:
            out = out.replace(s, "***")
    return _SECRET_PARAM.sub(lambda m: f"{m.group(1)}{m.group(2)}***", out)
