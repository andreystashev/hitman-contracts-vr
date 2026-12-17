param([Parameter(Mandatory=$true)][string]$LegacyGameExe,
    [Parameter(Mandatory=$true)][string]$SteamGameExe,
    [string]$BundleDirectory)
$ErrorActionPreference='Stop'
$root=Split-Path (Split-Path $PSScriptRoot)
if(-not $BundleDirectory){$BundleDirectory=Join-Path $root '.cache-build\dxvk-3.1.1\contracts-x86'}
$fixture=Join-Path $root ('.cache-build\renderer-selection-tests\'+[Guid]::NewGuid().ToString('N'))
$package=Join-Path $fixture 'Package With Spaces'
$scripts=Join-Path $package 'tools-read'
New-Item -ItemType Directory -Path $scripts -Force | Out-Null
foreach($name in @('contracts-renderer-trial.ps1','contracts-renderer-trial.psm1')){
    Copy-Item -LiteralPath (Join-Path $root ('tools-read/'+$name)) -Destination (Join-Path $scripts $name)
}
$cli=Join-Path $scripts 'contracts-renderer-trial.ps1'
$configuration=Join-Path $package 'launcher.ini'
$legacy=Join-Path $fixture 'Legacy Game'
$steam=Join-Path $fixture 'Steam Game'
foreach($game in @($legacy,$steam)){New-Item -ItemType Directory -Path $game | Out-Null}
Copy-Item -LiteralPath $LegacyGameExe -Destination (Join-Path $legacy 'HitmanContracts.exe')
Copy-Item -LiteralPath $SteamGameExe -Destination (Join-Path $steam 'HitmanContracts.exe')
$script:checks=0
function Check([bool]$Value,[string]$Message){$script:checks++;if(-not $Value){throw "FAIL: $Message"}}
function Reject([scriptblock]$Code,[string]$Pattern){
    $caught=$false
    try{& $Code | Out-Null}catch{if($_.Exception.Message -notlike ('*'+$Pattern+'*')){throw};$caught=$true}
    Check $caught ('Expected rejection: '+$Pattern)
}
function Configure([string]$Text,[Text.Encoding]$Encoding){[IO.File]::WriteAllText($configuration,$Text,$Encoding)}
function Preflight{& $cli -Action Preflight -BundleDirectory $BundleDirectory}
Configure ("[Launcher]`r`nGameExe="+(Join-Path $legacy 'HitmanContracts.exe')+"`r`n") ([Text.Encoding]::Unicode)
$pre=Preflight
Check ($pre.gameDirectory -eq $legacy -and $pre.gameProfile -eq 'retail-174') 'UTF-16 launcher selection targets the legacy private game'
Configure ("[Other]`nGameExe=X:\ignored\HitmanContracts.exe`n[Launcher]`nGameExe="+(Join-Path $steam 'HitmanContracts.exe')+"`n") ([Text.UTF8Encoding]::new($true))
$pre=Preflight
Check ($pre.gameDirectory -eq $steam -and $pre.gameProfile -eq 'steam-175') 'UTF-8 BOM selection targets Steam and ignores keys in other sections'
$pre=& $cli -Action Preflight -BundleDirectory $BundleDirectory -GameDirectory $legacy
Check ($pre.gameDirectory -eq $legacy) 'explicit GameDirectory overrides the launcher selection'
Configure ("[launcher]`nGAMEEXE=`""+(Join-Path $steam 'HitmanContracts.exe')+"`"`n") ([Text.Encoding]::UTF8)
Check ((Preflight).gameDirectory -eq $steam) 'case-insensitive INI keys and quoted paths select the game'
Configure "[Launcher]`nGameExe=.\HitmanContracts.exe`n" ([Text.Encoding]::UTF8)
Reject {Preflight} 'absolute executable path'
Configure ("[Launcher]`nGameExe="+(Join-Path $steam 'Other.exe')+"`n") ([Text.Encoding]::UTF8)
Reject {Preflight} 'must name HitmanContracts.exe'
$unknown=Join-Path $fixture 'Unknown Game'
New-Item -ItemType Directory -Path $unknown | Out-Null
$unknownExe=Join-Path $unknown 'HitmanContracts.exe'
Copy-Item -LiteralPath $LegacyGameExe -Destination $unknownExe
$file=[IO.File]::Open($unknownExe,[IO.FileMode]::Append,[IO.FileAccess]::Write)
try{$file.WriteByte(0x5A)}finally{$file.Dispose()}
Configure ("[Launcher]`nGameExe="+$unknownExe+"`n") ([Text.Encoding]::UTF8)
Reject {Preflight} 'does not match a supported Contracts build'
$sentinel=Join-Path $fixture 'must-not-execute'
$payload='$([IO.File]::WriteAllText('''+$sentinel+''',''executed''))'
Configure ("[Launcher]`nGameExe="+(Join-Path $fixture ($payload+'\HitmanContracts.exe'))+"`n") ([Text.Encoding]::UTF8)
Reject {Preflight} 'GetFullPath'
Check (-not(Test-Path -LiteralPath $sentinel)) 'configured PowerShell syntax stays literal text'
Remove-Item -LiteralPath $configuration
Reject {Preflight} 'Choose HitmanContracts.exe in Contracts VR settings first'
foreach($game in @($legacy,$steam,$unknown)){
    Check (-not(Test-Path -LiteralPath (Join-Path $game '.contracts-vr-renderer-backup'))) 'entrypoint preflight never creates game backups'
    foreach($name in @('d3d8.dll','d3d9.dll','dxvk.conf')){
        Check (-not(Test-Path -LiteralPath (Join-Path $game $name))) ('entrypoint preflight never writes '+$name)
    }
}
Write-Output ("Renderer selection: {0} checks passed; preflight only; no game/input." -f $script:checks)
Write-Output ("Fixture retained at {0}" -f $fixture)
