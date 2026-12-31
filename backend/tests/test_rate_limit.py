from __future__ import annotations

import asyncio
import json
from pathlib import Path

from fastapi.testclient import TestClient

from noise_monitor.app import create_app
from noise_monitor.config import Settings, load_settings
from noise_monitor.rate_limit import (
    DEFAULT_RATE_LIMIT_BURST,
    DEFAULT_RATE_LIMIT_PER_SECOND,
    RateLimiter,
    RateLimitMiddleware,
)

ROOT = Path(__file__).resolve().parents[2]


class FakeClock:
    def __init__(self, start: float = 100.0) -> None:
        self.now = start

    def __call__(self) -> float:
        return self.now

    def advance(self, seconds: float) -> None:
        self.now += seconds


def packet(device_id: str = "esp32-bedroom-01", sequence: int = 1) -> dict:
    data = json.loads((ROOT / "shared" / "fixtures" / "quiet_baseline.json").read_text())
    data["device_id"] = device_id
    data["sequence"] = sequence
    return data


def make_client(tmp_path: Path, clock: FakeClock) -> TestClient:
    settings = Settings(
        database_path=tmp_path / "telemetry.sqlite3",
        device_keys={"esp32-bedroom-01": "device-a", "device-b": "device-b"},
        readers_by_key=load_settings({
            "NOISE_MONITOR_DEVICE_KEYS_JSON": '{"esp32-bedroom-01":"device-a"}',
            "NOISE_MONITOR_READ_KEYS_JSON": (
                '{"reader-a":{"key":"read-a","device_ids":["esp32-bedroom-01"]},'
                '"reader-b":{"key":"read-b","device_ids":["device-b"]}}'
            ),
        }).readers_by_key,
        cors_origins=[],
        fresh_after_seconds=30,
    )
    return TestClient(create_app(settings, clock=clock))


def assert_rate_limited(response) -> None:
    assert response.status_code == 429
    assert response.headers["Retry-After"] == "1"
    body = response.json()
    assert body["error"]["code"] == "rate_limited"
    assert isinstance(body["error"]["message"], str) and body["error"]["message"]


def test_burst_then_429_and_recovery_with_fake_clock(tmp_path: Path):
    clock = FakeClock()
    body = packet()
    with make_client(tmp_path, clock) as api:
        for _ in range(DEFAULT_RATE_LIMIT_BURST):
            response = api.post(
                "/api/v1/telemetry", json=body, headers={"X-Device-Key": "device-a"}
            )
            assert response.status_code == 202

        blocked = api.post("/api/v1/telemetry", json=body, headers={"X-Device-Key": "device-a"})
        assert_rate_limited(blocked)

        # Half a token is not enough yet.
        clock.advance(0.5 / DEFAULT_RATE_LIMIT_PER_SECOND)
        still_blocked = api.post(
            "/api/v1/telemetry", json=body, headers={"X-Device-Key": "device-a"}
        )
        assert_rate_limited(still_blocked)

        # Completing one full refill interval allows exactly one request.
        clock.advance(0.5 / DEFAULT_RATE_LIMIT_PER_SECOND)
        recovered = api.post("/api/v1/telemetry", json=body, headers={"X-Device-Key": "device-a"})
        assert recovered.status_code == 202
        assert_rate_limited(
            api.post("/api/v1/telemetry", json=body, headers={"X-Device-Key": "device-a"})
        )

        # Refilling caps at the burst size even after a long idle period.
        clock.advance(60.0)
        for _ in range(DEFAULT_RATE_LIMIT_BURST):
            assert (
                api.post(
                    "/api/v1/telemetry", json=body, headers={"X-Device-Key": "device-a"}
                ).status_code
                == 202
            )
        assert_rate_limited(
            api.post("/api/v1/telemetry", json=body, headers={"X-Device-Key": "device-a"})
        )


def test_separate_buckets_per_device(tmp_path: Path):
    clock = FakeClock()
    body_a = packet("esp32-bedroom-01")
    body_b = packet("device-b")
    with make_client(tmp_path, clock) as api:
        for _ in range(DEFAULT_RATE_LIMIT_BURST):
            assert (
                api.post(
                    "/api/v1/telemetry", json=body_a, headers={"X-Device-Key": "device-a"}
                ).status_code
                == 202
            )
        assert_rate_limited(
            api.post("/api/v1/telemetry", json=body_a, headers={"X-Device-Key": "device-a"})
        )

        # A second configured device still has its full burst available.
        for _ in range(20):
            assert (
                api.post(
                    "/api/v1/telemetry", json=body_b, headers={"X-Device-Key": "device-b"}
                ).status_code
                == 202
            )


def test_invalid_key_flood_does_not_affect_valid_keys_or_grow_memory(tmp_path: Path):
    clock = FakeClock()
    body = packet()
    with make_client(tmp_path, clock) as api:
        limiter = api.app.state.rate_limiter
        initial_buckets = (len(limiter._device_buckets), len(limiter._read_buckets))

        for i in range(DEFAULT_RATE_LIMIT_BURST):
            response = api.post(
                "/api/v1/telemetry",
                json=body,
                headers={"X-Device-Key": f"attacker-key-{i}"},
            )
            assert response.status_code == 401

        for i in range(50):
            blocked = api.post(
                "/api/v1/telemetry",
                json=body,
                headers={"X-Device-Key": f"attacker-overflow-{i}"},
            )
            assert_rate_limited(blocked)

        # Missing key shares the same unauthenticated bucket.
        assert_rate_limited(api.post("/api/v1/telemetry", json=body))

        # Memory does not grow with attacker-chosen keys.
        assert (len(limiter._device_buckets), len(limiter._read_buckets)) == initial_buckets

        # Valid device and valid reader are unaffected.
        assert (
            api.post("/api/v1/telemetry", json=body, headers={"X-Device-Key": "device-a"}).status_code
            == 202
        )
        assert (
            api.get(
                "/api/v1/devices/esp32-bedroom-01/latest", headers={"X-Read-Key": "read-a"}
            ).status_code
            == 200
        )


def test_reads_are_rate_limited_per_reader(tmp_path: Path):
    clock = FakeClock()
    with make_client(tmp_path, clock) as api:
        assert (
            api.post(
                "/api/v1/telemetry", json=packet(), headers={"X-Device-Key": "device-a"}
            ).status_code
            == 202
        )

        for _ in range(DEFAULT_RATE_LIMIT_BURST):
            response = api.get(
                "/api/v1/devices/esp32-bedroom-01/latest", headers={"X-Read-Key": "read-a"}
            )
            assert response.status_code == 200

        assert_rate_limited(
            api.get("/api/v1/devices/esp32-bedroom-01/latest", headers={"X-Read-Key": "read-a"})
        )
        assert_rate_limited(
            api.get("/api/v1/devices/esp32-bedroom-01/history", headers={"X-Read-Key": "read-a"})
        )
        assert_rate_limited(
            api.get("/api/v1/devices/esp32-bedroom-01/events", headers={"X-Read-Key": "read-a"})
        )
        assert_rate_limited(
            api.get(
                "/api/v1/devices/esp32-bedroom-01/reports/nightly",
                headers={"X-Read-Key": "read-a"},
            )
        )

        # Other reader bucket is separate.
        other = api.get("/api/v1/devices/device-b/latest", headers={"X-Read-Key": "read-b"})
        assert other.status_code == 404

        clock.advance(1.0 / DEFAULT_RATE_LIMIT_PER_SECOND)
        recovered = api.get(
            "/api/v1/devices/esp32-bedroom-01/latest", headers={"X-Read-Key": "read-a"}
        )
        assert recovered.status_code == 200


def test_rate_limit_checked_before_reading_body(tmp_path: Path):
    clock = FakeClock()
    body = packet()
    with make_client(tmp_path, clock) as api:
        for _ in range(DEFAULT_RATE_LIMIT_BURST):
            assert (
                api.post(
                    "/api/v1/telemetry", json=body, headers={"X-Device-Key": "device-a"}
                ).status_code
                == 202
            )

        # Oversized or malformed bodies get 429, not 413 or 400.
        oversized = api.post(
            "/api/v1/telemetry",
            content=iter([b" " * 40000, b" " * 40000]),
            headers={"X-Device-Key": "device-a"},
        )
        assert_rate_limited(oversized)
        malformed = api.post(
            "/api/v1/telemetry", content=b"{", headers={"X-Device-Key": "device-a"}
        )
        assert_rate_limited(malformed)

    # Directly confirm the middleware rejects without calling ASGI receive().
    limiter = RateLimiter(["device-a"], [], rate=10.0, burst=1, clock=clock)
    assert limiter.allow_device("device-a")

    async def inner(scope, receive, send):
        raise AssertionError("inner app should not be called when rate limited")

    async def fail_receive():
        raise AssertionError("request body should not be read when rate limited")

    sent = []

    async def capture_send(message):
        sent.append(message)

    middleware = RateLimitMiddleware(inner, limiter)
    scope = {
        "type": "http",
        "method": "POST",
        "path": "/api/v1/telemetry",
        "headers": [(b"x-device-key", b"device-a")],
    }
    asyncio.run(middleware(scope, fail_receive, capture_send))
    assert sent[0]["status"] == 429
    assert (b"retry-after", b"1") in sent[0]["headers"]


def test_openapi_health_check_is_not_rate_limited(tmp_path: Path):
    clock = FakeClock()
    with make_client(tmp_path, clock) as api:
        for _ in range(DEFAULT_RATE_LIMIT_BURST):
            api.get("/api/v1/devices/esp32-bedroom-01/latest")
        assert_rate_limited(api.get("/api/v1/devices/esp32-bedroom-01/latest"))

        for _ in range(DEFAULT_RATE_LIMIT_BURST + 20):
            assert api.get("/openapi.json").status_code == 200
