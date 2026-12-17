param([Parameter(Mandatory=$true)][string]$ToolchainDirectory,
      [string]$RendererDirectory)
$ErrorActionPreference='Stop'
$root=Split-Path (Split-Path $PSScriptRoot)
$cache=Join-Path $root '.cache-build/on12-test'
New-Item -ItemType Directory -Force $cache|Out-Null
if(-not $RendererDirectory){$RendererDirectory=Join-Path $root '.cache-build/on12/renderer'}
if(-not(Test-Path "$RendererDirectory/d3d8.dll")){throw 'Build the On12 renderer first.'}
& "$RendererDirectory/CheckOn12.exe"
if($LASTEXITCODE){throw 'On12 prerequisites failed on this test machine'}
$bin=Join-Path $ToolchainDirectory 'bin'
$objects=@()
foreach($name in @('buffer','hook','trampoline','hde/hde32')){
    $obj=Join-Path $cache ($name.Replace('/','-')+'.obj')
    & "$bin/i686-w64-mingw32-clang.exe" -O2 -c "$root/vendor/minhook/src/$name.c" -o $obj
    if($LASTEXITCODE){throw 'MinHook fixture compilation failed'}
    $objects+=$obj
}
$flags=@('-std=c++17','-O2','-Wall','-Wextra','-Werror','-static','-municode','-DCONTRACTS_HOST_FIXTURE=1','-I',"$root/src",'-I',"$root/vendor",'-I',"$root/vendor/minhook/include")
$libs=@('-ld3d11','-ldxgi','-lopengl32','-lgdi32','-luser32','-luuid')
& "$bin/i686-w64-mingw32-clang++.exe" @flags "$root/tests/integration/on12-streaming-buffer-test.cpp" -o "$cache/stream-render.exe" -luser32
if($LASTEXITCODE){throw 'Streaming GPU fixture compilation failed'}
& "$cache/stream-render.exe" ([IO.Path]::GetFullPath("$RendererDirectory/d3d8.dll"))
if($LASTEXITCODE){throw 'Streaming actual GPU fixture failed'}
& "$bin/i686-w64-mingw32-clang++.exe" @flags "$root/tests/integration/on12-transport-test.cpp" "$root/src/game/render/contracts_on12_capture.cpp" @objects -o "$cache/producer.exe" @libs
if($LASTEXITCODE){throw 'On12 x86 fixture compilation failed'}
& "$bin/x86_64-w64-mingw32-clang++.exe" @flags "$root/tests/integration/on12-transport-test.cpp" -o "$cache/consumer.exe" @libs
if($LASTEXITCODE){throw 'On12 x64 fixture compilation failed'}
& "$cache/producer.exe" "$cache/consumer.exe" ([IO.Path]::GetFullPath("$RendererDirectory/d3d8.dll"))
if($LASTEXITCODE){throw 'On12 actual-device transport fixture failed'}
& "$bin/i686-w64-mingw32-clang++.exe" @flags "$root/tests/integration/on12-stereo-pair-test.cpp" "$root/src/game/render/contracts_on12_renderer.cpp" -o "$cache/pair-producer.exe" @libs
if($LASTEXITCODE){throw 'On12 pair producer compilation failed'}
& "$bin/x86_64-w64-mingw32-clang++.exe" @flags "$root/tests/integration/on12-stereo-pair-test.cpp" -o "$cache/pair-consumer.exe" @libs
if($LASTEXITCODE){throw 'On12 pair host compilation failed'}
& "$cache/pair-producer.exe" "$cache/pair-consumer.exe"
if($LASTEXITCODE){throw 'On12 coherent stereo pair fixture failed'}
