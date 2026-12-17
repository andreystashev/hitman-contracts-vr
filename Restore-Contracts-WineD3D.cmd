@echo off
setlocal
cd /d "%~dp0"
if not exist "%~dp0tools-read\contracts-renderer-trial.ps1" (
    for %%D in (dist-vr-contracts-local dist-vr-contracts-0.1.0.16-review dist-vr-contracts-0.1.0.16-candidate dist-vr-contracts-steam-r13) do (
        if exist "%~dp0%%D\Restore-Contracts-WineD3D.cmd" (
            call "%~dp0%%D\Restore-Contracts-WineD3D.cmd" %*
            exit /b
        )
    )
    echo Renderer restore script is missing. Reinstall the complete mod package.
    pause
    exit /b 2
)
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0tools-read\contracts-renderer-trial.ps1" -Action Restore -BundleDirectory "%~dp0renderer-dxvk-x86" %*
set "RESTORE_RESULT=%errorlevel%"
pause
exit /b %RESTORE_RESULT%
