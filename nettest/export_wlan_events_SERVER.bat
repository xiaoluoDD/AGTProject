@echo off
rem Run on the SERVER IPC. Read-only. Output: export_SERVER folder next to this file.
cd /d "%~dp0"
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0export_wlan_events.ps1" -Role SERVER
pause
