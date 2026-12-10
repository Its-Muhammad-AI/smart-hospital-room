param(
    [Parameter(Mandatory)][string]$PlaywrightModule,
    [string]$BrowserExecutable=(Join-Path $env:ProgramFiles 'Google/Chrome/Application/chrome.exe')
)
. "$PSScriptRoot/../windows/Common.ps1"
$test = Join-Path $Runtime ('test-runs/' + (Get-Date -Format 'yyyyMMdd-HHmmss-fff'))
$node = (Get-Command node.exe).Source
$redRoot = Join-Path $env:APPDATA 'npm/node_modules/node-red'
$linux = Get-HospitalWslMosquitto
$linuxTest = Convert-HospitalWslPath $test
$linuxIp = Get-HospitalWslAddress
$port = 21886
if (Get-NetTCPConnection -State Listen -LocalPort 21880,21884 -ErrorAction SilentlyContinue) { throw 'The isolated Windows test ports are in use.' }
if (Test-HospitalTcp $linuxIp $port) { throw 'The isolated Ubuntu test port is in use.' }
if (!(Test-Path -LiteralPath $PlaywrightModule) -or !(Test-Path -LiteralPath $BrowserExecutable)) { throw 'Set PlaywrightModule and BrowserExecutable to existing paths.' }
New-Item -Path $test -ItemType Directory -Force | Out-Null
$publisher = [guid]::NewGuid().ToString('N')
$subscriber = [guid]::NewGuid().ToString('N')
$relayProcess = $redProcess = $wslBroker = $null
$oldHistoryFile = $env:SMART_HOSPITAL_HISTORY_FILE
function Start-IsolatedNodeRed([string]$Suffix) {
    Start-Process -FilePath $node -ArgumentList $argsRed -WindowStyle Hidden -PassThru `
        -WorkingDirectory $test -RedirectStandardOutput "$test/node-red$Suffix.log" -RedirectStandardError "$test/node-red$Suffix-error.log"
}
try {
    Copy-Item -LiteralPath "$Project/mqtt/room.acl" -Destination "$test/room.acl"
    $config = (Get-Content "$Project/mqtt/mosquitto.conf" -Raw).Replace('listener 1884 127.0.0.1',"listener $port $linuxIp")
    Write-HospitalUtf8 "$test/mosquitto.conf" ($config+"`npid_file test-mosquitto.pid`n")
    Write-HospitalUtf8 "$test/users.pw" "room01:$publisher`ndashboard:$subscriber`n"
    & wsl.exe -d $WslDistro --exec env "LD_LIBRARY_PATH=$linux/usr/lib/x86_64-linux-gnu" "$linux/usr/bin/mosquitto_passwd" -U "$linuxTest/users.pw"
    if ($LASTEXITCODE) { throw 'Test password hashing failed.' }
    $argsWsl = "-d $WslDistro --cd `"$linuxTest`" --exec env LD_LIBRARY_PATH=$linux/usr/lib/x86_64-linux-gnu $linux/usr/sbin/mosquitto -c mosquitto.conf"
    $wslBroker = Start-Process -FilePath wsl.exe -ArgumentList $argsWsl -WindowStyle Hidden -PassThru `
        -RedirectStandardOutput "$test/mqtt.log" -RedirectStandardError "$test/mqtt-error.log"
    for ($i=0; $i -lt 12 -and !(Test-HospitalTcp $linuxIp $port); $i++) { Start-Sleep -Milliseconds 200 }
    if (!(Test-HospitalTcp $linuxIp $port)) { throw 'Ubuntu test broker is not listening.' }
    $relay = Join-Path $Project 'windows/mqtt-relay.cjs'
    $relayProcess = Start-Process -FilePath $node -ArgumentList "`"$relay`" $linuxIp $port 21884 127.0.0.1" `
        -WindowStyle Hidden -PassThru -RedirectStandardOutput "$test/relay.log" -RedirectStandardError "$test/relay-error.log"
    Write-HospitalUtf8 "$test/settings.js" "module.exports = {uiPort:21880,uiHost:'127.0.0.1',flowFile:'flows.json',functionExternalModules:true,editorTheme:{projects:{enabled:false}}};"
    Write-HospitalUtf8 "$test/flows.json" '[]'
    $argsRed = '"' + (Join-Path $redRoot 'red.js') + '" --userDir "' + $test + '" --settings "' + $test + '/settings.js"'
    $env:SMART_HOSPITAL_HISTORY_FILE=Join-Path $test 'room-history.sqlite'
    & $node -e 'const d=new(require("node:sqlite").DatabaseSync)(process.argv[1]);d.exec("CREATE TABLE room_events (id INTEGER PRIMARY KEY AUTOINCREMENT, timestamp INTEGER NOT NULL, label TEXT NOT NULL, tone TEXT NOT NULL)");d.prepare("INSERT INTO room_events(timestamp,label,tone) VALUES (?,?,?)").run(Date.now(),"Legacy event fixture","");d.close()' $env:SMART_HOSPITAL_HISTORY_FILE
    if ($LASTEXITCODE) { throw 'Could not seed the isolated prior-format history.' }
    $redProcess = Start-IsolatedNodeRed ''
    $url = 'http://127.0.0.1:21880/flows'
    $headers = @{'Node-RED-API-Version'='v2'}
    $live = $null
    for ($attempt=0; $attempt -lt 20 -and !$live; $attempt++) {
        try { $live = Invoke-RestMethod $url -Headers $headers -TimeoutSec 1 } catch { Start-Sleep -Milliseconds 200 }
    }
    if (!$live) { throw 'Test Node-RED did not start.' }
    $flow = Get-Content "$Project/node-red/hospital-local.flow.json" -Raw | ConvertFrom-Json
    $configNode = $flow | Where-Object id -eq n3broker
    $configNode.port = '21884'
    $configNode | Add-Member -NotePropertyName credentials -NotePropertyValue @{user='dashboard';password=$subscriber}
    Invoke-RestMethod $url -Method Post -Headers $headers -ContentType 'application/json; charset=utf-8' `
        -Body (@{rev=$live.rev;flows=$flow} | ConvertTo-Json -Depth 60 -Compress) -TimeoutSec 5 | Out-Null
    $legacy = (Invoke-RestMethod 'http://127.0.0.1:21880/hospital/history' -TimeoutSec 5).records
    if ($legacy.Count -ne 1 -or $legacy[0].label -ne 'Legacy event fixture') { throw 'Migration changed the existing record.' }
    $env:SMART_HOSPITAL_NODE_RED_PACKAGE = Join-Path $redRoot 'package.json'
    $env:SMART_HOSPITAL_PLAYWRIGHT = (Resolve-Path -LiteralPath $PlaywrightModule).Path
    $env:SMART_HOSPITAL_CHROME = (Resolve-Path -LiteralPath $BrowserExecutable).Path
    $env:SMART_HOSPITAL_TEST_PUBLISHER = $publisher
    $env:SMART_HOSPITAL_TEST_SUBSCRIBER = $subscriber
    $env:SMART_HOSPITAL_SCREENSHOT = Join-Path $test 'browser.png'
    & $node "$PSScriptRoot/browser-integration.cjs" | Tee-Object -FilePath "$test/result.json"
    if ($LASTEXITCODE) { throw 'Browser integration test failed.' }
    $historyUrl='http://127.0.0.1:21880/hospital/history'
    $before=@((Invoke-RestMethod $historyUrl -TimeoutSec 5).records)
    if (!$before.Count) { throw 'Expected an event saved after the clear.' }
    $monitorUrl='http://127.0.0.1:21880/hospital/monitor'
    $resolvedBefore=@((Invoke-RestMethod $monitorUrl -TimeoutSec 5).history)
    $samplesBefore=@((Invoke-RestMethod "$monitorUrl/samples?metric=surface_temp" -TimeoutSec 5).points)
    if (!$resolvedBefore.Count -or !$samplesBefore.Count) { throw 'Expected persisted alerts and surface samples.' }
    Stop-Process -Id $redProcess.Id
    if (!$redProcess.WaitForExit(5000)) { throw 'Isolated Node-RED did not stop.' }
    $redProcess=Start-IsolatedNodeRed '-restart'
    $reopened=$null
    for ($attempt=0; $attempt -lt 20 -and !$reopened; $attempt++) {
        try { $reopened=Invoke-RestMethod $historyUrl -TimeoutSec 1 } catch { Start-Sleep -Milliseconds 200 }
    }
    if (!$reopened -or (ConvertTo-Json -Compress -InputObject $before) -cne (ConvertTo-Json -Compress -InputObject @($reopened.records))) {
        throw 'Saved events did not survive the isolated Node-RED restart.'
    }
    $resolvedAfter=@((Invoke-RestMethod $monitorUrl -TimeoutSec 5).history)
    $samplesAfter=@((Invoke-RestMethod "$monitorUrl/samples?metric=surface_temp" -TimeoutSec 5).points)
    if ((ConvertTo-Json -Compress -InputObject $resolvedBefore) -cne (ConvertTo-Json -Compress -InputObject $resolvedAfter) -or
        (ConvertTo-Json -Compress -InputObject $samplesBefore) -cne (ConvertTo-Json -Compress -InputObject $samplesAfter)) {
        throw 'Alert or chart records did not survive the isolated Node-RED restart.'
    }
    $result=Get-Content -Raw -LiteralPath "$test/result.json" | ConvertFrom-Json
    $result.verified+= 'history persisted across a Node-RED process restart'
    $result.exhibition+= 'prior-format SQLite record preserved by migration and new alert/surface data survive Node-RED restart'
    $result|ConvertTo-Json -Depth 12|Set-Content -LiteralPath "$test/result.json" -Encoding utf8
    Write-Host 'Saved history survived an isolated Node-RED process restart.'
} finally {
    $env:SMART_HOSPITAL_HISTORY_FILE=$oldHistoryFile
    Remove-Item Env:SMART_HOSPITAL_TEST_PUBLISHER,Env:SMART_HOSPITAL_TEST_SUBSCRIBER -ErrorAction SilentlyContinue
    if ($redProcess -and !$redProcess.HasExited) { Stop-Process -Id $redProcess.Id }
    if ($relayProcess -and !$relayProcess.HasExited) { Stop-Process -Id $relayProcess.Id }
    if ($wslBroker -and !$wslBroker.HasExited -and (Test-Path "$test/test-mosquitto.pid")) {
        $linuxPid = (Get-Content -LiteralPath "$test/test-mosquitto.pid" -Raw).Trim()
        if ($linuxPid -match '^\d+$') { & wsl.exe -d $WslDistro --exec kill -TERM $linuxPid }
    }
    Write-Host "Test directory $test"
}
