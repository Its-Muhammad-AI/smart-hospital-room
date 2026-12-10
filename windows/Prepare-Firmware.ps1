param([string]$BrokerAddress, [switch]$UseStoredWiFi, [int]$InterfaceIndex=0)
. "$PSScriptRoot/Common.ps1"
if (!$BrokerAddress) { $BrokerAddress = (Get-HospitalNetwork $InterfaceIndex).Address }
$ip = [Net.IPAddress]::None
if (![Net.IPAddress]::TryParse($BrokerAddress,[ref]$ip) -or $ip.AddressFamily -ne 'InterNetwork' -or [Net.IPAddress]::IsLoopback($ip)) {
    throw 'Use the laptop LAN IPv4 address for the ESP32 broker.'
}
$mqttUser = 'room01'
$mqttPassword = Get-HospitalPassword 'room01'
$port = $MqttPort
$ssid = ''
$wifi = ''
if (!$UseStoredWiFi) {
    $ssid = Read-Host 'ESP32 Wi-Fi network name'
    if (!$ssid) { throw 'Wi-Fi network name cannot be empty.' }
    $wifi = [Net.NetworkCredential]::new('',(Read-Host 'ESP32 Wi-Fi password' -AsSecureString)).Password
}
function To-CppString([string]$Text) {
    return '"' + $Text.Replace('\','\\').Replace('"','\"').Replace("`r",'\r').Replace("`n",'\n') + '"'
}
$privateSketch = Join-Path $Runtime 'firmware/SmartHospital'
New-Item -Path $privateSketch -ItemType Directory -Force | Out-Null
Copy-Item -Path (Join-Path $Project 'firmware/SmartHospital/*') -Destination $privateSketch -Force
$header = @"
#pragma once
#define HOSP_WIFI_SSID $(To-CppString $ssid)
#define HOSP_WIFI_PASSWORD $(To-CppString $wifi)
#define HOSP_USE_STORED_WIFI $([int]$UseStoredWiFi.IsPresent)
#define HOSP_MQTT_HOST $(To-CppString $BrokerAddress)
#define HOSP_MQTT_PORT $port
#define HOSP_MQTT_USER $(To-CppString $mqttUser)
#define HOSP_MQTT_PASSWORD $(To-CppString $mqttPassword)
#define HOSP_PUBLIC_ROLLBACK 0
"@
Write-HospitalUtf8 (Join-Path $privateSketch 'LocalSettings.h') $header
Write-HospitalUtf8 (Join-Path $Runtime 'firmware-target.txt') $BrokerAddress
Write-Host "Prepared private sketch for ${BrokerAddress}:$port"
Write-Output $privateSketch
