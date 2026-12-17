param([Parameter(Mandatory=$true)][string]$BuildReport, [Parameter(Mandatory=$true)][string]$SteamGameExe)
$ErrorActionPreference='Stop'
$taskRoot=Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$taskReport=Get-Content -LiteralPath $BuildReport -Raw -Encoding UTF8|ConvertFrom-Json
if(-not $taskReport.fixture){throw 'This test only accepts the separate fixture AppId installer.'}
$taskAppId='D16DEBFA-A60B-40BF-892F-65223F2D6158'
$taskRegistry='Software\Microsoft\Windows\CurrentVersion\Uninstall\{'+$taskAppId+'}_is1'
$taskRegistryBase=[Microsoft.Win32.RegistryKey]::OpenBaseKey([Microsoft.Win32.RegistryHive]::CurrentUser,[Microsoft.Win32.RegistryView]::Registry32)
$taskExisting=$taskRegistryBase.OpenSubKey($taskRegistry)
if($taskExisting){$taskExisting.Dispose();throw 'A fixture installation is already registered. Remove that test installation first.'}
$taskFixture=Join-Path $taskRoot ('.cache-build/installer-workflow-'+[Guid]::NewGuid().ToString('N'))
$taskFolder=Join-Path $taskFixture ('installed '+[char]0x041F+[char]0x0440+' with spaces')
$taskGame=Join-Path $taskFixture 'game fixture'
$taskUnsupported=Join-Path $taskFixture 'unsupported game'
New-Item -ItemType Directory -Path $taskFixture,$taskGame,$taskUnsupported|Out-Null
$taskLiveGame=$SteamGameExe
if(-not(Test-Path -LiteralPath $taskLiveGame)){throw 'The test needs the locally supported Steam executable as a read-only fixture source.'}
$taskLiveHash=(Get-FileHash -LiteralPath $taskLiveGame -Algorithm SHA256).Hash
Copy-Item -LiteralPath $taskLiveGame -Destination (Join-Path $taskGame 'HitmanContracts.exe')
[IO.File]::WriteAllText((Join-Path $taskGame 'HitmanContracts.ini'),"Resolution 3840x2160`r`nWindow 1`r`n")
New-Item -ItemType Directory -Path (Join-Path $taskGame 'Save')|Out-Null
[IO.File]::WriteAllBytes((Join-Path $taskGame 'Save/fixture.sav'),[byte[]](1,2,3,4,5))
[IO.File]::WriteAllText((Join-Path $taskUnsupported 'HitmanContracts.exe'),'not a supported executable')
$taskBefore=@{}
Get-ChildItem -LiteralPath $taskGame -Recurse -File|ForEach-Object {$taskBefore[$_.FullName]=(Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash}
$taskChecks=0
$taskHeld=$null
$taskHoldEvent=$null
function Assert-Installer([bool]$Condition,[string]$Message){
    if(-not $Condition){throw "Installer workflow: $Message"}
    $script:taskChecks++
}
function Run-Installer([string]$Exe,[string[]]$Arguments){
    $taskChild=Start-Process -FilePath $Exe -ArgumentList $Arguments -WindowStyle Hidden -PassThru
    if(-not $taskChild.WaitForExit(45000)){throw "Private fixture process did not exit in 45 seconds: $($taskChild.Id)"}
    return $taskChild.ExitCode
}
function Setup-Arguments([string]$Directory,[string]$GameExe,[string]$Name){
    return @('/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART',('/FIXTUREAPPID='+$taskAppId),('/DIR="'+$Directory+'"'),('/GAMEEXE="'+$GameExe+'"'),'/TASKS=desktopicon',('/LOG="'+(Join-Path $taskFixture ($Name+'.log'))+'"'))
}
try{
    $taskManifest=Get-Content -LiteralPath (Join-Path $taskReport.payload 'payload-manifest.json') -Raw -Encoding UTF8|ConvertFrom-Json
    Assert-Installer ((Get-FileHash -LiteralPath $taskReport.installerPath -Algorithm SHA256).Hash.ToLowerInvariant() -eq $taskReport.installerSha256) 'installer hash matches build report'
    Assert-Installer ((Get-FileHash -LiteralPath (Join-Path $taskReport.payload 'payload-manifest.json') -Algorithm SHA256).Hash.ToLowerInvariant() -eq $taskReport.payloadManifestSha256) 'payload manifest matches build report'
    $taskCode=Run-Installer $taskReport.installerPath (Setup-Arguments $taskFolder (Join-Path $taskGame 'HitmanContracts.exe') 'install')
    Assert-Installer ($taskCode -eq 0) 'fresh install succeeds'
    foreach($taskFile in $taskManifest.files){
        Assert-Installer (Test-Path -LiteralPath (Join-Path $taskFolder $taskFile.file) -PathType Leaf) ('installed '+$taskFile.file)
        if($taskFile.file -ne 'launcher.ini'){
            Assert-Installer ((Get-FileHash -LiteralPath (Join-Path $taskFolder $taskFile.file) -Algorithm SHA256).Hash.ToLowerInvariant() -eq $taskFile.sha256) ('checked bytes '+$taskFile.file)
        }
    }
    $taskMod=Get-Content -LiteralPath (Join-Path $taskFolder 'mod.ini') -Raw -Encoding UTF8
    Assert-Installer ($taskMod -match '(?m)^Crosshairs=0\s*$') 'crosshair defaults off'
    Assert-Installer ($taskMod -match '(?m)^WristControlHints=0\s*$') 'legacy controller hints default off'
    $taskVr=Get-Content -LiteralPath (Join-Path $taskFolder 'vr.ini') -Raw -Encoding UTF8
    Assert-Installer ($taskVr -match '(?m)^PhysicalReload=1\s*$') 'physical reloading defaults on'
    $taskLauncher=Get-Content -LiteralPath (Join-Path $taskFolder 'launcher.ini') -Raw -Encoding UTF8
    Assert-Installer ($taskLauncher.Contains('GameExe='+(Join-Path $taskGame 'HitmanContracts.exe'))) 'selected game path is saved'
    Assert-Installer ($taskLauncher -match '(?m)^Connection=Auto\s*$') 'Automatic connection profile is ready by default'
    $taskDefaultRenderer=if(Test-Path -LiteralPath (Join-Path $taskReport.payload 'renderer-on12-x86/d3d8.dll')){'on12'}else{'original'}
    Assert-Installer ($taskLauncher -match ('(?m)^Renderer='+$taskDefaultRenderer+'\s*$')) 'installer renderer default matches its bundled backends'
    # Run the installed renderer entry script against a harmless mocked module.
    # This verifies GameExe selection without touching either renderer or game.
    $taskSelection=Join-Path $taskFixture 'renderer selection'
    New-Item -ItemType Directory -Path (Join-Path $taskSelection 'tools-read')|Out-Null
    Copy-Item -LiteralPath (Join-Path $taskFolder 'launcher.ini') -Destination $taskSelection
    Copy-Item -LiteralPath (Join-Path $taskFolder 'tools-read/contracts-renderer-trial.ps1') -Destination (Join-Path $taskSelection 'tools-read')
    [IO.File]::WriteAllText((Join-Path $taskSelection 'tools-read/contracts-renderer-trial.psm1'),@'
function Invoke-ContractsRendererTrial {
    param([string]$Action,[string]$GameDirectory,[string]$BundleDirectory)
    [ordered]@{action=$Action;game=$GameDirectory;bundle=$BundleDirectory}|ConvertTo-Json
}
'@)
    $taskSelectedText=& (Join-Path $taskSelection 'tools-read/contracts-renderer-trial.ps1') -Action Restore -BundleDirectory (Join-Path $taskFolder 'renderer-dxvk-x86')
    $taskSelected=($taskSelectedText -join [Environment]::NewLine)|ConvertFrom-Json
    Assert-Installer ($taskSelected.action -eq 'Restore') 'restore wrapper selects the restore action'
    Assert-Installer ($taskSelected.game -eq $taskGame) 'renderer restore follows the saved game selection'
    Assert-Installer ($taskSelected.bundle -eq (Join-Path $taskFolder 'renderer-dxvk-x86')) 'renderer restore uses the installed bundle'
    $taskWsh=New-Object -ComObject WScript.Shell
    $taskPrograms=[Environment]::GetFolderPath('Programs')
    $taskDesktop=[Environment]::GetFolderPath('Desktop')
    foreach($taskLocation in @($taskPrograms,$taskDesktop)){
        foreach($taskShortcut in @('Contracts VR Installer Test','Contracts VR Installer Test Settings')){
            $taskLink=Join-Path $taskLocation ($taskShortcut+'.lnk')
            Assert-Installer (Test-Path -LiteralPath $taskLink) ('shortcut exists '+$taskShortcut)
            $taskRead=$taskWsh.CreateShortcut($taskLink)
            Assert-Installer ($taskRead.TargetPath -eq (Join-Path $taskFolder 'ContractsVR.exe')) 'shortcut points to installed launcher'
            if($taskShortcut.EndsWith('Settings')){Assert-Installer ($taskRead.Arguments -eq '--settings') 'settings shortcut selects settings'}
        }
    }
    # Upgrades reset mod preferences while retaining unrelated user files.
    $taskModified=$taskMod.Replace('Crosshairs=0','Crosshairs=1').Replace('WristControlHints=0','WristControlHints=1')
    [IO.File]::WriteAllText((Join-Path $taskFolder 'mod.ini'),$taskModified,[Text.UTF8Encoding]::new($false))
    Add-Content -LiteralPath (Join-Path $taskFolder 'vr.ini') -Value "`r`n[Fixture]`r`nCustomSetting=42`r`nOpenXRRuntimeJson=stale-vdxr.json" -Encoding UTF8
    Add-Content -LiteralPath (Join-Path $taskFolder 'launcher.ini') -Value "`r`n[Fixture]`r`nRelocationSetting=preserve" -Encoding UTF8
    $taskVrHash=(Get-FileHash -LiteralPath (Join-Path $taskFolder 'vr.ini') -Algorithm SHA256).Hash
    $taskModHash=(Get-FileHash -LiteralPath (Join-Path $taskFolder 'mod.ini') -Algorithm SHA256).Hash
    New-Item -ItemType Directory -Path (Join-Path $taskFolder 'recordings')|Out-Null
    [IO.File]::WriteAllText((Join-Path $taskFolder 'recordings/fixture.mp4'),'user recording fixture')
    [IO.File]::WriteAllText((Join-Path $taskFolder 'user-file.txt'),'user file fixture')
    $taskEventName='Local\ContractsVR-Installer-Test-'+[Guid]::NewGuid().ToString('N')
    $taskHoldEvent=[Threading.EventWaitHandle]::new($false,[Threading.EventResetMode]::ManualReset,$taskEventName)
    $taskHeld=Start-Process -FilePath (Join-Path $taskFolder 'ContractsVRSetupGuard.exe') -ArgumentList @('--hold-test-event',$taskEventName) -WindowStyle Hidden -PassThru
    Start-Sleep -Milliseconds 200
    $taskGuard=Join-Path $taskReport.payload 'ContractsVRSetupGuard.exe'
    Assert-Installer ((Run-Installer $taskGuard @('--check-install-path',('"'+$taskFolder+'"'))) -eq 4) 'running installed module is detected'
    Assert-Installer ((Run-Installer $taskGuard @('--check-install-path',('"'+(Join-Path $taskFixture 'different folder')+'"'))) -eq 0) 'another installation remains eligible'
    Assert-Installer ((Run-Installer $taskGuard @('--check-install-path','relative-path')) -eq 5) 'relative installation path is rejected'
    $taskCode=Run-Installer $taskReport.installerPath (Setup-Arguments $taskFolder (Join-Path $taskGame 'HitmanContracts.exe') 'busy-update')
    Assert-Installer ($taskCode -ne 0) 'busy update is refused'
    $taskBusyOther=Join-Path $taskFixture 'busy relocation target'
    $taskCode=Run-Installer $taskReport.installerPath (Setup-Arguments $taskBusyOther (Join-Path $taskGame 'HitmanContracts.exe') 'busy-relocation')
    Assert-Installer ($taskCode -ne 0) 'relocation checks the old registered folder for running modules'
    Assert-Installer (-not(Test-Path -LiteralPath (Join-Path $taskBusyOther 'ContractsVR.exe'))) 'busy relocation leaves the destination without a second launcher'
    $taskUninstaller=(Get-ChildItem -LiteralPath $taskFolder -Filter 'unins*.exe'|Select-Object -First 1).FullName
    $taskCode=Run-Installer $taskUninstaller @('/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART',('/LOG="'+(Join-Path $taskFixture 'busy-uninstall.log')+'"'))
    Assert-Installer ($taskCode -ne 0) 'busy uninstall is refused'
    $taskHeld.Refresh();Assert-Installer (-not $taskHeld.HasExited) 'busy process is left running'
    Assert-Installer (Test-Path -LiteralPath (Join-Path $taskFolder 'ContractsVR.dll')) 'busy refusal preserves installed binaries'
    $taskHoldEvent.Set()|Out-Null
    Assert-Installer ($taskHeld.WaitForExit(5000)) 'fixture process exits through its event'
    $taskHeld=$null
    # A standalone OpenXR host must block updates even when the settings
    # launcher has closed. Use a private event-driven fixture with that name.
    $taskOpenXRFixture=Join-Path $taskFolder 'private host fixture'
    New-Item -ItemType Directory -Path $taskOpenXRFixture|Out-Null
    $taskOpenXRFixtureExe=Join-Path $taskOpenXRFixture 'ContractsOpenXRHost.exe'
    Copy-Item -LiteralPath $taskGuard -Destination $taskOpenXRFixtureExe
    $taskHoldEvent.Reset()|Out-Null
    $taskHeld=Start-Process -FilePath $taskOpenXRFixtureExe -ArgumentList @('--hold-test-event',$taskEventName) -WindowStyle Hidden -PassThru
    Start-Sleep -Milliseconds 200
    Assert-Installer ((Run-Installer $taskGuard @('--check-install-path',('"'+$taskFolder+'"'))) -eq 4) 'running OpenXR host is detected'
    $taskCode=Run-Installer $taskReport.installerPath (Setup-Arguments $taskFolder (Join-Path $taskGame 'HitmanContracts.exe') 'busy-openxr-update')
    Assert-Installer ($taskCode -ne 0) 'running OpenXR host blocks an update'
    $taskHeld.Refresh();Assert-Installer (-not $taskHeld.HasExited) 'OpenXR fixture is not terminated by the installer'
    $taskHoldEvent.Set()|Out-Null
    Assert-Installer ($taskHeld.WaitForExit(5000)) 'OpenXR fixture exits through its event'
    $taskHeld=$null
    Remove-Item -LiteralPath $taskOpenXRFixtureExe
    Remove-Item -LiteralPath $taskOpenXRFixture
    $taskCode=Run-Installer $taskReport.installerPath (Setup-Arguments $taskFolder (Join-Path $taskGame 'HitmanContracts.exe') 'upgrade')
    Assert-Installer ($taskCode -eq 0) 'same-folder update succeeds'
    Assert-Installer ((Get-FileHash -LiteralPath (Join-Path $taskFolder 'mod.ini') -Algorithm SHA256).Hash -eq (Get-FileHash -LiteralPath (Join-Path $taskReport.payload 'mod.ini') -Algorithm SHA256).Hash) 'update resets modifier choices'
    Assert-Installer ((Get-FileHash -LiteralPath (Join-Path $taskFolder 'vr.ini') -Algorithm SHA256).Hash -eq (Get-FileHash -LiteralPath (Join-Path $taskReport.payload 'vr.ini') -Algorithm SHA256).Hash) 'update resets VR settings'
    Assert-Installer (-not (Get-Content -LiteralPath (Join-Path $taskFolder 'launcher.ini') -Raw).Contains('RelocationSetting=preserve')) 'update removes stale launcher settings'
    $taskVrHash=(Get-FileHash -LiteralPath (Join-Path $taskFolder 'vr.ini') -Algorithm SHA256).Hash
    $taskModHash=(Get-FileHash -LiteralPath (Join-Path $taskFolder 'mod.ini') -Algorithm SHA256).Hash
    $taskOverlap=Join-Path $taskFolder 'nested relocation'
    $taskCode=Run-Installer $taskReport.installerPath (Setup-Arguments $taskOverlap (Join-Path $taskGame 'HitmanContracts.exe') 'nested-relocation')
    Assert-Installer ($taskCode -ne 0) 'relocation inside the old mod directory is refused'
    Assert-Installer (-not(Test-Path -LiteralPath (Join-Path $taskOverlap 'ContractsVR.exe'))) 'overlap refusal leaves no nested second installation'
    Add-Content -LiteralPath (Join-Path $taskFolder 'README.md') -Value 'User modification must survive verified cleanup.' -Encoding UTF8
    $taskModifiedReadmeHash=(Get-FileHash -LiteralPath (Join-Path $taskFolder 'README.md') -Algorithm SHA256).Hash
    $taskOther=Join-Path $taskFixture 'other installation'
    $taskCode=Run-Installer $taskReport.installerPath (Setup-Arguments $taskOther (Join-Path $taskGame 'HitmanContracts.exe') 'changed-folder')
    Assert-Installer ($taskCode -eq 0) 'relocation to a separate folder succeeds without uninstalling first'
    Assert-Installer (Test-Path -LiteralPath (Join-Path $taskOther 'ContractsVR.exe')) 'relocation installs the new launcher'
    Assert-Installer ((Get-FileHash -LiteralPath (Join-Path $taskOther 'mod.ini') -Algorithm SHA256).Hash -eq $taskModHash) 'relocation uses default modifier preferences'
    Assert-Installer ((Get-FileHash -LiteralPath (Join-Path $taskOther 'vr.ini') -Algorithm SHA256).Hash -eq $taskVrHash) 'relocation uses default VR preferences'
    Assert-Installer (-not (Get-Content -LiteralPath (Join-Path $taskOther 'launcher.ini') -Raw).Contains('RelocationSetting=preserve')) 'relocation does not migrate old launcher preferences'
    foreach($taskBinary in @('ContractsVR.exe','ContractsVR.dll','ContractsVRHost.exe','ContractsOpenXRHost.exe','ContractsVRSetupGuard.exe')){
        Assert-Installer (-not(Test-Path -LiteralPath (Join-Path $taskFolder $taskBinary))) ('relocation removes a verified old mod binary '+$taskBinary)
    }
    Assert-Installer (@(Get-ChildItem -LiteralPath $taskFolder -Filter 'unins*.exe').Count -eq 0) 'relocation removes the verified old uninstaller rather than leaving a stale AppId uninstaller'
    Assert-Installer (@(Get-ChildItem -LiteralPath $taskFolder -Filter 'unins*.dat').Count -eq 0) 'relocation removes the verified old uninstall data'
    Assert-Installer (Test-Path -LiteralPath (Join-Path $taskFolder 'recordings/fixture.mp4')) 'relocation keeps recordings in their original folder'
    Assert-Installer (-not(Test-Path -LiteralPath (Join-Path $taskOther 'recordings/fixture.mp4'))) 'relocation does not copy user recordings automatically'
    Assert-Installer (Test-Path -LiteralPath (Join-Path $taskFolder 'user-file.txt')) 'relocation leaves unknown user files untouched'
    Assert-Installer ((Get-FileHash -LiteralPath (Join-Path $taskFolder 'README.md') -Algorithm SHA256).Hash -eq $taskModifiedReadmeHash) 'relocation leaves a modified manifest-listed file untouched'
    Assert-Installer ((Get-FileHash -LiteralPath (Join-Path $taskFolder 'mod.ini') -Algorithm SHA256).Hash -eq $taskModHash) 'relocation retains the old preferences as well'
    $taskMovedKey=$taskRegistryBase.OpenSubKey($taskRegistry)
    try{Assert-Installer ($taskMovedKey.GetValue('InstallLocation').TrimEnd('\') -eq $taskOther) 'relocation retargets the fixture uninstall registration to the new folder'}finally{$taskMovedKey.Dispose()}
    $taskPrevious=$taskFolder;$taskFolder=$taskOther
    $taskUninstaller=(Get-ChildItem -LiteralPath $taskFolder -Filter 'unins*.exe'|Select-Object -First 1).FullName
    # A user can manually delete a guard or runtime binary while leaving INIs
    # and uninstall registration behind. The setup's temporary guard repairs it.
    Remove-Item -LiteralPath (Join-Path $taskFolder 'ContractsVRSetupGuard.exe')
    Remove-Item -LiteralPath (Join-Path $taskFolder 'ContractsVR.dll')
    $taskCode=Run-Installer $taskReport.installerPath (Setup-Arguments $taskFolder (Join-Path $taskGame 'HitmanContracts.exe') 'partial-manual-deletion-repair')
    Assert-Installer ($taskCode -eq 0) 'same-folder reinstall repairs manually deleted mod files'
    Assert-Installer (Test-Path -LiteralPath (Join-Path $taskFolder 'ContractsVRSetupGuard.exe')) 'reinstall restores a missing setup guard'
    Assert-Installer (Test-Path -LiteralPath (Join-Path $taskFolder 'ContractsVR.dll')) 'reinstall restores the missing game module'
    Assert-Installer ((Get-FileHash -LiteralPath (Join-Path $taskFolder 'mod.ini') -Algorithm SHA256).Hash -eq $taskModHash) 'manual-deletion repair preserves modifier settings'
    $taskCode=Run-Installer $taskReport.installerPath (Setup-Arguments $taskFolder (Join-Path $taskUnsupported 'HitmanContracts.exe') 'unsupported')
    Assert-Installer ($taskCode -ne 0) 'unsupported executable is rejected'
    $taskCode=Run-Installer $taskReport.installerPath (Setup-Arguments $taskGame (Join-Path $taskGame 'HitmanContracts.exe') 'game-folder')
    Assert-Installer ($taskCode -ne 0) 'installation into the game folder is refused'
    $taskCode=Run-Installer $taskUninstaller @('/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART',('/LOG="'+(Join-Path $taskFixture 'uninstall.log')+'"'))
    Assert-Installer ($taskCode -eq 0) 'idle uninstall succeeds'
    Assert-Installer (-not(Test-Path -LiteralPath (Join-Path $taskFolder 'ContractsVR.exe'))) 'launcher binary is removed'
    Assert-Installer (-not(Test-Path -LiteralPath (Join-Path $taskFolder 'ContractsVR.dll'))) 'game module binary is removed'
    Assert-Installer (Test-Path -LiteralPath (Join-Path $taskPrevious 'recordings/fixture.mp4')) 'old recordings survive relocation and uninstall'
    Assert-Installer (Test-Path -LiteralPath (Join-Path $taskPrevious 'user-file.txt')) 'old user files survive relocation and uninstall'
    Assert-Installer ((Get-FileHash -LiteralPath (Join-Path $taskFolder 'mod.ini') -Algorithm SHA256).Hash -eq $taskModHash) 'modifier settings survive uninstall'
    Assert-Installer ((Get-FileHash -LiteralPath (Join-Path $taskFolder 'vr.ini') -Algorithm SHA256).Hash -eq $taskVrHash) 'VR settings survive uninstall'
    foreach($taskLocation in @($taskPrograms,$taskDesktop)){
        Assert-Installer (-not(Test-Path -LiteralPath (Join-Path $taskLocation 'Contracts VR Installer Test.lnk'))) 'launch shortcut is removed'
        Assert-Installer (-not(Test-Path -LiteralPath (Join-Path $taskLocation 'Contracts VR Installer Test Settings.lnk'))) 'settings shortcut is removed'
    }
    foreach($taskPath in $taskBefore.Keys){Assert-Installer ((Get-FileHash -LiteralPath $taskPath -Algorithm SHA256).Hash -eq $taskBefore[$taskPath]) ('game fixture is unchanged '+(Split-Path -Leaf $taskPath))}
    Assert-Installer ((Get-FileHash -LiteralPath $taskLiveGame -Algorithm SHA256).Hash -eq $taskLiveHash) 'real game executable remains unchanged'
    $taskKey=$taskRegistryBase.OpenSubKey($taskRegistry)
    Assert-Installer ($null -eq $taskKey) 'fixture uninstall registration is removed'
    # Deleting a mod folder manually does not delete Windows' uninstall key.
    # Seed only the separate fixture AppId, then verify setup repairs that stale
    # registration without first deleting it or touching the original game.
    $taskMissingPrevious=Join-Path $taskFixture 'manually deleted mod folder'
    Assert-Installer (-not(Test-Path -LiteralPath $taskMissingPrevious)) 'stale registration fixture points to an absent directory'
    $taskStaleKey=$taskRegistryBase.CreateSubKey($taskRegistry)
    try{
        $taskStaleKey.SetValue('InstallLocation',$taskMissingPrevious+'\')
        $taskStaleKey.SetValue('Inno Setup: App Path',$taskMissingPrevious)
        $taskStaleKey.SetValue('UninstallString','"'+(Join-Path $taskMissingPrevious 'unins000.exe')+'"')
        $taskStaleKey.SetValue('DisplayName','Contracts VR Installer Test')
    }finally{$taskStaleKey.Dispose()}
    $taskRepair=Join-Path $taskFixture 'new folder after manual deletion'
    $taskCode=Run-Installer $taskReport.installerPath (Setup-Arguments $taskRepair (Join-Path $taskGame 'HitmanContracts.exe') 'stale-registration-repair')
    Assert-Installer ($taskCode -eq 0) 'a missing previous directory no longer blocks reinstall into another folder'
    Assert-Installer (Test-Path -LiteralPath (Join-Path $taskRepair 'ContractsVR.exe')) 'stale registration repair installs a working launcher'
    Assert-Installer (-not(Test-Path -LiteralPath $taskMissingPrevious)) 'repair never recreates or writes the manually deleted old directory'
    $taskRepairedKey=$taskRegistryBase.OpenSubKey($taskRegistry)
    try{Assert-Installer ($taskRepairedKey.GetValue('InstallLocation').TrimEnd('\') -eq $taskRepair) 'stale registration is retargeted only to the new successful installation'}finally{$taskRepairedKey.Dispose()}
    $taskRepairUninstaller=(Get-ChildItem -LiteralPath $taskRepair -Filter 'unins*.exe'|Select-Object -First 1).FullName
    $taskCode=Run-Installer $taskRepairUninstaller @('/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART',('/LOG="'+(Join-Path $taskFixture 'repair-uninstall.log')+'"'))
    Assert-Installer ($taskCode -eq 0) 'repaired installation uninstalls normally'
    $taskRepairedKey=$taskRegistryBase.OpenSubKey($taskRegistry)
    Assert-Installer ($null -eq $taskRepairedKey) 'repaired fixture uninstall registration is removed'
    $taskNonModPrevious=Join-Path $taskFixture 'existing unrelated folder'
    New-Item -ItemType Directory -Path $taskNonModPrevious|Out-Null
    [IO.File]::WriteAllText((Join-Path $taskNonModPrevious 'user-file.txt'),'unrelated folder must stay untouched')
    [IO.File]::WriteAllText((Join-Path $taskNonModPrevious 'mod.ini'),"[HUD]`r`nCrosshairs=1`r`n")
    $taskNonModHashes=@{};foreach($taskName in @('user-file.txt','mod.ini')){$taskNonModHashes[$taskName]=(Get-FileHash -LiteralPath (Join-Path $taskNonModPrevious $taskName) -Algorithm SHA256).Hash}
    foreach($taskCase in @(
        [pscustomobject]@{name='unrelated-folder';previous=$taskNonModPrevious},
        [pscustomobject]@{name='relative-registration';previous='relative-stale-registration'}
    )){
        $taskStaleKey=$taskRegistryBase.CreateSubKey($taskRegistry)
        try{
            $taskStaleKey.SetValue('InstallLocation',$taskCase.previous)
            $taskStaleKey.SetValue('Inno Setup: App Path',$taskCase.previous)
            $taskStaleKey.SetValue('UninstallString','"'+$taskCase.previous+'\unins000.exe"')
            $taskStaleKey.SetValue('DisplayName','Contracts VR Installer Test')
        }finally{$taskStaleKey.Dispose()}
        $taskRepair=Join-Path $taskFixture ('new installation after '+$taskCase.name)
        $taskCode=Run-Installer $taskReport.installerPath (Setup-Arguments $taskRepair (Join-Path $taskGame 'HitmanContracts.exe') ('repair-'+$taskCase.name))
        Assert-Installer ($taskCode -eq 0) ('safe reinstall repairs stale registration: '+$taskCase.name)
        Assert-Installer (Test-Path -LiteralPath (Join-Path $taskRepair 'ContractsVR.exe')) ('safe reinstall creates the chosen new launcher: '+$taskCase.name)
        Assert-Installer ((Get-Content -LiteralPath (Join-Path $taskRepair 'mod.ini') -Raw) -match '(?m)^Crosshairs=0\s*$') ('unverified old directory settings are not imported: '+$taskCase.name)
        foreach($taskName in $taskNonModHashes.Keys){Assert-Installer ((Get-FileHash -LiteralPath (Join-Path $taskNonModPrevious $taskName) -Algorithm SHA256).Hash -eq $taskNonModHashes[$taskName]) ('unrelated previous directory is untouched: '+$taskCase.name+'/'+$taskName)}
        $taskRepairUninstaller=(Get-ChildItem -LiteralPath $taskRepair -Filter 'unins*.exe'|Select-Object -First 1).FullName
        $taskCode=Run-Installer $taskRepairUninstaller @('/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART',('/LOG="'+(Join-Path $taskFixture ('repair-uninstall-'+$taskCase.name+'.log'))+'"'))
        Assert-Installer ($taskCode -eq 0) ('repaired install uninstalls cleanly: '+$taskCase.name)
        $taskRepairedKey=$taskRegistryBase.OpenSubKey($taskRegistry)
        Assert-Installer ($null -eq $taskRepairedKey) ('fixture registration is removed after repair: '+$taskCase.name)
    }
    foreach($taskPath in $taskBefore.Keys){Assert-Installer ((Get-FileHash -LiteralPath $taskPath -Algorithm SHA256).Hash -eq $taskBefore[$taskPath]) ('all relocation/repair cases preserve the game fixture '+(Split-Path -Leaf $taskPath))}
    [ordered]@{passed=$true;checks=$taskChecks;fixtureRoot=$taskFixture;installerSha256=$taskReport.installerSha256;realGameLaunched=$false;realGameChanged=$false;headsetStarted=$false}|ConvertTo-Json|Set-Content -LiteralPath (Join-Path $taskFixture 'result.json') -Encoding UTF8
    Write-Output "Contracts installer workflow: $taskChecks checks passed. No game or headset started. Report: $taskFixture\result.json"
}finally{
    if($taskHoldEvent){$taskHoldEvent.Set()|Out-Null;if($taskHeld){$taskHeld.WaitForExit(5000)|Out-Null};$taskHoldEvent.Dispose()}
    $taskRegistryBase.Dispose()
}
