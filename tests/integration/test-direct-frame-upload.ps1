param([Parameter(Mandatory=$true)][string]$ToolchainDirectory,[ValidateSet('both','original','dxvk')][string]$Backend='both')
$ErrorActionPreference='Stop'
$root=Split-Path (Split-Path $PSScriptRoot)
$cache=Join-Path $root '.cache-build/direct-frame-upload'
New-Item -ItemType Directory -Force $cache | Out-Null
$bin=Join-Path $ToolchainDirectory 'bin'
$objects=@()
foreach($source in @('buffer','hook','trampoline','hde/hde32')){
    $object=Join-Path $cache (($source.Replace('/','-'))+'.obj')
    & "$bin/i686-w64-mingw32-clang.exe" -O2 -c "$root/vendor/minhook/src/$source.c" -o $object
    if($LASTEXITCODE -ne 0){throw 'Direct upload hook fixture compilation failed'}
    $objects+=$object
}
$flags=@('-std=c++17','-O2','-Wall','-Wextra','-Werror','-static','-municode','-DCONTRACTS_HOST_FIXTURE=1','-I',"$root/src",'-I',"$root/vendor",'-I',"$root/vendor/minhook/include")
$libraries=@('-ld3d11','-ldxgi','-lopengl32','-lgdi32','-luser32','-lbcrypt')
& "$bin/i686-w64-mingw32-clang++.exe" @flags "$root/tests/integration/direct-frame-upload-test.cpp" @objects -o "$cache/producer.exe" @libraries
if($LASTEXITCODE -ne 0){throw 'Direct upload x86 fixture compilation failed'}
& "$bin/x86_64-w64-mingw32-clang++.exe" @flags "$root/tests/integration/direct-frame-upload-test.cpp" -o "$cache/consumer.exe" @libraries
if($LASTEXITCODE -ne 0){throw 'Direct upload x64 fixture compilation failed'}
$backends=@()
if($Backend -ne 'dxvk'){$backends+=(Join-Path ([Environment]::GetFolderPath('SystemX86')) 'd3d8.dll')}
if($Backend -ne 'original'){$backends+=(Join-Path $root '.cache-build/dxvk-3.1.1/contracts-x86/d3d8.dll')}
$env:DXVK_LOG_PATH=$cache
$env:DXVK_SHADER_CACHE_PATH=$cache
$env:DXVK_HUD='0'
foreach($backendPath in $backends){
    if(-not(Test-Path -LiteralPath $backendPath)){throw "Required direct upload backend fixture missing: $backendPath"}
    & "$cache/producer.exe" "$cache/consumer.exe" ([IO.Path]::GetFullPath($backendPath))
    if($LASTEXITCODE -ne 0){throw "Direct frame upload test failed: $backendPath"}
    & "$cache/producer.exe" "$cache/consumer.exe" ([IO.Path]::GetFullPath($backendPath)) --lockable
    if($LASTEXITCODE -ne 0){throw "Lockable direct/fallback frame upload test failed: $backendPath"}
}
& "$bin/i686-w64-mingw32-clang++.exe" @flags "$root/tests/integration/cpu-stereo-pair-test.cpp" -o "$cache/pair-producer.exe" @libraries
if($LASTEXITCODE -ne 0){throw 'CPU pair x86 fixture compilation failed'}
& "$bin/x86_64-w64-mingw32-clang++.exe" @flags "$root/tests/integration/cpu-stereo-pair-test.cpp" -o "$cache/pair-consumer.exe" @libraries
if($LASTEXITCODE -ne 0){throw 'CPU pair x64 fixture compilation failed'}
& "$cache/pair-producer.exe" "$cache/pair-consumer.exe"
if($LASTEXITCODE -ne 0){throw 'CPU coherent stereo pair fixture failed'}
if($Backend -ne 'original'){
    & "$bin/i686-w64-mingw32-clang++.exe" @flags "$root/tests/integration/dxvk-gpu-bridge-test.cpp" "$root/src/game/render/contracts_dxvk_capture.cpp" -o "$cache/dxvk-gpu-bridge.exe" @libraries -luuid
    if($LASTEXITCODE -ne 0){throw 'DXVK GPU bridge fixture compilation failed'}
    & "$cache/dxvk-gpu-bridge.exe" (Join-Path $root '.cache-build/dxvk-3.1.1/contracts-x86/d3d8.dll')
    if($LASTEXITCODE -ne 0){throw 'DXVK GPU bridge fixture failed'}
}
