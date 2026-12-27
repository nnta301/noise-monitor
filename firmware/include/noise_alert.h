#pragma once

#include <array>
#include <cstring>
#include "noise_features.h"

namespace noise {
constexpr unsigned kAlertWindowSeconds = 30;
// Brief dips do not cancel a sustained event: 24 loud seconds of 30 are enough.
constexpr unsigned kAlertOnSeconds = 24;
// The lower release level stops the light flickering around the trigger point.
constexpr unsigned kAlertOffSeconds = 12;

// Runs on the device so the alert works without a network connection.
class SustainedAlert {
 public:
  explicit SustainedAlert(int threshold) : threshold_(threshold) {}

  // Call once per finished second. Missing seconds never count as loud.
  bool update(const Feature& feature) {
    const bool loud = std::strcmp(feature.flag, "missing") != 0 &&
                      feature.median >= threshold_;
    count_ += static_cast<unsigned>(loud);
    count_ -= static_cast<unsigned>(history_[next_]);
    history_[next_] = loud;
    next_ = (next_ + 1) % kAlertWindowSeconds;
    active_ = active_ ? count_ >= kAlertOffSeconds : count_ >= kAlertOnSeconds;
    return active_;
  }

  // Earlier seconds were judged by the old threshold, so they are forgotten.
  void setThreshold(int threshold) {
    threshold_ = threshold;
    history_.fill(false);
    count_ = 0;
    active_ = false;
  }

  bool active() const { return active_; }
  int threshold() const { return threshold_; }
  unsigned loudSeconds() const { return count_; }

 private:
  std::array<bool, kAlertWindowSeconds> history_{};
  unsigned next_ = 0, count_ = 0;
  int threshold_;
  bool active_ = false;
};
}  // namespace noise
