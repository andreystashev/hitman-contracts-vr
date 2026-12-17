param([Parameter(Mandatory=$true)][string]$ToolchainDirectory,[string]$On12Directory='')
$ErrorActionPreference='Stop'
$root=Split-Path (Split-Path $PSScriptRoot)
$cache=Join-Path $root '.cache-build/foreground-depth'
New-Item -ItemType Directory -Force $cache|Out-Null
$compiler=Join-Path $ToolchainDirectory 'bin/i686-w64-mingw32-clang++.exe'
$fixture=Join-Path $cache 'foreground-depth-test.exe'
& $compiler -std=c++17 -O2 -Wall -Wextra -Werror -static -municode -I "$root/src" "$root/tests/integration/foreground-depth-test.cpp" -o $fixture
if($LASTEXITCODE){throw 'Foreground GPU fixture compilation failed'}
$backends=@((Join-Path ([Environment]::GetFolderPath('SystemX86')) 'd3d8.dll'),(Join-Path $root '.cache-build/dxvk-3.1.1/contracts-x86/d3d8.dll'))
if($On12Directory){$backends+=(Join-Path $On12Directory 'd3d8.dll')}
$env:DXVK_LOG_PATH=$cache;$env:DXVK_SHADER_CACHE_PATH=$cache;$env:DXVK_HUD='0'
foreach($backend in $backends){
    if(-not(Test-Path -LiteralPath $backend -PathType Leaf)){throw "Foreground test backend missing: $backend"}
    & $fixture ([IO.Path]::GetFullPath($backend))
    if($LASTEXITCODE){throw "Foreground GPU/state/Reset regression failed: $backend"}
}
