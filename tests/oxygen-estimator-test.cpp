#include <cassert>
#include <cmath>
#include <iostream>
#include "../firmware/SmartHospital/OxygenEstimator.h"

void addWave(OxygenEstimator& sensor, int start, int end, double redAmplitude) {
  for (int i = start; i < end; ++i) {
    const double phase = 6.28318530718 * i / 80;
    sensor.addSample(uint32_t(160000 + 2500 * std::sin(phase)),
                     uint32_t(110000 + redAmplitude * std::sin(phase)), true);
  }
}

int main() {
  OxygenEstimator sensor;
  assert(sensor.reading().status == PulseStatus::PlaceFinger);
  addWave(sensor, 0, 399, 1030);
  assert(sensor.reading().status == PulseStatus::Measuring && sensor.reading().percent == 0);
  addWave(sensor, 399, 400, 1030);
  assert(sensor.reading().status == PulseStatus::Live);
  const int firstEstimate = sensor.reading().percent;
  assert(firstEstimate >= 1 && firstEstimate <= 100);
  sensor.addSample(1300, 1400, false);
  assert(sensor.reading().status == PulseStatus::PlaceFinger && sensor.reading().percent == 0);

  addWave(sensor, 0, 500, 1800);
  assert(sensor.reading().status == PulseStatus::Live && sensor.reading().percent != firstEstimate);
  sensor.addSample(160000, 262143, true);
  assert(sensor.reading().status == PulseStatus::Measuring && sensor.reading().percent == 0);

  for (int i = 0; i < 500; ++i) sensor.addSample(160000, 110000, true);
  assert(sensor.reading().status == PulseStatus::Measuring && sensor.reading().percent == 0);
  addWave(sensor, 0, 500, 1030);
  assert(sensor.reading().status == PulseStatus::Live);
  sensor.reset(PulseStatus::Unavailable);
  assert(sensor.reading().status == PulseStatus::Unavailable && sensor.reading().percent == 0);
  std::cout << "Oxygen estimator passed timing, red/IR ratio, finger removal, clipping, flat signal and disconnect checks.\n";
}
