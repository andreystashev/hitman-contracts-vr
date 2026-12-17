param([Parameter(Mandatory=$true)][string]$OutputDirectory,[string]$SourceRoot,[string]$Archive)
$ErrorActionPreference='Stop'
if(-not $SourceRoot){$SourceRoot=Split-Path $PSScriptRoot}
$root=(Resolve-Path -LiteralPath $SourceRoot).Path
$output=[IO.Path]::GetFullPath($OutputDirectory)
New-Item -ItemType Directory -Path $output -Force | Out-Null
foreach($name in @('Launch-Contracts-VR-DXVK.cmd','Restore-Contracts-WineD3D.cmd')){
    Copy-Item -LiteralPath (Join-Path $root $name) -Destination (Join-Path $output $name) -Force
}
$scripts=Join-Path $output 'tools-read'
New-Item -ItemType Directory -Path $scripts -Force | Out-Null
foreach($name in @('contracts-renderer-trial.ps1','contracts-renderer-trial.psm1')){
    Copy-Item -LiteralPath (Join-Path (Join-Path $root 'tools-read') $name) -Destination (Join-Path $scripts $name) -Force
}
$bundle=Join-Path $root '.cache-build\dxvk-3.1.1\contracts-x86'
$archiveHash='40565b4a724aadc4433fa4e010b4b23916d9b1f1baeee64e17186db94f54e608'
if($Archive){
    $Archive=(Resolve-Path -LiteralPath $Archive).Path
    if((Get-FileHash -LiteralPath $Archive -Algorithm SHA256).Hash -ine $archiveHash){
        throw 'The archive does not match the pinned DXVK 3.1.1 release.'
    }
    $extract=Join-Path $root '.cache-build/dxvk-3.1.1/upstream'
    New-Item -ItemType Directory -Path $extract,$bundle -Force | Out-Null
    & tar.exe -xf $Archive -C $extract 'dxvk-3.1.1/x32/d3d8.dll' 'dxvk-3.1.1/x32/d3d9.dll'
    if($LASTEXITCODE){throw 'Could not extract the x86 DXVK wrappers.'}
    foreach($name in @('d3d8.dll','d3d9.dll')){
        Copy-Item -LiteralPath (Join-Path $extract ('dxvk-3.1.1/x32/'+$name)) -Destination $bundle -Force
    }
    $config="d3d9.presentInterval = 0`nd3d8.batching = False`n"
    [IO.File]::WriteAllText((Join-Path $bundle 'dxvk.conf'),$config,[Text.Encoding]::ASCII)
    $license=[IO.File]::ReadAllText((Join-Path $root 'licenses/DXVK-LICENSE.txt')).Replace("`r`n","`n")
    [IO.File]::WriteAllText((Join-Path $bundle 'LICENSE'),$license,(New-Object Text.UTF8Encoding($false)))
}

$expected=[ordered]@{
    'd3d8.dll'='9152ba43386e756790a66f61cdcee01b3287d156d4161c7456d816faa82fc364'
    'd3d9.dll'='265888c31ca78dffa290c39cb7e50bfb02762590e41927906e46fb32f01497fa'
    'dxvk.conf'='fb7a92abe57007512c0e847a9386f569077fc9211da1f58a19707a2f746df612'
    'LICENSE'='a5cb1a6ded7d2d7e92d550ba28edd21be2d1d4044662b399887351023e30ce64'
}
$missing=@($expected.Keys | Where-Object {-not(Test-Path -LiteralPath (Join-Path $bundle $_) -PathType Leaf)})
if($missing.Count){
    Write-Host ('DXVK trial bundle unavailable: missing verified cache files '+($missing -join ', ')+'. No network download was attempted.')
    return
}
foreach($name in $expected.Keys){
    if((Get-FileHash -LiteralPath (Join-Path $bundle $name) -Algorithm SHA256).Hash.ToLowerInvariant() -ne $expected[$name]){
        throw "DXVK packaging stopped: unverified cache file $name"
    }
}
$target=Join-Path $output 'renderer-dxvk-x86'
New-Item -ItemType Directory -Path $target -Force | Out-Null
foreach($name in $expected.Keys){Copy-Item -LiteralPath (Join-Path $bundle $name) -Destination (Join-Path $target $name) -Force}
$provenance=[ordered]@{
    release='DXVK 3.1.1'
    source='https://github.com/doitsujin/dxvk/releases/tag/v3.1.1'
    licenseSource='https://raw.githubusercontent.com/doitsujin/dxvk/v3.1.1/LICENSE'
    archiveSha256=$archiveHash
    architecture='x86'
    files=$expected
    purpose='Optional reversible game renderer trial. Packaging does not install or launch it.'
}
[IO.File]::WriteAllText((Join-Path $target 'provenance.json'),($provenance | ConvertTo-Json -Depth 5),(New-Object Text.UTF8Encoding($false)))
Write-Host 'Packaged verified x86 DXVK DLLs/config/license and reversible trial launch/restore scripts.'
