#pragma once

#include "OxygenEstimator.h"

enum class OpticalLink : uint8_t { Starting, NoResponse, UnexpectedId, NoSamples, Streaming };

struct OpticalReading {
  PulseReading pulse;
  OxygenReading oxygen;
  OpticalLink link;
};

void startPulseSensor(int sda, int scl);
OpticalReading readPulseSensor();
