param(
    [Parameter(Mandatory=$true)][string]$PackageDirectory,
    [string]$Version='0.1.0.17',
    [string]$OutputDirectory='dist-installer',
    [string]$Compiler='',
    [string]$Toolchain='',
    [switch]$Fixture,
    [switch]$Plan
)
$ErrorActionPreference='Stop'
$taskRoot=$PSScriptRoot
$taskRootItem=Get-Item -LiteralPath $taskRoot -Force
if($taskRootItem.Attributes -band [IO.FileAttributes]::ReparsePoint){
    $taskTargets=@($taskRootItem.Target)
    if($taskTargets.Count -ne 1 -or -not $taskTargets[0]){throw 'Cannot resolve the checkout directory link.'}
    $taskCanonicalRoot=if([IO.Path]::IsPathRooted($taskTargets[0])){$taskTargets[0]}else{Join-Path (Split-Path -Parent $taskRoot) $taskTargets[0]}
    $taskCanonicalRoot=[IO.Path]::GetFullPath($taskCanonicalRoot)
    if(-not (Test-Path -LiteralPath $taskCanonicalRoot -PathType Container) -or
       -not (Test-Path -LiteralPath (Join-Path $taskCanonicalRoot 'src/game/core/contracts_vr.cpp') -PathType Leaf)){
        throw 'The checkout directory link does not target Contracts VR sources.'
    }
    $taskRoot=$taskCanonicalRoot
}
. (Join-Path $taskRoot 'build/dependencies.ps1')
function Resolve-InstallerPath([string]$Path){
    if([IO.Path]::IsPathRooted($Path)){return [IO.Path]::GetFullPath($Path)}
    return [IO.Path]::GetFullPath((Join-Path $taskRoot $Path))
}
$PackageDirectory=Resolve-InstallerPath $PackageDirectory
$OutputDirectory=Resolve-InstallerPath $OutputDirectory
if(-not $Compiler){
    $taskCompiler=Get-Command ISCC.exe -ErrorAction SilentlyContinue
    if($taskCompiler){$Compiler=$taskCompiler.Source}
    else{
        $taskCandidates=@(Join-Path $taskRoot 'tools/InnoSetup/ISCC.exe')
        foreach($taskPrograms in @($env:ProgramFiles,${env:ProgramFiles(x86)})){
            if($taskPrograms){$taskCandidates+=Join-Path $taskPrograms 'Inno Setup 6/ISCC.exe';$taskCandidates+=Join-Path $taskPrograms 'Inno Setup 7/ISCC.exe'}
        }
        $Compiler=$taskCandidates|Where-Object {Test-Path -LiteralPath $_ -PathType Leaf}|Select-Object -First 1
    }
}
$Toolchain=Find-ContractsToolchain -Root $taskRoot -Directory $Toolchain
if($Version -notmatch '^\d+\.\d+\.\d+\.\d+$'){throw 'Version must have four numeric components.'}
$taskManifestPath=Join-Path $PackageDirectory 'build-manifest.json'
$taskRuntime=Get-Content -LiteralPath $taskManifestPath -Raw -Encoding UTF8|ConvertFrom-Json
if($taskRuntime.sourceCommit -notmatch '^[a-fA-F0-9]{40}$'){throw 'Package has no source commit.'}
if($taskRuntime.installerVersion -and $taskRuntime.installerVersion -ne $Version){throw 'Installer version differs from runtime manifest.'}
if($Plan){
    [ordered]@{version=$Version;package=$PackageDirectory;sourceCommit=$taskRuntime.sourceCommit;compiler=$Compiler;toolchain=$Toolchain;output=$OutputDirectory;fixture=[bool]$Fixture;writesFiles=$false}|ConvertTo-Json
    return
}
if(-not $Compiler -or -not(Test-Path -LiteralPath $Compiler -PathType Leaf)){throw 'Inno Setup compiler not found. Pass -Compiler <ISCC.exe>.'}
if(-not $Toolchain){throw 'LLVM-MinGW not found. Pass -Toolchain or set VR_TOOLCHAIN.'}
$taskClang=Join-Path $Toolchain 'bin/x86_64-w64-mingw32-clang++.exe'
if(-not(Test-Path -LiteralPath $taskClang -PathType Leaf)){throw 'LLVM-MinGW compiler not found. Pass -Toolchain <folder>.'}
& powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $taskRoot 'tests/installer/cleanup-previous-install-test.ps1')
if($LASTEXITCODE -ne 0){throw 'Previous-installation cleanup verification failed.'}
$taskStamp=[DateTime]::UtcNow.ToString('yyyyMMdd-HHmmss-fff')+'-'+$PID
$taskStage=Join-Path $taskRoot ('.cache-build/installer-'+$taskStamp)
$taskPayload=Join-Path $taskStage 'payload'
$taskGuard=Join-Path $taskStage 'ContractsVRSetupGuard.exe'
$taskPublished=Join-Path $OutputDirectory ($Version+'-'+$taskStamp)
New-Item -ItemType Directory -Path $taskStage,$taskPublished|Out-Null
& $taskClang -std=c++17 -O2 -Wall -Wextra -Werror -static -municode (Join-Path $taskRoot 'installer/contracts_installer_guard.cpp') -o $taskGuard
if($LASTEXITCODE){throw 'Installer preflight helper compilation failed.'}
& python -X utf8 (Join-Path $taskRoot 'scripts/stage-installer.py') --root $taskRoot --package $PackageDirectory --guard $taskGuard --output $taskPayload --version $Version
if($LASTEXITCODE){throw 'Installer payload staging failed.'}
$taskCompileArgs=@('/Qp',('/DPayloadDir='+$taskPayload),('/DModVersion='+$Version),('/DOutputDir='+$taskPublished))
if($Fixture){$taskCompileArgs+='/DInstallerSmoke=1'}
$taskCompileArgs+=Join-Path $taskRoot 'installer/ContractsVR.iss'
& $Compiler @taskCompileArgs
if($LASTEXITCODE){throw 'Inno Setup compilation failed.'}
$taskInstaller=Join-Path $taskPublished ('ContractsVR-'+$Version+'-Setup.exe')
$taskReport=[ordered]@{schemaVersion=1;product='Contracts VR';version=$Version;sourceCommit=$taskRuntime.sourceCommit;sourceDirty=[bool]$taskRuntime.sourceDirty;
    installerSourceCommit=(& git -C $taskRoot rev-parse HEAD).Trim();installerSourceDirty=(@(& git -C $taskRoot status --porcelain).Count -ne 0);
    fixture=[bool]$Fixture;installer=(Split-Path -Leaf $taskInstaller);installerSha256=(Get-FileHash -LiteralPath $taskInstaller -Algorithm SHA256).Hash.ToLowerInvariant();
    payloadManifestSha256=(Get-FileHash -LiteralPath (Join-Path $taskPayload 'payload-manifest.json') -Algorithm SHA256).Hash.ToLowerInvariant();
    payload=$taskPayload;installerPath=$taskInstaller;createdUtc=[DateTime]::UtcNow.ToString('o')}
$taskReport|ConvertTo-Json -Depth 5|Set-Content -LiteralPath (Join-Path $taskPublished 'installer-build.json') -Encoding UTF8
Write-Output ('Installer ready: '+$taskInstaller)
Write-Output ('Payload: '+$taskPayload)
