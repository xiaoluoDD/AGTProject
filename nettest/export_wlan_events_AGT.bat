@echo off
rem Run on the AGT IPC. Read-only. Output: export_AGT folder next to this file.
cd /d "%~dp0"
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0export_wlan_events.ps1" -Role AGT
pause
