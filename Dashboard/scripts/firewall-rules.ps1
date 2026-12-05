# Run as Administrator on the demo laptop to allow Root ESP32 access to MQTT (1883) and Phone access to Node-RED (1880)
New-NetFirewallRule -DisplayName "SafeMesh-20 MQTT 1883" -Direction Inbound -Protocol TCP -LocalPort 1883 -Action Allow -Profile Any
New-NetFirewallRule -DisplayName "SafeMesh-20 Node-RED 1880" -Direction Inbound -Protocol TCP -LocalPort 1880 -Action Allow -Profile Any
Write-Host "Firewall rules created for ports 1883 and 1880."
