from __future__ import annotations

import threading
from collections.abc import Callable, Iterable
from time import monotonic

from fastapi.responses import JSONResponse
from starlette.datastructures import Headers
from starlette.types import ASGIApp, Receive, Scope, Send

DEFAULT_RATE_LIMIT_PER_SECOND = 10.0
DEFAULT_RATE_LIMIT_BURST = 100


class TokenBucket:
    def __init__(self, rate: float, burst: int, now: float) -> None:
        self._rate = rate
        self._capacity = float(burst)
        self._tokens = float(burst)
        self._updated_at = now

    def allow(self, now: float) -> bool:
        if now > self._updated_at:
            elapsed = now - self._updated_at
            self._tokens = min(self._capacity, self._tokens + elapsed * self._rate)
            self._updated_at = now
        if self._tokens + 1e-9 < 1.0:
            return False
        self._tokens = max(0.0, self._tokens - 1.0)
        return True


class RateLimiter:
    """In-memory token-bucket limiter with fixed buckets for configured keys."""

    def __init__(
        self,
        device_keys: Iterable[str],
        read_keys: Iterable[str],
        *,
        rate: float = DEFAULT_RATE_LIMIT_PER_SECOND,
        burst: int = DEFAULT_RATE_LIMIT_BURST,
        clock: Callable[[], float] = monotonic,
    ) -> None:
        if rate <= 0 or burst < 1:
            raise ValueError("rate must be positive and burst must be at least 1.")
        self._clock = clock
        self._lock = threading.Lock()
        now = clock()
        self._device_buckets = {key: TokenBucket(rate, burst, now) for key in device_keys}
        self._read_buckets = {key: TokenBucket(rate, burst, now) for key in read_keys}
        self._unknown_bucket = TokenBucket(rate, burst, now)

    def allow_device(self, key: str | None) -> bool:
        with self._lock:
            bucket = self._device_buckets.get(key) if key else None
            return (bucket or self._unknown_bucket).allow(self._clock())

    def allow_reader(self, key: str | None) -> bool:
        with self._lock:
            bucket = self._read_buckets.get(key) if key else None
            return (bucket or self._unknown_bucket).allow(self._clock())

    def allow_unknown(self) -> bool:
        with self._lock:
            return self._unknown_bucket.allow(self._clock())


class RateLimitMiddleware:
    def __init__(self, app: ASGIApp, limiter: RateLimiter) -> None:
        self.app = app
        self.limiter = limiter

    async def __call__(self, scope: Scope, receive: Receive, send: Send) -> None:
        if scope["type"] != "http":
            await self.app(scope, receive, send)
            return
        path = scope["path"]
        if path == "/openapi.json":
            await self.app(scope, receive, send)
            return

        method = scope.get("method", "").upper()
        headers = Headers(scope=scope)
        if path == "/api/v1/telemetry" and method == "POST":
            allowed = self.limiter.allow_device(headers.get("x-device-key"))
        elif path.startswith("/api/v1/devices/") and method == "GET":
            allowed = self.limiter.allow_reader(headers.get("x-read-key"))
        else:
            allowed = self.limiter.allow_unknown()

        if not allowed:
            response = JSONResponse(
                status_code=429,
                content={
                    "error": {
                        "code": "rate_limited",
                        "message": "Rate limit exceeded. Try again later.",
                    }
                },
                headers={"Retry-After": "1"},
            )
            await response(scope, receive, send)
            return

        await self.app(scope, receive, send)
