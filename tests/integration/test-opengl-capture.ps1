param([Parameter(Mandatory=$true)][string]$ToolchainDirectory)
$ErrorActionPreference='Stop'
$root=Split-Path (Split-Path $PSScriptRoot)
$compiler=Join-Path $ToolchainDirectory 'bin/i686-w64-mingw32-clang++.exe'
$cache=Join-Path $root '.cache-build'
New-Item -ItemType Directory -Force $cache | Out-Null
$library=Join-Path $cache 'opengl-capture-test.dll'
$test=Join-Path $cache 'opengl-capture-runtime-test.exe'
& $compiler -std=c++17 -O2 -Wall -Wextra -Werror -static -shared -I "$root/src" "$root/src/game/render/opengl_capture.cpp" "$root/tests/integration/opengl-capture-test-exports.cpp" -o $library -lopengl32 -lgdi32 -luser32 -ld3d11 -ldxgi
if($LASTEXITCODE -ne 0){throw 'OpenGL fixture DLL build failed'}
& $compiler -std=c++17 -O2 -Wall -Wextra -Werror -static -I "$root/src" "$root/tests/integration/opengl-capture-runtime-test.cpp" -o $test -lopengl32 -lgdi32 -luser32 -ld3d11 -ldxgi
if($LASTEXITCODE -ne 0){throw 'OpenGL fixture build failed'}
& (Join-Path $PSScriptRoot 'test-opengl-gpu-transport.ps1') -ToolchainDirectory $ToolchainDirectory
if($LASTEXITCODE -ne 0){throw 'GPU transport tests failed'}
& $test $library (Join-Path $cache 'opengl-gpu-transport-x64.exe')
if($LASTEXITCODE -ne 0){throw 'OpenGL real-context test failed'}
