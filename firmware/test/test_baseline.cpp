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

int main() {
  // A steady background is accepted after exactly 120 valid seconds.
  noise::Baseline steady;
  for (int i = 0; i < 119; ++i) assert(!steady.update(second(44 + i % 5)));
  assert(!steady.ready());
  assert(steady.update(second(46)));
  assert(steady.ready() && steady.level() == 46 && steady.threshold() == 55);

  // Later sounds do not change it.
  for (int i = 0; i < 300; ++i) assert(!steady.update(second(200)));
  assert(steady.level() == 46);

  // A low background keeps the minimum margin.
  noise::Baseline low;
  for (int i = 0; i < 120; ++i) low.update(second(17));
  assert(low.threshold() == 23);

  // Missing and clipped seconds are not used.
  noise::Baseline invalid;
  for (int i = 0; i < 300; ++i) {
    assert(!invalid.update(second(0, "missing")));
    assert(!invalid.update(second(4000, "clipping")));
  }

  // An unsteady period is discarded; the next quiet one is accepted.
  noise::Baseline unsteady;
  for (int i = 0; i < 120; ++i) assert(!unsteady.update(second(i % 2 ? 150 : 45)));
  assert(!unsteady.ready());
  for (int i = 0; i < 119; ++i) assert(!unsteady.update(second(45)));
  assert(unsteady.update(second(45)) && unsteady.threshold() == 54);

  // The threshold can be replaced, and the window then starts empty.
  noise::SustainedAlert alert(20);
  for (int i = 0; i < 30; ++i) alert.update(second(45));
  assert(alert.active());
  alert.setThreshold(54);
  assert(!alert.active() && alert.loudSeconds() == 0);
  for (int i = 0; i < 60; ++i) assert(!alert.update(second(45)));
  for (int i = 0; i < 24; ++i) alert.update(second(61));
  assert(alert.active());
  std::cout << "Baseline tests passed\n";
}
