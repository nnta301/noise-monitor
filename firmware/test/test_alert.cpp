#include <cassert>
#include <iostream>
#include "noise_alert.h"

static noise::Feature second(int median, const char* flag = "ok") {
  noise::Feature feature;
  feature.median = median;
  feature.peak = median;
  feature.flag = flag;
  return feature;
}

int main() {
  // The threshold is inclusive and 23 loud seconds are not enough.
  noise::SustainedAlert alert(65);
  for (int i = 0; i < 23; ++i) assert(!alert.update(second(65)));
  assert(alert.update(second(65)));

  // It releases only when fewer than 12 of the last 30 seconds are loud.
  for (int i = 0; i < 100; ++i) alert.update(second(80));
  assert(alert.loudSeconds() == 30);
  for (int i = 0; i < 18; ++i) assert(alert.update(second(40)));
  assert(!alert.update(second(40)));

  // Brief dips do not prevent the alert: every fifth second is quiet.
  noise::SustainedAlert dips(65);
  bool raised = false;
  for (int i = 0; i < 30; ++i) raised = dips.update(second(i % 5 == 4 ? 40 : 90));
  assert(raised && dips.loudSeconds() == 24);

  // A short event, even a very loud one, does not raise the alert.
  noise::SustainedAlert brief(65);
  for (int i = 0; i < 100; ++i) assert(!brief.update(second(i < 20 ? 4000 : 40)));

  // Missing seconds are unknown, not loud. Clipping is loud.
  noise::SustainedAlert missing(65);
  for (int i = 0; i < 60; ++i) assert(!missing.update(second(4000, "missing")));
  assert(missing.loudSeconds() == 0);
  noise::SustainedAlert clipping(65);
  for (int i = 0; i < 24; ++i) clipping.update(second(4000, "clipping"));
  assert(clipping.active());
  std::cout << "Alert tests passed\n";
}
