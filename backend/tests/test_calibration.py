from zoneinfo import ZoneInfo

import pytest

from noise_monitor.calibration import read_diary, recommend, score


def night(*loud_periods, quiet=30, seconds=3600):
    timeline = {second: (quiet, quiet * 2, "ok") for second in range(seconds)}
    for start, end, level in loud_periods:
        timeline.update({second: (level, level * 2, "ok") for second in range(start, end)})
    return timeline


def scores(timeline, noise):
    return [score(timeline, noise, threshold) for threshold in range(20, 205, 5)]


def test_short_bangs_never_count_as_noise_even_when_very_loud():
    # A door every ten minutes, three seconds each, far above any threshold.
    timeline = night(*[(start, start + 3, 2000) for start in range(300, 3600, 600)])
    assert score(timeline, [], 65)["unexplained"] == []


def test_threshold_falls_between_fan_and_real_noise():
    # A fan at 50 is normal here; music at 120 was reported as noise.
    timeline = night((600, 1200, 50), (2000, 2300, 120))
    noise = [(2000, 2300)]
    choice = recommend(scores(timeline, noise), len(noise))
    assert 50 < choice < 120
    assert score(timeline, noise, choice) == {
        "threshold": choice, "detected": 1, "extra_minutes": 0, "unexplained": []}
    # Too low: one event covers the whole night, which is not a correct result.
    assert score(timeline, noise, 30)["extra_minutes"] > 50


def test_no_recommendation_without_usable_diary():
    timeline = night()
    assert recommend(scores(timeline, []), 0) is None
    # Every candidate above the quiet level misses this period.
    high = [score(timeline, [(100, 200)], threshold) for threshold in (60, 65)]
    assert recommend(high, 1) is None


def test_diary_uses_local_time_and_rejects_reversed_rows(tmp_path):
    diary = tmp_path / "diary.csv"
    diary.write_text("start,end\n1970-01-01T07:01:00,1970-01-01T07:02:00\n", encoding="utf-8")
    zone = ZoneInfo("Asia/Ho_Chi_Minh")
    assert read_diary(diary, zone)[0][1] - read_diary(diary, zone)[0][0] == 60
    diary.write_text("start,end\n1970-01-02T08:00:00,1970-01-02T07:00:00\n", encoding="utf-8")
    with pytest.raises(ValueError):
        read_diary(diary, zone)
