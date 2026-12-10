param([switch]$EnableLan, [int]$InterfaceIndex=0, [ValidateSet('Wsl','Native')][string]$Backend='Wsl')
. "$PSScriptRoot/Common.ps1"
$broker = if ($Backend -eq 'Wsl') { (Get-Command node.exe).Source } else { Get-HospitalMosquitto }
Initialize-HospitalCredentials $Backend
$network = Get-HospitalNetwork $InterfaceIndex
$binding = ''
if ($EnableLan) {
    $rule = Get-NetFirewallRule -Name $FirewallName -ErrorAction SilentlyContinue
    $ruleProgram = $rule | Get-NetFirewallApplicationFilter -ErrorAction SilentlyContinue
    $scope = $rule | Get-NetFirewallAddressFilter -ErrorAction SilentlyContinue
    $port = $rule | Get-NetFirewallPortFilter -ErrorAction SilentlyContinue
    if ($network.Category -eq 'Private' -and $rule -and $rule.Enabled -eq 'True' -and $rule.Profile -eq 'Private' -and
        $rule.Direction -eq 'Inbound' -and $rule.Action -eq 'Allow' -and $ruleProgram.Program -eq $broker -and
        $scope.RemoteAddress -eq 'LocalSubnet' -and $port.Protocol -eq 'TCP' -and $port.LocalPort -eq $MqttPort) {
        $binding = $network.Address
    } else { Write-Warning 'LAN listener unavailable. Windows needs the project firewall rule on a trusted Private network.' }
}
$config = Join-Path $Runtime 'mosquitto.conf'
$statePath = Join-Path $Runtime 'broker.json'
$activeState = if (Test-Path -LiteralPath $statePath) { Get-Content -LiteralPath $statePath -Raw | ConvertFrom-Json }
$listener = @(Get-NetTCPConnection -State Listen -LocalPort $MqttPort -ErrorAction SilentlyContinue)
if ($listener.Count) {
    $pidOnPort = $listener[0].OwningProcess
    $process = Get-Process -Id $pidOnPort -ErrorAction SilentlyContinue
    if (!$activeState -or $activeState.pid -ne $pidOnPort -or $process.Path -ne $broker -or
        $process.StartTime.ToUniversalTime().Ticks -ne [long]$activeState.startTicks) {
        throw "Port $MqttPort is owned by another process. The script left it running."
    }
    if ([string]$activeState.lan -ne $binding -or $activeState.backend -ne $Backend) {
        Stop-Process -Id $pidOnPort
        if (!$process.WaitForExit(5000)) { throw 'Previous project broker did not stop.' }
        $listener = @()
    }
}
if ($Backend -eq 'Wsl') {
    $wslAddress = Get-HospitalWslAddress
    if ($listener.Count -and $wslAddress -ne $activeState.wslAddress) {
        Stop-Process -Id $process.Id
        if (!$process.WaitForExit(5000)) { throw 'Previous project MQTT relay did not stop.' }
        $listener = @()
    }
    if (!(Test-HospitalTcp $wslAddress $WslPort)) {
        $linux = Get-HospitalWslMosquitto
        $relativeConfig = 'mosquitto-wsl.conf'
        $linuxDir = Convert-HospitalWslPath $Runtime
        $settings = (Get-Content -LiteralPath (Join-Path $Project 'mqtt/mosquitto.conf') -Raw).Replace('listener 1884 127.0.0.1',"listener $WslPort $wslAddress") + "`npid_file mosquitto-wsl.pid`n"
        Write-HospitalUtf8 (Join-Path $Runtime $relativeConfig) $settings
        Copy-Item -LiteralPath (Join-Path $Project 'mqtt/room.acl') -Destination (Join-Path $Runtime 'room.acl') -Force
        $argsWsl = "-d $WslDistro --cd `"$linuxDir`" --exec env LD_LIBRARY_PATH=$linux/usr/lib/x86_64-linux-gnu $linux/usr/sbin/mosquitto -c $relativeConfig"
        $mosquittoWsl = Start-Process -FilePath wsl.exe -ArgumentList $argsWsl -WindowStyle Hidden -PassThru `
            -RedirectStandardOutput (Join-Path $Runtime 'mosquitto-wsl.log') -RedirectStandardError (Join-Path $Runtime 'mosquitto-wsl-error.log')
        for ($i=0; $i -lt 18; $i++) {
            if ($mosquittoWsl.HasExited) { throw 'Ubuntu Mosquitto stopped at startup. See mosquitto-wsl-error.log.' }
            if (Test-HospitalTcp $wslAddress $WslPort) { break }
            Start-Sleep -Milliseconds 250
        }
    }
    if (!(Test-HospitalTcp $wslAddress $WslPort)) { throw 'Windows could not reach the Ubuntu Mosquitto listener.' }
}
if (!$listener.Count) {
    if ($Backend -eq 'Wsl') {
        $relay = Join-Path $PSScriptRoot 'mqtt-relay.cjs'
        $argsBroker = "`"$relay`" $wslAddress $WslPort $MqttPort 127.0.0.1 $binding"
    } else {
        $settings = Get-Content -LiteralPath (Join-Path $Project 'mqtt/mosquitto.conf') -Raw
        if ($binding) { $settings += "`nlistener $MqttPort $binding`n" }
        Write-HospitalUtf8 $config $settings
        Copy-Item -LiteralPath (Join-Path $Project 'mqtt/room.acl') -Destination (Join-Path $Runtime 'room.acl') -Force
        $argsBroker = '-c mosquitto.conf'
    }
    $process = Start-Process -FilePath $broker -WorkingDirectory $Runtime -ArgumentList $argsBroker `
        -RedirectStandardOutput (Join-Path $Runtime 'broker.log') -RedirectStandardError (Join-Path $Runtime 'broker-error.log') -WindowStyle Hidden -PassThru
    @{ pid=$process.Id; lan=$binding; backend=$Backend; wslAddress=$wslAddress; startTicks=$process.StartTime.ToUniversalTime().Ticks.ToString() } |
        ConvertTo-Json | Set-Content -LiteralPath $statePath -Encoding ascii
    for ($i=0; $i -lt 14; $i++) {
        if ($process.HasExited) { throw 'The MQTT listener stopped at startup. See the private runtime broker logs.' }
        $listener = @(Get-NetTCPConnection -State Listen -LocalPort $MqttPort -ErrorAction SilentlyContinue | Where-Object OwningProcess -eq $process.Id)
        if (($listener.LocalAddress -contains '127.0.0.1') -and (!$binding -or $listener.LocalAddress -contains $binding)) { break }
        Start-Sleep -Milliseconds 250
    }
}
if ($listener.LocalAddress -notcontains '127.0.0.1') { throw 'Mosquitto loopback listener failed.' }
if ($binding -and $listener.LocalAddress -notcontains $binding) { throw 'Mosquitto LAN listener failed.' }
Write-Host "PASS: Mosquitto loopback on 127.0.0.1:$MqttPort"
if ($binding) { Write-Host "PASS: Mosquitto LAN on ${binding}:$MqttPort" }

$url = 'http://127.0.0.1:1880/hospital'
if (!(Get-NetTCPConnection -State Listen -LocalPort 1880 -ErrorAction SilentlyContinue)) {
    $nodeRed = Join-Path $env:APPDATA 'npm/node_modules/node-red/red.js'
    if (!(Test-Path -LiteralPath $nodeRed)) { throw 'Node-RED was not found in the Windows user npm installation.' }
    Start-Process -FilePath (Get-Command node.exe).Source -ArgumentList ('"'+$nodeRed+'"') `
        -RedirectStandardOutput (Join-Path $Runtime 'node-red.log') -RedirectStandardError (Join-Path $Runtime 'node-red-error.log') -WindowStyle Hidden
}
$ready = $false
for ($i=0; $i -lt 12 -and !$ready; $i++) {
    try {
        $response = Invoke-WebRequest -Uri $url -UseBasicParsing -TimeoutSec 2
        $ready = $response.StatusCode -eq 200 -and $response.Content.Contains('Smart Hospital')
    } catch { Start-Sleep -Milliseconds 300 }
}
if (!$ready) { throw 'Node-RED did not serve the hospital dashboard on port 1880.' }
Write-Host "PASS: Dashboard $url"
& (Get-Command node.exe).Source (Join-Path $PSScriptRoot 'Check-Dashboard.cjs')
if ($LASTEXITCODE -eq 0) { Write-Host 'PASS: Live readings from the dashboard WebSocket' }
else { Write-Warning 'Dashboard is ready and awaits fresh ESP32 telemetry.' }

if ($network) {
    Write-Host "Active LAN IPv4: $($network.Address) ($($network.Category))"
    $target = Join-Path $Runtime 'firmware-target.txt'
    if (Test-Path -LiteralPath $target) {
        if ((Get-Content -LiteralPath $target -Raw).Trim() -ne $network.Address) {
            Write-Warning 'The last prepared firmware targets a different IPv4 address. Prepare a new build or restore the previously used laptop IPv4.'
        }
    } else { Write-Warning 'No local firmware target has been prepared on this computer.' }
}
