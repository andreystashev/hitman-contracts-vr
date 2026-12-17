param([Parameter(Mandatory=$true)][string]$ToolchainDirectory,
      [Parameter(Mandatory=$true)][string]$OutputDirectory,[switch]$DiagnosticProfile)
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot
$vendor=Join-Path $root 'vendor/d3d8to9'
$compiler=Join-Path $ToolchainDirectory 'bin/i686-w64-mingw32-clang++.exe'
New-Item -ItemType Directory -Force $OutputDirectory|Out-Null
$sources=@(Get-ChildItem (Join-Path $vendor 'source') -Filter '*.cpp'|ForEach-Object FullName)
$diagnosticFlags=@();if($DiagnosticProfile){$diagnosticFlags+='-DCONTRACTS_RENDER_PROFILE=1'}
# Keep assertion locations relative to the source tree in distributed binaries.
& $compiler -std=c++17 -O2 "-ffile-prefix-map=$root=." -static -shared -DD3D8TO9NOLOG -DUNICODE -D_UNICODE @diagnosticFlags -Wno-delete-non-abstract-non-virtual-dtor -Wno-unknown-pragmas -I "$root/src" -I "$root/src/shared/graphics" -I "$root/src/game/render" @sources "$root/src/game/render/contracts_on12_renderer.cpp" "$vendor/res/d3d8.def" -o "$OutputDirectory/d3d8.dll" -ld3d9 -lgdi32 -luser32 -lshell32 -luuid '-Wl,--kill-at'
if($LASTEXITCODE){throw 'D3D8 -> Microsoft D3D9On12 renderer compilation failed.'}
& $compiler -std=c++17 -O2 -Wall -Wextra -Werror -static -municode -I "$root/src" "$root/src/game/render/contracts_on12_probe.cpp" "$root/src/game/render/contracts_on12_renderer.cpp" -o "$OutputDirectory/CheckOn12.exe" -ld3d11 -ldxgi -luser32 -luuid
if($LASTEXITCODE){throw 'On12 prerequisite probe compilation failed.'}
Copy-Item "$vendor/LICENSE.md" "$OutputDirectory/LICENSE-d3d8to9.md" -Force
Copy-Item "$vendor/provenance.json" "$OutputDirectory/upstream.json" -Force
[ordered]@{schemaVersion=1;backend='d3d8to9-microsoft-d3d9on12';files=@([ordered]@{file='d3d8.dll';sha256=(Get-FileHash "$OutputDirectory/d3d8.dll" -Algorithm SHA256).Hash.ToLowerInvariant()})}|ConvertTo-Json -Depth 5|Set-Content "$OutputDirectory/provenance.json" -Encoding UTF8
