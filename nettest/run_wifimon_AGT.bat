@echo off
rem Run on the AGT IPC. Target = server 172.29.229.241. Ctrl+C to stop. Logs in wifimon_logs.
cd /d "%~dp0"
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0wifimon.ps1" -Target 172.29.229.241
pause
