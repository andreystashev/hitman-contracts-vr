$ErrorActionPreference='Stop'
$taskRoot=Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$taskFixture=Join-Path $taskRoot ('.cache-build/diagnostics-collector-'+[Guid]::NewGuid().ToString('N'))
$taskMod=Join-Path $taskFixture 'private-user-canary mod'
$taskGame=Join-Path $taskFixture 'private-user-canary game'
$taskOutput=Join-Path $taskFixture 'output'
$taskCanary='PRIVATE_CANARY_USER_44'
$taskSecrets='C:\Users\'+$taskCanary+'\Documents\secretfile.txt alice-canary@example.com PC-PRIVATE-CANARY 192.168.57.93 {19550678-9abc-def0-1234-56789abcdef0}'
New-Item -ItemType Directory -Path $taskMod,$taskGame,$taskOutput,(Join-Path $taskGame '.contracts-vr-renderer-backup/trial-logs') -Force|Out-Null
foreach($taskFile in @('ContractsVR.exe','ContractsVR.dll')){[IO.File]::WriteAllText((Join-Path $taskMod $taskFile),'private fixture, never executed')}
[IO.File]::WriteAllText((Join-Path $taskGame 'HitmanContracts.exe'),'private game fixture, never executed')
[IO.File]::WriteAllText((Join-Path $taskMod 'launcher.ini'),"[Launcher]`r`nGameExe="+(Join-Path $taskGame 'HitmanContracts.exe')+"`r`nConnection=VDXR`r`nRenderer=dxvk`r`nWidth=0`r`nHeight=0`r`nSecret="+$taskSecrets,(New-Object Text.UnicodeEncoding($false,$true)))
[IO.File]::WriteAllText((Join-Path $taskMod 'vr.ini'),"[VR]`nDisableVSync=1`nBackend=OpenXR`nOpenXRRuntimeJson="+$taskSecrets)
[IO.File]::WriteAllText((Join-Path $taskMod 'mod.ini'),"[HUD]`nCrosshairs=0`n[UI]`nWristControlHints=1`nPrivate="+$taskSecrets)
[IO.File]::WriteAllText((Join-Path $taskGame 'HitmanContracts.ini'),"Resolution 3840x2160`nWindow 1`nPrivate "+$taskSecrets)
[IO.File]::WriteAllText((Join-Path $taskGame 'dxvk.conf'),"d3d9.presentInterval = 0`nd3d8.batching = False`nPrivate = "+$taskSecrets)
[IO.File]::WriteAllText((Join-Path $taskMod 'ContractsVR.log'),"[103] Native wrist UI channel ready; "+$taskSecrets+"`n[104] D3D8 capture: CreateDevice result 0x8007000e "+$taskSecrets+"`n"+$taskSecrets)
[IO.File]::WriteAllText((Join-Path $taskMod 'ContractsVRHost.log'),('A'*1048608)+"`nerror -35 "+$taskSecrets)
[IO.File]::WriteAllText((Join-Path $taskMod 'ContractsVRLauncher-status.json'),(@{phase='error';audioEndpointId=$taskSecrets;message=$taskSecrets;audioRouteApplied=$true;disableVSync=$true;sourceWidth=$taskSecrets}|ConvertTo-Json))
[IO.File]::WriteAllText((Join-Path $taskMod 'ContractsVRHost-status.json'),(@{phase='submitting';sourceWidth=3840;sourceHeight=2160;framesSubmitted=5;rawHandPositions=@(0.44,0.55);unknown=$taskSecrets}|ConvertTo-Json))
[IO.File]::WriteAllText((Join-Path $taskMod 'ContractsVR-status.json'),'{"broken": '+$taskSecrets)
[IO.File]::WriteAllText((Join-Path $taskMod 'payload-manifest.json'),(@{version='0.1.0.12';sourceCommit=('a'*40);sourceDirty=$false;unknown=$taskSecrets;files=@(@{file=$taskSecrets})}|ConvertTo-Json))
[IO.File]::WriteAllText((Join-Path $taskMod 'ContractsVR-startup.jsonl'),(@{event='exception-observed';stage='capture.create-hal';code='0xc0000005';module='nvwgf2um.dll';rva=4660;availableCommitMiB=2048;privateMiB=300;unknown=$taskSecrets}|ConvertTo-Json -Compress)+"`n"+(@{event=$taskSecrets;stage=$taskSecrets;module=$taskSecrets;code=$taskSecrets}|ConvertTo-Json -Compress))
$taskManagedDxvk="info: DXVK: v3.1.1`nerr: VK_ERROR_OUT_OF_DEVICE_MEMORY "+$taskSecrets+"`ninfo:  Found device: AMD Radeon RX 7900 XTX`ninfo:  Creating device:`ninfo:  AMD Radeon RX 7900 XTX:`ninfo:    Driver   : AMD 25.8.1`ninfo:  Creating device:`ninfo:  PRIVATE_CANARY_USER_44 NVIDIA GeForce RTX 4080:`ninfo:    Driver   : NVIDIA 999.4.2`ninfo:  Creating device:`ninfo:  NVIDIA GeForce RTX 5080 Ti:`ninfo:    Driver   : NVIDIA 621.1.0`n"
[IO.File]::WriteAllText((Join-Path $taskGame '.contracts-vr-renderer-backup/trial-logs/HitmanContracts_d3d9.log'),$taskManagedDxvk)
$taskDirectDxvk="info:  Creating device:`ninfo:  NVIDIA GeForce RTX 4090:`ninfo:    Driver   : NVIDIA 600.1.0`ninfo:  Found device: NVIDIA GeForce RTX 5080`ninfo:  Creating device:`ninfo:  PRIVATE_CANARY_USER_44 NVIDIA GeForce RTX 5080:`ninfo:    Driver   : NVIDIA 621.1.0`n"
[IO.File]::WriteAllText((Join-Path $taskGame 'HitmanContracts_d3d9.log'),$taskDirectDxvk)
[IO.File]::WriteAllText((Join-Path $taskGame 'unrelated-private.txt'),$taskSecrets)
[IO.File]::WriteAllText((Join-Path $taskMod 'recording.mp4'),$taskSecrets)
function global:Get-CimInstance([string]$ClassName){
    if($ClassName -eq 'Win32_OperatingSystem'){return [pscustomobject]@{Caption='Windows '+$taskSecrets;Version='10.0.26100';BuildNumber='26100';OSArchitecture='64-bit';RegisteredUser=$taskSecrets;TotalVisibleMemorySize=33554432;FreePhysicalMemory=16777216;TotalVirtualMemorySize=67108864;FreeVirtualMemory=33554432}}
    return [pscustomobject]@{Name='NVIDIA GeForce RTX 5080 '+$taskSecrets;DriverVersion='32.0.15.1234';DriverDate=[DateTime]'2026-10-26';Status='OK';SerialNumber=$taskSecrets}
}
function New-CrashFixture([int]$Id,[string]$Xml){$taskObject=[pscustomobject]@{Id=$Id;Xml=$Xml;Message=$taskSecrets;MachineName=$taskSecrets};$taskObject|Add-Member -MemberType ScriptMethod -Name ToXml -Value {return $this.Xml};return $taskObject}
function global:Get-WinEvent($FilterHashtable,[int]$MaxEvents){
    return @((New-CrashFixture 1000 ('<Event><EventData><Data Name="AppName">HitmanContracts.exe</Data><Data Name="ModuleName">C:\Users\'+$taskCanary+'\nvwgf2um.dll</Data><Data Name="ExceptionCode">c0000005</Data><Data Name="FaultingOffset">1234</Data><Data Name="AppPath">'+$taskSecrets+'</Data></EventData></Event>')),
        (New-CrashFixture 1001 '<Event><EventData><Data Name="P1">HitmanContracts.exe</Data><Data Name="P4">d3d8.dll</Data><Data Name="P7">8007000e</Data><Data Name="P8">abcd</Data></EventData></Event>'),
        (New-CrashFixture 1000 ('<Event><EventData><Data Name="AppName">HitmanContracts.exe</Data><Data Name="ModuleName">C:\Users\'+$taskCanary+'.dll</Data><Data Name="ExceptionCode">c0000005</Data></EventData></Event>')),
        (New-CrashFixture 1000 ('<Event><EventData><Data Name="AppName">OtherApplication.exe</Data><Data Name="ModuleName">'+$taskCanary+'.dll</Data></EventData></Event>')))
}
$taskBeforeGame=(Get-FileHash -LiteralPath (Join-Path $taskGame 'HitmanContracts.exe')).Hash
$taskBeforeIni=(Get-FileHash -LiteralPath (Join-Path $taskMod 'launcher.ini')).Hash
$taskResult=Join-Path $taskFixture 'local-result.json'
& (Join-Path $taskRoot 'scripts/collect-contracts-diagnostics.ps1') -ModDirectory $taskMod -OutputDirectory $taskOutput -ResultFile $taskResult
$taskChecks=0
function Assert-Collection([bool]$Okay,[string]$Message){if(-not $Okay){throw ('Collector test: '+$Message)};$script:taskChecks++}
$taskZip=Get-ChildItem -LiteralPath $taskOutput -Filter '*.zip'|Select-Object -First 1
Assert-Collection ($null -ne $taskZip) 'creates a new support ZIP'
Assert-Collection (((Get-Content -LiteralPath $taskResult -Raw|ConvertFrom-Json).archive) -eq $taskZip.FullName) 'returns archive path only through local result file'
Add-Type -AssemblyName System.IO.Compression.FileSystem
$taskArchive=[IO.Compression.ZipFile]::OpenRead($taskZip.FullName)
try{
    $taskNames=@($taskArchive.Entries|ForEach-Object {$_.FullName.Replace('\','/')})
    Assert-Collection (-not(@($taskNames|Where-Object {$_ -match '(?i)\.(exe|dll|mp4|dmp|ini|log|jsonl)$'}).Count)) 'never exports binaries, recordings, dumps or raw configs/logs'
    Assert-Collection (-not(@($taskNames|Where-Object {$_ -match 'local-result'}).Count)) 'archive excludes local result path'
    $taskCombined='';$taskFiles=@{}
    foreach($taskEntry in $taskArchive.Entries){if(-not $taskEntry.Length){continue};$taskReader=New-Object IO.StreamReader($taskEntry.Open());try{$taskText=$taskReader.ReadToEnd();$taskCombined+=$taskText;$taskFiles[[IO.Path]::GetFileName($taskEntry.FullName)]=$taskText}finally{$taskReader.Dispose()}}
    foreach($taskSecret in @($taskCanary,'alice-canary@example.com','PC-PRIVATE-CANARY','192.168.57.93','19550678-9abc-def0-1234-56789abcdef0','private-user-canary', $taskFixture)){
        Assert-Collection (-not $taskCombined.Contains($taskSecret)) ('excludes privacy canary '+$taskSecret)
    }
    $taskEvents=$taskFiles['windows-crash-events.json']|ConvertFrom-Json
    Assert-Collection ($taskEvents.events.Count -eq 3) 'only Contracts fault events included'
    Assert-Collection ($taskEvents.events[0].module -eq 'nvwgf2um.dll' -and $taskEvents.events[0].exceptionCode -eq '0xc0000005' -and $taskEvents.events[0].offset -eq '0x1234') 'retains named exception/module/offset without event raw message or paths'
    Assert-Collection ($taskEvents.events[1].exceptionCode -eq '0x8007000e') 'extracts WER report named signature fields'
    Assert-Collection ($taskEvents.events[2].module -eq 'other-module') 'unknown module basename cannot export a personal identifier'
    $taskSystem=$taskFiles['system.json']|ConvertFrom-Json
    Assert-Collection ($taskSystem.gpu[0].model -eq 'RTX 5080' -and $taskSystem.gpu[0].driverVersion -eq '32.0.15.1234') 'canonical GPU model and numeric driver retained'
    Assert-Collection ($taskSystem.os.FreeVirtualMemoryKiB -eq 33554432) 'system commit availability retained'
    $taskSettings=$taskFiles['settings.json']|ConvertFrom-Json
    Assert-Collection ($taskSettings.'launcher.ini'.'launcher/connection' -eq 'VDXR' -and $taskSettings.game.Resolution[0] -eq 3840 -and $taskSettings.game.Resolution[1] -eq 2160) 'reads UTF16 launcher and actual game resolution without local path'
    $taskStartup=$taskFiles['startup-events.json']|ConvertFrom-Json
    Assert-Collection ($taskFiles['startup-events.json'] -match 'native_ui_ready' -and $taskFiles['startup-events.json'] -match '0x8007000e') 'canonical startup stage and failure code survive personal text on same line'
    Assert-Collection ($taskFiles['startup-events.json'] -match 'VK_ERROR_OUT_OF_DEVICE_MEMORY' -and $taskFiles['startup-events.json'] -match '3.1.1') 'retains DXVK API error and version from managed log'
    $taskDevice=$taskStartup.'managed-HitmanContracts_d3d9.log'.lastDxvkDevice
    Assert-Collection ($taskDevice.vendor -eq 'NVIDIA' -and $taskDevice.model -eq 'RTX 5080 TI' -and $taskDevice.driverVersion -eq '621.1.0') 'last complete DXVK device and numeric driver are retained from recognized names only'
    Assert-Collection ($taskDevice.scope -eq 'last_logged_device_may_be_probe_or_previous_launch') 'device provenance cannot be confused with the currently selected gameplay adapter'
    $taskUnknown=$taskStartup.'HitmanContracts_d3d9.log'.lastDxvkDevice
    Assert-Collection ($taskUnknown.vendor -eq 'other' -and $null -eq $taskUnknown.model -and $null -eq $taskUnknown.driverVersion) 'unknown latest device replaces prior recognized GPU without extracting private strings or attributing its driver'
    Assert-Collection ($taskFiles['README.txt'] -match 'temporary probe' -and $taskFiles['README.txt'] -match 'previous launch') 'report explains device detection limits'
    Assert-Collection ($taskCombined -match 'only the last 1 MiB') 'bounds raw input and records truncation'
    Assert-Collection ($taskStartup.'ContractsVRHost.log'.events[0].codes[0] -eq '-35') 'keeps numeric failure at end of bounded log'
    $taskJournal=$taskFiles['startup-journal.json']|ConvertFrom-Json
    Assert-Collection ($taskJournal.events[0].stage -eq 'capture.create-hal' -and $taskJournal.events[0].rva -eq 4660 -and $taskJournal.events[0].availableCommitMiB -eq 2048) 'retains safe journal stage fault location and memory pressure'
    $taskStatus=$taskFiles['render-status.json']|ConvertFrom-Json
    Assert-Collection ($taskStatus.'ContractsVRHost-status.json'.sourceWidth -eq 3840 -and $null -eq $taskStatus.'ContractsVRLauncher-status.json'.sourceWidth) 'status scalar allowlist rejects malicious numeric field strings'
    Assert-Collection ($taskCombined -notmatch 'rawHandPositions|audioEndpointId|MachineName|RegisteredUser|SerialNumber') 'excludes identifiers and tracking fields'
    Assert-Collection ($taskFiles['README.txt'] -match 'Nothing is uploaded automatically') 'archive states local-only collection'
    $taskRelease=$taskFiles['release.json']|ConvertFrom-Json
    Assert-Collection ($taskRelease.'payload-manifest.json'.version -eq '0.1.0.12' -and $taskRelease.'payload-manifest.json'.sourceCommit -eq ('a'*40)) 'release version/commit retained through scalar metadata allowlist'
    Assert-Collection ($taskCombined -match 'malformed status omitted') 'malformed structured inputs do not prevent collection or leak parser errors'
}finally{$taskArchive.Dispose()}
Assert-Collection ((Get-FileHash -LiteralPath (Join-Path $taskGame 'HitmanContracts.exe')).Hash -eq $taskBeforeGame) 'game fixture unchanged'
Assert-Collection ((Get-FileHash -LiteralPath (Join-Path $taskMod 'launcher.ini')).Hash -eq $taskBeforeIni) 'mod configuration unchanged'
Write-Output ("Diagnostic collector: $taskChecks checks passed; mocked system/events, no game/headset or real user logs opened.")
