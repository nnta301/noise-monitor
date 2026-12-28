#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include "noise_features.h"

namespace noise {
// The background is the level exceeded in 90% of the last 60 minutes of valid
// seconds (L90 in environmental noise measurement).
constexpr unsigned kBackgroundSeconds = 3600;
constexpr unsigned kBackgroundQuietPercent = 10;
// Valid seconds needed before the first level is used.
constexpr unsigned kBackgroundMinSeconds = 120;
// Threshold = 1.25 times the background, and at least 14 units above it. The
// margin decides below a level of about 58; it keeps quiet nights free of alerts.
constexpr int kThresholdPercent = 125;
constexpr int kThresholdMinMargin = 14;
constexpr int kAdcMax = 4095;

// Follows the background, because it differs between power-ups and drifts for
// hours afterwards. It only rises once less than 10% of the window is quiet, so
// with a full window a steady noise is learned after about 54 minutes. A real
// rise of the background takes equally long; a fall starts to show within 6 minutes.
// About 15 KB: keep the object out of task stacks.
class Baseline {
 public:
  // Call once per finished second. Returns true when the level changed.
  bool update(const Feature& feature) {
    if (std::strcmp(feature.flag, "ok") != 0) return false;
    const auto value =
        static_cast<uint16_t>(std::min(kAdcMax, std::max(0, static_cast<int>(feature.median))));
    if (stored_ == kBackgroundSeconds) --counts_[seconds_[next_]];
    else ++stored_;
    seconds_[next_] = value;
    ++counts_[value];
    next_ = (next_ + 1) % kBackgroundSeconds;
    if (!ready()) return false;
    const int previous = level_;
    const unsigned rank = stored_ * kBackgroundQuietPercent / 100;
    unsigned seen = 0;
    int level = 0;
    while ((seen += counts_[level]) <= rank) ++level;
    level_ = level;
    return level_ != previous;
  }

  bool ready() const { return stored_ >= kBackgroundMinSeconds; }
  int level() const { return level_; }
  // Valid only when ready().
  int threshold() const {
    return std::min(kAdcMax, std::max((level_ * kThresholdPercent + 50) / 100,
                                      level_ + kThresholdMinMargin));
  }

 private:
  std::array<uint16_t, kBackgroundSeconds> seconds_{};  // ring buffer
  std::array<uint16_t, kAdcMax + 1> counts_{};          // seconds per value
  unsigned next_ = 0, stored_ = 0;
  int level_ = -1;
};
}  // namespace noise
