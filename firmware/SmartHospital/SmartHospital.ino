#include <Arduino.h>
#include <DHT.h>
#include <HX711.h>
#include <esp_random.h>
#include "Telemetry.h"
#include "PulseSensor.h"
#include "RoomPins.h"
#include "RoomSensors.h"
#include "BedsideDisplay.h"

// ====================================
// PIN CONFIGURATION
// ====================================
#define DHT_TYPE DHT22

DHT dht(DHT_PIN, DHT_TYPE);
HX711 bedScale;

// ====================================
// INDEPENDENT GAS LIMITS
// ====================================
const int MQ2_NORMAL = 500;
const int MQ2_FAN = 850;
const int MQ2_WARNING = 1650;

const int MQ135_NORMAL = 200;
const int MQ135_FAN = 350;
const int MQ135_WARNING = 700;

// ====================================
// TIMING
// ====================================
const unsigned long BASELINE_MS = 30000;
const unsigned long SAMPLE_MS = 250;
const unsigned long PRINT_MS = 5000;
const unsigned long DHT_MS = 2500;
const unsigned long CONFIRM_MS = 1500;

// BED: These RAW count thresholds worked in the earlier load-cell experiment.
// Recalibrate if your physical setup or sensitivity has changed.
const long BED_OCCUPIED_THRESHOLD = 60000L;
const long BED_EMPTY_THRESHOLD = 50000L;
const unsigned long BED_CONFIRM_MS = 1200;
const unsigned long BED_READ_MS = 150;
const unsigned long PIR_READ_MS = 100;
const unsigned long CORRIDOR_MANUAL_MS = 60000;
const unsigned long NURSE_DEBOUNCE_MS = 45;
const unsigned long ROOM_DEBOUNCE_MS = 45;
const unsigned long BED_TARE_TIMEOUT_MS = 8000;
const int BED_TARE_SAMPLES = 10;

// ====================================
// VARIABLES
// ====================================
int mq2Value = 0;
int mq135Value = 0;

int mq2Peak = 0;
int mq135Peak = 0;

int mq2Level = 0;
int mq135Level = 0;

int currentLevel = 0;
int candidateLevel = 0;

double mq2BaselineSum = 0;
double mq135BaselineSum = 0;
unsigned long baselineSamples = 0;

float mq2Baseline = 0;
float mq135Baseline = 0;

float temperature = NAN;
float humidity = NAN;

bool baselineReady = false;
bool gasSampled = false;

unsigned long startTime = 0;
unsigned long lastSample = 0;
unsigned long lastPrint = 0;
unsigned long lastDHT = 0;
unsigned long candidateStart = 0;


// BED: start the ESP32 with the bed/load cell UNLOADED.
// 0=initializing, 1=empty, 2=occupied. Only publish 0/1 after initialization.
int bedState = 0;
int bedCandidate = 0;
unsigned long bedCandidateSince = 0;
unsigned long bedLastRead = 0;
long bedZeroRaw = 0;
long bedDifference = 0;
bool bedExitAlarm = false;
bool bedReady = false;
int bedZeroSamples = 0;
int64_t bedZeroAccumulator = 0;
unsigned long bedInitStarted = 0;

unsigned long bedLastGood = 0;
const unsigned long BED_SIGNAL_TIMEOUT_MS = 1000;

// NURSE CALL: each debounced button press toggles the request.
// Button wired between GPIO25 and GND, using INPUT_PULLUP.
// Green LED on GPIO14, HIGH = ON.
bool nurseCallActive = false;
uint32_t nurseCallId = 0;
bool nurseButtonStable = HIGH;
bool nurseButtonLastRaw = HIGH;
unsigned long nurseButtonRawChangedAt = 0;

void setNurseCall(bool active) {
  nurseCallActive = active;
  nurseCallId = active ? (esp_random() & 0x7fffff) + 1 : 0;
  digitalWrite(NURSE_GREEN_LED_PIN, active ? HIGH : LOW);
  Serial.println(active ? "NURSE CALL: ACTIVE | GREEN LED ON"
                        : "NURSE CALL: CLEARED | GREEN LED OFF");
}

void updateNurseCall(unsigned long now) {
  bool raw = digitalRead(NURSE_BUTTON_PIN);
  if (raw != nurseButtonLastRaw) {
    nurseButtonLastRaw = raw;
    nurseButtonRawChangedAt = now;
  }
  if (now - nurseButtonRawChangedAt < NURSE_DEBOUNCE_MS) return;
  if (raw != nurseButtonStable) {
    nurseButtonStable = raw;
    if (nurseButtonStable == LOW) {
      setNurseCall(!nurseCallActive);
    }
  }
}

// ROOM LIGHT: each press toggles all three white LEDs together.
// GPIO4 is used only for low-current standard LEDs, each with its own 330-ohm resistor.
// Avoid holding GPIO5 button during boot (ESP32 strapping pin).
bool roomLightOn = false;
bool roomButtonStable = HIGH;
bool roomButtonLastRaw = HIGH;
unsigned long roomButtonRawChangedAt = 0;

void updateRoomLight(unsigned long now) {
  bool raw = digitalRead(ROOM_BUTTON_PIN);
  if (raw != roomButtonLastRaw) {
    roomButtonLastRaw = raw;
    roomButtonRawChangedAt = now;
  }
  if (now - roomButtonRawChangedAt < ROOM_DEBOUNCE_MS) return;
  if (raw != roomButtonStable) {
    roomButtonStable = raw;
    if (roomButtonStable == LOW) {
      roomLightOn = !roomLightOn;
      Serial.println(roomLightOn ? "ROOM LIGHT: ON" : "ROOM LIGHT: OFF");
    }
  }
}

// PIR corridor light operates independently of gas and bed alerts.
bool motionDetected = false;
bool corridorLightOn = false;
bool corridorOverride = false;
bool fanOn = false;
bool fanOverride = false;
unsigned long corridorOverrideStarted = 0;
unsigned long lastPIRRead = 0;

void updatePIR(unsigned long now) {
  if (now - lastPIRRead < PIR_READ_MS) return;
  lastPIRRead = now;
  bool detected = digitalRead(PIR_PIN) == HIGH;
  if (detected != motionDetected) {
    motionDetected = detected;
    Serial.println(motionDetected ? "PIR: MOTION DETECTED" : "PIR: NO MOTION");
  }
}


void updateBed(unsigned long now) {
  if (now - bedLastRead < BED_READ_MS) return;
  bedLastRead = now;

  if (!bedScale.is_ready()) {
    if (!bedReady && now - bedInitStarted >= BED_TARE_TIMEOUT_MS) {
      Serial.println("BED HX711 NOT READY - CHECK DT/SCK/WIRING");
      bedInitStarted = now; // repeat warning, don't hang ESP32
    }
    return;
  }

  // Read one raw sample. The HX711 library is expected to be installed.
  if (now - bedLastGood > BED_SIGNAL_TIMEOUT_MS) bedCandidate = bedState;
  long raw = bedScale.read();
  bedLastGood = now;
  if (!bedReady) {
    bedZeroAccumulator += (int64_t)raw;
    bedZeroSamples++;
    if (bedZeroSamples >= BED_TARE_SAMPLES) {
      bedZeroRaw = (long)(bedZeroAccumulator / bedZeroSamples);
      bedReady = true;
      bedState = 1; // initial empty; patient placed AFTER zeroing
      bedCandidate = 1;
      bedCandidateSince = now;
      Serial.print("BED READY, EMPTY ZERO RAW = ");
      Serial.println(bedZeroRaw);
    }
    return;
  }

  int64_t delta = (int64_t)raw - (int64_t)bedZeroRaw;
  if (delta < 0) delta = -delta;
  bedDifference = (delta > 2147483647LL) ? 2147483647L : (long)delta;

  // Hysteresis: in the middle band, keep the current state.
  int target = bedState;
  if (bedDifference >= BED_OCCUPIED_THRESHOLD) target = 2;
  else if (bedDifference <= BED_EMPTY_THRESHOLD) target = 1;

  if (target == bedState) {
    bedCandidate = bedState;
    bedCandidateSince = now;
    return;
  }
  if (target != bedCandidate) {
    bedCandidate = target;
    bedCandidateSince = now;
    return;
  }
  if (now - bedCandidateSince < BED_CONFIRM_MS) return;

  int previous = bedState;
  bedState = target;
  bedCandidateSince = now;
  if (previous == 2 && bedState == 1) {
    bedExitAlarm = true;
    Serial.println("!!! BED EXIT ALERT: PATIENT LEFT !!!");
  } else if (bedState == 2) {
    bedExitAlarm = false;
    Serial.println("BED: PATIENT RETURNED / OCCUPIED");
  }
}


// ====================================
// ALERT LEVEL CALCULATION
// ====================================
int calculateLevel(
  int value,
  int normalLimit,
  int fanLimit,
  int warningLimit
) {
  if (value <= normalLimit) return 0;
  if (value <= fanLimit) return 1;
  if (value <= warningLimit) return 2;
  return 3;
}

const char* levelName(int level) {
  switch (level) {
    case 0: return "NORMAL";
    case 1: return "VENTILATION";
    case 2: return "WARNING";
    case 3: return "HIGH ALERT";
    default: return "UNKNOWN";
  }
}

// ====================================
// LEVEL TRANSITIONS
// ====================================
void updateLevel(int wantedLevel, unsigned long now) {

  if (wantedLevel == currentLevel) {
    candidateLevel = currentLevel;
    candidateStart = now;
    return;
  }

  // HIGH ALERT immediately
  if (wantedLevel == 3) {
    currentLevel = 3;
    candidateLevel = 3;
    candidateStart = now;

    Serial.println("!!! LEVEL 3 HIGH ALERT !!!");
    return;
  }

  // Confirm other level changes
  if (wantedLevel != candidateLevel) {
    candidateLevel = wantedLevel;
    candidateStart = now;
    return;
  }

  if (now - candidateStart >= CONFIRM_MS) {
    currentLevel = wantedLevel;

    Serial.print("ALERT LEVEL: ");
    Serial.println(currentLevel);
  }
}

// ====================================
// LOCAL HARDWARE OUTPUTS
// ====================================
void updateOutputs(unsigned long now) {
  // A manual request can add ventilation. Auto always follows gas detection.
  int gasLevel = baselineReady ? currentLevel : 0;
  fanOn = gasLevel >= 1 || fanOverride;
  if (corridorOverride && now - corridorOverrideStarted >= CORRIDOR_MANUAL_MS) {
    corridorOverride = false;
  }
  corridorLightOn = corridorOverride || motionDetected;
  digitalWrite(RELAY_PIN, fanOn ? HIGH : LOW);
  digitalWrite(CORRIDOR_LED_PIN, corridorLightOn ? HIGH : LOW);
  digitalWrite(ROOM_LED_PIN, roomLightOn ? HIGH : LOW);

}

// ====================================
// SETUP
// ====================================
void setup() {
  pinMode(RELAY_PIN, OUTPUT);
  pinMode(PIR_PIN, INPUT);
  pinMode(CORRIDOR_LED_PIN, OUTPUT);
  pinMode(NURSE_BUTTON_PIN, INPUT_PULLUP);
  pinMode(NURSE_GREEN_LED_PIN, OUTPUT);
  pinMode(ROOM_LED_PIN, OUTPUT);
  pinMode(ROOM_BUTTON_PIN, INPUT_PULLUP);

  digitalWrite(RELAY_PIN, LOW);
  digitalWrite(CORRIDOR_LED_PIN, LOW);
  digitalWrite(NURSE_GREEN_LED_PIN, LOW);
  digitalWrite(ROOM_LED_PIN, LOW);

  Serial.begin(115200);

  dht.begin();
  bedScale.begin(HX711_DT, HX711_SCK);
  bedInitStarted = millis();
  analogReadResolution(12);

  pinMode(MQ2_PIN, INPUT);
  pinMode(MQ135_PIN, INPUT);

  startTime = millis();
  startPulseSensor(PULSE_SDA_PIN, PULSE_SCL_PIN);
  startTelemetry();
  startSurfaceSensor();
  startBedsideDisplay();
  Serial.printf("Exhibition firmware ready; free heap: %u bytes\n", ESP.getFreeHeap());
}

// ====================================
// MAIN LOOP
// ====================================
// Collect the same ten samples for each sensor without sleeping in the control loop.
void updateGas(unsigned long now) {
  static unsigned long lastAdcRead = 0;
  static int count = 0;
  static unsigned int mq2Sum = 0;
  static unsigned int mq135Sum = 0;
  if (count == 0 && now - lastSample < SAMPLE_MS) return;
  if (now - lastAdcRead < 2) return;
  if (count == 0) lastSample = now;
  lastAdcRead = now;
  mq2Sum += analogRead(MQ2_PIN);
  mq135Sum += analogRead(MQ135_PIN);
  if (++count < 10) return;

  mq2Value = mq2Sum / count;
  mq135Value = mq135Sum / count;
  gasSampled = true;
  mq2Sum = mq135Sum = count = 0;
  if (!baselineReady) {
    mq2BaselineSum += mq2Value;
    mq135BaselineSum += mq135Value;
    baselineSamples++;

    if (now - startTime >= BASELINE_MS) {
      mq2Baseline = mq2BaselineSum / baselineSamples;
      mq135Baseline = mq135BaselineSum / baselineSamples;
      baselineReady = true;

      Serial.println();
      Serial.println("===== BASELINE RESULTS =====");
      Serial.print("MQ2: ");
      Serial.println(mq2Baseline, 1);
      Serial.print("MQ135: ");
      Serial.println(mq135Baseline, 1);
      Serial.println("============================");
    }
  }
  else {
    mq2Peak = max(mq2Peak, mq2Value);
    mq135Peak = max(mq135Peak, mq135Value);

    mq2Level = calculateLevel(
      mq2Value, MQ2_NORMAL, MQ2_FAN, MQ2_WARNING
    );

    mq135Level = calculateLevel(
      mq135Value,
      MQ135_NORMAL,
      MQ135_FAN,
      MQ135_WARNING
    );

    updateLevel(max(mq2Level, mq135Level), now);
  }
}

void loop() {
  const unsigned long now = millis();
  updateGas(now);
  sampleRoomNoise(now);
  updateBed(now);
  updatePIR(now);
  updateNurseCall(now);
  updateRoomLight(now);
  ControlCommand command;
  const bool controlled = takeControlCommand(command);
  if (controlled) {
    const bool on = command.action == '1';
    if (command.device == 'L') roomLightOn = on;
    else if (command.device == 'F') fanOverride = on;
    else if (command.device == 'C') {
      corridorOverride = on;
      corridorOverrideStarted = now;
    } else if (command.device == 'N') {
      command.rejected = !nurseCallActive || command.nurseCallId != nurseCallId;
      if (!command.rejected) setNurseCall(false);
    }
  }
  updateOutputs(now);
  if (controlled) acknowledgeControl(command);

  if (now - lastDHT >= DHT_MS) {
    lastDHT = now;
    temperature = dht.readTemperature();
    humidity = dht.readHumidity();
  }

  // Copy a bounded snapshot. Networking owns Wi-Fi and MQTT on a separate task.
  const bool bedFresh = bedReady && now - bedLastGood <= BED_SIGNAL_TIMEOUT_MS;
  const RoomReading reading{temperature, humidity, gasSampled ? mq2Value : -1, gasSampled ? mq135Value : -1,
                  baselineReady ? currentLevel : -1, fanOn,
                  bedFresh ? int(bedState == 2) : -1, bedFresh ? int(bedExitAlarm) : -1,
                  motionDetected, nurseCallActive, nurseCallId, roomLightOn,
                  corridorLightOn, corridorOverride, fanOverride, lastDHT, readPulseSensor(), readExtensionSensors()};
  stageTelemetry(reading);
  stageBedsideDisplay(reading, bedExitAlarm);

  if (now - lastPrint >= PRINT_MS) {
    lastPrint = now;
    Serial.printf("Local: MQ2=%d MQ135=%d gas=%s fan=%d temp=%.1f RH=%.1f bed=%d delta=%ld exit=%d PIR=%d nurse=%d light=%d\n",
                  mq2Value, mq135Value, baselineReady ? levelName(currentLevel) : "warming up",
                  fanOn, temperature, humidity,
                  bedFresh ? int(bedState == 2) : -1, bedDifference, bedExitAlarm,
                  motionDetected, nurseCallActive, roomLightOn);
    const auto& ext = reading.extension;
    Serial.printf("Extensions: surface=%0.1f C status=%d noise=%d status=%d sustained=%d heap=%u\n",
                  ext.surfaceC, int(ext.surfaceStatus), ext.relativeNoise, int(ext.noiseStatus),
                  ext.sustainedNoise, ESP.getFreeHeap());
  }
  delay(1);
}
