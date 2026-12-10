#include <Arduino.h>
#include <WiFi.h>
#include <PubSubClient.h>
#include <freertos/queue.h>
#include "Telemetry.h"

#if __has_include("LocalSettings.h")
#include "LocalSettings.h"
#else
#include "LocalSettings.example.h"
#endif

namespace {
constexpr unsigned long WIFI_RETRY_MS = 10000;
constexpr unsigned long MQTT_RETRY_MS = 1500;
constexpr unsigned long GAS_REFRESH_MS = 500;
constexpr unsigned long STATE_REFRESH_MS = 2000;
constexpr unsigned long NOISE_REFRESH_MS = 1000;
constexpr unsigned long CONTROL_QUEUE_TTL_MS = 2500;
constexpr char AVAILABILITY[] = "anas_room1/availability";
constexpr char CONTROL_SET[] = "anas_room1/control/set";
constexpr char CONTROL_RESULT[] = "anas_room1/control/result";

struct Topic {
  const char* name;
  unsigned long refresh;
  float lastValue = NAN;
  unsigned long lastSent = 0;
};

enum Slot { Smoke, Air, Temperature, Humidity, Gas, Fan, Bed, BedExit, Motion, Nurse, Light, HeartStatus, HeartRate, SpO2Status, SpO2Percent,
            CorridorLight, CorridorOverride, FanOverride, OpticalStatus, NurseCallId,
            SurfaceStatus, SurfaceTemperature, SurfaceWarning, NoiseStatus, RelativeNoise, NoiseClass, NoiseSustained, SlotCount };
Topic topics[] = {
    {"anas_room1/smoke", GAS_REFRESH_MS},
    {"anas_room1/air", GAS_REFRESH_MS},
    {"anas_room1/temp", 0},
    {"anas_room1/humidity", 0},
    {"anas_room1/gas_level", STATE_REFRESH_MS},
    {"anas_room1/fan", STATE_REFRESH_MS},
    {"anas_room1/bed_weight", STATE_REFRESH_MS},
    {"anas_room1/bed_exit", STATE_REFRESH_MS},
    {"anas_room1/motion", STATE_REFRESH_MS},
    {"anas_room1/nurse_call", STATE_REFRESH_MS},
    {"anas_room1/room_light", STATE_REFRESH_MS},
    {"anas_room1/heart_status", STATE_REFRESH_MS},
    {"anas_room1/heart", STATE_REFRESH_MS},
    {"anas_room1/spo2_status", STATE_REFRESH_MS},
    {"anas_room1/spo2", STATE_REFRESH_MS},
    {"anas_room1/corridor_light", STATE_REFRESH_MS},
    {"anas_room1/corridor_override", STATE_REFRESH_MS},
    {"anas_room1/fan_override", STATE_REFRESH_MS},
    {"anas_room1/optical_link", STATE_REFRESH_MS},
    {"anas_room1/nurse_call_id", STATE_REFRESH_MS},
    {"anas_room1/surface_status", STATE_REFRESH_MS},
    {"anas_room1/surface_temp", STATE_REFRESH_MS},
    {"anas_room1/surface_warning", STATE_REFRESH_MS},
    {"anas_room1/noise_status", STATE_REFRESH_MS},
    {"anas_room1/noise_relative", NOISE_REFRESH_MS},
    {"anas_room1/noise_class", STATE_REFRESH_MS},
    {"anas_room1/noise_sustained", STATE_REFRESH_MS},
};
static_assert(sizeof(topics) / sizeof(*topics) == SlotCount);

QueueHandle_t mailbox = nullptr;
QueueHandle_t controls = nullptr;
QueueHandle_t acknowledgments = nullptr;
unsigned long lastPublishWarning = 0;
unsigned long climateSent = 0;

int hexDigit(byte digit) {
  if (digit >= '0' && digit <= '9') return digit - '0';
  if (digit >= 'a' && digit <= 'f') return digit - 'a' + 10;
  return -1;
}

void receiveControl(char* topic, byte* payload, unsigned int length) {
  constexpr unsigned int commandLength = 26;
  constexpr unsigned int nurseLength = commandLength + 6;
  if (!controls || strcmp(topic, CONTROL_SET) != 0 || (length != commandLength && length != nurseLength)) return;
  ControlCommand command{};
  for (unsigned int i = 0; i < sizeof(command.id) - 1; ++i) {
    const char digit = payload[i];
    if (hexDigit(digit) < 0) return;
    command.id[i] = digit;
  }
  command.device = payload[24];
  command.action = payload[25];
  if (command.device == 'N') {
    if (length != nurseLength || command.action != '0') return;
    for (unsigned int i = commandLength; i < nurseLength; ++i) {
      const int digit = hexDigit(payload[i]);
      if (digit < 0) return;
      command.nurseCallId = (command.nurseCallId << 4) | uint32_t(digit);
    }
    if (!command.nurseCallId) return;
  } else if (length != commandLength) {
    return;
  } else if (command.device == 'L') {
    if (command.action != '0' && command.action != '1') return;
  } else if (command.device == 'C' || command.device == 'F') {
    if (command.action != 'A' && command.action != '1') return;
  } else {
    return;
  }
  command.received = millis();
  xQueueSend(controls, &command, 0);
}

bool publish(PubSubClient& mqtt, const char* topic, const char* payload, bool retained = false) {
  if (mqtt.publish(topic, payload, retained)) return true;
  const unsigned long now = millis();
  if (lastPublishWarning == 0 || now - lastPublishWarning >= 3000) {
    lastPublishWarning = now;
    Serial.printf("MQTT publish failed: %s (state %d)\n", topic, mqtt.state());
  }
  return false;
}

bool send(PubSubClient& mqtt, Slot slot, float value, unsigned long now, bool changed) {
  Topic& topic = topics[slot];
  if (!isfinite(value)) {
    topic.lastValue = NAN;
    return true;
  }
  if (!isnan(topic.lastValue) && !changed &&
      (topic.refresh == 0 || now - topic.lastSent < topic.refresh)) return true;
  char payload[24];
  const bool decimal = slot == Temperature || slot == Humidity || slot == SurfaceTemperature;
  snprintf(payload, sizeof(payload), decimal ? "%.1f" : "%.0f", value);
  if (!publish(mqtt, topic.name, payload)) return false;
  topic.lastValue = value;
  topic.lastSent = now;
  return true;
}

bool sendState(PubSubClient& mqtt, Slot slot, int value, unsigned long now) {
  return send(mqtt, slot, value < 0 ? NAN : float(value), now, value != topics[slot].lastValue);
}

bool sendReading(PubSubClient& mqtt, const RoomReading& r, unsigned long now) {
  if (!sendState(mqtt, Nurse, r.nurse, now) || !sendState(mqtt, Light, r.roomLight, now) ||
      !sendState(mqtt, Motion, r.motion, now) || !sendState(mqtt, Bed, r.bed, now) ||
      !sendState(mqtt, Gas, r.gasLevel, now) || !sendState(mqtt, Fan, r.fan, now) ||
      (!HOSP_PUBLIC_ROLLBACK && !sendState(mqtt, BedExit, r.bedExit, now)) ||
      !send(mqtt, Smoke, r.smoke < 0 ? NAN : float(r.smoke), now, false) ||
      !send(mqtt, Air, r.air < 0 ? NAN : float(r.air), now, false)) return false;

  if (r.climateSample != climateSent) {
    if (!send(mqtt, Temperature, r.temperature, now, true) ||
        !send(mqtt, Humidity, r.humidity, now, true)) return false;
    climateSent = r.climateSample;
  }
  if (!HOSP_PUBLIC_ROLLBACK) {
    if (controls &&
        (!sendState(mqtt, CorridorLight, r.corridorLight, now) ||
         !sendState(mqtt, CorridorOverride, r.corridorOverride, now) ||
         !sendState(mqtt, FanOverride, r.fanOverride, now) ||
         !sendState(mqtt, NurseCallId, int(r.nurseCallId), now))) return false;
    const auto& pulse = r.vitals.pulse;
    const auto& oxygen = r.vitals.oxygen;
    const int bpm = pulse.status == PulseStatus::Live ? pulse.bpm : -1;
    const int percent = oxygen.status == PulseStatus::Live ? oxygen.percent : -1;
    if (!sendState(mqtt, OpticalStatus, int(r.vitals.link), now) ||
        !sendState(mqtt, HeartStatus, int(pulse.status), now) ||
        !sendState(mqtt, HeartRate, bpm, now) ||
        !sendState(mqtt, SpO2Status, int(oxygen.status), now) ||
        !sendState(mqtt, SpO2Percent, percent, now)) return false;
    const ExtensionReading& ext = r.extension;
    const bool surfaceReady = ext.surfaceStatus == RoomSensorStatus::Ready;
    const bool noiseReady = ext.noiseStatus == RoomSensorStatus::Ready;
    if (!sendState(mqtt, SurfaceStatus, int(ext.surfaceStatus), now) ||
        !send(mqtt, SurfaceTemperature, surfaceReady ? ext.surfaceC : NAN, now, false) ||
        !sendState(mqtt, SurfaceWarning, surfaceReady ? int(ext.surfaceWarning) : -1, now) ||
        !sendState(mqtt, NoiseStatus, int(ext.noiseStatus), now) ||
        !send(mqtt, RelativeNoise, noiseReady ? float(ext.relativeNoise) : NAN, now, false) ||
        !sendState(mqtt, NoiseClass, noiseReady ? ext.noiseClass : -1, now) ||
        !sendState(mqtt, NoiseSustained, noiseReady ? int(ext.sustainedNoise) : -1, now)) return false;
  }
  return true;
}

void networkTask(void*) {
  WiFiClient client;
  PubSubClient mqtt(client);
  client.setConnectionTimeout(1200);
  mqtt.setServer(HOSP_MQTT_HOST, HOSP_MQTT_PORT);
  mqtt.setSocketTimeout(HOSP_PUBLIC_ROLLBACK ? 10 : 2);
  mqtt.setKeepAlive(HOSP_PUBLIC_ROLLBACK ? 30 : 10);
  if (controls) mqtt.setCallback(receiveControl);

  char clientId[32];
  snprintf(clientId, sizeof(clientId), "sh-room1-%012llx", (unsigned long long)ESP.getEfuseMac());
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  unsigned long lastWifiAttempt = millis() - WIFI_RETRY_MS;
  unsigned long lastMqttAttempt = millis() - MQTT_RETRY_MS;
  bool hadWifi = false;
  bool hadMqtt = false;

  for (;;) {
    const unsigned long now = millis();
    if (WiFi.status() != WL_CONNECTED) {
      if (hadWifi) {
        client.stop();
        hadWifi = hadMqtt = false;
        Serial.println("Wi-Fi link lost");
      }
      if (now - lastWifiAttempt >= WIFI_RETRY_MS) {
        lastWifiAttempt = now;
        if (HOSP_USE_STORED_WIFI) WiFi.begin();
        else WiFi.begin(HOSP_WIFI_SSID, HOSP_WIFI_PASSWORD);
      }
    } else {
      if (!hadWifi) {
        hadWifi = true;
        lastMqttAttempt = now - MQTT_RETRY_MS;
        Serial.printf("Wi-Fi connected: %s, RSSI %d dBm\n", WiFi.localIP().toString().c_str(), WiFi.RSSI());
      }
      if (!mqtt.connected() && now - lastMqttAttempt >= MQTT_RETRY_MS) {
        const bool connected = HOSP_PUBLIC_ROLLBACK ? mqtt.connect(clientId) :
            mqtt.connect(clientId, HOSP_MQTT_USER, HOSP_MQTT_PASSWORD, AVAILABILITY, 0, true, "0");
        lastMqttAttempt = millis();
        Serial.printf("MQTT %s in %lu ms (state %d)\n", connected ? "connected" : "failed",
                      lastMqttAttempt - now, mqtt.state());
        if (connected) {
          for (Topic& topic : topics) topic.lastValue = NAN;
          climateSent = 0;
          if ((controls && !mqtt.subscribe(CONTROL_SET)) ||
              (!HOSP_PUBLIC_ROLLBACK && !publish(mqtt, AVAILABILITY, "1", true))) client.stop();
        }
      }
      if (mqtt.loop()) {
        hadMqtt = true;
        RoomReading reading;
        if (xQueuePeek(mailbox, &reading, 0) == pdTRUE && !sendReading(mqtt, reading, millis())) {
          client.stop();
        } else if (acknowledgments) {
          ControlCommand applied;
          while (xQueueReceive(acknowledgments, &applied, 0) == pdTRUE) {
            char result[sizeof(applied.id) + 1];
            snprintf(result, sizeof(result), "%s%s", applied.id, applied.rejected ? "!" : "");
            if (millis() - applied.received <= CONTROL_QUEUE_TTL_MS &&
                !publish(mqtt, CONTROL_RESULT, result)) {
              client.stop();
              break;
            }
          }
        }
      } else if (hadMqtt) {
        hadMqtt = false;
        Serial.printf("MQTT link lost (state %d)\n", mqtt.state());
      }
    }
    vTaskDelay(pdMS_TO_TICKS(20));
  }
}
}  // namespace

void startTelemetry() {
  if ((!HOSP_USE_STORED_WIFI && !HOSP_WIFI_SSID[0]) || (!HOSP_PUBLIC_ROLLBACK && !HOSP_MQTT_PASSWORD[0])) {
    Serial.println("No private network settings. Local sensors and outputs remain available.");
    return;
  }
  mailbox = xQueueCreate(1, sizeof(RoomReading));
  if (!HOSP_PUBLIC_ROLLBACK && mailbox) {
    controls = xQueueCreate(4, sizeof(ControlCommand));
    acknowledgments = xQueueCreate(4, sizeof(ControlCommand));
    if (!controls || !acknowledgments) {
      if (controls) vQueueDelete(controls);
      if (acknowledgments) vQueueDelete(acknowledgments);
      controls = acknowledgments = nullptr;
      Serial.println("Dashboard control queues could not start");
    }
  }
  if (mailbox && xTaskCreatePinnedToCore(networkTask, "room-mqtt", 6144, nullptr, 1, nullptr, 0) != pdPASS) {
    vQueueDelete(mailbox);
    mailbox = nullptr;
  }
  if (!mailbox) Serial.println("MQTT task could not start");
}

void stageTelemetry(const RoomReading& reading) {
  if (!mailbox) return;
  // Refresh often enough to capture debounced transitions without spinning on the queue.
  static unsigned long lastStage = 0;
  const unsigned long now = millis();
  if (now - lastStage < 10) return;
  lastStage = now;
  xQueueOverwrite(mailbox, &reading);
}

bool takeControlCommand(ControlCommand& command) {
  if (!controls) return false;
  while (xQueueReceive(controls, &command, 0) == pdTRUE) {
    if (millis() - command.received <= CONTROL_QUEUE_TTL_MS) return true;
  }
  return false;
}

void acknowledgeControl(const ControlCommand& command) {
  if (acknowledgments) xQueueSend(acknowledgments, &command, 0);
}
