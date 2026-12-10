#pragma once

#include <algorithm>
#include <cstdint>

enum class PulseStatus : uint8_t { Unavailable, PlaceFinger, Measuring, Live };

struct PulseReading {
  PulseStatus status;
  int bpm;
};

class PulseEstimator {
public:
  // The FIFO produces 100 samples/s after averaging four 400 Hz conversions.
  static constexpr uint32_t SAMPLE_HZ = 100;

  // The sensor produces 18-bit IR readings; SparkFun's PBA uses signed 16-bit
  // filter values and fixed amplitude bounds. Scale before entering that filter.
  static constexpr int32_t beatDetectorInput(uint32_t ir) { return int32_t(ir >> 3); }

  PulseReading addSample(uint32_t ir, bool beatDetected) {
    ++sample;
    const bool usable = ir >= (fingerPresent ? FINGER_OFF_IR : FINGER_ON_IR) && ir < CLIPPING_IR;
    if (!usable) {
      goodContactSamples = 0;
      if (!fingerPresent || ++badSamples >= RELEASE_SAMPLES) {
        fingerPresent = false;
        clearRate();
      }
      return reading();
    }

    badSamples = 0;
    if (!fingerPresent) {
      if (++goodContactSamples < CONTACT_SAMPLES) return reading();
      fingerPresent = true;
      fingerSince = sample;
    }
    if (sample - fingerSince < SETTLE_SAMPLES) return reading();

    if (hasLastBeat && sample - lastBeat > BEAT_TIMEOUT_SAMPLES) clearRate();
    if (beatDetected) updateBeat();
    return reading();
  }

  PulseReading reading() const {
    if (!fingerPresent) return {PulseStatus::PlaceFinger, 0};
    if (estimatedBpm == 0) return {PulseStatus::Measuring, 0};
    return {PulseStatus::Live, estimatedBpm};
  }

private:
  // Optical contact thresholds in raw IR counts, tuned for the demo probe.
  static constexpr uint32_t FINGER_ON_IR = 30000;
  static constexpr uint32_t FINGER_OFF_IR = 20000;
  static constexpr uint32_t CLIPPING_IR = 250000;
  static constexpr uint32_t CONTACT_SAMPLES = 3;
  static constexpr uint32_t RELEASE_SAMPLES = 8;
  static constexpr uint32_t SETTLE_SAMPLES = SAMPLE_HZ / 2;
  static constexpr uint32_t BEAT_TIMEOUT_SAMPLES = 3 * SAMPLE_HZ;
  static constexpr uint32_t MIN_INTERVAL = (60 * SAMPLE_HZ + 219) / 220;
  static constexpr uint32_t MAX_INTERVAL = (60 * SAMPLE_HZ) / 35;

  void clearRate() {
    hasLastBeat = false;
    intervals[0] = intervals[1] = intervals[2] = 0;
    estimatedBpm = 0;
  }

  void updateBeat() {
    if (!hasLastBeat) {
      hasLastBeat = true;
      lastBeat = sample;
      return;
    }
    const uint32_t interval = sample - lastBeat;
    if (interval < MIN_INTERVAL) return;
    lastBeat = sample;
    if (interval > MAX_INTERVAL) {
      clearRate();
      hasLastBeat = true;
      return;
    }
    intervals[0] = intervals[1];
    intervals[1] = intervals[2];
    intervals[2] = interval;
    if (intervals[1] == 0) return;
    if (intervals[0] == 0) {
      const uint32_t mean = (intervals[1] + intervals[2] + 1) / 2;
      const uint32_t spread = std::max(intervals[1], intervals[2]) - std::min(intervals[1], intervals[2]);
      // Allow an earlier first estimate only when the two completed intervals agree closely.
      estimatedBpm = spread * 8 <= mean ? (60 * SAMPLE_HZ + mean / 2) / mean : 0;
      return;
    }

    const uint32_t shortest = std::min({intervals[0], intervals[1], intervals[2]});
    const uint32_t longest = std::max({intervals[0], intervals[1], intervals[2]});
    const uint32_t median = intervals[0] + intervals[1] + intervals[2] - shortest - longest;
    estimatedBpm = (longest - shortest) * 4 <= median ? (60 * SAMPLE_HZ + median / 2) / median : 0;
  }

  uint32_t sample = 0;
  uint32_t fingerSince = 0;
  uint32_t lastBeat = 0;
  uint32_t badSamples = 0;
  uint32_t goodContactSamples = 0;
  uint32_t intervals[3] = {};
  int estimatedBpm = 0;
  bool fingerPresent = false;
  bool hasLastBeat = false;
};
