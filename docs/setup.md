# Windows setup and quick start

## Prerequisites

- Windows with WSL 2 in NAT mode and a distribution named `Ubuntu-22.04`.
- Node.js 24 and the Windows user npm installation of Node-RED 5.0.10.
- Arduino IDE with **ESP32 by Espressif Systems 3.3.12** and board option **ESP32 Dev Module**.
- Arduino libraries **PubSubClient**, **DHT sensor library**, **Adafruit Unified Sensor**, **HX711 Arduino Library**, **SparkFun MAX3010x Pulse and Proximity Sensor Library**, **OneWire**, **DallasTemperature**, **Adafruit GFX Library**, and **Adafruit ST7735 and ST7789 Library**.
- The ESP32 and Windows laptop on the same trusted local network. Ensure the ESP32 has access to 2.4 GHz Wi-Fi and the access point permits communication between clients.

## First deployment

Run commands from the root of your local clone. Install Node-RED and Mosquitto on a fresh setup with the following commands. On an existing setup, verify the dependencies and check for occupied ports first.

```powershell
npm install -g node-red@5.0.10
$installer = (Resolve-Path .\windows\Install-MosquittoWsl.sh).Path -replace '\\', '/'
$linuxInstaller = wsl.exe -d Ubuntu-22.04 --exec wslpath -u $installer
wsl.exe -d Ubuntu-22.04 --exec bash $linuxInstaller
```

1. Run Node-RED once to generate its user settings, then exit it. In your own Node-RED user settings, set `uiHost: "127.0.0.1"` and ensure `functionExternalModules: true` so the flow can load built-in modules such as `node:sqlite`. Restart Node-RED after changing its settings. The default local launcher expects port 1880.
2. On the trusted demonstration network, run `.\windows\Enable-HospitalLan.ps1 -TrustCurrentNetwork` from an elevated PowerShell window. This configures LAN access for the MQTT relay on that network.
3. Run `windows\Start-Hospital.cmd` as your normal Windows user to generate local MQTT credentials and start the broker and Node-RED. On the first run the dashboard route appears after the next step.
4. Run `.\windows\Set-HospitalFlow.ps1` to install the local flow and provision the dashboard's MQTT login. The script backs up the existing flows before deploying. Use a dedicated local Node-RED instance for the prototype.
5. Run `.\windows\Prepare-Firmware.ps1`. Use the Wi-Fi information for this demonstration network and confirm the laptop's LAN IPv4 against the startup output. The generated sketch is under your Windows user's application-data directory. The script prints the actual path. Keep its `LocalSettings.h` with that private sketch.
6. Follow the [GPIO2 upload procedure](wiring.md#uploading-with-ds18b20-installed), then open the [local dashboard](http://127.0.0.1:1880/hospital). Run `windows\Start-Hospital.cmd` again to check broker connectivity and fresh WebSocket telemetry.

The ESP32 connects to the laptop's LAN address on port 1884. Node-RED uses `127.0.0.1:1884` on the laptop. Keep the dashboard and editor local. The browser connects to `/ws/hospital` for live readings and has no direct broker credentials.

## Repeat use and troubleshooting

- **Daily start.** With the bed empty, power the board, run `windows\Start-Hospital.cmd` and open the dashboard. Wait for **Live** and for the gas readings to finish their startup window.
- **Dashboard without fresh readings.** Check that the ESP32 joined the intended network. Compare the configured MQTT address with the laptop's current Wi-Fi IPv4. Use `Get-NetIPConfiguration` and `Get-NetTCPConnection -State Listen -LocalPort 1884` when diagnosing a network change. If the laptop address changed, reprepare and upload the sketch.
- **TFT works but upload fails.** Close Serial Monitor, confirm the detected USB port and follow the GPIO2 procedure before retrying.
- **Sound disabled.** Open **Nurse Station**, enable alarm sound in that tab and select **Test alarm**. Re-enable sound after a page reload.
- **Settings and backup.** SQLite, generated credentials and the last prepared sketch belong to the running device. The default runtime directory is `%LOCALAPPDATA%\SmartHospitalRoom`. Preserve its private backups on the operating machine.

## تشغيل مختصر بالعربي

اتبع [جدول التوصيلات](wiring.md)، وجهّز Node-RED وMosquitto، ثم شغّل الملف `windows\Start-Hospital.cmd`. في أول تشغيل ثبّت التدفق باستخدام `Set-HospitalFlow.ps1` وجهّز سكيتش اللوحة باستخدام `Prepare-Firmware.ps1`. ارفع الكود والسرير فارغ باتباع إجراء GPIO2. افتح الداشبورد وتأكد من ظهور **Live**. فعّل صوت الإنذار من **Nurse Station** إذا احتجته أثناء العرض.
