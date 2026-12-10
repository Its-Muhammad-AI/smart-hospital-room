$ErrorActionPreference = 'Stop'
$Project = Split-Path -Parent $PSScriptRoot
$Runtime = if ($env:SMART_HOSPITAL_RUNTIME) { $env:SMART_HOSPITAL_RUNTIME } else { Join-Path $env:LOCALAPPDATA 'SmartHospitalRoom' }
$MqttPort = 1884
$FirewallName = 'SmartHospitalRoom-MQTT-1884'
$WslDistro = 'Ubuntu-22.04'
$WslPort = 21885

function Convert-HospitalWslPath([string]$WindowsPath) {
    $normalized = $WindowsPath.Replace('\','/')
    if ($normalized -notmatch '^([A-Za-z]):(/.*)$') { throw 'WSL broker expects a local Windows drive.' }
    return '/mnt/' + $Matches[1].ToLowerInvariant() + $Matches[2]
}

function Get-HospitalWslMosquitto {
    $linuxHome = ((& wsl.exe -d $WslDistro --exec printenv HOME) -join "`n").Trim()
    if ($LASTEXITCODE -ne 0 -or $linuxHome -notmatch '^/[a-zA-Z0-9_/-]+$') { throw 'The Ubuntu WSL distribution is unavailable.' }
    return "$linuxHome/.local/share/smart-hospital/mosquitto/root"
}

function Get-HospitalWslAddress {
    $network = (& wsl.exe -d $WslDistro --exec ip -4 -o addr show dev eth0 scope global) -join ' '
    if ($network -match 'inet (\d+\.\d+\.\d+\.\d+)/') { return $Matches[1] }
    throw 'Ubuntu WSL did not report an IPv4 address for eth0.'
}

function Test-HospitalTcp([string]$Address, [int]$Port) {
    $client = [Net.Sockets.TcpClient]::new()
    try { return $client.ConnectAsync($Address,$Port).Wait(650) -and $client.Connected }
    catch { return $false }
    finally { $client.Dispose() }
}

function Get-HospitalMosquitto {
    $installed = @(
        (Join-Path $Runtime 'mosquitto/mosquitto.exe'),
        (Join-Path $env:ProgramFiles 'mosquitto/mosquitto.exe')
    ) | Where-Object { Test-Path -LiteralPath $_ } | Select-Object -First 1
    if (-not $installed) { throw 'Mosquitto is missing. Install Eclipse Mosquitto for Windows.' }
    return (Resolve-Path -LiteralPath $installed).Path
}

function Get-HospitalNetwork([int]$InterfaceIndex = 0) {
    $nic = Get-NetIPConfiguration | Where-Object {
        $_.IPv4Address -and $_.IPv4DefaultGateway -and (!$InterfaceIndex -or $_.InterfaceIndex -eq $InterfaceIndex)
    } | Sort-Object { $_.NetIPv4Interface.InterfaceMetric } | Select-Object -First 1
    if ($nic) {
        $profile = Get-NetConnectionProfile -InterfaceIndex $nic.InterfaceIndex -ErrorAction SilentlyContinue
        [pscustomobject]@{ Address=$nic.IPv4Address[0].IPAddress; Index=$nic.InterfaceIndex; Category=$profile.NetworkCategory; Name=$profile.Name }
    }
}

function Initialize-HospitalCredentials([ValidateSet('Wsl','Native')][string]$Backend='Wsl') {
    New-Item -Path $Runtime -ItemType Directory -Force | Out-Null
    $hashFile = Join-Path $Runtime 'users.pw'
    $secretPath = Join-Path $Runtime 'secrets.json'
    if ((Test-Path $hashFile) -and (Test-Path $secretPath)) { return }
    if ((Test-Path $hashFile) -or (Test-Path $secretPath)) { throw 'The private broker credential files are incomplete.' }
    $device = [guid]::NewGuid().ToString('N')
    $dashboard = [guid]::NewGuid().ToString('N')
    $pending = Join-Path $Runtime 'users.pending'
    $sealed = Join-Path $Runtime 'secrets.pending'
    try {
        Write-HospitalUtf8 $pending "room01:$device`ndashboard:$dashboard`n"
        if ($Backend -eq 'Wsl') {
            $linux = Get-HospitalWslMosquitto
            $linuxPending = Convert-HospitalWslPath $pending
            & wsl.exe -d $WslDistro --exec env "LD_LIBRARY_PATH=$linux/usr/lib/x86_64-linux-gnu" "$linux/usr/bin/mosquitto_passwd" -U $linuxPending
        } else {
            $passwd = Join-Path (Split-Path (Get-HospitalMosquitto)) 'mosquitto_passwd.exe'
            & $passwd -U $pending
        }
        if ($LASTEXITCODE -ne 0) { throw 'Mosquitto could not generate password hashes.' }
        @{ room01=(ConvertTo-SecureString $device -AsPlainText -Force | ConvertFrom-SecureString)
           dashboard=(ConvertTo-SecureString $dashboard -AsPlainText -Force | ConvertFrom-SecureString) } |
            ConvertTo-Json | Set-Content -LiteralPath $sealed -Encoding ascii
        Move-Item -LiteralPath $pending -Destination $hashFile
        try { Move-Item -LiteralPath $sealed -Destination $secretPath }
        catch { Remove-Item -LiteralPath $hashFile -ErrorAction SilentlyContinue; throw }
    } finally {
        Remove-Item -LiteralPath $pending,$sealed -Force -ErrorAction SilentlyContinue
    }
}

function Get-HospitalPassword([string]$Account) {
    $stored = Get-Content -LiteralPath (Join-Path $Runtime 'secrets.json') -Raw | ConvertFrom-Json
    $captured = $stored.$Account | ConvertTo-SecureString
    return [Net.NetworkCredential]::new($Account,$captured).Password
}

function Write-HospitalUtf8([string]$Path, [string]$Value) {
    [IO.File]::WriteAllText($Path,$Value,[Text.UTF8Encoding]::new($false))
}
