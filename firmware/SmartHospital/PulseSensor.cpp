#include <Arduino.h>
#include <Wire.h>
#include <atomic>
#include <driver/gpio.h>
#include <heartRate.h>
#include "PulseSensor.h"

namespace {
constexpr uint32_t FIFO_SAMPLE_RATE = 400;
constexpr uint8_t FIFO_AVERAGING = 4;
static_assert(FIFO_SAMPLE_RATE / FIFO_AVERAGING == PulseEstimator::SAMPLE_HZ);
constexpr unsigned long POLL_MS = 5;
constexpr unsigned long SENSOR_TIMEOUT_MS = 650;
constexpr unsigned long SENSOR_RETRY_MS = 800;
constexpr uint32_t STANDARD_I2C_HZ = 100000;
constexpr uint32_t FALLBACK_I2C_HZ = 50000;
constexpr unsigned long DIAGNOSTIC_MS = 3000;
constexpr uint32_t BYTE_MASK = 0xff;
constexpr uint8_t SENSOR_ADDRESS = 0x57;
constexpr uint8_t PART_ID_REGISTER = 0xff;
constexpr uint8_t EXPECTED_PART_ID = 0x15;
constexpr uint8_t FIFO_WRITE_POINTER = 0x04;
constexpr uint8_t FIFO_OVERFLOW = 0x05;
constexpr uint8_t FIFO_READ_POINTER = 0x06;
constexpr uint8_t FIFO_DATA = 0x07;
constexpr uint8_t FIFO_CONFIG = 0x08;
constexpr uint8_t MODE_CONFIG = 0x09;
constexpr uint8_t SPO2_CONFIG = 0x0a;
constexpr uint8_t RED_LED_CURRENT = 0x0c;
constexpr uint8_t IR_LED_CURRENT = 0x0d;
constexpr uint8_t RESET_MODE = 0x40;
constexpr uint8_t SHUTDOWN_MODE = 0x80;
constexpr uint8_t RED_IR_MODE = 0x03;
constexpr uint8_t AVERAGE_FOUR = 0x40;
constexpr uint8_t OPTICAL_SETTINGS = 0x2f; // 4096 nA range, 400 Hz, 411 us (18 bits).
constexpr uint8_t LED_CURRENT = 0x1f;
constexpr uint8_t FIFO_POINTER_MASK = 31;
constexpr size_t SAMPLE_BYTES = 6;
constexpr size_t MAX_BATCH = 16;

struct PulsePins { int sda; int scl; };
PulsePins pulsePins{};
// Pass both values and the link state together across the ESP32 cores.
std::atomic<uint32_t> opticalResult{0};

void setReading(PulseReading pulse, OxygenReading oxygen, OpticalLink link) {
  const uint32_t packed = uint32_t(pulse.bpm) | (uint32_t(oxygen.percent) << 8) |
                          (uint32_t(pulse.status) << 16) | (uint32_t(oxygen.status) << 18) |
                          (uint32_t(link) << 20);
  opticalResult.store(packed, std::memory_order_relaxed);
}

void setLinkFailure(OpticalLink link) {
  setReading({PulseStatus::Unavailable, 0}, {PulseStatus::Unavailable, 0}, link);
}

bool readRegisters(uint8_t address, uint8_t* bytes, size_t length) {
  Wire.beginTransmission(SENSOR_ADDRESS);
  Wire.write(address);
  if (Wire.endTransmission(false) != 0 || Wire.requestFrom(SENSOR_ADDRESS, length) != length) return false;
  for (size_t i = 0; i < length; ++i) {
    const int value = Wire.read();
    if (value < 0) return false;
    bytes[i] = uint8_t(value);
  }
  return true;
}

bool writeRegister(uint8_t address, uint8_t value) {
  Wire.beginTransmission(SENSOR_ADDRESS);
  Wire.write(address);
  Wire.write(value);
  return Wire.endTransmission() == 0;
}

bool clearFifo() {
  return writeRegister(FIFO_WRITE_POINTER, 0) && writeRegister(FIFO_OVERFLOW, 0) &&
         writeRegister(FIFO_READ_POINTER, 0);
}

bool restartFifo() {
  // Stop conversions before clearing both pointers. Popping one complete
  // pair releases a full FIFO and zeroes OVF_COUNTER on the MAX30102.
  uint8_t discarded[SAMPLE_BYTES];
  return writeRegister(MODE_CONFIG, RED_IR_MODE | SHUTDOWN_MODE) &&
         readRegisters(FIFO_DATA, discarded, sizeof(discarded)) &&
         clearFifo() && writeRegister(MODE_CONFIG, RED_IR_MODE);
}

bool configureMax30102() {
  if (!writeRegister(MODE_CONFIG, RESET_MODE)) return false;
  vTaskDelay(pdMS_TO_TICKS(30) + 1);
  // Program both channels and the FIFO before enabling conversions.
  const bool configured = writeRegister(FIFO_CONFIG, AVERAGE_FOUR) &&
                          writeRegister(SPO2_CONFIG, OPTICAL_SETTINGS) &&
                          writeRegister(RED_LED_CURRENT, LED_CURRENT) &&
                          writeRegister(IR_LED_CURRENT, LED_CURRENT) && clearFifo() &&
                          writeRegister(MODE_CONFIG, RED_IR_MODE);
  uint8_t mode, settings;
  return configured && readRegisters(MODE_CONFIG, &mode, 1) && mode == RED_IR_MODE &&
         readRegisters(SPO2_CONFIG, &settings, 1) && settings == OPTICAL_SETTINGS;
}

uint8_t probeAddress() {
  Wire.beginTransmission(SENSOR_ADDRESS);
  return Wire.endTransmission();
}

void releaseBus(PulsePins pins) {
  Wire.end();
  const auto sda = gpio_num_t(pins.sda);
  const auto scl = gpio_num_t(pins.scl);
  for (auto pin : {sda, scl}) {
    gpio_set_level(pin, 1);
    gpio_pullup_en(pin);
    gpio_set_direction(pin, GPIO_MODE_INPUT_OUTPUT_OD);
  }
  if (gpio_get_level(sda) || !gpio_get_level(scl)) return;

  // A receiver paused mid-byte can release SDA after up to nine open-drain clocks.
  for (int clock = 0; clock < 9 && !gpio_get_level(sda); ++clock) {
    gpio_set_level(scl, 0);
    delayMicroseconds(10);
    gpio_set_level(scl, 1);
    delayMicroseconds(10);
    if (!gpio_get_level(scl)) return;
  }
  if (gpio_get_level(sda)) {
    gpio_set_level(scl, 0);
    gpio_set_level(sda, 0);
    delayMicroseconds(10);
    gpio_set_level(scl, 1);
    delayMicroseconds(10);
    gpio_set_level(sda, 1);
  }
}

uint32_t decodeChannel(const uint8_t* bytes) {
  return (uint32_t(bytes[0] & 0x03) << 16) | (uint32_t(bytes[1]) << 8) | bytes[2];
}

const char* statusName(PulseStatus status) {
  switch (status) {
    case PulseStatus::Unavailable: return "unavailable";
    case PulseStatus::PlaceFinger: return "place finger";
    case PulseStatus::Measuring: return "measuring";
    case PulseStatus::Live: return "live";
  }
  return "unavailable";
}

void pulseTask(void* argument) {
  const PulsePins pins = *static_cast<const PulsePins*>(argument);
  OpticalLink lastFailure = OpticalLink::Starting;
  unsigned long lastProbeReport = 0;
  uint32_t busSpeed = STANDARD_I2C_HZ;
  for (;;) {
    Wire.setTimeOut(20);
    const bool open = Wire.begin(pins.sda, pins.scl, busSpeed);
    uint8_t partId = 0;
    const bool responded = open && readRegisters(PART_ID_REGISTER, &partId, 1);
    const bool identified = responded && partId == EXPECTED_PART_ID;
    if (!identified || !configureMax30102()) {
      const auto failure = identified ? OpticalLink::NoSamples :
                           responded ? OpticalLink::UnexpectedId : OpticalLink::NoResponse;
      setLinkFailure(failure);
      if (failure != lastFailure || millis() - lastProbeReport >= DIAGNOSTIC_MS) {
        if (identified) {
          Serial.println("Pulse: MAX30102 responded but configuration readback failed");
        } else {
          const uint8_t addressStatus = open ? probeAddress() : 4;
          Serial.printf("Pulse: MAX30102 probe failed | 0x57 at %lu Hz | address=%u ID=0x%02x | SDA%d=%d SCL%d=%d\n",
                        (unsigned long)busSpeed, addressStatus, partId,
                        pins.sda, gpio_get_level(gpio_num_t(pins.sda)), pins.scl, gpio_get_level(gpio_num_t(pins.scl)));
        }
        lastProbeReport = millis();
      }
      lastFailure = failure;
      releaseBus(pins);
      busSpeed = busSpeed == STANDARD_I2C_HZ ? FALLBACK_I2C_HZ : STANDARD_I2C_HZ;
      vTaskDelay(pdMS_TO_TICKS(SENSOR_RETRY_MS));
      continue;
    }

    PulseEstimator estimator;
    OxygenEstimator oxygenEstimator;
    unsigned long lastSample = millis(), lastReport = lastSample;
    unsigned errors = 0, gaps = 0, samples = 0;
    uint32_t ir = 0, red = 0;
    PulseStatus lastPulse = PulseStatus::Unavailable, lastOxygen = PulseStatus::Unavailable;
    while (millis() - lastSample < SENSOR_TIMEOUT_MS) {
      uint8_t pointers[3];
      if (!readRegisters(FIFO_WRITE_POINTER, pointers, sizeof(pointers))) {
        ++errors;
        vTaskDelay(pdMS_TO_TICKS(POLL_MS) + 1);
        continue;
      }
      if (pointers[1] & FIFO_POINTER_MASK) {
        ++gaps;
        if (!restartFifo()) break;
        estimator = PulseEstimator{};
        oxygenEstimator.reset();
        setLinkFailure(OpticalLink::NoSamples);
        vTaskDelay(pdMS_TO_TICKS(POLL_MS) + 1);
        continue;
      }

      const size_t ready = (pointers[0] - pointers[2]) & FIFO_POINTER_MASK;
      const size_t batch = std::min(ready, MAX_BATCH);
      uint8_t bytes[MAX_BATCH * SAMPLE_BYTES];
      if (batch && !readRegisters(FIFO_DATA, bytes, batch * SAMPLE_BYTES)) {
        ++errors;
        // A short transfer can consume part of a sample. Re-read from the saved boundary.
        if (!writeRegister(FIFO_READ_POINTER, pointers[2] & FIFO_POINTER_MASK)) {
          ++gaps;
          if (!restartFifo()) break;
          estimator = PulseEstimator{};
          oxygenEstimator.reset();
          setLinkFailure(OpticalLink::NoSamples);
        }
        vTaskDelay(pdMS_TO_TICKS(POLL_MS) + 1);
        continue;
      }
      for (size_t i = 0; i < batch; ++i) {
        const uint8_t* frame = bytes + i * SAMPLE_BYTES;
        red = decodeChannel(frame);
        ir = decodeChannel(frame + 3);
        const bool beat = checkForBeat(PulseEstimator::beatDetectorInput(ir));
        const auto pulse = estimator.addSample(ir, beat);
        oxygenEstimator.addSample(ir, red, pulse.status != PulseStatus::PlaceFinger);
        ++samples;
      }
      if (batch) {
        if (lastFailure != OpticalLink::Streaming) {
          Serial.printf("Pulse: MAX30102 streaming at 0x57, I2C=%lu Hz\n", (unsigned long)busSpeed);
        }
        lastFailure = OpticalLink::Streaming;
        lastSample = millis();
        setReading(estimator.reading(), oxygenEstimator.reading(), OpticalLink::Streaming);
      }
      const PulseReading pulse = estimator.reading();
      const OxygenReading oxygen = oxygenEstimator.reading();
      if (pulse.status != lastPulse || oxygen.status != lastOxygen || millis() - lastReport >= DIAGNOSTIC_MS) {
        Serial.printf("Pulse: %s BPM=%d | SpO2: %s estimate=%d | IR=%lu red=%lu | samples=%u I2C errors=%u gaps=%u\n",
                      statusName(pulse.status), pulse.bpm, statusName(oxygen.status), oxygen.percent,
                      (unsigned long)ir, (unsigned long)red, samples, errors, gaps);
        samples = errors = gaps = 0;
        lastReport = millis();
        lastPulse = pulse.status;
        lastOxygen = oxygen.status;
      }
      vTaskDelay(pdMS_TO_TICKS(POLL_MS) + 1);
    }
    setLinkFailure(OpticalLink::NoSamples);
    if (lastFailure != OpticalLink::NoSamples) {
      Serial.printf("Pulse: no fresh samples; retrying I2C | errors=%u gaps=%u\n", errors, gaps);
    }
    lastFailure = OpticalLink::NoSamples;
    releaseBus(pins);
    busSpeed = busSpeed == STANDARD_I2C_HZ ? FALLBACK_I2C_HZ : STANDARD_I2C_HZ;
    vTaskDelay(pdMS_TO_TICKS(SENSOR_RETRY_MS));
  }
}
}  // namespace

void startPulseSensor(int sda, int scl) {
  pulsePins = {sda, scl};
  // Keep I2C acquisition off the Wi-Fi core and ahead of display updates.
  if (xTaskCreatePinnedToCore(pulseTask, "pulse-ppg", 6144, &pulsePins, 2, nullptr, 1) != pdPASS) {
    setLinkFailure(OpticalLink::NoSamples);
    Serial.println("Pulse: sampler task could not start");
  }
}

OpticalReading readPulseSensor() {
  const uint32_t packed = opticalResult.load(std::memory_order_relaxed);
  return {{PulseStatus((packed >> 16) & 3), int(packed & BYTE_MASK)},
          {PulseStatus((packed >> 18) & 3), int((packed >> 8) & BYTE_MASK)},
          OpticalLink(packed >> 20)};
}
