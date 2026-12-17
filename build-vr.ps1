param([int]$Jobs = 4, [string]$OutputDirectory = 'dist-vr-contracts-local', [string]$Version = '0.1.0.17', [switch]$CheckHeadset, [string]$ToolchainDirectory = '', [switch]$CheckOpenGL, [switch]$CheckDirectUpload, [switch]$CheckOn12, [switch]$CheckForegroundDepth,
      [string]$MetaSdkDirectory, [string]$SteamGameExe, [string]$LegacyGameExe, [string]$DxvkArchive)
$ErrorActionPreference = 'Stop'
if($Version -notmatch '^\d+\.\d+\.\d+\.\d+$' -or @($Version.Split('.')|Where-Object {[long]$_ -gt 65535}).Count){throw 'Invalid four-part release version.'}
$root = $PSScriptRoot
$taskRootItem = Get-Item -LiteralPath $root -Force
if($taskRootItem.Attributes -band [IO.FileAttributes]::ReparsePoint){
    $taskTargets = @($taskRootItem.Target)
    if($taskTargets.Count -ne 1 -or -not $taskTargets[0]){throw 'Cannot resolve the checkout directory link.'}
    $taskCanonicalRoot = if([IO.Path]::IsPathRooted($taskTargets[0])){$taskTargets[0]}else{Join-Path (Split-Path -Parent $root) $taskTargets[0]}
    $taskCanonicalRoot = [IO.Path]::GetFullPath($taskCanonicalRoot)
    if(-not (Test-Path -LiteralPath $taskCanonicalRoot -PathType Container) -or
       -not (Test-Path -LiteralPath (Join-Path $taskCanonicalRoot 'src/game/core/contracts_vr.cpp') -PathType Leaf)){
        throw 'The checkout directory link does not target Contracts VR sources.'
    }
    $root = $taskCanonicalRoot
}
. (Join-Path $root 'build/dependencies.ps1')
$toolchain=Find-ContractsToolchain -Root $root -Directory $ToolchainDirectory
if(-not $toolchain){throw 'LLVM-MinGW toolchain not found. Pass -ToolchainDirectory, set VR_TOOLCHAIN, or extract it into tools/. See README.md.'}
$metaInclude=Find-ContractsMetaInclude -Directory $MetaSdkDirectory
$steamExe=$SteamGameExe
$legacyExe=$LegacyGameExe
foreach($gameExe in @($steamExe,$legacyExe)){
    if($gameExe -and -not(Test-Path -LiteralPath $gameExe -PathType Leaf)){throw "Game fixture does not exist: $gameExe"}
}
$metaFlags=@()
if($metaInclude){$metaFlags=@('-DCONTRACTS_WITH_META_SDK=1','-I',$metaInclude)}
$dist = if([IO.Path]::IsPathRooted($OutputDirectory)){[IO.Path]::GetFullPath($OutputDirectory)}else{[IO.Path]::GetFullPath((Join-Path $root $OutputDirectory))}
$cache = Join-Path $root '.cache-build'
New-Item -ItemType Directory -Force $dist, "$cache\x86", "$cache\x64" | Out-Null

$bin = Join-Path $toolchain 'bin'
$clang32 = Join-Path $bin 'i686-w64-mingw32-clang++.exe'
$clang64 = Join-Path $bin 'x86_64-w64-mingw32-clang++.exe'
$cc32 = Join-Path $bin 'i686-w64-mingw32-clang.exe'
$cc64 = Join-Path $bin 'x86_64-w64-mingw32-clang.exe'
foreach($compiler in @($clang32,$clang64,$cc32,$cc64)){
    if(-not (Test-Path $compiler)){ throw "Missing compiler: $compiler" }
}

$src = Join-Path $root 'src'
$unitTests = Join-Path $root 'tests/unit'
$mh = Join-Path $root 'vendor\minhook'
$mhInclude = Join-Path $mh 'include'
$checkedSuites=0
if($CheckOn12){
    & (Join-Path $root 'build/build-on12-renderer.ps1') -ToolchainDirectory $toolchain -OutputDirectory (Join-Path $dist 'renderer-on12-x86')
    if($LASTEXITCODE){throw 'On12 renderer build failed'}
}

function CompileEach($cc, $sources, $objDir, $flags) {
    $objects = @()
    foreach($source in $sources){
        $obj = Join-Path $objDir (([IO.Path]::GetFileNameWithoutExtension($source)) + '.obj')
        & $cc @flags -c $source -o $obj 2>&1 | ForEach-Object { Write-Host "  $_" }
        if($LASTEXITCODE -ne 0){ throw "Compilation failed: $source" }
        $objects += $obj
    }
    return $objects
}

Write-Host "== ContractsVR.dll (x86 game module) =="
$mh32 = CompileEach $cc32 @("$mh\src\buffer.c","$mh\src\hook.c","$mh\src\trampoline.c","$mh\src\hde\hde32.c") "$cache\x86" @('-O2')
$gameSources=@(
    "$src\game\core\contracts_vr.cpp", "$src\game\camera\native_camera.cpp",
    "$src\game\hud\native_aim_ui.cpp", "$src\game\hud\native_ui.cpp",
    "$src\game\hud\native_briefing.cpp", "$src\game\hud\native_menu_navigation.cpp",
    "$src\game\character\native_hands.cpp", "$src\game\character\native_rig.cpp",
    "$src\game\character\native_head_skin.cpp", "$src\game\character\native_foreground_depth.cpp",
    "$src\game\weapons\native_aim_pose.cpp", "$src\game\weapons\native_weapon.cpp",
    "$src\game\interaction\native_interactions.cpp", "$src\game\weapons\native_scope.cpp",
    "$src\game\weapons\native_two_hand.cpp", "$src\game\hud\native_billboards.cpp",
    "$src\game\hud\native_reticle_trace.cpp", "$src\game\weapons\native_reload.cpp",
    "$src\game\weapons\native_reload_audio.cpp", "$src\game\weapons\native_melee.cpp",
    "$src\game\character\native_hands_mesh.cpp", "$src\game\interaction\native_visibility.cpp",
    "$src\game\render\d3d8_capture.cpp", "$src\game\render\contracts_on12_capture.cpp",
    "$src\game\render\contracts_dxvk_capture.cpp", "$src\game\render\contracts_wgc_capture.cpp",
    "$src\game\render\opengl_capture.cpp", "$src\game\core\vr_bridge.cpp",
    "$src\game\render\native_weather.cpp", "$src\game\hud\native_sprite_cache.cpp"
)
$mod32 = CompileEach $clang32 $gameSources "$cache\x86" @('-std=c++17','-O2','-Wall','-Wextra','-Werror','-I',$mhInclude,'-I',$src)
$damage32 = CompileEach $clang32 @("$src\game\weapons\native_damage_reaction.cpp") "$cache\x86" @('-std=c++17','-O2','-Wall','-Wextra','-Werror','-I',$mhInclude,'-I',$src)
& $clang32 ($mod32 + $damage32 + $mh32) -shared -static -o "$dist\ContractsVR.dll" -lbcrypt -lopengl32 -lgdi32 -ld3d11 -ldxgi -lole32 -luuid 2>&1 | ForEach-Object { Write-Host "  $_" }
if($LASTEXITCODE -ne 0){ throw "Link failed: ContractsVR.dll" }

Write-Host "== ContractsVRAudio.dll (x86 process-only playback) =="
& $clang32 -std=c++17 -O2 -Wall -Wextra -Werror -static -shared "$src\launcher\contracts_audio_proxy.cpp" "$src\launcher\contracts_audio_proxy.def" -o "$dist\ContractsVRAudio.dll" -lole32
if($LASTEXITCODE -ne 0){throw 'Link failed: ContractsVRAudio.dll'}

Write-Host "== LaunchVR.exe (x86 launcher) =="
$launch32 = CompileEach $clang32 @("$src\launcher\launcher.cpp") "$cache\x86" @('-std=c++17','-O2','-municode','-I',$src)
& $clang32 $launch32 -static -municode -o "$dist\LaunchVR.exe" -lbcrypt 2>&1 | ForEach-Object { Write-Host "  $_" }
if($LASTEXITCODE -ne 0){ throw "Link failed: LaunchVR.exe" }

if($metaInclude){
    Write-Host "== ContractsVRHost.exe (x64 native Meta compositor) =="
    $host64 = CompileEach $clang64 @("$src\host\contracts_vr_host.cpp") "$cache\x64" (@('-std=c++17','-O2','-municode','-I',$src,'-I',"$root\vendor")+$metaFlags)
    & $clang64 $host64 -static -municode -o "$dist\ContractsVRHost.exe" -ld3d11 -ldxgi -luser32 -lgdi32 2>&1 | ForEach-Object { Write-Host "  $_" }
    if($LASTEXITCODE -ne 0){ throw "Link failed: ContractsVRHost.exe" }
}elseif(Test-Path -LiteralPath (Join-Path $dist 'ContractsVRHost.exe')){
    throw 'The output contains a native Meta host from an earlier build. Pick a new output directory or supply the Meta PC SDK.'
}

Write-Host "== ContractsOpenXRHost.exe (x64 OpenXR compositor) =="
& $clang64 -std=c++17 -O2 -Wall -Wextra -Werror -static -municode -DCONTRACTS_OPENXR_HOST=1 -I $src -I "$root\vendor" "$src\host\contracts_vr_host.cpp" -o "$dist\ContractsOpenXRHost.exe" -ld3d11 -ldxgi -luser32 -lgdi32 -luuid
if($LASTEXITCODE -ne 0){throw 'Link failed: ContractsOpenXRHost.exe'}
$openxrLoader=Join-Path $root 'vendor/openxr_loader.dll'
if((Get-FileHash -LiteralPath $openxrLoader -Algorithm SHA256).Hash.ToLowerInvariant() -ne '3c894b7b34d883b03cddadbc2d60dbbaffc795893cf5488cb280620be67771e0'){
    throw 'OpenXR loader differs from the pinned Khronos build.'
}
foreach($dependency in @('openxr_loader.dll','OPENXR-LICENSE','JSONCPP-LICENSE')){
    Copy-Item -LiteralPath (Join-Path $root ('vendor/'+$dependency)) -Destination (Join-Path $dist $dependency) -Force
}

Write-Host "== ContractsVR.exe (x64 settings and launch) =="
$settings64 = CompileEach $clang64 @("$src\launcher\contracts_launcher.cpp","$src\launcher\contracts_launcher_runtime.cpp") "$cache\x64" (@('-std=c++17','-O2','-Wall','-Wextra','-Werror','-municode','-I',$src,'-I',"$root\vendor")+$metaFlags)
$contractsUiManifest=@('-Wl,--Xlink=/manifest:embed',
    '-Wl,--Xlink=/manifestuac:level=''asInvoker'' uiAccess=''false''',
    '-Wl,--Xlink=/manifestdependency:type=''win32'' name=''Microsoft.Windows.Common-Controls'' version=''6.0.0.0'' processorArchitecture=''*'' publicKeyToken=''6595b64144ccf1df'' language=''*''')
& $clang64 $settings64 -static -municode -mwindows @contractsUiManifest -o "$dist\ContractsVR.exe" -lbcrypt -lole32 -luuid -lpropsys -lcomctl32 -lcomdlg32 -lshell32 -luser32 -lgdi32
if($LASTEXITCODE -ne 0){ throw 'Link failed: ContractsVR.exe' }

foreach($settingsFile in @('vr.ini','mod.ini')){
    $settingsTarget=Join-Path $dist $settingsFile
    if(-not (Test-Path -LiteralPath $settingsTarget)){
        Copy-Item (Join-Path $root $settingsFile) $settingsTarget
    }
}
Copy-Item (Join-Path $root 'Launch-Contracts-VR.cmd') $dist -Force
Copy-Item -LiteralPath (Join-Path $root 'Play-Contracts-VR.cmd'),(Join-Path $root 'Settings-Contracts-VR.cmd') -Destination $dist -Force
Copy-Item (Join-Path $root 'Check-VR.ps1') $dist -Force
Copy-Item -LiteralPath (Join-Path $root 'Record-Contracts-VR.cmd'),(Join-Path $root 'Record-VR.ps1') -Destination $dist -Force
New-Item -ItemType Directory -Path (Join-Path $dist 'scripts') -Force | Out-Null
Copy-Item -LiteralPath (Join-Path $root 'scripts\record-vr.py') -Destination (Join-Path $dist 'scripts\record-vr.py') -Force
Copy-Item -LiteralPath (Join-Path $root 'scripts\collect-contracts-diagnostics.ps1') -Destination (Join-Path $dist 'scripts\collect-contracts-diagnostics.ps1') -Force
Copy-Item -LiteralPath (Join-Path $root 'Collect-Contracts-Diagnostics.cmd') -Destination $dist -Force
foreach($document in @('README.md','INSTALLATION.md','CONTROLS.md','RELEASE-NOTES.md','THIRD-PARTY-NOTICES.md','TROUBLESHOOTING.md')){
    Copy-Item -LiteralPath (Join-Path $root $document) -Destination $dist -Force
}
& (Join-Path $root 'build/package-renderer-trial.ps1') -OutputDirectory $dist -SourceRoot $root -Archive $DxvkArchive
Copy-Item -LiteralPath (Join-Path $root 'tools-read/contracts-on12-renderer.ps1') -Destination (Join-Path $dist 'tools-read') -Force
Copy-Item -LiteralPath (Join-Path $root 'Restore-Contracts-On12.cmd') -Destination $dist -Force
if($CheckOn12 -and -not(Test-Path -LiteralPath (Join-Path $dist 'launcher.ini'))){
    # A fresh review package discovers the game and headset locally. Never ship
    # a developer's absolute path or force an unverified optional GPU backend.
    "[Launcher]`r`nRenderer=on12`r`nExperimentalOn12=1`r`nExperimentalOpenGL=0`r`nConnection=Auto`r`n" |
        Set-Content -LiteralPath (Join-Path $dist 'launcher.ini') -Encoding UTF8
}

Write-Host "== Self tests =="
foreach($testSource in @('opengl_stereo_math_test','contracts_startup_diagnostics_test','contracts_game_options_test','native_camera_math_test','native_reference_test','native_camera_body_follow_test','native_stereo_npc_pose_test','native_camera_action_test','native_camera_owned_test','native_camera_root_motion_test','native_camera_height_test','native_camera_running_bob_test','native_body_test','native_visibility_test','native_hands_math_test','native_hands_pair_test','native_hands_ipc_test','native_hands_reconnect_test','native_arm_math_test','native_rig_math_test','native_rig_fingers_test','native_head_skin_math_test','native_head_skin_pair_test','native_head_skin_torso_test','native_head_skin_abi_test','native_head_skin_pass_test','native_head_skin_view_test','native_foreground_owned_test','native_optic_owned_test','native_foreground_depth_test','native_hand_geometry_test','native_crosshair_geometry_test','native_reticle_test','native_reticle_trace_test','native_scope_test','native_two_hand_test','native_two_hand_adapter_test','native_billboards_test','native_billboards_abi_test','native_optic_mask_test','native_weapon_math_tests','native_weapon_input_test','physical_reload_test','native_interactions_test','native_menu_state_tests','native_menu_navigation_test','controller_input_tests','controller_posture_test','controller_escape_test','wrist_ui_test','wrist_inspect_test','swap_control_test','native_thread_cpu_test','native_action_list_test','native_action_extension_test','native_briefing_test','native_ui_abi_test','native_ui_data_test','native_cinematic_tests')) {
    $testExe=Join-Path $cache ($testSource+'.exe')
    $testOptions=@('-std=c++17','-O2','-Wall','-Wextra','-Werror','-static','-I',$src,'-I',$mhInclude)
    if($testSource -eq 'native_hands_reconnect_test'){$testOptions+='-municode'}
    & $clang32 @testOptions "$unitTests\$testSource.cpp" -o $testExe
    if($LASTEXITCODE -ne 0){ throw "Test compile failed: $testSource" }
    & $testExe
    if($LASTEXITCODE -ne 0){ throw "Test failed: $testSource" }
    $checkedSuites++
}
foreach($adapter in @('native-camera-cinematic-adapter-test','native-menu-adapter-test','native-reticle-adapter-test','native-scope-adapter-test','native-reticle-trace-adapter-test','native-reload-adapter-test','native-melee-adapter-test','native-rig-melee-adapter-test','native-weapon-update-adapter-test','native-aim-pose-adapter-test','native-damage-reaction-adapter-test','native-weapon-death-adapter-test','vr-host-selection-test')){
    $adapterTest=Join-Path $cache (($adapter.Replace('-update-','-prepost-'))+'.exe')
    & $clang32 -std=c++17 -O2 -Wall -Wextra -Werror -static -I $src -I $mhInclude "$root\tests\integration\$adapter.cpp" -o $adapterTest
    if($LASTEXITCODE -ne 0){throw "Native adapter compile failed: $adapter"}
    & $adapterTest
    if($LASTEXITCODE -ne 0){throw "Native adapter test failed: $adapter"}
    $checkedSuites++
}
& "$dist\LaunchVR.exe" --self-test
if($LASTEXITCODE -ne 0){ throw 'Launcher self-test failed' }
$checkedSuites++
foreach($wgcCompiler in @($clang32,$clang64)){
    $wgcArch=if($wgcCompiler -eq $clang32){'x86'}else{'x64'}
    $wgcTest=Join-Path $cache ("wgc-frame-ipc-test-$wgcArch.exe")
    & $wgcCompiler -std=c++17 -O2 -Wall -Wextra -Werror -static -I $src "$unitTests\wgc_frame_ipc_test.cpp" -o $wgcTest
    if($LASTEXITCODE -ne 0){throw "WGC IPC test compile failed: $wgcArch"}
    & $wgcTest
    if($LASTEXITCODE -ne 0){throw "WGC IPC test failed: $wgcArch"}
    $checkedSuites++
}
foreach($hostTest in @('wrist-host-layer-test','host-keyboard-test','recording-mirror-test','wrist-control-hints-host-test')){
    $hostTestExe=Join-Path $cache ($hostTest+'.exe')
    & $clang64 -std=c++17 -O2 -Wall -Wextra -Werror -static -I $src -I "$root\vendor" -DCONTRACTS_HOST_FIXTURE=1 "$root\tests\integration\$hostTest.cpp" -o $hostTestExe -ld3d11 -ldxgi -luser32 -lgdi32 -luuid
    if($LASTEXITCODE -ne 0){ throw "Host test compile failed: $hostTest" }
    & $hostTestExe
    if($LASTEXITCODE -ne 0){ throw "Host test failed: $hostTest" }
    $checkedSuites++
}
& $clang64 -std=c++17 -O2 -Wall -Wextra -Werror -static -I $src "$unitTests\contracts_launcher_settings_test.cpp" -o "$cache\contracts-launcher-settings-test.exe"
if($LASTEXITCODE -ne 0){throw 'Launcher settings test compile failed'}
& "$cache\contracts-launcher-settings-test.exe"
if($LASTEXITCODE -ne 0){throw 'Launcher settings test failed'}
$checkedSuites++
& $clang64 -std=c++17 -O2 -Wall -Wextra -Werror -static @contractsUiManifest -I $src -I "$root\vendor" @metaFlags "$root\tests\integration\contracts-launcher-diagnostics-test.cpp" "$src\launcher\contracts_launcher_runtime.cpp" -o "$cache\contracts-launcher-diagnostics-test.exe" -lbcrypt -lole32 -luuid -lpropsys -lcomctl32 -lcomdlg32 -lshell32 -luser32 -lgdi32
if($LASTEXITCODE -ne 0){throw 'Launcher diagnostic worker test compile failed'}
& "$cache\contracts-launcher-diagnostics-test.exe"
if($LASTEXITCODE -ne 0){throw 'Launcher diagnostic worker test failed'}
$checkedSuites++
foreach($connectionTest in @('contracts_game_discovery_test','contracts_connection_test','contracts_steamvr_audio_test','contracts_openxr_adapter_test')){
    $connectionTestExe=Join-Path $cache ($connectionTest+'.exe')
    & $clang64 -std=c++17 -O2 -Wall -Wextra -Werror -static -I $src -I "$root\vendor" "$unitTests\$connectionTest.cpp" -o $connectionTestExe -ld3d11 -ldxgi -luser32 -lgdi32 -luuid
    if($LASTEXITCODE -ne 0){throw "Connection/OpenXR test compile failed: $connectionTest"}
    & $connectionTestExe
    if($LASTEXITCODE -ne 0){throw "Connection/OpenXR test failed: $connectionTest"}
    $checkedSuites++
}
& $clang64 -std=c++17 -O2 -Wall -Wextra -Werror -static -shared "$unitTests\meta_runtime_fixture.cpp" -o "$cache\meta-runtime-fixture.dll"
if($LASTEXITCODE -ne 0){throw 'Shared Meta runtime fixture compile failed'}
& $clang64 -std=c++17 -O2 -Wall -Wextra -Werror -static -I $src "$unitTests\meta_runtime_test.cpp" -o "$cache\meta-runtime-test.exe"
if($LASTEXITCODE -ne 0){throw 'Shared Meta runtime test compile failed'}
& "$cache\meta-runtime-test.exe" "$cache\meta-runtime-fixture.dll"
if($LASTEXITCODE -ne 0){throw 'Shared Meta runtime test failed'}
$checkedSuites++
& $clang64 -std=c++17 -O2 -Wall -Wextra -Werror -static -municode -I $src -I "$root\vendor" @metaFlags "$root\tests\integration\contracts-launcher-runtime-test.cpp" -o "$cache\contracts-launcher-runtime-test.exe" -lbcrypt -lole32 -luuid -lpropsys -lshell32 -luser32
if($LASTEXITCODE -ne 0){throw 'Launcher runtime test compile failed'}
$launcherFixtureArgs=@()
if($steamExe){$launcherFixtureArgs=@('--steam-fixture',$steamExe)}
& "$cache\contracts-launcher-runtime-test.exe" @launcherFixtureArgs
if($LASTEXITCODE -ne 0){throw 'Launcher runtime test failed'}
$checkedSuites++
& $clang32 -std=c++17 -O2 -Wall -Wextra -Werror -static -municode -I $src "$root\tests\integration\steam-launcher-test.cpp" -o "$cache\steam-launcher-test.exe" -lbcrypt
if($LASTEXITCODE -ne 0){throw 'Steam launcher test compile failed'}
if($steamExe -and $legacyExe){
    & "$cache\steam-launcher-test.exe" $steamExe $legacyExe
} else { & "$cache\steam-launcher-test.exe" }
if($LASTEXITCODE -ne 0){throw 'Steam launcher test failed'}
$checkedSuites++
& $clang32 -std=c++17 -O2 -Wall -Wextra -Werror -static -municode -I $src "$root\tests\integration\steam-native-profile-test.cpp" -o "$cache\steam-native-profile-test.exe" -lbcrypt
if($LASTEXITCODE -ne 0){throw 'Steam native profile test compile failed'}
if($steamExe -and $legacyExe){
    & "$cache\steam-native-profile-test.exe" $legacyExe $steamExe
    if($LASTEXITCODE -ne 0){throw 'Steam native profile test failed'}
    $checkedSuites++
} else { Write-Host 'Real two-version native profile audit requires both owned game executables; standalone native adapters ran above.' }
foreach($transportTarget in @(@{Name='x86';Compiler=$clang32},@{Name='x64';Compiler=$clang64})){
    & $transportTarget.Compiler -std=c++17 -O2 -Wall -Wextra -Werror -static -municode -I $src "$root\tests\integration\vr-ipc-transport-test.cpp" -o "$cache\vr-ipc-transport-test-$($transportTarget.Name).exe"
    if($LASTEXITCODE -ne 0){throw "High resolution IPC test compile failed: $($transportTarget.Name)"}
    $epochTest=Join-Path $cache ("cpu-publication-epoch-test-"+$transportTarget.Name+'.exe')
    & $transportTarget.Compiler -std=c++17 -O2 -Wall -Wextra -Werror -static -municode -I $src "$root\tests\integration\cpu-publication-epoch-test.cpp" -o $epochTest -luuid
    if($LASTEXITCODE -ne 0){throw "CPU publication epoch test compile failed: $($transportTarget.Name)"}
    & $epochTest
    if($LASTEXITCODE -ne 0){throw "CPU publication epoch test failed: $($transportTarget.Name)"}
    $checkedSuites++
}
& "$cache\vr-ipc-transport-test-x86.exe" "$cache\vr-ipc-transport-test-x64.exe"
if($LASTEXITCODE -ne 0){throw 'Actual x86-to-x64 high resolution IPC test failed'}
$checkedSuites++
foreach($audioImport in @('eax','enumerate')){
    & "$bin\llvm-dlltool.exe" -m i386 -d "$root\tests\integration\contracts-audio-$audioImport-fixture.def" -l "$cache\contracts-audio-$audioImport-fixture.a"
    if($LASTEXITCODE -ne 0){throw "Audio fixture import library failed: $audioImport"}
}
$audioTestFlags=@('-std=c++17','-O2','-Wall','-Wextra','-Werror','-static','-municode')
& $clang32 @audioTestFlags -I $src "$root\tests\integration\contracts-audio-proxy-test.cpp" -o "$cache\contracts-audio-proxy-test.exe" -lole32 -luuid -lpropsys -luser32
if($LASTEXITCODE -ne 0){throw 'Audio proxy test compile failed'}
& $clang32 @audioTestFlags -I $src -DCONTRACTS_AUDIO_STARTUP_FIXTURE "$root\tests\integration\contracts-audio-proxy-test.cpp" "$cache\contracts-audio-eax-fixture.a" "$cache\contracts-audio-enumerate-fixture.a" -o "$cache\contracts-audio-startup-fixture.exe" -lole32 -luuid -lpropsys -luser32
if($LASTEXITCODE -ne 0){throw 'Audio startup fixture compile failed'}
$audioEaxCandidates=@(foreach($gameExe in @($steamExe,$legacyExe)){if($gameExe){Join-Path (Split-Path -Parent $gameExe) 'eax.dll'}})
$audioEax=@($audioEaxCandidates | Where-Object {Test-Path -LiteralPath $_} | Select-Object -First 1)
if($audioEax.Count){
    & "$cache\contracts-audio-proxy-test.exe" "$dist\ContractsVRAudio.dll" $audioEax[0] "$cache\contracts-audio-startup-fixture.exe"
} else {
    & "$cache\contracts-audio-proxy-test.exe" "$dist\ContractsVRAudio.dll"
}
if($LASTEXITCODE -ne 0){throw 'Audio proxy test failed'}
$checkedSuites++
& powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $root 'tests/tools/collect-contracts-diagnostics-test.ps1')
if($LASTEXITCODE -ne 0){throw 'Privacy diagnostic collection test failed'}
$checkedSuites++
& "$dist\ContractsVR.exe" --ui-smoke
if($LASTEXITCODE -ne 0){throw 'Launcher UI smoke failed'}
if($CheckOpenGL){
    & (Join-Path $root 'tests/integration/test-opengl-capture.ps1') -ToolchainDirectory $toolchain
    if($LASTEXITCODE -ne 0){throw 'OpenGL real-context tests failed'}
    $checkedSuites++
    & (Join-Path $root 'tests/integration/test-opengl-gpu-transport.ps1') -ToolchainDirectory $toolchain
    if($LASTEXITCODE -ne 0){throw 'OpenGL GPU transport tests failed'}
    $checkedSuites++
}
if($CheckDirectUpload){
    & (Join-Path $root 'tests/integration/test-direct-frame-upload.ps1') -ToolchainDirectory $toolchain
    if($LASTEXITCODE -ne 0){throw 'Original/DXVK direct frame upload tests failed'}
    $checkedSuites++
}
if($CheckOn12){
    & (Join-Path $root 'tests/integration/test-on12-transport.ps1') -ToolchainDirectory $toolchain -RendererDirectory (Join-Path $dist 'renderer-on12-x86')
    if($LASTEXITCODE){throw 'On12 GPU transport tests failed'}
    $checkedSuites++
    if($steamExe){
        & (Join-Path $root 'tests/integration/test-on12-renderer-switch.ps1') -BundleDirectory (Join-Path $dist 'renderer-on12-x86') -PackageDirectory $dist -GameExe $steamExe
        if($LASTEXITCODE){throw 'On12 renderer switch tests failed'}
        $checkedSuites++
    }
}
if($CheckForegroundDepth){
    $foregroundArgs=@{ToolchainDirectory=$toolchain}
    if(Test-Path -LiteralPath (Join-Path $dist 'renderer-on12-x86/d3d8.dll')){$foregroundArgs.On12Directory=Join-Path $dist 'renderer-on12-x86'}
    & (Join-Path $root 'tests/integration/test-foreground-depth.ps1') @foregroundArgs
    if($LASTEXITCODE){throw 'Foreground GPU regression failed'}
    $checkedSuites++
}
if($CheckHeadset){
    # Optional headset check remains independent from the On12 device fixtures.
    & "$dist\ContractsOpenXRHost.exe" --check --seconds 2
    Write-Host "Host --check exit code: $LASTEXITCODE"
}

Copy-Item -LiteralPath (Join-Path $root 'LICENSE') -Destination $dist -Force
Copy-Item -LiteralPath (Join-Path $root 'licenses') -Destination $dist -Recurse -Force

Write-Host "== Package: $dist =="
Get-ChildItem $dist | Format-Table Name, Length -AutoSize

# Installer staging consumes only these checked runtime files. Personal INIs,
# logs, captures and local game paths never enter the runtime manifest.
$runtimeNames=@('ContractsVR.exe','ContractsVR.dll','ContractsOpenXRHost.exe','ContractsVRAudio.dll','LaunchVR.exe',
    'openxr_loader.dll','OPENXR-LICENSE','JSONCPP-LICENSE',
    'tools-read/contracts-renderer-trial.ps1','tools-read/contracts-renderer-trial.psm1','Record-VR.ps1','scripts/record-vr.py','scripts/collect-contracts-diagnostics.ps1')
if($metaInclude){$runtimeNames+='ContractsVRHost.exe'}
if(Test-Path -LiteralPath (Join-Path $dist 'renderer-dxvk-x86/provenance.json')){
    $runtimeNames+=@('renderer-dxvk-x86/d3d8.dll','renderer-dxvk-x86/d3d9.dll','renderer-dxvk-x86/dxvk.conf',
        'renderer-dxvk-x86/LICENSE','renderer-dxvk-x86/provenance.json')
}
$runtimeCommit=(& git -C $root rev-parse HEAD).Trim()
if($CheckOn12){$runtimeNames+=@('renderer-on12-x86/d3d8.dll','renderer-on12-x86/CheckOn12.exe','renderer-on12-x86/LICENSE-d3d8to9.md','renderer-on12-x86/upstream.json','renderer-on12-x86/provenance.json')}
$runtimeNames+=@('tools-read/contracts-on12-renderer.ps1','Restore-Contracts-On12.cmd')
if($LASTEXITCODE -ne 0 -or $runtimeCommit -notmatch '^[a-f0-9]{40}$'){throw 'Cannot record runtime source revision.'}
$runtimeDirty=@(& git -C $root status --porcelain).Count -ne 0
if($LASTEXITCODE -ne 0){throw 'Cannot inspect runtime source state.'}
$runtimeFiles=@(foreach($name in $runtimeNames){
    $path=Join-Path $dist $name
    if(-not(Test-Path -LiteralPath $path -PathType Leaf)){throw "Checked runtime file missing: $name"}
    [ordered]@{file=$name;sha256=(Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash.ToLowerInvariant();size=(Get-Item -LiteralPath $path).Length}
})
$runtimeManifest=[ordered]@{schemaVersion=1;product='Contracts VR';edition='Review Version';installerVersion=$Version;
    sourceCommit=$runtimeCommit;sourceDirty=$runtimeDirty;runtime='steam-r13';
    verification=[ordered]@{automatedSuites=$checkedSuites;passed=$true;headsetCheckRequested=[bool]$CheckHeadset;openGLCheckRequested=[bool]$CheckOpenGL;directUploadCheckRequested=[bool]$CheckDirectUpload;on12CheckRequested=[bool]$CheckOn12;foregroundDepthCheckRequested=[bool]$CheckForegroundDepth};files=$runtimeFiles}
[IO.File]::WriteAllText((Join-Path $dist 'build-manifest.json'),($runtimeManifest|ConvertTo-Json -Depth 8),(New-Object Text.UTF8Encoding($false)))
Write-Host 'Wrote checked runtime build-manifest.json for installer staging.'
