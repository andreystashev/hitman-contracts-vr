@echo off
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0tools-read\contracts-on12-renderer.ps1" -Action Restore
if errorlevel 1 pause
