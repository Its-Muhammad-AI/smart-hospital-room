# System reference

The ESP32 reads input signals and controls room devices locally. Separate tasks handle network communication, MAX30102 sampling and the bedside display. The Windows MQTT relay connects the laptop's LAN and loopback listeners to Mosquitto in Ubuntu on WSL 2. Node-RED validates the data and serves a browser dashboard on `/hospital` and a WebSocket at `/ws/hospital`.

## Room behaviour

| Gas state | MQ-2 raw ADC counts | MQ-135 raw ADC counts | Response |
| --- | ---: | ---: | --- |
| Normal | 0–500 | 0–200 | Automatic ventilation is off. |
| Ventilation | 501–850 | 201–350 | Automatic ventilation switches on. |
| Warning | 851–1,650 | 351–700 | Ventilation with a warning state. |
| High alert | >1,650 | >700 | Ventilation with a high-priority display and dashboard alert. |

The higher of the two states wins after the startup window of about 30 seconds. Normal transitions require confirmation for 1.5 seconds. Entry into high alert occurs on the first evaluated high sample. Gas levels are based on raw readings, with thresholds configured for this specific prototype.

The unloaded bed is tared at startup. The load-cell count needs to reach 60,000 to enter the occupied state or fall to 50,000 to return to empty. A 1.2-second confirmation window suppresses brief transitions. A confirmed return to empty from occupied triggers bed exit. Reoccupying the bed clears that condition.

The physical light button toggles the room lights. PIR controls the corridor in **Auto**, with a one-minute dashboard override. The fan supports manual on and automatic control. The device retains gas-driven ventilation priority. Nurse call begins at the physical button and can be cleared from the local dashboard using the active call ID.

## MQTT interface

All topics below are prefixed by `anas_room1/`. The `room01` role publishes telemetry and control acknowledgements. The `dashboard` role reads those topics and publishes control requests. See the [Mosquitto ACL](../mqtt/room.acl). Telemetry is numeric text. Availability uses a retained MQTT Last Will.

| Topic suffix | Value |
| --- | --- |
| `temp`, `humidity` | DHT22 temperature in °C and relative humidity in percent |
| `smoke`, `air`, `gas_level` | MQ-2 and MQ-135 raw readings and combined gas level 0–3 |
| `fan`, `fan_override` | Fan output 0 or 1 and manual mode 0 or 1 |
| `bed_weight`, `bed_exit` | Occupancy 0 or 1 and exit state 0 or 1 |
| `motion`, `corridor_light`, `corridor_override` | PIR, corridor light and timed override states 0 or 1 |
| `room_light` | Room light state 0 or 1 |
| `nurse_call`, `nurse_call_id` | Active state 0 or 1 and the current call ID |
| `heart`, `spo2` | Experimental bpm and SpO₂ percent |
| `heart_status`, `spo2_status` | 0 unavailable, 1 place finger, 2 measuring, 3 valid |
| `optical_link` | 0 starting, 1 no I²C response, 2 unexpected part ID, 3 waiting, 4 streaming |
| `surface_temp`, `surface_status`, `surface_warning` | Surface °C, sensor status and experimental warning request |
| `noise_relative`, `noise_status`, `noise_class`, `noise_sustained` | Relative 0–100% amplitude, status, class 0–2 and sustained noise flag |
| `availability` | 1 online or 0 offline |
| `control/set`, `control/result` | Request and device acknowledgement |

Surface and noise status values are 0 while starting, 1 when valid and 2 when unavailable. An unavailable sensor can continue to report status without emitting a numeric reading. The dashboard clears stale numbers per sensor.

## Controls and history

The browser posts a control request to `/hospital/control`. The server validates the input and device state, then publishes a non-retained MQTT command with a 24-character hexadecimal request ID. The command suffixes encode room light on/off, corridor timed on/auto, fan manual on/auto or nurse call clear. Nurse call clear includes the call ID, so a delayed acknowledgement cannot clear a newer request. The ESP32 publishes the output and acknowledgement and the browser correlates it with the request.

Node-RED stores room state changes, alert lifecycle records and valid minute samples in SQLite. PIR movement is shown live without filling the event history. Acknowledging an alert stops sound repetition while the condition stays active. Resolution records that the condition has cleared. Readings older than the freshness window display as unavailable.

In the Standard sound profile, a high-priority nurse call or bed exit pattern lasts about three seconds and the emergency pattern lasts about four seconds. The dashboard repeats unresolved verified alerts with its configured severity interval. Sound in Brave must be enabled in the dashboard tab. The TFT can still show warnings when the browser is unavailable.
