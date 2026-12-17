@echo off
setlocal
cd /d "%~dp0"
if "%~1"=="" (
    call "%~dp0Play-Contracts-VR.cmd"
    exit /b
)
if exist "%~dp0LaunchVR.exe" (
    "%~dp0LaunchVR.exe" %*
    exit /b
)
for %%D in (dist-vr-contracts-local dist-vr-contracts-0.1.0.16-review dist-vr-contracts-0.1.0.16-candidate dist-vr-contracts-steam-r13) do (
    if exist "%~dp0%%D\LaunchVR.exe" (
        "%~dp0%%D\LaunchVR.exe" %*
        exit /b
    )
)
echo Build or reinstall the current Contracts VR package first.
pause
exit /b 2
