# Smart Hospital Room

An ESP32-based university prototype for room monitoring, bedside status and nurse-call alerts. The room keeps sensing and controlling its local outputs when Wi-Fi is unavailable. Node-RED presents the room over a local MQTT connection.

![Smart Hospital Room dashboard](dashboard/preview.png)

*Dashboard screenshot taken with simulated readings.*

## What it does

- **Room Monitoring** shows MQ-2 and MQ-135 sensor states, DHT22 room climate, relative noise, motion, lights and ventilation. The dashboard can control room lighting, override corridor lighting for one minute and request manual ventilation. Gas-driven ventilation has priority.
- **Patient Monitoring** shows bed occupancy, bed exit, surface temperature and experimental heart rate and SpO₂ estimates. The ST7789 bedside display shows patient readings and local warnings.
- **Nurse Station** shows and acknowledges alerts. The dashboard can clear a nurse call after confirmation from the ESP32. Browser audio is enabled per tab.
- **System Monitoring** shows connectivity and sensor health. SQLite stores room events, alerts and sampled trends. Stale or invalid readings are shown as unavailable.

```mermaid
flowchart LR
    Sensors["Room and bedside sensors"] --> ESP["ESP32"]
    ESP --> Local["TFT, lighting and ventilation"]
    ESP <-->|"Telemetry and controls"| MQTT["Local Mosquitto"]
    MQTT <-->|MQTT| NR["Node-RED"]
    NR <--> DB["SQLite"]
    NR <-->|"HTTP and WebSocket"| UI["Browser dashboard"]
```

## The prototype

| Room model | Room from above |
| --- | --- |
| ![Hospital room model with bed, bedside display and sensors](docs/images/room-model.jpg) | ![Top view of the hospital room model](docs/images/room-top-view.jpg) |

| ESP32 and sensors on the breadboard | Wiring panel |
| --- | --- |
| ![ESP32 and sensor modules on the breadboard](docs/images/esp32-breadboard.jpg) | ![Wiring panel of the prototype](docs/images/wiring-panel.jpg) |

## Run and inspect the project

1. Follow the [wiring guide](docs/wiring.md) and verify your module pinouts before connecting power.
2. Follow the [Windows setup and quick start](docs/setup.md) to install dependencies, deploy the local flow and prepare the sketch.
3. Use the [system reference](docs/system.md) for topics, thresholds, alert behaviour and control rules.
4. See [verification and the demo checklist](docs/testing.md) for test procedures, recorded results and pending validation.

## Repository layout

| Directory | Purpose |
| --- | --- |
| [firmware/SmartHospital](firmware/SmartHospital/) | Arduino sketch, sensor processing, networking and bedside display |
| [node-red](node-red/) | Importable local flow and its source components |
| [dashboard](dashboard/) | Dashboard markup, monitoring script and preview |
| [mqtt](mqtt/) | Local Mosquitto configuration template and access-control list |
| [windows](windows/) | Start, deploy, configure the ESP32 and verify live data |
| [tests](tests/) | Isolated software tests and recorded synthetic integration results |
| [docs](docs/) | Wiring, setup, system details and validation |

To regenerate the Node-RED export after editing its dashboard or function sources, run `node node-red/Build-LocalFlow.cjs` from the repository root.

## Prototype scope

This is an educational prototype. The optical readings are estimates, the temperature probe measures the contact surface, and the gas and sound indicators are relative measurements. The project has no clinical or life-safety certification.
