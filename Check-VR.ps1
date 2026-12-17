$ErrorActionPreference='Stop'
$root=$PSScriptRoot
Write-Host "== Files =="
foreach($file in @('ContractsVR.dll','LaunchVR.exe','ContractsOpenXRHost.exe','openxr_loader.dll','vr.ini')){
    $path=Join-Path $root $file
    if(Test-Path $path){
        $hash=(Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash.Substring(0,16)
        Write-Host ("  {0}  {1}" -f $file,$hash)
    } else { Write-Warning "  $file missing" }
}
Write-Host "== Game status =="
$statusPath=Join-Path $root 'ContractsVR-status.json'
if(Test-Path $statusPath){
    (Get-Content $statusPath -Raw | ConvertFrom-Json) | Format-List
} else { Write-Host "No ContractsVR-status.json yet." }
Write-Host "== Last active gameplay timing =="
$performancePath=Join-Path $root 'ContractsVR-performance.jsonl'
if(Test-Path -LiteralPath $performancePath){
    try {
        $timing=Get-Content -LiteralPath $performancePath -Tail 1 | ConvertFrom-Json
        Write-Host ("  Recorded {0}, game PID {1}" -f $timing.utc,$timing.pid)
        Write-Host ("  New game frames: {0:N1} fps; left/right eye: {1:N1}/{2:N1} fps" -f $timing.gamePresentFps,$timing.sceneEyeFps[0],$timing.sceneEyeFps[1])
        Write-Host ("  Frame {0:N2} ms; game/driver between presents {1:N2} ms; readback {2:N2} ms; native Present {3:N2} ms" -f $timing.frameMs,$timing.gameBetweenPresentsMs,$timing.gpuReadbackMs,$timing.nativePresentMs)
        if($null -ne $timing.gameThreadCpuMs){
            Write-Host ("  Render-thread CPU between presents {0:N2} ms (scheduler accounting; compare averages); read failures {1}, invalid intervals {2}" -f $timing.gameThreadCpuMs,$timing.gameCpuReadFailures,$timing.gameCpuInvalidIntervals)
        }
        if($timing.swapControlAvailable -and $null -ne $timing.swapInterval){
            Write-Host ("  Observed swap interval {0}; swap control available {1}; failures {2}" -f $timing.swapInterval,$timing.swapControlAvailable,$timing.swapIntervalFailures)
        } elseif($null -ne $timing.swapControlAvailable){
            Write-Host '  WGL swap control is not used by this backend; the launcher sets DXVK d3d9.presentInterval for its game child.'
        }
        if($null -ne $timing.modCpuInclusiveMsPerGameFrame){
            Write-Host '  Mod CPU milliseconds per game frame (inclusive scopes overlap):'
            $timing.modCpuInclusiveMsPerGameFrame | Format-List
        }
    } catch { Write-Host 'Last timing record is incomplete; see the game status above.' }
} else { Write-Host 'No active gameplay timing recorded yet.' }
Write-Host "== Launcher status =="
$launcherStatusPath=Join-Path $root 'ContractsVRLauncher-status.json'
if(Test-Path -LiteralPath $launcherStatusPath){
    (Get-Content -LiteralPath $launcherStatusPath -Raw | ConvertFrom-Json) |
        Select-Object gamePid,phase,renderer,gameResolution,disableVSync,audioEndpointName,audioRouteVerified,audioRouteMatchesRequest | Format-List
} else { Write-Host 'No ContractsVRLauncher-status.json yet.' }
Write-Host "== Host status =="
$hostPath=Join-Path $root 'ContractsVRHost-status.json'
if(Test-Path $hostPath){
    (Get-Content $hostPath -Raw | ConvertFrom-Json) | Format-List
} else { Write-Host "No ContractsVRHost-status.json yet." }
