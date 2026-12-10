#pragma once

#include <stdint.h>

enum class RoomSensorStatus : uint8_t { Waiting, Ready, Unavailable };

struct ExtensionReading {
  float surfaceC;
  RoomSensorStatus surfaceStatus;
  bool surfaceWarning;
  int relativeNoise;
  RoomSensorStatus noiseStatus;
  int noiseClass;
  bool sustainedNoise;
};

void startSurfaceSensor();
void sampleRoomNoise(unsigned long now);
ExtensionReading readExtensionSensors();
