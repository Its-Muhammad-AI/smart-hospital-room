#pragma once

#include "PulseSensor.h"
#include "RoomSensors.h"

struct RoomReading {
  float temperature;
  float humidity;
  int smoke;
  int air;
  int gasLevel;
  int fan;
  int bed;
  int bedExit;
  int motion;
  int nurse;
  uint32_t nurseCallId;
  int roomLight;
  int corridorLight;
  int corridorOverride;
  int fanOverride;
  unsigned long climateSample;
  OpticalReading vitals;
  ExtensionReading extension;
};

struct ControlCommand {
  char id[25];
  char device;
  char action;
  unsigned long received;
  uint32_t nurseCallId;
  bool rejected;
};

void startTelemetry();
void stageTelemetry(const RoomReading& reading);
bool takeControlCommand(ControlCommand& command);
void acknowledgeControl(const ControlCommand& command);
