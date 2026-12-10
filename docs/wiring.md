# Wiring and pin map

The [firmware pin map](../firmware/SmartHospital/RoomPins.h) checks at build time that GPIO assignments do not overlap. Read the GPIO labels on the ESP32 board and the signal labels on each module.

| Component | Module signal | ESP32 GPIO | Notes |
| --- | --- | ---: | --- |
| MQ-2 | AO | 34 | ADC1. Verify the module output level and use suitable level scaling when needed. |
| MQ-135 | AO | 35 | ADC1. Verify the module output level and use suitable level scaling when needed. |
| DHT22 | DATA | 19 | Check the pull-up if using a bare sensor. |
| Sound module | AO | 36 | ADC1, used for relative amplitude. The demonstrated sound module used 3.3 V. |
| HX711 | DT, SCK | 32, 33 | Tare the unloaded bed at startup. |
| PIR | OUT | 27 | Triggers automatic corridor lighting. |
| Corridor LED | Output | 18 | Use a current-limiting resistor. |
| Room light button | Input | 5 | Button to GND with internal pull-up. Release during boot. |
| Room lighting | Output | 4 | The prototype uses three LED branches, each with its own 330 Ω resistor. |
| Nurse call button | Input | 25 | Button to GND with internal pull-up. |
| Nurse call green LED | Output | 14 | Use a current-limiting resistor. |
| Fan relay interface | Control input | 13 | Logic HIGH requests ventilation. Use the driver and supply specified by your module. |
| MAX30102 | SDA, SCL | 21, 22 | I²C. Verify the breakout power pin and voltage before connecting. |
| DS18B20 | DATA | 2 | OneWire. The prototype uses two 10 kΩ pull-ups in parallel to 3.3 V, equivalent to 5 kΩ. |
| ST7789 TFT | SCL/SCK, SDA/MOSI | 26, 23 | SPI clock and data. |
| ST7789 TFT | RST, DC, CS | 17, 16, 15 | Display reset, data/command and chip select. |

The prototype powers its ST7789, DS18B20 and sound module at 3.3 V with common ground. The TFT is 240 × 240 with a 180° orientation in the sketch. Connect grounds together and verify every ESP32 input is within the board's permitted voltage. GPIO13 supplies a logic signal to the fan interface.

## Uploading with DS18B20 installed

1. Disconnect all power, including USB, and empty the bed.
2. Disconnect the DS18B20 DATA lead and its external pull-up from GPIO2.
3. Reconnect USB. Choose **ESP32 Dev Module** and the detected port, then upload with Serial Monitor closed.
4. Disconnect power again, reconnect DATA and its pull-up, then power the prototype on with the bed empty. Release the room light button during boot.
5. Check the display, serial output at 115200 baud and dashboard telemetry.

These are the signal connections documented in the prototype. A circuit drawing with exact connector, supply and driver parts can be added when those modules are identified from the hardware.
