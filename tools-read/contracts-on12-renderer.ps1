param([ValidateSet('Enable','Restore')][string]$Action='Restore',
      [string]$GameDirectory,[string]$BundleDirectory)
$ErrorActionPreference='Stop'
Set-StrictMode -Version 2
if(-not $GameDirectory){
    $configuration=Join-Path (Split-Path $PSScriptRoot) 'launcher.ini'
    $selectedExe=$null;$inside=$false
    foreach($line in (Get-Content -LiteralPath $configuration)){
        if($line.Trim() -match '^\[([^\]]+)\]'){$inside=$Matches[1] -ieq 'Launcher';continue}
        if($inside -and $line -match '^\s*GameExe\s*=(.*)$'){$selectedExe=$Matches[1].Trim().Trim('"');break}
    }
    if(-not $selectedExe -or $selectedExe -notmatch '^(?:[A-Za-z]:[\\/]|\\\\)' -or [IO.Path]::GetFileName($selectedExe) -ine 'HitmanContracts.exe'){throw 'Select HitmanContracts.exe in Contracts VR settings first.'}
    $GameDirectory=[IO.Path]::GetDirectoryName([IO.Path]::GetFullPath($selectedExe))
}
function Hash([string]$Path){if(Test-Path -LiteralPath $Path -PathType Leaf){(Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash.ToLowerInvariant()}}
function Stopped {
    if(@(Get-Process HitmanContracts,ContractsPerf,ContractsVRHost,ContractsOpenXRHost -ErrorAction SilentlyContinue).Count){throw 'Close Contracts and its VR host before switching renderer.'}
}
function Json([string]$Path,$Value){
    $temporary=$Path+'.tmp'
    [IO.File]::WriteAllText($temporary,($Value|ConvertTo-Json -Depth 6),(New-Object Text.UTF8Encoding($false)))
    Move-Item -LiteralPath $temporary -Destination $Path -Force
}
$game=(Resolve-Path -LiteralPath $GameDirectory).Path.TrimEnd('\')
$exeHash=Hash (Join-Path $game 'HitmanContracts.exe')
if($exeHash -notin @('51a17df39de3d725484c6b4b4a96bf0d45b4ab6e82effc80230e58ca7859f09d','189f8ce2e40603db1387266e960fcf102c479ad4de83d31b1cbfe3647b6cd702')){throw 'Unsupported Contracts executable.'}
$backup=Join-Path $game '.contracts-vr-on12-backup'
$manifestPath=Join-Path $backup 'original.json'
$statePath=Join-Path $backup 'active.json'
$target=Join-Path $game 'd3d8.dll'
$original=Join-Path $backup 'd3d8.original.dll'
if((Test-Path -LiteralPath $target) -and ((Get-Item -LiteralPath $target -Force).Attributes -band [IO.FileAttributes]::ReparsePoint)){throw 'Renderer DLL is a link; it was left untouched.'}
$manifest=$null;$state=$null
if(Test-Path -LiteralPath $manifestPath){
    $manifest=Get-Content -LiteralPath $manifestPath -Raw|ConvertFrom-Json
    if($manifest.schema -ne 1 -or $manifest.gameDirectory -ne $game -or $manifest.gameExeSha256 -ne $exeHash){throw 'On12 backup belongs to another directory/build.'}
    if($manifest.existed -and ((Hash $original) -ne $manifest.sha256)){throw 'Original On12 backup is missing or changed.'}
    # Windows PowerShell 5 serializes AutomationNull from a no-output Hash
    # call as {} inside a dictionary. Accept only that exact legacy empty
    # object for an absent original, without changing the immutable backup.
    $legacyEmptyHash=$manifest.sha256 -is [pscustomobject] -and @($manifest.sha256.PSObject.Properties).Count -eq 0
    if(-not $manifest.existed -and $manifest.sha256 -and -not $legacyEmptyHash){throw 'Invalid original-absence record.'}
}
if(Test-Path -LiteralPath $statePath){
    if(-not $manifest){throw 'On12 active state has no original backup.'}
    $state=Get-Content -LiteralPath $statePath -Raw|ConvertFrom-Json
    if($state.schema -ne 1 -or @($state.allowedHashes|Where-Object {$_ -notmatch '^[0-9a-f]{64}$'}).Count){throw 'Invalid On12 active state.'}
}
if($Action -eq 'Restore' -and -not $manifest){return}
Stopped
if($Action -eq 'Restore' -and (-not $state -or @($state.allowedHashes).Count -eq 0)){return}
$current=Hash $target
$originalHash=if($manifest -and $manifest.existed){$manifest.sha256}else{$null}
if($manifest -and $current -ne $originalHash -and (-not $state -or $current -notin @($state.allowedHashes))){
    throw 'Renderer changed outside the On12 preview; it was left untouched.'
}
if($Action -eq 'Restore'){
    # A restored, inactive preview must not reject a subsequently selected DXVK.
    if(-not $state -or @($state.allowedHashes).Count -eq 0){return}
    if($current -ne $originalHash){
        if($manifest.existed){Copy-Item -LiteralPath $original -Destination $target -Force}
        elseif(Test-Path -LiteralPath $target){Remove-Item -LiteralPath $target -Force}
        if((Hash $target) -ne $originalHash){throw 'On12 restore verification failed.'}
    }
    Json $statePath ([ordered]@{schema=1;allowedHashes=@()})
    return
}
if(-not $BundleDirectory){throw 'The checked On12 bundle is required.'}
$bundle=(Resolve-Path -LiteralPath $BundleDirectory).Path
$bundleManifest=Get-Content -LiteralPath (Join-Path $bundle 'provenance.json') -Raw|ConvertFrom-Json
if($bundleManifest.schemaVersion -ne 1 -or $bundleManifest.backend -ne 'd3d8to9-microsoft-d3d9on12' -or @($bundleManifest.files).Count -ne 1 -or $bundleManifest.files[0].file -ne 'd3d8.dll'){throw 'Invalid On12 bundle manifest.'}
$source=Join-Path $bundle 'd3d8.dll';$installedHash=Hash $source
if(-not $installedHash -or $installedHash -ne $bundleManifest.files[0].sha256){throw 'On12 bundle checksum failed.'}
$bytes=[IO.File]::ReadAllBytes($source);$pe=[BitConverter]::ToInt32($bytes,0x3c)
if($bytes.Length -lt 256 -or $pe -lt 0 -or $pe -gt $bytes.Length-6 -or [BitConverter]::ToUInt32($bytes,$pe) -ne 0x4550 -or [BitConverter]::ToUInt16($bytes,$pe+4) -ne 0x14c){throw 'On12 renderer must be PE32 x86.'}
if(-not $manifest){
    if(Test-Path -LiteralPath $backup){if(@(Get-ChildItem -LiteralPath $backup -Force).Count){throw 'Unowned On12 backup directory; no files were overwritten.'}}
    if($current -eq $installedHash){throw 'On12 is present without an original backup.'}
    New-Item -ItemType Directory -Force $backup|Out-Null
    if($current){Copy-Item -LiteralPath $target -Destination $original;if((Hash $original) -ne $current){throw 'Original backup verification failed.'}}
    $manifest=[ordered]@{schema=1;gameDirectory=$game;gameExeSha256=$exeHash;existed=[bool]$current;sha256=$null}
    if($current){$manifest.sha256=[string]$current}
    Json $manifestPath $manifest
}
# An inactive backup may see a legitimate renderer switch. It must be restored
# to its original base by the DXVK manager before enabling On12 again.
$originalHash=if($manifest.existed){$manifest.sha256}else{$null}
if($current -ne $originalHash -and (-not $state -or $current -notin @($state.allowedHashes))){throw 'Restore Original before enabling On12.'}
$staged=Join-Path $backup 'd3d8.next.dll';$previous=Join-Path $backup 'd3d8.previous.dll'
if(Test-Path -LiteralPath $staged){Remove-Item -LiteralPath $staged -Force}
if(Test-Path -LiteralPath $previous){throw 'An interrupted On12 transaction needs recovery before replacing its backup.'}
Copy-Item -LiteralPath $source -Destination $staged
if((Hash $staged) -ne $installedHash){throw 'Staged On12 checksum failed.'}
Stopped
if((Hash $target) -ne $current){throw 'Renderer changed during staging.'}
$allowed=@($installedHash);if($state){$allowed+=@($state.allowedHashes)}
Json $statePath ([ordered]@{schema=1;allowedHashes=@($allowed|Select-Object -Unique)})
try{
    if($current){[IO.File]::Replace($staged,$target,$previous,$true)}else{[IO.File]::Move($staged,$target)}
    if((Hash $target) -ne $installedHash){throw 'Installed On12 checksum failed.'}
    Json $statePath ([ordered]@{schema=1;allowedHashes=@($installedHash)})
    if(Test-Path -LiteralPath $previous){Remove-Item -LiteralPath $previous -Force}
}catch{
    if((Hash $previous) -eq $current -and $current){Copy-Item -LiteralPath $previous -Destination $target -Force;Remove-Item -LiteralPath $previous -Force}
    if((Hash $target) -ne $current){throw 'On12 switch failed; transaction backups were retained for recovery.'}
    if($state){Json $statePath $state}else{Json $statePath ([ordered]@{schema=1;allowedHashes=@()})}
    throw
}finally{if(Test-Path -LiteralPath $staged){Remove-Item -LiteralPath $staged -Force}}
