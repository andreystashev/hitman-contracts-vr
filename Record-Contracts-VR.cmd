@echo off
setlocal
cd /d "%~dp0"
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0Record-VR.ps1" %*
set "RECORD_RESULT=%errorlevel%"
pause
exit /b %RECORD_RESULT%
