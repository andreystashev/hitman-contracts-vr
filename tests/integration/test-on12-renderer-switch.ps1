param([Parameter(Mandatory=$true)][string]$BundleDirectory,
      [Parameter(Mandatory=$true)][string]$GameExe,
      [string]$PackageDirectory)
$ErrorActionPreference='Stop'
$root=Split-Path (Split-Path $PSScriptRoot)
$switch=Join-Path $root 'tools-read/contracts-on12-renderer.ps1'
$testRoot=Join-Path $root ('.cache-build/on12-switch-'+[Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Force $testRoot|Out-Null
$script:checks=0
function Check([bool]$Value,[string]$Why){$script:checks++;if(-not $Value){throw "On12 switch test: $Why"}}
function GetHash([string]$Path){if(Test-Path -LiteralPath $Path){(Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash}}
function Reject([scriptblock]$Code,[string]$Message){$caught=$false;try{& $Code}catch{$caught=$true};Check $caught $Message}
foreach($existed in @($false,$true)){
    $game=Join-Path $testRoot ('Game With Spaces '+$existed)
    New-Item -ItemType Directory -Force $game|Out-Null
    Copy-Item -LiteralPath $GameExe -Destination "$game/HitmanContracts.exe"
    if($existed){[IO.File]::WriteAllText("$game/d3d8.dll",'original fixture renderer')}
    [IO.File]::WriteAllText("$game/d3d9.dll",'unrelated existing D3D9')
    [IO.File]::WriteAllText("$game/dxvk.conf",'unrelated existing configuration')
    $original=GetHash "$game/d3d8.dll";$nine=GetHash "$game/d3d9.dll";$conf=GetHash "$game/dxvk.conf"
    & $switch -GameDirectory $game -Action Restore
    Check (-not(Test-Path "$game/.contracts-vr-on12-backup")) 'no-op restore creates no backup'
    & $switch -GameDirectory $game -BundleDirectory $BundleDirectory -Action Enable
    Check ((GetHash "$game/d3d8.dll") -eq (GetHash "$BundleDirectory/d3d8.dll")) 'selected On12 DLL installed exactly'
    Check ((GetHash "$game/d3d9.dll") -eq $nine -and (GetHash "$game/dxvk.conf") -eq $conf) 'D3D9 and DXVK configuration preserved'
    $backup="$game/.contracts-vr-on12-backup";$manifest=GetHash "$backup/original.json"
    & $switch -GameDirectory $game -BundleDirectory $BundleDirectory -Action Enable
    Check ((GetHash "$backup/original.json") -eq $manifest) 'repeated enable preserves original manifest'
    $lock=[IO.File]::Open("$game/d3d8.dll",[IO.FileMode]::Open,[IO.FileAccess]::Read,[IO.FileShare]::Read)
    try{Reject {& $switch -GameDirectory $game -BundleDirectory $BundleDirectory -Action Enable} 'locked DLL rejected'}finally{$lock.Dispose()}
    Check ((GetHash "$game/d3d8.dll") -eq (GetHash "$BundleDirectory/d3d8.dll")) 'failed replacement preserves active DLL'
    [IO.File]::WriteAllText("$game/d3d8.dll",'changed by another tool')
    Reject {& $switch -GameDirectory $game -Action Restore} 'unknown renderer never overwritten'
    Check ([IO.File]::ReadAllText("$game/d3d8.dll") -eq 'changed by another tool') 'unknown bytes preserved'
    Copy-Item "$BundleDirectory/d3d8.dll" "$game/d3d8.dll" -Force
    if($existed){
        [IO.File]::WriteAllText("$backup/d3d8.original.dll",'tampered backup')
        Reject {& $switch -GameDirectory $game -Action Restore} 'tampered original rejected'
        [IO.File]::WriteAllText("$backup/d3d8.original.dll",'original fixture renderer')
    }
    & $switch -GameDirectory $game -Action Restore
    Check ((GetHash "$game/d3d8.dll") -eq $original) 'exact original bytes or absence restored'
    Check ((GetHash "$backup/original.json") -eq $manifest) 'restoration keeps original manifest immutable'
    & $switch -GameDirectory $game -Action Restore
    Check ((GetHash "$game/d3d8.dll") -eq $original) 'restore is idempotent'
    [IO.File]::WriteAllText("$game/d3d8.dll",'later legitimate renderer')
    & $switch -GameDirectory $game -Action Restore
    Check ([IO.File]::ReadAllText("$game/d3d8.dll") -eq 'later legitimate renderer') 'inactive preview does not interfere with later renderers'
    Reject {& $switch -GameDirectory $game -BundleDirectory $BundleDirectory -Action Enable} 'unknown new renderer cannot replace the original backup'
    if($existed){[IO.File]::WriteAllText("$game/d3d8.dll",'original fixture renderer')}else{Remove-Item -LiteralPath "$game/d3d8.dll"}
    & $switch -GameDirectory $game -BundleDirectory $BundleDirectory -Action Enable
    & $switch -GameDirectory $game -Action Restore
    Check ((GetHash "$game/d3d8.dll") -eq $original) 'preview can be enabled after restoring the original base'
}
$fixturePackage=Join-Path $testRoot 'Selected Package'
New-Item -ItemType Directory -Force "$fixturePackage/tools-read"|Out-Null
Copy-Item -LiteralPath $switch -Destination "$fixturePackage/tools-read/contracts-on12-renderer.ps1"
"[Launcher]`r`nGameExe=$game\HitmanContracts.exe"|Set-Content "$fixturePackage/launcher.ini" -Encoding UTF8
& $switch -GameDirectory $game -BundleDirectory $BundleDirectory -Action Enable
& "$fixturePackage/tools-read/contracts-on12-renderer.ps1" -Action Restore
Check ((GetHash "$game/d3d8.dll") -eq $original) 'headset-free restore follows the explicitly selected launcher game'
if($PackageDirectory){
    $launcherFixture=Join-Path $root '.cache-build/contracts-launcher-runtime-test.exe'
    if(-not(Test-Path -LiteralPath $launcherFixture)){throw 'Build the launcher runtime fixture first.'}
    foreach($baseExists in @($false,$true)){
    $game=Join-Path $testRoot ('Production Game '+$baseExists)
    New-Item -ItemType Directory -Force $game|Out-Null
    Copy-Item -LiteralPath $GameExe -Destination "$game/HitmanContracts.exe"
    if($baseExists){[IO.File]::WriteAllText("$game/d3d8.dll",'production original fixture')}
    [IO.File]::WriteAllText("$game/d3d9.dll",'production D3D9 fixture')
    [IO.File]::WriteAllText("$game/dxvk.conf",'production config fixture')
    $original=GetHash "$game/d3d8.dll";$nine=GetHash "$game/d3d9.dll";$conf=GetHash "$game/dxvk.conf"
    foreach($renderer in @('original','dxvk','on12','dxvk','original','on12','original')){
        & $launcherFixture --renderer $PackageDirectory "$game/HitmanContracts.exe" $renderer
        if($LASTEXITCODE){throw "Production launcher renderer transition failed: $renderer"}
        $expected=if($renderer -eq 'on12'){GetHash "$BundleDirectory/d3d8.dll"}elseif($renderer -eq 'dxvk'){GetHash "$PackageDirectory/renderer-dxvk-x86/d3d8.dll"}else{$original}
        Check ((GetHash "$game/d3d8.dll") -eq $expected) "production launcher selects exact $renderer bytes"
        if($renderer -ne 'dxvk'){Check ((GetHash "$game/d3d9.dll") -eq $nine -and (GetHash "$game/dxvk.conf") -eq $conf) 'original D3D9/config retained after cross-renderer transition'}
    }
    $record=Get-Content -LiteralPath "$game/.contracts-vr-on12-backup/original.json" -Raw|ConvertFrom-Json
    Check ($baseExists -or $null -eq $record.sha256) 'production Windows PowerShell records true JSON null for absent originals'
    if(-not $baseExists){
        $record.sha256=[pscustomobject]@{}
        $record|ConvertTo-Json -Depth 6|Set-Content -LiteralPath "$game/.contracts-vr-on12-backup/original.json" -Encoding UTF8
        & $launcherFixture --renderer $PackageDirectory "$game/HitmanContracts.exe" on12
        if($LASTEXITCODE){throw 'Legacy empty-object absence record rejected on enable'}
        & $launcherFixture --renderer $PackageDirectory "$game/HitmanContracts.exe" original
        Check ($LASTEXITCODE -eq 0 -and -not(Test-Path -LiteralPath "$game/d3d8.dll")) 'legacy PowerShell empty-object record restores exact original absence'
    }
    }
    $rejected=Join-Path $testRoot 'RejectedOn12'
    New-Item -ItemType Directory -Force "$rejected/renderer-on12-x86"|Out-Null
    Copy-Item -LiteralPath $launcherFixture -Destination "$rejected/renderer-on12-x86/CheckOn12.exe"
    $before=GetHash "$game/d3d8.dll"
    # Windows PowerShell 5 turns redirected native stderr into an ErrorRecord.
    # This child is deliberately failing; inspect its exit code explicitly.
    $previousPreference=$ErrorActionPreference
    try{
        $ErrorActionPreference='SilentlyContinue'
        & $launcherFixture --renderer $rejected "$game/HitmanContracts.exe" on12 2>$null
        $rejectedExit=$LASTEXITCODE
    }finally{$ErrorActionPreference=$previousPreference}
    Check ($rejectedExit -ne 0 -and (GetHash "$game/d3d8.dll") -eq $before) 'failed On12 prerequisite leaves game renderer unchanged before installer access'
    Check ([IO.File]::ReadAllText("$rejected/ContractsVRLauncher.log").Contains('Rejected prerequisite fixture')) 'failed prerequisite preserves its diagnostic reason'
    $global:LASTEXITCODE=0 # The preceding nonzero exit was the expected negative fixture.
}
Write-Output "On12 reversible renderer switch: $script:checks checks passed; private game copies only."
