#pragma once

namespace MonitoringConfig {
// Academic surface-temperature warning. Tune for the surface under test.
constexpr bool surfaceWarningEnabled = false;
constexpr float surfaceLowC = 28.0f;
constexpr float surfaceHighC = 40.0f;
constexpr float surfaceHysteresisC = 0.5f;
constexpr unsigned long surfaceConfirmMs = 6000;

// ADC peak-to-peak counts. Zero measures the baseline from quiet startup windows.
constexpr int noiseBaselineCounts = 0;
constexpr float noiseCountsToFullScale = 350.0f;
constexpr float noiseSensitivity = 1.0f;
constexpr int noiseModeratePercent = 28;
constexpr int noiseLoudPercent = 68;
constexpr int noiseClearPercent = 50;
constexpr unsigned long sustainedNoiseMs = 2500;
}
