#pragma once

constexpr int MQ2_PIN = 34;
constexpr int MQ135_PIN = 35;
constexpr int DHT_PIN = 19;
constexpr int RELAY_PIN = 13;
constexpr int HX711_DT = 32;
constexpr int HX711_SCK = 33;
constexpr int PIR_PIN = 27;
constexpr int CORRIDOR_LED_PIN = 18;
constexpr int NURSE_BUTTON_PIN = 25;
constexpr int NURSE_GREEN_LED_PIN = 14;
constexpr int ROOM_LED_PIN = 4;
constexpr int ROOM_BUTTON_PIN = 5;
constexpr int PULSE_SDA_PIN = 21;
constexpr int PULSE_SCL_PIN = 22;
constexpr int TFT_SCK_PIN = 26;
constexpr int TFT_MOSI_PIN = 23;
constexpr int TFT_RESET_PIN = 17;
constexpr int TFT_DC_PIN = 16;
constexpr int TFT_CS_PIN = 15;
constexpr int SOUND_PIN = 36;
constexpr int SURFACE_PIN = 2;

constexpr int roomPins[] = {MQ2_PIN, MQ135_PIN, DHT_PIN, RELAY_PIN, HX711_DT, HX711_SCK,
  PIR_PIN, CORRIDOR_LED_PIN, NURSE_BUTTON_PIN, NURSE_GREEN_LED_PIN, ROOM_LED_PIN,
  ROOM_BUTTON_PIN, PULSE_SDA_PIN, PULSE_SCL_PIN, TFT_SCK_PIN, TFT_MOSI_PIN,
  TFT_RESET_PIN, TFT_DC_PIN, TFT_CS_PIN, SOUND_PIN, SURFACE_PIN};

constexpr bool uniqueRoomPins() {
  for (unsigned i = 0; i < sizeof(roomPins) / sizeof(*roomPins); ++i) {
    for (unsigned j = 0; j < i; ++j) {
      if (roomPins[i] == roomPins[j]) return false;
    }
  }
  return true;
}

static_assert(uniqueRoomPins(), "Two room components share a GPIO");
static_assert(MQ2_PIN == 34 && MQ135_PIN == 35 && SOUND_PIN == 36,
              "Analog sensors must use their validated ADC1 pins");
