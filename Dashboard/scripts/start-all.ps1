param(
    [switch]$UseMosquitto
)

$dashDir = Split-Path -Parent $PSScriptRoot
$envFile = Join-Path $dashDir ".env"

if (Test-Path $envFile) {
    Get-Content $envFile | ForEach-Object {
        if ($_ -match '^\s*([^#][^=]+)=(.*)$') {
            [System.Environment]::SetEnvironmentVariable($matches[1].Trim(), $matches[2].Trim(), "Process")
        }
    }
}

if ($UseMosquitto) {
    $mosqConf = Join-Path $dashDir "mosquitto\mosquitto.conf"
    Start-Process -FilePath "mosquitto" -ArgumentList "-c `"$mosqConf`" -v"
} else {
    $brokerJs = Join-Path $dashDir "broker\broker.js"
    Start-Process -FilePath "node" -ArgumentList "`"$brokerJs`""
}

Write-Host "MQTT broker started on port 1883. Starting Node-RED..."
Write-Host "Import flow from: $dashDir\nodered\flows.json"
Write-Host "Dashboard URL: http://localhost:1880/dashboard"
node-red
