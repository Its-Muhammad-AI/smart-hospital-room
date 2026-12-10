#include <cstring>
#include <spo2_algorithm.h>
#include "OxygenEstimator.h"

namespace {
constexpr uint32_t CLIPPING_LIMIT = 250000;

bool hasUsableVariation(const uint32_t* samples, uint32_t count, uint32_t minRange) {
  const auto extremes = std::minmax_element(samples, samples + count);
  const uint32_t range = *extremes.second - *extremes.first;
  // Reject flat traces and large excursions caused by movement or changing contact.
  return range >= minRange && range <= *extremes.second / 10;
}
}  // namespace

void OxygenEstimator::reset(PulseStatus status) {
  irSum = redSum = count = pending = 0;
  result = {status, 0};
}

void OxygenEstimator::addSample(uint32_t ir, uint32_t red, bool fingerPresent) {
  static_assert(PulseEstimator::SAMPLE_HZ % OXYGEN_SAMPLE_HZ == 0);
  if (!fingerPresent) {
    reset();
    return;
  }
  if (ir < 20000 || red < 8000 || ir >= CLIPPING_LIMIT || red >= CLIPPING_LIMIT) {
    reset(PulseStatus::Measuring);
    return;
  }
  if (result.status == PulseStatus::PlaceFinger) result.status = PulseStatus::Measuring;

  irSum += ir;
  redSum += red;
  if (++pending < INPUTS_PER_SAMPLE) return;

  // Both channels are averaged together at 25 Hz and scaled equally to leave
  // headroom in Maxim's 32-bit AC/DC ratio calculation.
  irWindow[count] = irSum / (2 * INPUTS_PER_SAMPLE);
  redWindow[count] = redSum / (2 * INPUTS_PER_SAMPLE);
  irSum = redSum = pending = 0;
  if (++count == WINDOW_SIZE) calculate();
}

void OxygenEstimator::calculate() {
  static_assert(OXYGEN_SAMPLE_HZ == FreqS && WINDOW_SIZE == BUFFER_SIZE);
  int32_t percent = 0;
  int32_t bpm = 0;
  int8_t validPercent = 0;
  int8_t validBpm = 0;
  if (hasUsableVariation(irWindow, WINDOW_SIZE, 60) && hasUsableVariation(redWindow, WINDOW_SIZE, 20)) {
    maxim_heart_rate_and_oxygen_saturation(irWindow, WINDOW_SIZE, redWindow,
                                         &percent, &validPercent, &bpm, &validBpm);
  }
  const bool valid = validPercent && validBpm && percent >= 1 && percent <= 100 && bpm >= 30 && bpm <= 220;
  result = valid ? OxygenReading{PulseStatus::Live, int(percent)} : OxygenReading{PulseStatus::Measuring, 0};

  // Keep the four-second analysis window and retry close to twice per second.
  count = WINDOW_SIZE - REFRESH_SAMPLES;
  std::memmove(irWindow, irWindow + REFRESH_SAMPLES, count * sizeof(*irWindow));
  std::memmove(redWindow, redWindow + REFRESH_SAMPLES, count * sizeof(*redWindow));
}
