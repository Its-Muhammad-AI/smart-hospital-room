. "$PSScriptRoot/Common.ps1"
$api = 'http://127.0.0.1:1880/flows'
$headers = @{'Node-RED-API-Version'='v2'; 'Node-RED-Deployment-Type'='flows'}
$live = Invoke-RestMethod -Uri $api -Headers $headers -TimeoutSec 5
$replacement = Get-Content -LiteralPath (Join-Path $Project 'node-red/hospital-local.flow.json') -Raw | ConvertFrom-Json
$otherFlows = @($live.flows | Where-Object { $_.z -ne 'n3flow' -and $_.id -notin @('n3flow','n3broker','n3ws') })
$newIds = @($replacement.id)
if ($otherFlows | Where-Object { $_.id -in $newIds -or $_.broker -eq 'n3broker' -or $_.server -eq 'n3ws' }) {
    throw 'Other flows share a project node or broker. Resolve that dependency before replacing the project flow.'
}
if ($otherFlows | Where-Object { $_.url -eq '/hospital' -or $_.path -eq '/ws/hospital' }) { throw 'Another flow uses a hospital endpoint.' }
$backup = Join-Path $Runtime ('flow-backups/' + (Get-Date -Format 'yyyyMMdd-HHmmss-fff'))
New-Item -Path $backup -ItemType Directory -Force | Out-Null
Write-HospitalUtf8 (Join-Path $backup 'live.flow.json') (ConvertTo-Json -InputObject @($live.flows) -Depth 70)
$userDir = Join-Path $env:USERPROFILE '.node-red'
foreach ($file in @('flows_cred.json','.config.runtime.json','settings.js')) {
    $from = Join-Path $userDir $file
    if (Test-Path -LiteralPath $from) { Copy-Item -LiteralPath $from -Destination $backup }
}
$broker = $replacement | Where-Object id -eq 'n3broker'
$credential = @{user='dashboard';password=(Get-HospitalPassword 'dashboard')}
$broker | Add-Member -NotePropertyName credentials -NotePropertyValue $credential
$body = ConvertTo-Json -InputObject @{rev=$live.rev;flows=($otherFlows + @($replacement))} -Depth 70 -Compress
try {
    $deployed = Invoke-RestMethod -Uri $api -Headers $headers -Method Post -ContentType 'application/json; charset=utf-8' -Body $body -TimeoutSec 8
} catch { throw "Node-RED deployment failed. Backup is at $backup." }
Write-Host "Deployed local flow. Revision $($deployed.rev). Backup: $backup"
