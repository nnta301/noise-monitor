#pragma once

#include <algorithm>
#include <array>
#include <cstring>
#include "noise_features.h"

namespace noise {
constexpr unsigned kBaselineSeconds = 120;
// Threshold = 1.2 times the quiet level, and at least 6 units above it.
constexpr int kBaselinePercent = 120;
constexpr int kBaselineMinMargin = 6;
// Steady background: the upper quartile is at most 1.5 times the lower one.
constexpr int kSteadyPercent = 150;

// Measures the background after power-up, because it differs between power-ups.
// An unsteady period (speech, music) is discarded and the measurement starts again.
// A loud but steady sound cannot be told apart from a high background.
class Baseline {
 public:
  // Call once per finished second. Returns true once, when the level is known.
  bool update(const Feature& feature) {
    if (ready_ || std::strcmp(feature.flag, "ok") != 0) return false;
    values_[count_++] = feature.median;
    if (count_ < kBaselineSeconds) return false;
    count_ = 0;
    std::sort(values_.begin(), values_.end());
    const int lower = values_[kBaselineSeconds / 4];
    const int upper = values_[kBaselineSeconds * 3 / 4];
    if (upper * 100 > lower * kSteadyPercent) return false;
    level_ = (values_[kBaselineSeconds / 2 - 1] + values_[kBaselineSeconds / 2]) / 2;
    ready_ = true;
    return true;
  }

  bool ready() const { return ready_; }
  int level() const { return level_; }
  int threshold() const {
    return std::min(4095, std::max((level_ * kBaselinePercent + 50) / 100,
                                   level_ + kBaselineMinMargin));
  }

 private:
  std::array<int, kBaselineSeconds> values_{};
  unsigned count_ = 0;
  int level_ = 0;
  bool ready_ = false;
};
}  // namespace noise
