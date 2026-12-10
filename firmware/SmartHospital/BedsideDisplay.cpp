#include <Arduino.h>
#include <Adafruit_ST7789.h>
#include <SPI.h>
#include <freertos/queue.h>
#include "BedsideDisplay.h"
#include "RoomPins.h"

namespace {
constexpr int panelWidth = 240;
constexpr int rowHeight = 30;
constexpr uint16_t ink = 0xffff;
constexpr uint16_t muted = 0x9d56;
constexpr uint16_t blue = 0x367f;
constexpr uint16_t amber = 0xff23;
constexpr uint16_t red = 0xfb0c;
constexpr uint16_t green = 0x47ec;
constexpr uint16_t background = 0x08a3;
constexpr uint16_t panel = 0x19a8;
constexpr uint16_t bedGreen = 0x1207;
constexpr uint16_t dangerBackground = 0x3003;
constexpr uint16_t dangerHeader = 0xb905;
constexpr uint16_t warningBackground = 0x29a3;

enum class RowStyle : uint8_t { Left, Split, Center, StatusDot, SymbolTop, SymbolBottom, Band };

struct View {
  RoomReading room;
  bool bedExitLatched;
};

struct Row {
  char first[26]{};
  char second[16]{};
  uint16_t left = ink;
  uint16_t right = ink;
  uint16_t fill = background;
  uint8_t size = 1;
  RowStyle style = RowStyle::Left;
};

QueueHandle_t displayMailbox = nullptr;
Adafruit_ST7789 tft(&SPI, TFT_CS_PIN, TFT_DC_PIN, TFT_RESET_PIN);

void line(Row& row, const char* text, uint16_t color = ink, uint8_t size = 1,
          RowStyle style = RowStyle::Left, uint16_t fill = background) {
  snprintf(row.first, sizeof(row.first), "%s", text);
  row.left = color;
  row.size = size;
  row.style = style;
  row.fill = fill;
}

void pair(Row& row, const char* left, const char* right, uint16_t a, uint16_t b, uint8_t size) {
  line(row, left, a, size, RowStyle::Split);
  snprintf(row.second, sizeof(row.second), "%s", right);
  row.right = b;
}

void number(char* out, size_t length, int value, const char* suffix = "") {
  if (value >= 0) snprintf(out, length, "%d%s", value, suffix);
  else snprintf(out, length, "--");
}

bool surfaceReady(const View& v) {
  return v.room.extension.surfaceStatus == RoomSensorStatus::Ready;
}

bool opticalFault(const View& v) {
  return v.room.vitals.link != OpticalLink::Starting &&
         v.room.vitals.link != OpticalLink::Streaming;
}

bool patientFault(const View& v) {
  return v.room.bed == 1 &&
    (opticalFault(v) || v.room.extension.surfaceStatus == RoomSensorStatus::Unavailable);
}

int priority(const View& v) {
  if (v.room.gasLevel == 3) return 3;
  if (v.bedExitLatched || v.room.nurse) return 2;
  if (v.room.gasLevel == 2 || v.room.extension.surfaceWarning || patientFault(v)) return 1;
  return 0;
}

void alertRows(const View& v, int level, Row (&rows)[8]) {
  const auto& r = v.room;
  const uint16_t base = level == 3 ? dangerBackground : warningBackground;
  const uint16_t accent = level == 3 ? red : amber;
  for (Row& row : rows) row.fill = base;
  line(rows[0], level == 3 ? "EMERGENCY" : level == 2 ? "PATIENT ALERT" : "WARNING",
       ink, 2, RowStyle::Center, level == 3 ? dangerHeader : panel);
  line(rows[1], "", accent, 2, RowStyle::SymbolTop, base);
  line(rows[2], "", accent, 2, RowStyle::SymbolBottom, base);
  const char* message = r.gasLevel == 3 ? "GAS ALERT" : v.bedExitLatched ? "BED EXIT" :
                        r.nurse ? "NURSE CALL" : r.gasLevel == 2 ? "GAS WARNING" :
                        r.extension.surfaceWarning ? "SURFACE TEMP" : "PATIENT SENSOR";
  line(rows[3], message, ink, strlen(message) > 13 ? 2 : 3, RowStyle::Center, base);
  const char* detail = r.gasLevel == 3 || (level == 1 && r.gasLevel == 2) ? "VENTILATION ACTIVE" :
      v.bedExitLatched && r.bed < 0 ? "BED STATUS UNVERIFIED" :
      v.bedExitLatched ? "CHECK PATIENT BED" : r.nurse ? "ASSISTANCE REQUESTED" : "CHECK SENSOR";
  line(rows[4], detail, accent, 1, RowStyle::Center, base);
  if (r.gasLevel == 3 && v.bedExitLatched) line(rows[5], "BED EXIT ALSO ACTIVE", accent, 1, RowStyle::Center, base);
  if ((r.gasLevel >= 2 || v.bedExitLatched) && r.nurse) line(rows[6], "NURSE CALL ACTIVE", accent, 1, RowStyle::Center, base);
  line(rows[7], "WARNING CONDITION ACTIVE", ink, 1, RowStyle::Band, level == 3 ? dangerHeader : panel);
}

const char* opticalState(PulseStatus status, const char* unit) {
  switch (status) {
    case PulseStatus::Live: return unit;
    case PulseStatus::PlaceFinger: return "PLACE FINGER";
    case PulseStatus::Measuring: return "MEASURING";
    default: return "UNAVAILABLE";
  }
}

void renderRows(const View& v, Row (&rows)[8]) {
  const RoomReading& r = v.room;
  const ExtensionReading& ex = r.extension;
  const int alert = priority(v);
  if (alert) {
    alertRows(v, alert, rows);
    return;
  }
  const bool pulseReady = r.vitals.pulse.status == PulseStatus::Live;
  const bool oxygenReady = r.vitals.oxygen.status == PulseStatus::Live;
  const bool noiseReady = ex.noiseStatus == RoomSensorStatus::Ready;
  char heart[10], oxygen[10], surface[12], noise[10];
  number(heart, sizeof(heart), pulseReady ? r.vitals.pulse.bpm : -1);
  number(oxygen, sizeof(oxygen), oxygenReady ? r.vitals.oxygen.percent : -1);
  if (surfaceReady(v)) snprintf(surface, sizeof(surface), "%.1f C", ex.surfaceC);
  else snprintf(surface, sizeof(surface), "--");
  number(noise, sizeof(noise), noiseReady ? ex.relativeNoise : -1, "%");
  line(rows[0], "PATIENT MONITOR", ink, 2, RowStyle::StatusDot, panel);
  rows[0].right = r.vitals.link == OpticalLink::Streaming ? green : muted;
  pair(rows[1], "HEART RATE", "SpO2", green, blue, 1);
  pair(rows[2], heart, oxygen, pulseReady ? green : muted, oxygenReady ? blue : muted, 3);
  pair(rows[3], opticalState(r.vitals.pulse.status,"BPM"), opticalState(r.vitals.oxygen.status,"%"),
      muted, muted, 1);
  pair(rows[4], "SURFACE TEMP.", "RELATIVE NOISE", amber, blue, 1);
  pair(rows[5], surface, noise, surfaceReady(v) ? amber : muted, noiseReady ? blue : muted, 2);
  line(rows[6], r.bed < 0 ? "BED STATUS UNKNOWN" : r.bed ? "BED OCCUPIED" : "BED EMPTY",
       r.bed == 1 ? green : muted, 1, RowStyle::Band, r.bed == 1 ? bedGreen : panel);
  line(rows[7], ex.sustainedNoise ? "SUSTAINED NOISE" : "ROOM 01  |  BEDSIDE",
       ex.sustainedNoise ? amber : muted, 1, RowStyle::Center);
}

bool same(const Row& a, const Row& b) {
  return a.style == b.style && a.fill == b.fill && a.size == b.size &&
    a.left == b.left && a.right == b.right &&
    strcmp(a.first,b.first) == 0 && strcmp(a.second,b.second) == 0;
}

void drawRow(GFXcanvas16& canvas, const Row& row, int index) {
  canvas.fillScreen(row.style == RowStyle::Band ? background : row.fill);
  if (row.style == RowStyle::Band) canvas.fillRoundRect(12,3,216,24,4,row.fill);
  if (row.style == RowStyle::SymbolTop || row.style == RowStyle::SymbolBottom) {
    const int offset = row.style == RowStyle::SymbolTop ? 0 : 30;
    canvas.drawTriangle(120,2-offset, 89,56-offset, 151,56-offset, row.left);
    canvas.drawTriangle(120,5-offset, 93,54-offset, 147,54-offset, row.left);
    canvas.fillRoundRect(118,19-offset,5,21,2,row.left);
    canvas.fillCircle(120,47-offset,2,row.left);
    return;
  }
  const bool centered = row.style == RowStyle::Center || row.style == RowStyle::Band;
  const int y = (rowHeight - int(row.size)*8) / 2;
  canvas.setTextSize(row.size);
  canvas.setCursor(centered ? (panelWidth - int(strlen(row.first))*6*row.size)/2 : 12,y);
  canvas.setTextColor(row.left);
  canvas.print(row.first);
  if (row.style == RowStyle::Split) {
    canvas.setCursor(130,y);
    canvas.setTextColor(row.right);
    canvas.print(row.second);
    if (index == 3) canvas.drawFastHLine(12,rowHeight-1,216,panel);
  }
  if (row.style == RowStyle::StatusDot) canvas.fillCircle(223,15,4,row.right);
}

void displayTask(void*) {
  SPI.begin(TFT_SCK_PIN, -1, TFT_MOSI_PIN, TFT_CS_PIN);
  tft.init(240, 240, SPI_MODE0);
  tft.setSPISpeed(1000000);
  tft.setRotation(2);  // The bedside panel is mounted upside down.
  tft.setTextWrap(false);
  GFXcanvas16 buffer(panelWidth, rowHeight);
  if (!buffer.getBuffer()) {
    Serial.println("TFT row buffer allocation failed");
    vTaskDelete(nullptr);
    return;
  }
  buffer.setTextWrap(false);
  Row current[8]{};
  bool drawn[8]{};
  View v{};
  for (;;) {
    if (xQueuePeek(displayMailbox, &v, 0) == pdTRUE) {
      Row wanted[8]{};
      renderRows(v, wanted);
      // Each pass draws at most one row, beginning with the high-priority header.
      for (unsigned i = 0; i < 8; ++i) {
        if (drawn[i] && same(wanted[i],current[i])) continue;
        drawRow(buffer,wanted[i],i);
        tft.drawRGBBitmap(0, i * rowHeight, buffer.getBuffer(), panelWidth, rowHeight);
        current[i] = wanted[i];
        drawn[i] = true;
        break;
      }
    }
    vTaskDelay(pdMS_TO_TICKS(12) + 1);
  }
}
}

void startBedsideDisplay() {
  displayMailbox = xQueueCreate(1, sizeof(View));
  if (displayMailbox && xTaskCreatePinnedToCore(displayTask, "bedside-tft", 4096,
      nullptr, 1, nullptr, 1) != pdPASS) {
    vQueueDelete(displayMailbox);
    displayMailbox = nullptr;
  }
  if (!displayMailbox) Serial.println("Bedside TFT task could not start");
}

void stageBedsideDisplay(const RoomReading& reading, bool bedExitLatched) {
  if (!displayMailbox) return;
  static unsigned long lastStage = 0;
  const unsigned long now = millis();
  if (now - lastStage < 45) return;
  lastStage = now;
  const View v{reading, bedExitLatched};
  xQueueOverwrite(displayMailbox, &v);
}
