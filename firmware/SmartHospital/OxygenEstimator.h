#pragma once

#include "PulseEstimator.h"

struct OxygenReading {
  PulseStatus status;
  int percent;
};

class OxygenEstimator {
public:
  void addSample(uint32_t ir, uint32_t red, bool fingerPresent);
  void reset(PulseStatus status = PulseStatus::PlaceFinger);
  OxygenReading reading() const { return result; }

private:
  static constexpr uint32_t OXYGEN_SAMPLE_HZ = 25;
  static constexpr uint32_t INPUTS_PER_SAMPLE = PulseEstimator::SAMPLE_HZ / OXYGEN_SAMPLE_HZ;
  static constexpr uint32_t WINDOW_SIZE = 4 * OXYGEN_SAMPLE_HZ;
  static constexpr uint32_t REFRESH_SAMPLES = OXYGEN_SAMPLE_HZ / 2;
  void calculate();

  uint32_t irWindow[WINDOW_SIZE] = {};
  uint32_t redWindow[WINDOW_SIZE] = {};
  uint32_t irSum = 0;
  uint32_t redSum = 0;
  uint32_t count = 0;
  uint32_t pending = 0;
  OxygenReading result{PulseStatus::PlaceFinger, 0};
};
