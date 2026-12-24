"""Report how long packets take from the end of measurement to storage."""

from __future__ import annotations

import argparse
import json
import math
import sqlite3
from pathlib import Path

from .timestamps import parse_rfc3339

BATCH_SECONDS = 10
TARGET_SECONDS = 20


def delays(rows: list[tuple[str, str]]) -> list[float]:
    """Each row holds the stored payload and the receipt time."""
    result = []
    for payload, received_at in rows:
        measured = parse_rfc3339(json.loads(payload)["measured_at"]).timestamp()
        result.append(parse_rfc3339(received_at).timestamp() - measured - BATCH_SECONDS)
    return sorted(result)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--db", type=Path, required=True)
    parser.add_argument("--device", required=True)
    parser.add_argument("--since", required=True, help="receipt time, UTC, 2026-12-27T15:00:00Z")
    args = parser.parse_args()
    parse_rfc3339(args.since)
    connection = sqlite3.connect(f"{args.db.resolve().as_uri()}?mode=ro", uri=True)
    rows = connection.execute(
        "SELECT payload_json, received_at FROM packets WHERE device_id = ? "
        "AND time_sync_status = 'synced' AND received_at >= ?",
        (args.device, args.since),
    ).fetchall()
    connection.close()
    values = delays(rows)
    if not values:
        parser.exit(1, "No synced packets in this period.\n")
    on_time = sum(value <= TARGET_SECONDS for value in values)
    print(f"packets: {len(values)}")
    print(f"stored within {TARGET_SECONDS} s: {100 * on_time / len(values):.1f}% (target 95%)")
    for name, fraction in (("p50", 0.5), ("p95", 0.95), ("max", 1.0)):
        print(f"{name}: {values[math.ceil(fraction * len(values)) - 1]:.1f} s")


if __name__ == "__main__":
    main()
