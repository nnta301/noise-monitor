"""Adverse conditions against the real API on loopback with temporary SQLite."""

from concurrent.futures import ThreadPoolExecutor
import contextlib
from datetime import datetime, timezone
from pathlib import Path
import socket
import sqlite3
import statistics
import tempfile
import threading
import time
import unittest
from uuid import UUID

from noise_monitor.app import create_app
from noise_monitor.config import Settings
import uvicorn

from scripts import simulate_telemetry as sim

START = datetime(2026, 10, 19, 22, tzinfo=timezone.utc)
DEVICES = 50
PACKETS_PER_DEVICE = 20


def free_port():
    with contextlib.closing(socket.socket()) as probe:
        probe.bind(("127.0.0.1", 0))
        return probe.getsockname()[1]


class Api:
    """One API process lifetime; reuse the port and database to restart it."""

    def __init__(self, port, database, device_keys):
        app = create_app(Settings(database, device_keys, {}, [], 30))
        self.server = uvicorn.Server(uvicorn.Config(
            app, host="127.0.0.1", port=port, log_level="error", access_log=False, lifespan="on",
        ))
        self.thread = threading.Thread(target=self.server.run, daemon=True)
        self.thread.start()
        deadline = time.monotonic() + 5
        while not self.server.started and time.monotonic() < deadline:
            time.sleep(0.01)
        if not self.server.started:
            raise RuntimeError("Temporary project API failed to start")

    def stop(self):
        self.server.should_exit = True
        self.thread.join(timeout=5)
        if self.thread.is_alive():
            raise RuntimeError("Temporary API did not stop")


class AdverseConditionTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.database = Path(self.temp.name) / "api.sqlite"
        self.keys = {f"synthetic-{n:03d}": f"synthetic-key-{n:03d}" for n in range(DEVICES)}
        self.port = free_port()
        self.endpoint = f"http://127.0.0.1:{self.port}/api/v1/telemetry"

    def packet(self, device, sequence):
        boot = str(UUID(int=int(device.rsplit("-", 1)[1]) + (4 << 76) + (8 << 60)))
        return sim.make_packet("quiet", device, boot, sequence, START, "Asia/Ho_Chi_Minh")

    def stored(self):
        with contextlib.closing(sqlite3.connect(self.database)) as db:
            return db.execute("SELECT device_id, sequence FROM packets").fetchall()

    def test_burst_from_many_devices_loses_nothing(self):
        api = Api(self.port, self.database, self.keys)
        self.addCleanup(api.stop)
        batches = {device: [self.packet(device, n) for n in range(PACKETS_PER_DEVICE)]
                   for device in self.keys}
        barrier = threading.Barrier(DEVICES)

        def send_all(device):
            barrier.wait()
            latencies = []
            for packet in batches[device]:
                begin = time.perf_counter()
                self.assertEqual(sim.send_packet(self.endpoint, packet, self.keys[device], 10), "accepted")
                latencies.append(time.perf_counter() - begin)
            return latencies

        begin = time.perf_counter()
        with ThreadPoolExecutor(DEVICES) as pool:
            latencies = [value for result in pool.map(send_all, self.keys) for value in result]
        elapsed = time.perf_counter() - begin
        total = DEVICES * PACKETS_PER_DEVICE
        rows = self.stored()
        self.assertEqual(len(rows), total)
        self.assertEqual(len(set(rows)), total)
        cuts = statistics.quantiles(latencies, n=100)
        print(f"\nburst: devices={DEVICES} packets={total} stored={len(rows)} elapsed={elapsed:.2f}s "
              f"p50={cuts[49] * 1000:.0f}ms p95={cuts[94] * 1000:.0f}ms max={max(latencies) * 1000:.0f}ms")

    def test_server_restart_loses_nothing_when_sender_retries(self):
        device = "synthetic-000"
        api = Api(self.port, self.database, self.keys)
        halfway, failures, outcomes = threading.Event(), [], []

        def sender():
            for sequence in range(20):
                packet = self.packet(device, sequence)
                deadline = time.monotonic() + 20
                while True:
                    try:
                        outcomes.append(sim.send_packet(self.endpoint, packet, self.keys[device], 2))
                        break
                    except RuntimeError:
                        # Same policy as the device: resend the identical packet.
                        failures.append(sequence)
                        if time.monotonic() > deadline:
                            return
                        time.sleep(0.1)
                if sequence == 9:
                    halfway.set()
                time.sleep(0.02)

        thread = threading.Thread(target=sender, daemon=True)
        thread.start()
        self.assertTrue(halfway.wait(10))
        api.stop()
        time.sleep(1)
        api = Api(self.port, self.database, self.keys)
        self.addCleanup(api.stop)
        thread.join(timeout=30)
        self.assertFalse(thread.is_alive())
        self.assertGreater(len(failures), 0, "The outage was not exercised")
        self.assertEqual(sorted(sequence for _, sequence in self.stored()), list(range(20)))
        print(f"\nrestart: packets=20 stored={len(self.stored())} failed_attempts={len(failures)}")


if __name__ == "__main__":
    unittest.main()
