@echo off
setlocal
cd /d "%~dp0"
if exist "%~dp0ContractsVR.exe" (
    start "" "%~dp0ContractsVR.exe" --settings
    exit /b
)
for %%D in (dist-vr-contracts-local dist-vr-contracts-0.1.0.16-review dist-vr-contracts-0.1.0.16-candidate dist-vr-contracts-steam-r13) do (
    if exist "%~dp0%%D\ContractsVR.exe" (
        start "" "%~dp0%%D\ContractsVR.exe" --settings
        exit /b
    )
)
echo Build or reinstall the current Contracts VR package first.
pause
exit /b 2
