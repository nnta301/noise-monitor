"""Sustained-noise events and nightly summaries derived from stored packets.

Events are computed on request instead of being stored: packets can arrive hours
late after an outage, and a stored event list would then be wrong.
Levels are relative ADC units, not dB SPL.
"""

from __future__ import annotations

import math
from collections.abc import Iterable
from datetime import date, datetime, time, timedelta, timezone
from typing import Any
from zoneinfo import ZoneInfo

from .timestamps import parse_rfc3339

# Same trigger rule as the device LED and the dashboard banner.
WINDOW_SECONDS = 30
MIN_LOUD_SECONDS = 24
DEFAULT_THRESHOLD = 65

Sample = tuple[int, int, str]  # median, peak, quality flag


def iso(epoch: int) -> str:
    return datetime.fromtimestamp(epoch, timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")


def to_timeline(packets: Iterable[dict[str, Any]], start: int, end: int) -> dict[int, Sample]:
    """Map each measured second in [start, end) to its sample; missing seconds are absent."""
    timeline: dict[int, Sample] = {}
    for packet in packets:
        first = math.floor(parse_rfc3339(packet["measured_at"]).timestamp())
        values = zip(packet["median_p2p"], packet["peak_p2p"], packet["quality_flags"])
        for offset, (median, peak, flag) in enumerate(values):
            if median is not None and peak is not None and start <= first + offset < end:
                timeline[first + offset] = (median, peak, flag)
    return timeline


def device_thresholds(packets: Iterable[dict[str, Any]]) -> dict[int, int]:
    """Threshold the device itself applied in each second, where it reported one."""
    limits: dict[int, int] = {}
    for packet in packets:
        first = math.floor(parse_rfc3339(packet["measured_at"]).timestamp())
        for offset, median in enumerate(packet["median_p2p"]):
            if median is None:
                continue
            # Where packets overlap, use the one whose sample is in the timeline.
            limits.pop(first + offset, None)
            if "alert_threshold" in packet:
                limits[first + offset] = packet["alert_threshold"]
    return limits


def find_events(timeline: dict[int, Sample], threshold: int,
                limits: dict[int, int] | None = None) -> list[dict[str, Any]]:
    """At least 24 loud seconds within 30. Overlapping matches form one event.

    `limits` overrides the threshold for single seconds.
    """
    limits = limits or {}
    loud = sorted(second for second, sample in timeline.items()
                  if sample[0] >= limits.get(second, threshold))
    spans: list[list[int]] = []
    for index in range(MIN_LOUD_SECONDS - 1, len(loud)):
        first, last = loud[index - MIN_LOUD_SECONDS + 1], loud[index]
        if last - first >= WINDOW_SECONDS:
            continue
        # The matching window may already contain earlier loud seconds.
        back = index - MIN_LOUD_SECONDS + 1
        while back > 0 and last - loud[back - 1] < WINDOW_SECONDS:
            back -= 1
        first = loud[back]
        if spans and first <= spans[-1][1] + 1:
            spans[-1][1] = last
        else:
            spans.append([first, last])
    events = []
    for first, last in spans:
        samples = [timeline[second] for second in range(first, last + 1) if second in timeline]
        events.append({
            "start": iso(first),
            "end": iso(last + 1),
            "duration_seconds": last + 1 - first,
            "max_median": max(sample[0] for sample in samples),
            "max_peak": max(sample[1] for sample in samples),
            "clipped_seconds": sum(sample[2] == "clipping" for sample in samples),
        })
    return events


def percentile(ordered: list[int], fraction: float) -> int:
    return ordered[max(0, math.ceil(fraction * len(ordered)) - 1)]


def levels(medians: list[int]) -> dict[str, Any] | None:
    if not medians:
        return None
    ordered = sorted(medians)
    return {
        "mean": round(sum(ordered) / len(ordered), 1),
        "p50": percentile(ordered, 0.5),
        "p95": percentile(ordered, 0.95),
        "max": ordered[-1],
    }


def night_window(day: date, start: time, end: time, zone: ZoneInfo) -> tuple[int, int]:
    """The night that begins on `day`; an end at or before the start is the next day."""
    begin = datetime.combine(day, start, zone)
    finish = datetime.combine(day + timedelta(days=1) if end <= start else day, end, zone)
    return int(begin.timestamp()), int(finish.timestamp())


def longest_gap(timeline: dict[int, Sample], start: int, end: int) -> int:
    longest, previous = 0, start - 1
    for second in [*sorted(timeline), end]:
        longest = max(longest, second - previous - 1)
        previous = second
    return longest


def delivery(packets: Iterable[dict[str, Any]]) -> dict[str, int]:
    """Sequence gaps inside each boot are packets that never arrived."""
    boots: dict[str, set[int]] = {}
    for packet in packets:
        boots.setdefault(packet["boot_id"], set()).add(packet["sequence"])
    return {
        "boots": len(boots),
        "packets_received": sum(len(sequences) for sequences in boots.values()),
        "packets_missing": sum(max(s) - min(s) + 1 - len(s) for s in boots.values()),
    }


def summarize(packets: list[dict[str, Any]], start: int, end: int, now: int,
              threshold: int, match_device: bool = False) -> dict[str, Any]:
    """Summarize a period. Seconds still in the future are not counted as missing."""
    limits = device_thresholds(packets) if match_device else {}
    until = max(start, min(end, now))
    timeline = to_timeline(packets, start, until)
    events = find_events(timeline, threshold, limits)
    used = [limits[second] for second in timeline if second in limits]
    hours = []
    for hour in range(start, until, 3600):
        stop = min(hour + 3600, until)
        measured = [second for second in range(hour, stop) if second in timeline]
        medians = [timeline[second][0] for second in measured]
        hours.append({
            "start": iso(hour),
            "measured_seconds": len(medians),
            "loud_seconds": sum(timeline[second][0] >= limits.get(second, threshold) for second in measured),
            "median_level": levels(medians),
        })
    return {
        "from": iso(start),
        "to": iso(end),
        "complete": now >= end,
        "threshold": threshold,
        # Range of the thresholds reported by the device; `threshold` covers other seconds.
        "device_threshold": {"min": min(used), "max": max(used), "seconds": len(used)} if used else None,
        "units": "relative ADC units",
        "coverage": {
            "elapsed_seconds": until - start,
            "measured_seconds": len(timeline),
            "longest_gap_seconds": longest_gap(timeline, start, until),
            **delivery(packets),
        },
        "median_level": levels([sample[0] for sample in timeline.values()]),
        "clipped_seconds": sum(sample[2] == "clipping" for sample in timeline.values()),
        "event_count": len(events),
        "event_seconds": sum(event["duration_seconds"] for event in events),
        "events": events,
        "hours": hours,
    }
