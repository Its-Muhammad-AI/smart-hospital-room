#include <Arduino.h>
#include <DallasTemperature.h>
#include <OneWire.h>
#include <freertos/queue.h>
#include "MonitoringConfig.h"
#include "RoomPins.h"
#include "RoomSensors.h"

namespace {
using namespace MonitoringConfig;
constexpr unsigned long surfacePeriodMs = 2000;
constexpr unsigned long conversionMs = 750;
constexpr unsigned long noiseWindowMs = 90;
constexpr unsigned long noiseSampleMs = 1;
constexpr unsigned noiseBaselineWindows = 24;

struct SurfaceReading {
  float c = NAN;
  RoomSensorStatus status = RoomSensorStatus::Waiting;
  bool warning = false;
};

QueueHandle_t surfaceMailbox = nullptr;
int noisePercent = -1;
int noiseClass = 0;
bool sustainedNoise = false;
RoomSensorStatus noiseStatus = RoomSensorStatus::Waiting;

void publishSurface(const SurfaceReading& reading) {
  xQueueOverwrite(surfaceMailbox, &reading);
}

void surfaceTask(void*) {
  OneWire bus(SURFACE_PIN);
  DallasTemperature sensor(&bus);
  DeviceAddress address{};
  bool present = false;
  bool pending = false;
  bool warning = false;
  unsigned long warningSince = 0;
  unsigned long requested = millis() - surfacePeriodMs;
  for (;;) {
    const unsigned long now = millis();
    if (pending && now - requested >= conversionMs) {
      pending = false;
      const float c = sensor.getTempC(address);
      // 85 C also represents an unconverted power-on scratchpad.
      const bool valid = isfinite(c) && c >= -55.0f && c <= 125.0f && c != 85.0f;
      if (!valid) {
        present = warning = false;
        warningSince = 0;
        publishSurface({NAN, RoomSensorStatus::Unavailable, false});
      } else {
        const bool outside = surfaceWarningEnabled &&
          (c < surfaceLowC + (warning ? surfaceHysteresisC : 0) ||
           c > surfaceHighC - (warning ? surfaceHysteresisC : 0));
        if (!outside) {
          warningSince = 0;
          warning = false;
        } else {
          if (!warningSince) warningSince = now;
          warning = now - warningSince >= surfaceConfirmMs;
        }
        publishSurface({c, RoomSensorStatus::Ready, warning});
      }
    }
    if (!pending && now - requested >= surfacePeriodMs) {
      requested = now;
      if (!present) {
        sensor.begin();
        sensor.setWaitForConversion(false);
        present = sensor.getAddress(address, 0) && address[0] == 0x28;
        if (present) sensor.setResolution(address, 12);
      }
      if (present && bus.reset()) {
        sensor.requestTemperaturesByAddress(address);
        requested = millis();
        pending = true;
      } else {
        present = warning = false;
        warningSince = 0;
        publishSurface({NAN, RoomSensorStatus::Unavailable, false});
      }
    }
    vTaskDelay(pdMS_TO_TICKS(20) + 1);
  }
}
}

void startSurfaceSensor() {
  surfaceMailbox = xQueueCreate(1, sizeof(SurfaceReading));
  if (surfaceMailbox && xTaskCreatePinnedToCore(surfaceTask, "surface-1wire", 4096,
      nullptr, 1, nullptr, 1) != pdPASS) {
    vQueueDelete(surfaceMailbox);
    surfaceMailbox = nullptr;
  }
  if (!surfaceMailbox) Serial.println("Surface sensor task could not start");
}

void sampleRoomNoise(unsigned long now) {
  static unsigned long windowStarted = now;
  static unsigned long lastSample = now;
  static int low = 4095, high = 0;
  static unsigned samples = 0, railWindows = 0, baselineWindows = 0;
  static float baseline = noiseBaselineCounts, smooth = 0;
  static unsigned long loudSince = 0;
  static bool loudTiming = false;
  if (now - lastSample >= noiseSampleMs) {
    lastSample = now;
    const int reading = analogRead(SOUND_PIN);
    low = min(low, reading);
    high = max(high, reading);
    ++samples;
  }
  if (now - windowStarted < noiseWindowMs) return;

  const int amplitude = high - low;
  railWindows = samples < 12 || high <= 3 || low >= 4092 ? railWindows + 1 : 0;
  low = 4095;
  high = 0;
  samples = 0;
  windowStarted = now;
  if (railWindows) {
    if (railWindows >= 3) {
      noiseStatus = RoomSensorStatus::Unavailable;
      noisePercent = -1;
      sustainedNoise = loudTiming = false;
      smooth = 0;
    }
    return;
  }
  if (noiseBaselineCounts == 0 && baselineWindows < noiseBaselineWindows) {
    ++baselineWindows;
    baseline += (amplitude - baseline) / baselineWindows;
    noiseStatus = RoomSensorStatus::Waiting;
    return;
  }
  const float scaled = constrain((amplitude - baseline) * 100.0f * noiseSensitivity /
      noiseCountsToFullScale, 0.0f, 100.0f);
  smooth += 0.25f * (scaled - smooth);
  noisePercent = int(smooth + 0.5f);
  noiseClass = noisePercent >= noiseLoudPercent ? 2 : noisePercent >= noiseModeratePercent ? 1 : 0;
  noiseStatus = RoomSensorStatus::Ready;
  if (noiseClass == 2) {
    if (!loudTiming) loudSince = now;
    loudTiming = true;
    if (now - loudSince >= sustainedNoiseMs) sustainedNoise = true;
  } else {
    loudTiming = false;
    if (noisePercent < noiseClearPercent) sustainedNoise = false;
  }
}

ExtensionReading readExtensionSensors() {
  SurfaceReading surface;
  if (surfaceMailbox) xQueuePeek(surfaceMailbox, &surface, 0);
  else surface.status = RoomSensorStatus::Unavailable;
  return {surface.c, surface.status, surface.warning, noisePercent, noiseStatus,
          noiseClass, sustainedNoise};
}
