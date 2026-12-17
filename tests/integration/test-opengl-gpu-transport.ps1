param([Parameter(Mandatory=$true)][string]$ToolchainDirectory)
$ErrorActionPreference='Stop'
$root=Split-Path (Split-Path $PSScriptRoot)
$cache=Join-Path $root '.cache-build'
New-Item -ItemType Directory -Force $cache | Out-Null
foreach($target in @(@{Name='x86';Arch='i686'},@{Name='x64';Arch='x86_64'})){
    $compiler=Join-Path $ToolchainDirectory ("bin/$($target.Arch)-w64-mingw32-clang++.exe")
    & $compiler -std=c++17 -O2 -Wall -Wextra -Werror -static -municode -I "$root/src" "$root/tests/integration/opengl-gpu-transport-test.cpp" -o "$cache/opengl-gpu-transport-$($target.Name).exe" -ld3d11 -ldxgi -lopengl32 -lgdi32 -luser32
    if($LASTEXITCODE -ne 0){throw "GPU transport $($target.Name) fixture build failed"}
}
& "$cache/opengl-gpu-transport-x86.exe" "$cache/opengl-gpu-transport-x64.exe"
if($LASTEXITCODE -ne 0){throw 'Actual x86 WGL -> x64 D3D11 GPU transport test failed'}
