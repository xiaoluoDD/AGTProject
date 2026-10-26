@echo off
rem Run on the SERVER IPC. Target = AGT 172.29.229.239. Ctrl+C to stop. Logs in wifimon_logs.
cd /d "%~dp0"
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0wifimon.ps1" -Target 172.29.229.239
pause
