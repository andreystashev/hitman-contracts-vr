param([Parameter(Mandatory=$true)][string]$GameExe,[string]$BundleDirectory,
    [string]$SteamGameExe)
$ErrorActionPreference='Stop'
$root=Split-Path (Split-Path $PSScriptRoot)
if(-not $BundleDirectory){$BundleDirectory=Join-Path $root '.cache-build\dxvk-3.1.1\contracts-x86'}
Import-Module (Join-Path $root 'tools-read/contracts-renderer-trial.psm1') -Force
$module=Get-Module contracts-renderer-trial
$script:checks=0
function Check([bool]$Value,[string]$Message){$script:checks++;if(-not $Value){throw "FAIL: $Message"}}
function Throws([scriptblock]$Code,[string]$Pattern){
    $caught=$false
    try{& $Code | Out-Null}catch{if($_.Exception.Message -notlike ('*'+$Pattern+'*')){throw};$caught=$true}
    Check $caught ("Expected rejection: $Pattern")
}
function Hash([string]$Path){if(Test-Path -LiteralPath $Path -PathType Leaf){return (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash}}
$testRoot=Join-Path $root ('.cache-build\renderer-trial-tests\'+[Guid]::NewGuid().ToString('N'))
$game=Join-Path $testRoot 'Game With Spaces'
New-Item -ItemType Directory -Path $game -Force | Out-Null
Copy-Item -LiteralPath $GameExe -Destination (Join-Path $game 'HitmanContracts.exe')
$originalWine=[Text.Encoding]::UTF8.GetBytes('private original renderer fixture')
$originalConfig=[Text.Encoding]::UTF8.GetBytes('private user config before trial')
[IO.File]::WriteAllBytes((Join-Path $game 'd3d8.dll'),$originalWine)
[IO.File]::WriteAllBytes((Join-Path $game 'dxvk.conf'),$originalConfig)
foreach($name in @('d3d11.dll','dxgi.dll','wined3d.dll')){[IO.File]::WriteAllText((Join-Path $game $name),'unrelated fixture '+$name)}
$untouched=@{};foreach($name in @('d3d11.dll','dxgi.dll','wined3d.dll')){$untouched[$name]=Hash (Join-Path $game $name)}
$wineHash=Hash (Join-Path $game 'd3d8.dll');$configHash=Hash (Join-Path $game 'dxvk.conf')
$backup=Join-Path $game '.contracts-vr-renderer-backup'
$common=@{GameDirectory=$game;BundleDirectory=$BundleDirectory}
# Only the isolated module's process observation is substituted. All actual
# file/hash/manifest/ShouldProcess and Launch code executes unchanged.
& $module {function script:Get-RendererRunningProcesses {@([pscustomobject]@{Id=98765;ProcessName='HitmanContracts';Path='private process observation'})}}
$pre=Invoke-ContractsRendererTrial @common
Check (-not $pre.canSwitch -and $pre.runningProcesses.Count -eq 1) 'preflight reports running process without modifying the target'
Check (-not(Test-Path -LiteralPath $backup)) 'preflight never creates a backup directory'
Throws {Invoke-ContractsRendererTrial @common -Action Enable} 'Close Hitman Contracts'
Check ((Hash (Join-Path $game 'd3d8.dll')) -eq $wineHash) 'running-game rejection leaves original renderer intact'
& $module {function script:Get-RendererRunningProcesses {@()}}
$pre=Invoke-ContractsRendererTrial @common
Check ($pre.canSwitch -and $pre.bundleVerified -and -not $pre.backupExists) 'private stopped target and exact verified bundle pass preflight'
Invoke-ContractsRendererTrial @common -Action Enable -WhatIf | Out-Null
Check (-not(Test-Path -LiteralPath $backup)) 'WhatIf cannot create the immutable backup'
Check ((Hash (Join-Path $game 'd3d8.dll')) -eq $wineHash -and -not(Test-Path -LiteralPath (Join-Path $game 'd3d9.dll'))) 'WhatIf cannot install either renderer DLL'
Invoke-ContractsRendererTrial @common -Action System | Out-Null
Check (-not(Test-Path -LiteralPath (Join-Path $game 'd3d8.dll'))) 'first system D3D8 selection preserves and removes the local wrapper'
Check ((Hash (Join-Path $backup 'originals\d3d8.dll')) -eq $wineHash) 'system selection creates a verified backup'
Invoke-ContractsRendererTrial @common -Action Original | Out-Null
Check ((Hash (Join-Path $game 'd3d8.dll')) -eq $wineHash) 'launcher restores the wrapper saved by first system launch'
$trialLogs=Join-Path $backup 'trial-logs'
Invoke-ContractsRendererTrial @common -Action Preflight | Out-Null
Check (-not(Test-Path -LiteralPath $trialLogs)) 'preflight leaves the existing backup without a log directory'
Invoke-ContractsRendererTrial @common -Action Enable -WhatIf | Out-Null
Check (-not(Test-Path -LiteralPath $trialLogs)) 'enable WhatIf leaves the existing backup without a log directory'
Invoke-ContractsRendererTrial @common -Action Enable | Out-Null
Check (Test-Path -LiteralPath $trialLogs -PathType Container) 'normal DXVK enable prepares the child renderer log directory'
$manifestPath=Join-Path $backup 'manifest.json';$manifestHash=Hash $manifestPath
$manifest=Get-Content -LiteralPath $manifestPath -Raw | ConvertFrom-Json
Check ($manifest.files.Count -eq 3) 'backup covers exactly the two DLLs and local configuration'
Check ((Hash (Join-Path $backup 'originals\d3d8.dll')) -eq $wineHash) 'original renderer is backed up byte exactly'
Check ((Hash (Join-Path $backup 'originals\dxvk.conf')) -eq $configHash) 'pre-existing user configuration is backed up byte exactly'
Check (-not(@($manifest.files | Where-Object {$_.name -eq 'd3d9.dll'})[0].existed)) 'original absence of d3d9 is recorded'
foreach($name in @('d3d8.dll','d3d9.dll','dxvk.conf')){Check ((Hash (Join-Path $game $name)) -eq (Hash (Join-Path $BundleDirectory $name))) ("enabled bundle hash: $name")}
foreach($name in $untouched.Keys){Check ((Hash (Join-Path $game $name)) -eq $untouched[$name]) ("unrelated file is untouched: $name")}
Invoke-ContractsRendererTrial @common -Action System | Out-Null
Check (-not(Test-Path -LiteralPath (Join-Path $game 'd3d8.dll'))) 'WGC mode chooses system D3D8 after a DXVK launch'
Check (-not(Test-Path -LiteralPath (Join-Path $game 'd3d9.dll'))) 'WGC mode removes the trial-only D3D9 DLL'
Check ((Hash (Join-Path $game 'dxvk.conf')) -eq $configHash) 'WGC mode restores the original configuration'
Check ((Hash $manifestPath) -eq $manifestHash) 'WGC mode preserves the exact renderer backup'
Invoke-ContractsRendererTrial @common -Action Original | Out-Null
Check ((Hash (Join-Path $game 'd3d8.dll')) -eq $wineHash) 'Original restores the previous local renderer after WGC'
Invoke-ContractsRendererTrial @common -Action Enable | Out-Null
$locked=[IO.File]::Open((Join-Path $game 'd3d9.dll'),[IO.FileMode]::Open,[IO.FileAccess]::Read,[IO.FileShare]::Read)
try{Throws {Invoke-ContractsRendererTrial @common -Action Original} 'previous renderer was restored'}finally{$locked.Dispose()}
foreach($name in @('d3d8.dll','d3d9.dll','dxvk.conf')){Check ((Hash (Join-Path $game $name)) -eq (Hash (Join-Path $BundleDirectory $name))) ("partial switch rolls the full DXVK set back: $name")}
Check ((Hash $manifestPath) -eq $manifestHash) 'failed switch preserves the immutable original backup'
Invoke-ContractsRendererTrial @common -Action Enable | Out-Null
Check ((Hash $manifestPath) -eq $manifestHash) 'repeated enable never overwrites the original immutable manifest'
Check ((Hash (Join-Path $backup 'originals\d3d8.dll')) -eq $wineHash) 'repeated enable never replaces Wine backup with DXVK'
[IO.File]::WriteAllText((Join-Path $game 'd3d9.dll'),'third party change')
$changedHash=Hash (Join-Path $game 'd3d9.dll')
Throws {Invoke-ContractsRendererTrial @common -Action Restore} 'changed outside this trial'
Check ((Hash (Join-Path $game 'd3d9.dll')) -eq $changedHash) 'unknown modified renderer file is preserved'
Copy-Item -LiteralPath (Join-Path $BundleDirectory 'd3d9.dll') -Destination (Join-Path $game 'd3d9.dll') -Force
Invoke-ContractsRendererTrial @common -Action Restore -WhatIf | Out-Null
Check ((Hash (Join-Path $game 'd3d8.dll')) -eq (Hash (Join-Path $BundleDirectory 'd3d8.dll'))) 'restore WhatIf leaves the installed trial intact'
Invoke-ContractsRendererTrial @common -Action Restore | Out-Null
Check ((Hash (Join-Path $game 'd3d8.dll')) -eq $wineHash) 'restore returns exact original Wine bytes'
Check ((Hash (Join-Path $game 'dxvk.conf')) -eq $configHash) 'restore returns exact original user configuration'
Check (-not(Test-Path -LiteralPath (Join-Path $game 'd3d9.dll'))) 'restore removes only the trial-created d3d9 file'
Check ((Hash $manifestPath) -eq $manifestHash) 'restore keeps the immutable backup and manifest available'
Invoke-ContractsRendererTrial @common -Action Restore | Out-Null
Check ((Hash (Join-Path $game 'd3d8.dll')) -eq $wineHash) 'repeated restore remains idempotent'
Invoke-ContractsRendererTrial @common -Action Enable | Out-Null
Check ((Hash $manifestPath) -eq $manifestHash) 'a later trial reuses rather than overwrites the original backup'
$savedBackup=[IO.File]::ReadAllBytes((Join-Path $backup 'originals\d3d8.dll'))
[IO.File]::WriteAllText((Join-Path $backup 'originals\d3d8.dll'),'tampered backup')
Throws {Invoke-ContractsRendererTrial @common -Action Restore} 'backup is missing or changed'
Check ((Hash (Join-Path $game 'd3d8.dll')) -eq (Hash (Join-Path $BundleDirectory 'd3d8.dll'))) 'tampered backup cannot overwrite the installed renderer'
[IO.File]::WriteAllBytes((Join-Path $backup 'originals\d3d8.dll'),$savedBackup)
Throws {Invoke-ContractsRendererTrial @common -Action Restore -BackupDirectory (Join-Path $testRoot 'outside-game')} 'must be a child directory'
$unownedBackup=Join-Path $game 'other-backup';New-Item -ItemType Directory -Path $unownedBackup | Out-Null
[IO.File]::WriteAllText((Join-Path $unownedBackup 'user-file.txt'),'unowned backup data')
Throws {Invoke-ContractsRendererTrial @common -Action Enable -BackupDirectory $unownedBackup} 'no valid immutable manifest'
Check ((Get-Content -LiteralPath (Join-Path $unownedBackup 'user-file.txt') -Raw) -eq 'unowned backup data') 'existing unowned backup data is untouched'
$badBundle=Join-Path $testRoot 'bad-bundle';New-Item -ItemType Directory -Path $badBundle | Out-Null
foreach($name in @('d3d8.dll','d3d9.dll','dxvk.conf')){Copy-Item -LiteralPath (Join-Path $BundleDirectory $name) -Destination (Join-Path $badBundle $name)}
[IO.File]::WriteAllText((Join-Path $badBundle 'dxvk.conf'),'unverified configuration')
Throws {Invoke-ContractsRendererTrial -GameDirectory $game -BundleDirectory $badBundle -Action Enable} 'Unverified DXVK bundle file'
Check ((Hash (Join-Path $game 'dxvk.conf')) -eq (Hash (Join-Path $BundleDirectory 'dxvk.conf'))) 'bad bundle cannot modify the active configuration'
$fakeLauncherDir=Join-Path $testRoot 'private launcher';New-Item -ItemType Directory -Path $fakeLauncherDir | Out-Null
$fakeLauncher=Join-Path $fakeLauncherDir 'LaunchVR.exe'
Add-Type -TypeDefinition @'
using System;
using System.IO;
class RendererTrialFixtureLauncher {
    static int Main(string[] args) {
        string game=Path.GetDirectoryName(args[0]);
        File.WriteAllLines(Path.Combine(game,"launch-witness.txt"),new string[]{Environment.GetEnvironmentVariable("DXVK_CONFIG_FILE"),Environment.GetEnvironmentVariable("DXVK_LOG_PATH"),args[0]});
        return 0;
    }
}
'@ -OutputAssembly $fakeLauncher -OutputType ConsoleApplication
$configBefore=[Environment]::GetEnvironmentVariable('DXVK_CONFIG_FILE','Process')
$logsBefore=[Environment]::GetEnvironmentVariable('DXVK_LOG_PATH','Process')
Invoke-ContractsRendererTrial @common -Action Launch -LauncherPath $fakeLauncher -WhatIf | Out-Null
Check (-not(Test-Path -LiteralPath (Join-Path $game 'launch-witness.txt'))) 'launch WhatIf never starts its private executable'
Invoke-ContractsRendererTrial @common -Action Launch -LauncherPath $fakeLauncher | Out-Null
$witness=Get-Content -LiteralPath (Join-Path $game 'launch-witness.txt')
Check ($witness[0] -eq (Join-Path $game 'dxvk.conf')) 'actual child launcher receives exact per-launch DXVK_CONFIG_FILE'
Check ($witness[1] -eq (Join-Path $backup 'trial-logs')) 'actual child launcher receives isolated trial log directory'
Check ($witness[2] -eq (Join-Path $game 'HitmanContracts.exe')) 'actual child launcher receives the complete game path including spaces'
Check ([Environment]::GetEnvironmentVariable('DXVK_CONFIG_FILE','Process') -eq $configBefore) 'DXVK_CONFIG_FILE is restored in the parent process'
Check ([Environment]::GetEnvironmentVariable('DXVK_LOG_PATH','Process') -eq $logsBefore) 'DXVK_LOG_PATH is restored in the parent process'
& $module {function script:Get-RendererRunningProcesses {@([pscustomobject]@{Id=98765;ProcessName='ContractsVRHost';Path='private host observation'})}}
Throws {Invoke-ContractsRendererTrial @common -Action Restore} 'Close Hitman Contracts'
Throws {Invoke-ContractsRendererTrial @common -Action Launch -LauncherPath $fakeLauncher} 'Close Hitman Contracts'
& $module {function script:Get-RendererRunningProcesses {@()}}
Invoke-ContractsRendererTrial @common -Action Restore | Out-Null
foreach($name in $untouched.Keys){Check ((Hash (Join-Path $game $name)) -eq $untouched[$name]) ("unrelated file remains untouched after all operations: $name")}

# A fresh installation uses system D3D8: none of these local files exists.
# Restore preserves that absence without copying another install's WineD3D.
$fresh=Join-Path $testRoot 'Fresh Native Game'
New-Item -ItemType Directory -Path $fresh | Out-Null
Copy-Item -LiteralPath $GameExe -Destination (Join-Path $fresh 'HitmanContracts.exe')
$freshCommon=@{GameDirectory=$fresh;BundleDirectory=$BundleDirectory}
$freshBackup=Join-Path $fresh '.contracts-vr-renderer-backup'
Invoke-ContractsRendererTrial @freshCommon -Action Original | Out-Null
Check (-not(Test-Path -LiteralPath $freshBackup)) 'fresh Original selection does not require or create a backup'
foreach($name in @('d3d8.dll','d3d9.dll','dxvk.conf')){Check (-not(Test-Path -LiteralPath (Join-Path $fresh $name))) ("fresh Original preserves system renderer absence: $name")}
foreach($orphan in @('d3d8.dll','d3d9.dll')){
    Copy-Item -LiteralPath (Join-Path $BundleDirectory $orphan) -Destination (Join-Path $fresh $orphan)
    Throws {Invoke-ContractsRendererTrial @freshCommon -Action Original} 'without the original backup'
    Check ((Hash (Join-Path $fresh $orphan)) -eq (Hash (Join-Path $BundleDirectory $orphan))) ('orphaned DXVK is never silently deleted: '+$orphan)
    Remove-Item -LiteralPath (Join-Path $fresh $orphan)
}
$configOnly=Join-Path $testRoot 'Original With Matching Config'
New-Item -ItemType Directory -Path $configOnly | Out-Null
Copy-Item -LiteralPath $GameExe -Destination (Join-Path $configOnly 'HitmanContracts.exe')
Copy-Item -LiteralPath (Join-Path $BundleDirectory 'dxvk.conf') -Destination (Join-Path $configOnly 'dxvk.conf')
$configOnlyCommon=@{GameDirectory=$configOnly;BundleDirectory=$BundleDirectory}
$configOnlyHash=Hash (Join-Path $configOnly 'dxvk.conf')
Invoke-ContractsRendererTrial @configOnlyCommon -Action Original | Out-Null
Check (-not(Test-Path -LiteralPath (Join-Path $configOnly '.contracts-vr-renderer-backup'))) 'matching config alone is not mistaken for installed DXVK binaries'
Check ((Hash (Join-Path $configOnly 'dxvk.conf')) -eq $configOnlyHash) 'Original preserves a matching user configuration without requiring a backup'
Invoke-ContractsRendererTrial @configOnlyCommon -Action Enable | Out-Null
Invoke-ContractsRendererTrial @configOnlyCommon -Action Original | Out-Null
Check ((Hash (Join-Path $configOnly 'dxvk.conf')) -eq $configOnlyHash) 'enable and restore preserve a matching pre-existing configuration'
foreach($name in @('d3d8.dll','d3d9.dll')){Check (-not(Test-Path -LiteralPath (Join-Path $configOnly $name))) ('matching configuration restore removes trial-only DLL: '+$name)}
Invoke-ContractsRendererTrial @freshCommon -Action Enable | Out-Null
$freshManifestPath=Join-Path $freshBackup 'manifest.json'
$freshManifestHash=Hash $freshManifestPath
$freshManifestBytes=[IO.File]::ReadAllBytes($freshManifestPath)
$freshManifest=Get-Content -LiteralPath $freshManifestPath -Raw | ConvertFrom-Json
Check ($freshManifest.gameExeSha256 -eq (Hash $GameExe)) 'manifest binds to the actual selected EXE rather than a global profile constant'
foreach($name in @('d3d8.dll','d3d9.dll','dxvk.conf')){
    $entry=@($freshManifest.files | Where-Object {$_.name -eq $name})[0]
    Check (-not $entry.existed -and -not $entry.originalSha256) ("original native renderer absence recorded: $name")
    Check (-not(Test-Path -LiteralPath (Join-Path $freshBackup ('originals\'+$name)))) ("no unrelated renderer backup fabricated: $name")
}
Invoke-ContractsRendererTrial @freshCommon -Action Original | Out-Null
foreach($name in @('d3d8.dll','d3d9.dll','dxvk.conf')){Check (-not(Test-Path -LiteralPath (Join-Path $fresh $name))) ("native system renderer restored by removing trial-only file: $name")}
Invoke-ContractsRendererTrial @freshCommon -Action Restore | Out-Null
Check ((Hash $freshManifestPath) -eq $freshManifestHash) 'native restore stays idempotent and never replaces the backup manifest'

if($SteamGameExe -and (Test-Path -LiteralPath $SteamGameExe -PathType Leaf)){
    # Private copies exercise the production allow-list without changing either installation.
    $steamHash=(Hash $SteamGameExe).ToLowerInvariant()
    Check ($steamHash -eq '189f8ce2e40603db1387266e960fcf102c479ad4de83d31b1cbfe3647b6cd702') 'Steam fixture uses the exact licensed EXE under review'
    Copy-Item -LiteralPath $SteamGameExe -Destination (Join-Path $fresh 'HitmanContracts.exe') -Force
    Throws {Invoke-ContractsRendererTrial @freshCommon -Action Preflight} 'belongs to another directory/build'
    Check ([Convert]::ToBase64String([IO.File]::ReadAllBytes($freshManifestPath)) -eq [Convert]::ToBase64String($freshManifestBytes)) 'another supported EXE cannot inherit or overwrite the old backup manifest'
    foreach($name in @('d3d8.dll','d3d9.dll','dxvk.conf')){Check (-not(Test-Path -LiteralPath (Join-Path $fresh $name))) ("cross-profile rejection leaves native files absent: $name")}

    $steam=Join-Path $testRoot 'Steam Library With Spaces'
    New-Item -ItemType Directory -Path $steam | Out-Null
    Copy-Item -LiteralPath $SteamGameExe -Destination (Join-Path $steam 'HitmanContracts.exe')
    $steamCommon=@{GameDirectory=$steam;BundleDirectory=$BundleDirectory}
    $steamPre=Invoke-ContractsRendererTrial @steamCommon -Action Preflight
    Check ($steamPre.gameExeSha256 -eq $steamHash -and $steamPre.gameProfile -eq 'steam-175') 'preflight reports the actual Steam EXE hash/profile'
    Invoke-ContractsRendererTrial @steamCommon -Action Enable | Out-Null
    $steamManifestPath=Join-Path $steam '.contracts-vr-renderer-backup\manifest.json'
    $steamManifest=Get-Content -LiteralPath $steamManifestPath -Raw | ConvertFrom-Json
    Check ($steamManifest.gameExeSha256 -eq $steamHash) 'Steam backup binds to Steam bytes, not the retail hash'
    foreach($entry in $steamManifest.files){Check (-not $entry.existed -and -not $entry.originalSha256) ("Steam backup preserves original absence: $($entry.name)")}
    Invoke-ContractsRendererTrial @steamCommon -Action Restore | Out-Null
    foreach($name in @('d3d8.dll','d3d9.dll','dxvk.conf')){Check (-not(Test-Path -LiteralPath (Join-Path $steam $name))) ("Steam restore returns to native system renderer: $name")}
}

$unknown=Join-Path $testRoot 'Unknown EXE'
New-Item -ItemType Directory -Path $unknown | Out-Null
$unknownExe=Join-Path $unknown 'HitmanContracts.exe'
Copy-Item -LiteralPath $GameExe -Destination $unknownExe
$unknownStream=[IO.File]::Open($unknownExe,[IO.FileMode]::Append,[IO.FileAccess]::Write)
try{$unknownStream.WriteByte(0x5A)}finally{$unknownStream.Dispose()}
Throws {Invoke-ContractsRendererTrial -GameDirectory $unknown -BundleDirectory $BundleDirectory -Action Enable} 'does not match a supported Contracts build'
Check (-not(Test-Path -LiteralPath (Join-Path $unknown '.contracts-vr-renderer-backup'))) 'unknown EXE rejection never creates or mutates a backup'
Write-Output ("Renderer trial: {0} checks passed; private files and private witness executable only; no game/input." -f $script:checks)
Write-Output ("Fixture retained at {0}" -f $testRoot)
