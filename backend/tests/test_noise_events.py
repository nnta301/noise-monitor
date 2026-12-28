from __future__ import annotations

from datetime import date, datetime, time, timedelta, timezone
from pathlib import Path
from zoneinfo import ZoneInfo

import pytest

from noise_monitor.noise_events import device_thresholds, find_events, night_window, summarize, to_timeline

from test_api import client, packet, post

READ = {"X-Read-Key": "read-a"}
BASE = "/api/v1/devices/esp32-bedroom-01"
START = datetime(2026, 12, 20, 15, 0, tzinfo=timezone.utc)  # 22:00 in Vietnam


def timeline(medians: list[int | None], first: int = 1000) -> dict[int, tuple[int, int, str]]:
    return {first + i: (m, m + 10, "ok") for i, m in enumerate(medians) if m is not None}


def night_packet(sequence: int, median: int, start: datetime = START) -> dict:
    value = packet()
    value.update(sequence=sequence, median_p2p=[median] * 10, peak_p2p=[median + 10] * 10,
                 quality_flags=["ok"] * 10,
                 measured_at=(start + timedelta(seconds=10 * sequence)).strftime("%Y-%m-%dT%H:%M:%SZ"))
    return value


def test_rule_boundaries():
    assert find_events(timeline([65] * 23), 65) == []
    event = find_events(timeline([65] * 24), 65)
    assert [item["duration_seconds"] for item in event] == [24]
    assert find_events(timeline([64] * 100), 65) == []
    # 24 loud seconds spread over 31 seconds do not match.
    assert find_events(timeline([90] * 12 + [40] * 7 + [90] * 12), 65) == []
    assert len(find_events(timeline([90] * 12 + [40] * 6 + [90] * 12), 65)) == 1


def test_missing_seconds_are_not_loud_and_split_events():
    assert find_events(timeline([90, None] * 60), 65) == []
    events = find_events(timeline([90] * 40 + [None] * 60 + [120] * 40), 65)
    assert [item["duration_seconds"] for item in events] == [40, 40]
    assert [item["max_median"] for item in events] == [90, 120]


def test_brief_dips_stay_in_one_trimmed_event():
    medians = [40] * 10 + ([90] * 9 + [40]) * 10 + [40] * 50
    events = find_events(timeline(medians, first=0), 65)
    assert len(events) == 1
    assert events[0]["start"] == "1970-01-01T00:00:10Z"
    assert events[0]["duration_seconds"] == 99


def test_events_do_not_depend_on_arrival_order():
    packets = [night_packet(i, 90 if 5 <= i < 15 else 40) for i in range(30)]
    start = int(START.timestamp())
    expected = find_events(to_timeline(packets, start, start + 300), 65)
    assert find_events(to_timeline(reversed(packets), start, start + 300), 65) == expected
    assert expected[0]["duration_seconds"] == 100


def test_night_window_crosses_midnight_and_uses_local_time():
    zone = ZoneInfo("Asia/Ho_Chi_Minh")
    first, last = night_window(date(2026, 12, 20), time(22), time(6), zone)
    assert first == int(START.timestamp()) and last - first == 8 * 3600
    first, last = night_window(date(2026, 12, 20), time(1), time(6), zone)
    assert last - first == 5 * 3600


def test_summary_counts_gaps_and_ignores_the_future():
    packets = [night_packet(i, 40) for i in range(360) if not 100 <= i < 160]
    start = int(START.timestamp())
    report = summarize(packets, start, start + 8 * 3600, start + 3600, 65)
    assert report["complete"] is False
    assert report["coverage"] == {
        "elapsed_seconds": 3600, "measured_seconds": 3000, "longest_gap_seconds": 600,
        "boots": 1, "packets_received": 300, "packets_missing": 60,
    }
    assert len(report["hours"]) == 1 and report["median_level"]["p95"] == 40
    empty = summarize([], start, start + 3600, start + 7200, 65)
    assert empty["median_level"] is None and empty["events"] == []
    assert empty["coverage"]["longest_gap_seconds"] == 3600


def test_endpoints_return_events_and_report(tmp_path: Path):
    with client(tmp_path) as api:
        # Late, out-of-order delivery after an outage gives the same result.
        for sequence in [*range(30, 60), *range(30)]:
            assert post(api, night_packet(sequence, 90 if 20 <= sequence < 32 else 40)).status_code == 202
        window = {"from_at": "2026-12-20T15:00:00Z", "to_at": "2026-12-20T16:00:00Z"}
        body = api.get(f"{BASE}/events", headers=READ, params=window).json()
        assert [(item["start"], item["duration_seconds"]) for item in body["items"]] == [("2026-12-20T15:03:20Z", 120)]
        assert api.get(f"{BASE}/events", headers=READ, params={**window, "threshold": 91}).json()["items"] == []
        report = api.get(f"{BASE}/reports/nightly", headers=READ, params={"night": "2026-12-20"}).json()
        assert report["from"] == "2026-12-20T15:00:00Z" and report["to"] == "2026-12-20T23:00:00Z"
        assert report["event_count"] == 1 and report["event_seconds"] == 120
        assert report["coverage"]["measured_seconds"] == 600
        assert len(report["hours"]) == 8 and report["hours"][1]["median_level"] is None


def test_device_threshold_applies_per_second(tmp_path: Path):
    # The device raises its threshold from 50 to 70 while the level stays at 60.
    packets = [night_packet(i, 60) for i in range(12)]
    for item in packets[:9]:
        item["alert_threshold"] = 50 if item["sequence"] < 6 else 70
    window = {"from_at": "2026-12-20T15:00:00Z", "to_at": "2026-12-20T16:00:00Z", "match_device": "true"}

    def durations(params: dict) -> list[int]:
        body = api.get(f"{BASE}/events", headers=READ, params=params).json()
        return [item["duration_seconds"] for item in body["items"]]

    with client(tmp_path) as api:
        for item in packets:
            assert post(api, item).status_code == 202
        # Packets without a reported threshold use the parameter.
        assert durations({**window, "threshold": 65}) == [60]
        assert durations({**window, "threshold": 55}) == [60, 30]
        assert durations({**window, "threshold": 55, "match_device": "false"}) == [120]
        params = {"night": "2026-12-20", "threshold": 55}
        report = api.get(f"{BASE}/reports/nightly", headers=READ, params={**params, "match_device": "true"}).json()
        assert report["event_seconds"] == 90 and report["hours"][0]["loud_seconds"] == 90
        assert report["device_threshold"] == {"min": 50, "max": 70, "seconds": 90}
        report = api.get(f"{BASE}/reports/nightly", headers=READ, params=params).json()
        assert report["event_seconds"] == 120 and report["device_threshold"] is None


def test_overlapping_packets_keep_sample_and_threshold_together():
    reported, silent, missing = (night_packet(0, 60) for _ in range(3))
    reported["alert_threshold"] = 50
    missing.update(median_p2p=[None] * 10, alert_threshold=90)
    start = int(START.timestamp())
    assert device_thresholds([reported, missing])[start] == 50
    assert device_thresholds([reported, silent]) == {}


def test_range_includes_a_batch_that_started_earlier(tmp_path: Path):
    with client(tmp_path) as api:
        for sequence in range(6):
            post(api, night_packet(sequence, 90))
        body = api.get(f"{BASE}/events", headers=READ, params={
            "from_at": "2026-12-20T15:00:05Z", "to_at": "2026-12-20T15:00:45Z"}).json()
        assert [item["duration_seconds"] for item in body["items"]] == [40]


@pytest.mark.parametrize("path", ["events", "reports/nightly"])
def test_endpoints_require_read_permission(tmp_path: Path, path: str):
    with client(tmp_path) as api:
        assert api.get(f"{BASE}/{path}").status_code == 401
        assert api.get(f"{BASE}/{path}", headers={"X-Read-Key": "read-b"}).status_code == 403


@pytest.mark.parametrize(("path", "params"), [
    ("events", {"from_at": "2026-12-20T00:00:00Z", "to_at": "2026-12-22T00:00:00Z"}),
    ("events", {"from_at": "2026-12-20T00:00:00Z", "to_at": "2026-12-20T00:00:00Z"}),
    ("events", {"from_at": "yesterday"}),
    ("reports/nightly", {"night": "20-12-2026"}),
    ("reports/nightly", {"night": "9999-12-31"}),
    ("reports/nightly", {"start": "25:00"}),
    ("reports/nightly", {"tz": "Mars/Base"}),
    ("reports/nightly", {"tz": "../etc"}),
])
def test_invalid_parameters_return_client_errors(tmp_path: Path, path: str, params: dict):
    with client(tmp_path) as api:
        assert api.get(f"{BASE}/{path}", headers=READ, params=params).status_code == 400
