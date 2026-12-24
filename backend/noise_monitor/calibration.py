"""Choose the sustained-noise threshold from recorded nights and a noise diary.

The diary is a CSV file with the columns `start,end` (local time, for example
2026-12-27T23:10:00) listing periods when disturbing noise was really heard.
Calibrate on the first nights, keep the result fixed, then check it on the others.
Levels are relative ADC units, not dB SPL.
"""

from __future__ import annotations

import argparse
import csv
import json
import math
import sqlite3
from datetime import date, datetime, time, timedelta
from pathlib import Path
from typing import Any
from zoneinfo import ZoneInfo

from .noise_events import (
    DEFAULT_THRESHOLD,
    Sample,
    find_events,
    levels,
    night_window,
    to_timeline,
)
from .timestamps import parse_rfc3339

CANDIDATES = range(20, 505, 5)
# Diary times are written by hand, and an event starts and ends a little off them.
DIARY_TOLERANCE_SECONDS = 60
Period = tuple[int, int]


def event_periods(timeline: dict[int, Sample], threshold: int) -> list[Period]:
    return [
        tuple(int(parse_rfc3339(event[key]).timestamp()) for key in ("start", "end"))
        for event in find_events(timeline, threshold)
    ]


def overlaps(first: Period, second: Period) -> bool:
    return first[0] < second[1] and second[0] < first[1]


def score(timeline: dict[int, Sample], noise: list[Period], threshold: int) -> dict[str, Any]:
    """Compare detected events with the diary."""
    events = event_periods(timeline, threshold)
    # Count time, not events: a threshold that is far too low merges the whole
    # night into one event, which would still overlap every diary period.
    explained = {
        second
        for start, end in noise
        for second in range(start - DIARY_TOLERANCE_SECONDS, end + DIARY_TOLERANCE_SECONDS)
    }
    extra = sum(second not in explained for event in events for second in range(*event))
    return {
        "threshold": threshold,
        "extra_minutes": math.ceil(extra / 60),
        "detected": sum(any(overlaps(period, event) for event in events) for period in noise),
        "unexplained": [e for e in events if not any(overlaps(e, period) for period in noise)],
    }


def recommend(scores: list[dict[str, Any]], noise_count: int) -> int | None:
    """Middle of the first run of thresholds that finds most noise with least extra alert time."""
    if noise_count == 0:
        return None
    best = min((noise_count - s["detected"], s["extra_minutes"]) for s in scores)
    if best[0] == noise_count:
        return None
    run: list[int] = []
    for item in scores:
        if (noise_count - item["detected"], item["extra_minutes"]) == best:
            run.append(item["threshold"])
        elif run:
            break
    return run[(len(run) - 1) // 2]


def read_diary(path: Path, zone: ZoneInfo) -> list[Period]:
    periods = []
    with path.open(newline="", encoding="utf-8") as source:
        for row in csv.DictReader(source):
            begin, finish = (
                int(datetime.fromisoformat(row[key].strip()).replace(tzinfo=zone).timestamp())
                for key in ("start", "end")
            )
            if finish <= begin:
                raise ValueError(f"diary row ends before it starts: {row['start']}")
            periods.append((begin, finish))
    return periods


def read_packets(database: Path, device_id: str) -> list[dict[str, Any]]:
    connection = sqlite3.connect(f"{database.resolve().as_uri()}?mode=ro", uri=True)
    try:
        rows = connection.execute(
            "SELECT payload_json FROM packets WHERE device_id = ? AND time_sync_status = 'synced'",
            (device_id,),
        )
        return [json.loads(row[0]) for row in rows]
    finally:
        connection.close()


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--db", type=Path, required=True)
    parser.add_argument("--device", required=True)
    parser.add_argument("--first-night", type=date.fromisoformat, required=True)
    parser.add_argument("--nights", type=int, default=1)
    parser.add_argument("--start", type=time.fromisoformat, default=time(22))
    parser.add_argument("--end", type=time.fromisoformat, default=time(6))
    parser.add_argument("--tz", type=ZoneInfo, default=ZoneInfo("Asia/Ho_Chi_Minh"))
    parser.add_argument("--diary", type=Path, help="CSV with start,end of noise really heard")
    parser.add_argument("--check", type=int, help="only evaluate this threshold")
    args = parser.parse_args()

    def local(epoch: int) -> str:
        return datetime.fromtimestamp(epoch, args.tz).strftime("%Y-%m-%d %H:%M:%S")

    packets = read_packets(args.db, args.device)
    timeline: dict[int, Sample] = {}
    windows = []
    print("night        measured  typical  p95  loudest second")
    for offset in range(args.nights):
        night = args.first_night + timedelta(days=offset)
        window = night_window(night, args.start, args.end, args.tz)
        part = to_timeline(packets, *window)
        windows.append(window)
        timeline.update(part)
        level = levels([sample[0] for sample in part.values()])
        share = 100 * len(part) / (window[1] - window[0])
        shown = f"{level['p50']:>7}  {level['p95']:>3}  {level['max']:>6}" if level else "no data"
        print(f"{night}   {share:5.1f}%  {shown}")
    if not timeline:
        parser.exit(1, "No synced measurements in these nights.\n")

    diary = read_diary(args.diary, args.tz) if args.diary else []
    noise = [p for p in diary if any(overlaps(p, window) for window in windows)]
    if len(noise) < len(diary):
        print(f"{len(diary) - len(noise)} diary rows are outside these nights and were ignored.")

    candidates = [args.check] if args.check else CANDIDATES
    scores = [score(timeline, noise, threshold) for threshold in candidates]
    print("\nthreshold  diary periods found  other alert minutes")
    previous = None
    for item in scores:
        row = (item["detected"], item["extra_minutes"])
        if row != previous:
            print(f"{item['threshold']:>9}  {row[0]:>9} of {len(noise):<7}  {row[1]:>19}")
        previous = row

    choice = args.check or recommend(scores, len(noise))
    if choice is None:
        print("\nNo recommendation: record some real noise in a diary first. Measurements alone "
              "cannot tell which sounds are disturbing.")
        choice = DEFAULT_THRESHOLD
    elif not args.check:
        print(f"\nRecommended threshold: {choice}")
    print(f"\nEvents at {choice} that are not in the diary (check whether they were real noise):")
    for begin, finish in score(timeline, noise, choice)["unexplained"]:
        print(f"  {local(begin)}  {finish - begin} s")


if __name__ == "__main__":
    main()
