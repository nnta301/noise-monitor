#include <cassert>
#include <iostream>
#include "noise_alert.h"
#include "noise_baseline.h"

static noise::Feature second(int median, const char* flag = "ok") {
  noise::Feature feature;
  feature.median = median;
  feature.peak = median;
  feature.flag = flag;
  return feature;
}

static void feed(noise::Baseline& baseline, int median, int seconds) {
  for (int i = 0; i < seconds; ++i) baseline.update(second(median));
}

int main() {
  // The first level is known after exactly 120 valid seconds.
  static noise::Baseline baseline;
  for (int i = 0; i < 119; ++i) assert(!baseline.update(second(44)));
  assert(!baseline.ready());
  assert(baseline.update(second(44)));
  assert(baseline.ready() && baseline.level() == 44 && baseline.threshold() == 58);

  // Noise right after that is not learned until under 10% of the time was quiet.
  feed(baseline, 90, 1000);
  assert(baseline.level() == 44);
  feed(baseline, 90, 100);
  assert(baseline.level() == 90);
  // Quiet again: the level falls once 10% of the window is quiet.
  feed(baseline, 44, 200);
  assert(baseline.level() == 44);

  // With a full window, 53 minutes of steady noise do not move it; 55 do.
  feed(baseline, 46, 3600);
  feed(baseline, 90, 53 * 60);
  assert(baseline.level() == 46);
  feed(baseline, 90, 2 * 60);
  assert(baseline.level() == 90);
  // A fall is followed after six minutes, and old seconds leave the window.
  feed(baseline, 26, 6 * 60);
  assert(baseline.level() == 90);
  feed(baseline, 26, 1);
  assert(baseline.level() == 26 && baseline.threshold() == 40);

  // The level is the value a sorted window has at rank 10%.
  static noise::Baseline ranked;
  for (int i = 0; i < 10000; ++i) ranked.update(second(i % 100));
  assert(ranked.level() == 10);

  // From a level of 58 the factor decides. Half a unit rounds up: 1.25 x 70 = 87.5.
  static noise::Baseline loud, factor;
  feed(loud, 70, 120);
  feed(factor, 80, 120);
  assert(loud.threshold() == 88 && factor.threshold() == 100);

  // Low backgrounds keep the minimum margin; the ADC range limits the top.
  static noise::Baseline low, high, silent;
  feed(low, 17, 120);
  feed(high, 5000, 120);
  feed(silent, 0, 120);
  assert(low.threshold() == 31 && high.level() == 4095 && high.threshold() == 4095);
  assert(silent.ready() && silent.level() == 0 && silent.threshold() == 14);

  // Missing and clipped seconds are not used.
  static noise::Baseline invalid;
  for (int i = 0; i < 300; ++i) {
    assert(!invalid.update(second(0, "missing")));
    assert(!invalid.update(second(4000, "clipping")));
  }
  assert(!invalid.ready());

  // A new threshold applies to the following seconds and keeps a running alert.
  noise::SustainedAlert alert(55);
  for (int i = 0; i < 30; ++i) alert.update(second(61));
  assert(alert.active());
  alert.setThreshold(60);
  assert(alert.active() && alert.loudSeconds() == 30);
  alert.setThreshold(70);
  for (int i = 0; i < 18; ++i) assert(alert.update(second(61)));
  assert(!alert.update(second(61)));
  std::cout << "Baseline tests passed\n";
}
