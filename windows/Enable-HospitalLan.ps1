param([int]$InterfaceIndex=0, [switch]$TrustCurrentNetwork, [ValidateSet('Wsl','Native')][string]$Backend='Wsl')
. "$PSScriptRoot/Common.ps1"
$principal = [Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()
if (!$principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    throw 'Run this script in an elevated PowerShell window to configure the Windows firewall rule.'
}
$network = Get-HospitalNetwork $InterfaceIndex
if (!$network) { throw 'No active IPv4 network with a default gateway.' }
if ($network.Category -ne 'Private') {
    if (!$TrustCurrentNetwork -or $network.Category -ne 'Public') { throw 'Select a trusted Private network first.' }
    Set-NetConnectionProfile -InterfaceIndex $network.Index -NetworkCategory Private
}
$broker = if ($Backend -eq 'Wsl') { (Get-Command node.exe).Source } else { Get-HospitalMosquitto }
$existing = Get-NetFirewallRule -Name $FirewallName -ErrorAction SilentlyContinue
if ($existing) { $existing | Remove-NetFirewallRule }
New-NetFirewallRule -Name $FirewallName -DisplayName 'Smart Hospital Room MQTT (Private LAN)' `
    -Direction Inbound -Action Allow -Protocol TCP -LocalPort $MqttPort -Profile Private `
    -RemoteAddress LocalSubnet -Program $broker | Out-Null
Write-Host "PASS: Private MQTT firewall rule for $($network.Address):$MqttPort"
