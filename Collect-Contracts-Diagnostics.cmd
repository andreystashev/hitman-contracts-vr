@echo off
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\collect-contracts-diagnostics.ps1" %*
pause
