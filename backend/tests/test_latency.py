import json

from noise_monitor.latency import delays


def test_delay_counts_from_the_end_of_the_batch():
    payload = json.dumps({"measured_at": "2026-12-25T00:00:00Z"})
    rows = [(payload, "2026-12-25T00:00:35Z"), (payload, "2026-12-25T00:00:11.500000Z")]
    assert delays(rows) == [1.5, 25.0]
