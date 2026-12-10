#include <cassert>
#include <iostream>
#include "../firmware/SmartHospital/PulseEstimator.h"

int main() {
  static_assert(PulseEstimator::beatDetectorInput(262143) == 32767);
  static_assert(PulseEstimator::beatDetectorInput(180000) == 22500);
  PulseEstimator pulse;
  for (int i = 0; i < 400; ++i) {
    const auto reading = pulse.addSample(2000, i % 81 == 0);
    assert(reading.status == PulseStatus::PlaceFinger && reading.bpm == 0);
  }
  pulse.addSample(54000, true);
  pulse.addSample(2000, false);
  assert(pulse.reading().status == PulseStatus::PlaceFinger);
  for (int i = 0; i < 240; ++i) {
    const auto reading = pulse.addSample(54000, i % 80 == 0);
    assert(reading.bpm == 0);
    assert(reading.status == (i < 2 ? PulseStatus::PlaceFinger : PulseStatus::Measuring));
  }
  pulse.addSample(54000, true);
  assert(pulse.reading().status == PulseStatus::Live && pulse.reading().bpm == 75);

  for (int i = 0; i < 310; ++i) pulse.addSample(54000, false);
  assert(pulse.reading().status == PulseStatus::Measuring && pulse.reading().bpm == 0);

  for (int i = 0; i < 800; ++i) pulse.addSample(54000, i % 80 == 0);
  assert(pulse.reading().status == PulseStatus::Live);
  for (int i = 0; i < 8; ++i) pulse.addSample(2000, false);
  assert(pulse.reading().status == PulseStatus::PlaceFinger && pulse.reading().bpm == 0);

  for (int i = 0; i < 500; ++i) pulse.addSample(262143, i % 80 == 0);
  assert(pulse.reading().status == PulseStatus::PlaceFinger && pulse.reading().bpm == 0);

  PulseEstimator moving;
  for (int i = 0; i < 700; ++i) {
    const int phase = i % 210;
    moving.addSample(54000, phase == 0 || phase == 60);
    assert(moving.reading().bpm == 0);
  }
  std::cout << "Pulse estimator passed contact, settling, 75 bpm, silence, removal, clipping and irregular-beat cases.\n";
}
