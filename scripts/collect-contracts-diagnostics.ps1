param([string]$ModDirectory='', [string]$OutputDirectory='', [string]$GameExe='', [string]$ResultFile='')
$ErrorActionPreference='Stop'
# Read-only support collection. No raw files/free-form strings are exported.
if(-not $ModDirectory){
    $taskCandidates=@((Split-Path -Parent $PSScriptRoot))
    foreach($taskKey in @('Registry::HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Uninstall\{A6D8D174-C751-4627-844A-27F06346130C}_is1','Registry::HKEY_CURRENT_USER\Software\WOW6432Node\Microsoft\Windows\CurrentVersion\Uninstall\{A6D8D174-C751-4627-844A-27F06346130C}_is1')){
        $taskInstalled=Get-ItemProperty -LiteralPath $taskKey -Name InstallLocation -ErrorAction SilentlyContinue
        if($taskInstalled.InstallLocation){$taskCandidates+=$taskInstalled.InstallLocation}
    }
    if($env:LOCALAPPDATA){$taskCandidates+=Join-Path $env:LOCALAPPDATA 'ContractsVR'}
    $ModDirectory=$taskCandidates|Where-Object {Test-Path -LiteralPath (Join-Path $_ 'ContractsVR.exe') -PathType Leaf}|Select-Object -First 1
}
if(-not $ModDirectory -or -not(Test-Path -LiteralPath (Join-Path $ModDirectory 'ContractsVR.exe') -PathType Leaf)){throw 'Installed mod not found. Choose the installed mod folder.'}
$taskMod=(Resolve-Path -LiteralPath $ModDirectory).Path
if(-not $OutputDirectory){$OutputDirectory=[Environment]::GetFolderPath([Environment+SpecialFolder]::DesktopDirectory)}
if(-not $OutputDirectory){throw 'Choose an output folder.'}
$taskOutput=[IO.Path]::GetFullPath($OutputDirectory)
New-Item -ItemType Directory -Path $taskOutput -Force|Out-Null
$taskFolder=Join-Path $taskOutput ('ContractsVR-Diagnostics-'+[DateTime]::Now.ToString('yyyyMMdd-HHmmss')+'-'+[Guid]::NewGuid().ToString('N').Substring(0,8))
New-Item -ItemType Directory -Path $taskFolder|Out-Null
$taskWarnings=New-Object 'System.Collections.Generic.List[string]'
$taskUtf8=New-Object Text.UTF8Encoding($false)
function Write-ReportJson([string]$Name,$Value){[IO.File]::WriteAllText((Join-Path $taskFolder $Name),($Value|ConvertTo-Json -Depth 12),$taskUtf8)}
function Read-SupportText([string]$Source,[string]$Label,[bool]$Tail=$false){
    if(-not(Test-Path -LiteralPath $Source -PathType Leaf)){return ''}
    try{
        $taskStream=New-Object IO.FileStream($Source,[IO.FileMode]::Open,[IO.FileAccess]::Read,([IO.FileShare]::ReadWrite -bor [IO.FileShare]::Delete))
        try{
            if(-not $Tail -and $taskStream.Length -gt 1048576){$taskWarnings.Add($Label+': oversized structured file omitted');return ''}
            $taskBytes=New-Object byte[] ([int][Math]::Min($taskStream.Length,1048576));$taskTruncated=$taskStream.Length -gt $taskBytes.Length
            if($Tail){[void]$taskStream.Seek(-$taskBytes.Length,[IO.SeekOrigin]::End)}
            $taskRead=0
            while($taskRead -lt $taskBytes.Length){$taskGot=$taskStream.Read($taskBytes,$taskRead,$taskBytes.Length-$taskRead);if(-not $taskGot){break};$taskRead+=$taskGot}
            if($taskRead -ne $taskBytes.Length){[Array]::Resize([ref]$taskBytes,$taskRead)}
            $taskText=if($taskBytes.Length -ge 2 -and $taskBytes[0] -eq 255 -and $taskBytes[1] -eq 254){[Text.Encoding]::Unicode.GetString($taskBytes,2,$taskBytes.Length-2)}else{[Text.Encoding]::UTF8.GetString($taskBytes).TrimStart([char]0xfeff)}
            if($taskTruncated){$taskWarnings.Add($Label+': only the last 1 MiB was scanned');$taskText=$taskText -replace '^[^\r\n]*[\r\n]+',''}
            return $taskText
        }finally{$taskStream.Dispose()}
    }catch{$taskWarnings.Add($Label+': unavailable');return ''}
}
function Numeric-Value($Value){
    if($Value -is [bool]){return $Value}
    if($null -ne $Value -and [string]$Value -match '^-?\d{1,18}(?:\.\d{1,9})?$'){
        $taskNumber=0.0
        if([double]::TryParse([string]$Value,[Globalization.NumberStyles]::Float,[Globalization.CultureInfo]::InvariantCulture,[ref]$taskNumber) -and -not [double]::IsInfinity($taskNumber)){return $taskNumber}
    };return $null
}
function Enum-Value($Value,[string[]]$Allowed){foreach($taskChoice in $Allowed){if([string]$Value -ieq $taskChoice){return $taskChoice}};return 'other'}
$taskModuleNames=@('HitmanContracts.exe','ContractsVR.dll','ContractsVRAudio.dll','d3d8.dll','d3d9.dll','dxgi.dll','d3d11.dll','d3d12.dll','ntdll.dll','kernelbase.dll','kernel32.dll','nvoglv32.dll','nvwgf2um.dll','nvd3dum.dll','nvldumd.dll','amdvlk32.dll','atidxx32.dll','aticfx32.dll','igdumdim32.dll','igc32.dll','vulkan-1.dll','wined3d.dll','RenderD3D.dll','RenderOpenGL.dll','other-module')
function Module-Value($Value){$taskModule=Enum-Value $Value $taskModuleNames;if($taskModule -eq 'other'){return 'other-module'};return $taskModule.ToLowerInvariant()}
function Ini-Values([string]$Text){
    $taskValues=@{};$taskSection=''
    foreach($taskLine in ($Text -split '\r?\n')){
        if($taskLine -match '^\s*\[([^\]]+)\]\s*$'){$taskSection=$Matches[1].ToLowerInvariant();continue}
        if($taskLine -match '^\s*([^;#=]+?)\s*=\s*(.*?)\s*$'){$taskValues[$taskSection+'/'+$Matches[1].Trim().ToLowerInvariant()]=$Matches[2].Trim('"')}
    };return $taskValues
}
function File-Identity([string]$Path,[string]$Label){
    if(-not(Test-Path -LiteralPath $Path -PathType Leaf)){return $null}
    try{
        $taskItem=Get-Item -LiteralPath $Path;$taskVersion=[string]$taskItem.VersionInfo.FileVersion
        if($taskVersion -notmatch '^\d{1,5}(?:[.,]\s?\d{1,5}){0,3}$'){$taskVersion=''}
        return [ordered]@{name=$Label;sha256=(Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash.ToLowerInvariant();bytes=$taskItem.Length;fileVersion=$taskVersion}
    }catch{$taskWarnings.Add($Label+': identity unavailable');return $null}
}
$taskConfig=[ordered]@{}
foreach($taskIniName in @('launcher.ini','vr.ini','mod.ini')){
    $taskValues=Ini-Values (Read-SupportText (Join-Path $taskMod $taskIniName) $taskIniName);$taskConfig[$taskIniName]=[ordered]@{}
    if($taskIniName -eq 'launcher.ini'){
        if(-not $GameExe){$GameExe=[string]$taskValues['launcher/gameexe']}
        foreach($taskKey in @('launcher/width','launcher/height','launcher/gamecheats','launcher/gamemissionselect')){if($taskValues.ContainsKey($taskKey)){$taskConfig[$taskIniName][$taskKey]=Numeric-Value $taskValues[$taskKey]}}
        if($taskValues.ContainsKey('launcher/connection')){$taskConfig[$taskIniName]['launcher/connection']=Enum-Value $taskValues['launcher/connection'] @('Auto','Meta','VDXR','SteamVR','OpenXR')}
        if($taskValues.ContainsKey('launcher/renderer')){$taskConfig[$taskIniName]['launcher/renderer']=Enum-Value $taskValues['launcher/renderer'] @('dxvk','legacy','wined3d','original')}
        $taskConfig[$taskIniName]['gameConfigured']=[bool]$taskValues['launcher/gameexe']
    }elseif($taskIniName -eq 'vr.ini'){
        foreach($taskKey in @('vr/autostart','vr/disablevsync','vr/stereomode','vr/renderfovpercent','vr/cullingfovpercent','vr/nearplanemm','vr/nativeplayerbody','vr/bodyyawfollow','vr/levelhorizon')){if($taskValues.ContainsKey($taskKey)){$taskConfig[$taskIniName][$taskKey]=Numeric-Value ($taskValues[$taskKey] -replace '\s+[;#].*$','')}}
        if($taskValues.ContainsKey('vr/backend')){$taskConfig[$taskIniName]['vr/backend']=Enum-Value $taskValues['vr/backend'] @('Auto','Meta','OpenXR')}
        $taskConfig[$taskIniName]['customRuntimeConfigured']=[bool]$taskValues['vr/openxrruntimejson']
    }else{foreach($taskKey in @('hud/crosshairs','ui/wristcontrolhints')){if($taskValues.ContainsKey($taskKey)){$taskConfig[$taskIniName][$taskKey]=Numeric-Value ($taskValues[$taskKey] -replace '\s+[;#].*$','')}}}
}
$taskIdentity=[ordered]@{mod=@();game=$null;renderer=@()}
foreach($taskBinary in @('ContractsVR.exe','ContractsVR.dll','ContractsVRHost.exe','ContractsOpenXRHost.exe','ContractsVRAudio.dll','openxr_loader.dll')){
    $taskValue=File-Identity (Join-Path $taskMod $taskBinary) $taskBinary;if($taskValue){$taskIdentity.mod+=,$taskValue}
}
$taskGame=''
if($GameExe -and [IO.Path]::IsPathRooted($GameExe) -and [IO.Path]::GetFileName($GameExe) -ieq 'HitmanContracts.exe'){
    $taskGame=[IO.Path]::GetDirectoryName($GameExe);$taskIdentity.game=File-Identity $GameExe 'HitmanContracts.exe'
    foreach($taskBinary in @('d3d8.dll','d3d9.dll','vulkan-1.dll','dxgi.dll','dinput8.dll','RenderD3D.dll','RenderOpenGL.dll')){$taskValue=File-Identity (Join-Path $taskGame $taskBinary) $taskBinary;if($taskValue){$taskIdentity.renderer+=,$taskValue}}
    $taskGameIni=Read-SupportText (Join-Path $taskGame 'HitmanContracts.ini') 'HitmanContracts.ini';$taskGameSettings=[ordered]@{}
    foreach($taskKey in @('Resolution','Window','ColorDepth','Antialias','TextureResolution')){if($taskGameIni -match ('(?im)^\s*'+$taskKey+'\s+([^\r\n]+)')){
        $taskValue=$Matches[1].Trim()
        if($taskKey -eq 'Resolution' -and $taskValue -match '^(\d{2,5})\s*[xX, ]\s*(\d{2,5})$'){$taskGameSettings[$taskKey]=@([int]$Matches[1],[int]$Matches[2])}elseif($taskKey -ne 'Resolution'){$taskGameSettings[$taskKey]=Numeric-Value $taskValue}
    }};$taskConfig['game']=$taskGameSettings
    $taskDxvk=Read-SupportText (Join-Path $taskGame 'dxvk.conf') 'dxvk.conf';$taskDxvkSettings=[ordered]@{}
    foreach($taskKey in @('d3d9.presentInterval','d3d8.batching','d3d9.maxFrameRate')){if($taskDxvk -match ('(?im)^\s*'+[regex]::Escape($taskKey)+'\s*=\s*([a-z0-9.-]+)\s*$')){
        $taskValue=$Matches[1];if($taskValue -ieq 'True' -or $taskValue -ieq 'False'){$taskDxvkSettings[$taskKey]=$taskValue -ieq 'True'}else{$taskDxvkSettings[$taskKey]=Numeric-Value $taskValue}
    }};$taskConfig['dxvk']=$taskDxvkSettings
}
Write-ReportJson 'file-identities.json' $taskIdentity
Write-ReportJson 'settings.json' $taskConfig
$taskRelease=[ordered]@{}
foreach($taskManifestName in @('payload-manifest.json','build-manifest.json')){
    $taskText=Read-SupportText (Join-Path $taskMod $taskManifestName) $taskManifestName
    if(-not $taskText){continue}
    try{
        $taskObject=$taskText|ConvertFrom-Json;$taskSelected=[ordered]@{}
        foreach($taskKey in @('version','installerVersion')){if([string]$taskObject.$taskKey -match '^\d{1,5}(?:\.\d{1,5}){1,3}$'){$taskSelected[$taskKey]=[string]$taskObject.$taskKey}}
        if([string]$taskObject.sourceCommit -match '^[a-fA-F0-9]{40}$'){$taskSelected['sourceCommit']=([string]$taskObject.sourceCommit).ToLowerInvariant()}
        if($taskObject.sourceDirty -is [bool]){$taskSelected['sourceDirty']=$taskObject.sourceDirty}
        $taskRelease[$taskManifestName]=$taskSelected
    }catch{$taskWarnings.Add($taskManifestName+': malformed release metadata omitted')}
};Write-ReportJson 'release.json' $taskRelease
# No identifiers, arbitrary error messages, game content or tracking poses.
$taskStatus=[ordered]@{}
$taskScalarKeys=@('hookInstalled','nativeCameraInstalled','stereoMode','captureEnabled','vrRequested','hostRunning','vrReady','vrError','framesSubmitted','presents','captured','callbackDrops','captureFailures','sourceWidth','sourceHeight','sourceFormat','lastCaptureResult','installResult','sceneFrames','panelFrames','incompleteGameplayFrames','gamePresentFps','panelFps','deviceParametersKnown','deviceBehaviorFlags','deviceAdapterOrdinal','deviceType','swapControlAvailable','swapIntervalBefore','swapIntervalAfter','swapIntervalFailures','audioRouteApplied','audioRouteVerified','audioRouteMatchesRequest','disableVSync','hostReady','hmdPresent','hmdMounted','visible','submitResult','error','leftFrameAgeMs','rightFrameAgeMs','runtimeRefreshHz','hostSubmitHz','observedLeftHz','observedRightHz','stereoPairAvailable','ipcReadCpuMeanMs','uploadCpuMeanMs','submitCpuMeanMs','ipcRejectedReads')
foreach($taskStatusName in @('ContractsVR-status.json','ContractsVRLauncher-status.json','ContractsVRHost-status.json')){
    $taskText=Read-SupportText (Join-Path $taskMod $taskStatusName) $taskStatusName;if(-not $taskText){continue}
    try{
        $taskObject=$taskText|ConvertFrom-Json;$taskSelected=[ordered]@{}
        foreach($taskKey in $taskScalarKeys){if($null -ne $taskObject.$taskKey){$taskNumber=Numeric-Value $taskObject.$taskKey;if($null -ne $taskNumber){$taskSelected[$taskKey]=$taskNumber}}}
        foreach($taskKey in @('phase','renderMode','renderer')){if($null -ne $taskObject.$taskKey){$taskSelected[$taskKey]=Enum-Value $taskObject.$taskKey @('starting','running','running_error','error','stopped','capture_failed','native_camera_failed','submitting','host_starting','waiting_for_f9','stale','mono','stereo','panel','scene','dxvk','legacy','wined3d','original')}}
        $taskStatus[$taskStatusName]=$taskSelected
    }catch{$taskWarnings.Add($taskStatusName+': malformed status omitted')}
};Write-ReportJson 'render-status.json' $taskStatus
$taskStages=[ordered]@{
    '^Contracts VR comfort fixes:'='mod_initializing';'^Native executable profile: Hitman: Contracts Steam 1\.75'='supported_steam_profile';'^Native player skeleton hook enabled'='skeleton_hook';'^Native pose, CameraSpace and engine projection hooks installed'='camera_hooks';'^Native wrist UI channel ready'='native_ui_ready';'^D3D8 capture installed'='capture_installed';'^D3D8 capture hook installation failed'='capture_failed';'^Contracts VR host started'='host_started';'^Contracts VR host exited'='host_exited';'^Contracts (?:Meta|OpenXR) compositor host'='host_initializing';'^Two eye swapchains created'='swapchains_created';'^Headset audio verified\.'='headset_audio_verified';'^Checking the game, headset and audio'='launcher_check';'^Preparing the renderer and game settings'='preparing_renderer';'^Starting Hitman: Contracts'='starting_game';'^Loading the VR mod'='injecting_mod';'^The game is running'='game_running';'^The game exited'='game_exited';'^Unsupported executable profile'='unsupported_game';'^VR IPC reservation or metadata commit failed'='ipc_allocation_failed';'^D3D8 startup:'='d3d8_startup';'^D3D8 capture install:'='d3d8_startup';'^D3D8 capture:'='d3d8_capture'
}
$taskSymbols=@('VK_ERROR_OUT_OF_HOST_MEMORY','VK_ERROR_OUT_OF_DEVICE_MEMORY','VK_ERROR_DEVICE_LOST','VK_ERROR_INITIALIZATION_FAILED','VK_ERROR_INCOMPATIBLE_DRIVER','E_OUTOFMEMORY','E_ACCESSDENIED','D3DERR_DEVICELOST','D3DERR_INVALIDCALL','DXGI_ERROR_DEVICE_REMOVED','DXGI_ERROR_DEVICE_HUNG','XR_ERROR_OUT_OF_MEMORY','XR_ERROR_RUNTIME_FAILURE','XR_ERROR_FORM_FACTOR_UNAVAILABLE')
# Only recognize complete standardized GPU names, never forward a raw device
# description. A DXVK log can outlive the most recent game and its last device
# can be the mod's temporary D3D8 probe, so it is not guaranteed to be the GPU
# chosen by the game itself.
function Dxvk-Device([string]$Name){
    $taskDevice=[ordered]@{vendor='other';scope='last_logged_device_may_be_probe_or_previous_launch'}
    if($Name -match '^(?i:NVIDIA)\s+(?:(?i:GeForce)\s+)?(?<family>(?i:RTX|GTX|GT|Quadro))\s+(?<number>[A-Za-z]?\d{3,5})(?:\s+(?<suffix>(?i:Ti|SUPER)))?$'){
        $taskDevice.vendor='NVIDIA';$taskDevice['model']=($Matches.family+' '+$Matches.number+$(if($Matches.suffix){' '+$Matches.suffix}else{''})).ToUpperInvariant()
    }elseif($Name -match '^(?i:AMD)\s+(?i:Radeon)\s+(?<family>(?i:RX|R[579]))\s+(?<number>\d{3,5})(?:\s+(?<suffix>(?i:XT|XTX)))?$'){
        $taskDevice.vendor='AMD';$taskDevice['model']=($Matches.family+' '+$Matches.number+$(if($Matches.suffix){' '+$Matches.suffix}else{''})).ToUpperInvariant()
    }elseif($Name -match '^(?i:Intel)(?:\(R\))?\s+(?<family>(?i:Arc|UHD|HD|Iris))(?:\(TM\)|\(R\))?\s+(?<number>[A-Za-z]?\d{3,4})(?:\s+(?i:Graphics))?$'){
        $taskDevice.vendor='Intel';$taskDevice['model']=($Matches.family+' '+$Matches.number).ToUpperInvariant()
    }
    return $taskDevice
}
function Summarize-Log([string]$Path,[string]$Label){
    $taskText=Read-SupportText $Path $Label $true;if(-not $taskText){return $null}
    $taskEntries=New-Object 'System.Collections.Generic.List[object]';$taskLineNumber=0;$taskOmitted=0
    $taskDxvkLog=$Label -match '^(?i:(?:managed-)?HitmanContracts_d3d9\.log)$'
    $taskDxvkDevice=$null;$taskDeviceLinePending=$false;$taskDriverLinePending=$false
    foreach($taskRaw in ($taskText -split '\r?\n'|Select-Object -Last 20000)){
        $taskLineNumber++;$taskLine=$taskRaw -replace '^\[\d+\]\s*','';$taskEntry=[ordered]@{line=$taskLineNumber}
        if($taskDxvkLog){
            if($taskLine -match '^info:\s+Creating device:\s*$'){
                $taskDxvkDevice=[ordered]@{vendor='other';scope='last_logged_device_may_be_probe_or_previous_launch'}
                $taskDeviceLinePending=$true;$taskDriverLinePending=$false
            }elseif($taskDeviceLinePending){
                $taskDeviceLinePending=$false;$taskDriverLinePending=$true
                if($taskLine -match '^info:\s+([^:\r\n]+):\s*$'){$taskDxvkDevice=Dxvk-Device $Matches[1].Trim()}
            }elseif($taskDriverLinePending){
                $taskDriverLinePending=$false
                if($taskDxvkDevice.vendor -ne 'other' -and $taskLine -match '^info:\s+Driver\s*:\s*(NVIDIA|AMD|Intel)\s+(\d{1,5}(?:\.\d{1,5}){1,3})\s*$' -and $Matches[1] -ieq $taskDxvkDevice.vendor){$taskDxvkDevice['driverVersion']=$Matches[2]}
            }
        }
        foreach($taskPattern in $taskStages.Keys){if($taskLine -match $taskPattern){$taskEntry['stage']=$taskStages[$taskPattern];break}}
        $taskFound=@($taskSymbols|Where-Object {$taskLine.Contains($_)});if($taskFound.Count){$taskEntry['apiResults']=$taskFound}
        $taskCodes=@([regex]::Matches($taskLine,'(?i)\b(?:code|result|HRESULT|hr|error)\s*[:=]?\s*(0x[0-9a-f]{1,8}|-?\d{1,10})\b')|ForEach-Object {$_.Groups[1].Value.ToLowerInvariant()});if($taskCodes.Count){$taskEntry['codes']=$taskCodes}
        if($taskLine -match '(?i)\b(?:out of (?:host |device |video )?memory|allocation failed|cannot allocate|failed to allocate)\b'){$taskEntry['memoryFailure']=$true}
        if($taskLine -match '(?i)\bDXVK\s*:?\s*v?(\d{1,3}\.\d{1,3}(?:\.\d{1,3})?)\b'){$taskEntry['dxvkVersion']=$Matches[1]}
        if($taskLine -match '(?i)\b(?:CreateDevice|Direct3DCreate8|GetAdapterDisplayMode|Present|Reset|probe window|hook targets|enable hooks|release probe)\b'){$taskEntry['operation']=$Matches[0].ToLowerInvariant()}
        if($taskEntry.Count -gt 1){$taskEntries.Add($taskEntry)}elseif($taskRaw.Trim()){$taskOmitted++}
    };$taskSummary=[ordered]@{scannedLines=$taskLineNumber;omittedFreeFormLines=$taskOmitted;events=@($taskEntries|Select-Object -Last 4000)}
    if($null -ne $taskDxvkDevice){$taskSummary['lastDxvkDevice']=$taskDxvkDevice}
    return $taskSummary
}
$taskLogs=[ordered]@{}
foreach($taskFile in @('ContractsVR.log','ContractsVRLauncher.log','ContractsVRHost.log')){$taskValue=Summarize-Log (Join-Path $taskMod $taskFile) $taskFile;if($taskValue){$taskLogs[$taskFile]=$taskValue}}
if($taskGame){foreach($taskDirectory in @($taskGame,(Join-Path $taskGame '.contracts-vr-renderer-backup/trial-logs'))){foreach($taskFile in @('HitmanContracts_d3d8.log','HitmanContracts_d3d9.log','HitmanContracts_dxgi.log')){
    $taskLabel=if($taskDirectory -eq $taskGame){$taskFile}else{'managed-'+$taskFile};$taskValue=Summarize-Log (Join-Path $taskDirectory $taskFile) $taskLabel;if($taskValue){$taskLogs[$taskLabel]=$taskValue}
}}};Write-ReportJson 'startup-events.json' $taskLogs
$taskJournal=Read-SupportText (Join-Path $taskMod 'ContractsVR-startup.jsonl') 'ContractsVR-startup.jsonl' $true
$taskJournalEntries=New-Object 'System.Collections.Generic.List[object]'
foreach($taskLine in ($taskJournal -split '\r?\n'|Select-Object -Last 4000)){
    if(-not $taskLine.Trim()){continue}
    try{
        $taskObject=$taskLine|ConvertFrom-Json;$taskEntry=[ordered]@{}
        if($taskObject.event){$taskEntry['event']=Enum-Value $taskObject.event @('session','stage','result','exception-observed')}
        if($taskObject.stage){$taskEntry['stage']=Enum-Value $taskObject.stage @('startup','native-hooks','capture.load','capture.create-api','capture.display-mode','capture.create-hal','capture.create-ref','capture.hooks','capture.release','capture.ready','bridge-loop')}
        foreach($taskKey in @('tick','operation','rva','availablePhysicalMiB','availableCommitMiB','availableVirtualMiB','privateMiB')){if($null -ne $taskObject.$taskKey){$taskNumber=Numeric-Value $taskObject.$taskKey;if($null -ne $taskNumber){$taskEntry[$taskKey]=$taskNumber}}}
        if([string]$taskObject.code -match '^0x[0-9a-fA-F]{8}$'){$taskEntry['code']=([string]$taskObject.code).ToLowerInvariant()}
        if($taskObject.module){$taskEntry['module']=Module-Value $taskObject.module}
        if($taskEntry.Count){$taskJournalEntries.Add($taskEntry)}
    }catch{if(-not $taskWarnings.Contains('ContractsVR-startup.jsonl: malformed record omitted')){$taskWarnings.Add('ContractsVR-startup.jsonl: malformed record omitted')}}
}
Write-ReportJson 'startup-journal.json' ([ordered]@{events=@($taskJournalEntries|Select-Object -Last 4000)})
try{
    $taskOS=Get-CimInstance Win32_OperatingSystem;$taskOSSelected=[ordered]@{}
    foreach($taskKey in @('Version','BuildNumber')){if([string]$taskOS.$taskKey -match '^\d{1,8}(?:\.\d{1,8}){0,3}$'){$taskOSSelected[$taskKey]=[string]$taskOS.$taskKey}}
    $taskOSSelected['architecture']=if([string]$taskOS.OSArchitecture -match '64'){'64-bit'}else{'32-bit'}
    foreach($taskKey in @('TotalVisibleMemorySize','FreePhysicalMemory','TotalVirtualMemorySize','FreeVirtualMemory')){$taskNumber=Numeric-Value $taskOS.$taskKey;if($null -ne $taskNumber){$taskOSSelected[$taskKey+'KiB']=$taskNumber}}
    $taskGPU=@(Get-CimInstance Win32_VideoController|ForEach-Object {
        $taskGpuSelected=[ordered]@{vendor='other'};$taskGpuName=[string]$_.Name
        if($taskGpuName -match '(?i)\bNVIDIA\b'){$taskGpuSelected.vendor='NVIDIA';if($taskGpuName -match '(?i)\b(?:GeForce )?((?:RTX|GTX|GT|Quadro)\s*[A-Z]?\d{3,5}(?:\s*(?:Ti|SUPER))?)\b'){$taskGpuSelected['model']=$Matches[1].ToUpperInvariant()}}
        elseif($taskGpuName -match '(?i)\b(?:AMD|Radeon)\b'){$taskGpuSelected.vendor='AMD';if($taskGpuName -match '(?i)\b((?:RX|R[579])\s*\d{3,5}(?:\s*(?:XT|XTX))?)\b'){$taskGpuSelected['model']=$Matches[1].ToUpperInvariant()}}
        elseif($taskGpuName -match '(?i)\bIntel\b'){$taskGpuSelected.vendor='Intel';if($taskGpuName -match '(?i)\b((?:Arc|UHD|HD|Iris)\s*[A-Z]?\d{3,4})\b'){$taskGpuSelected['model']=$Matches[1]}}
        if([string]$_.DriverVersion -match '^\d{1,8}(?:\.\d{1,8}){0,3}$'){$taskGpuSelected['driverVersion']=[string]$_.DriverVersion}
        if($_.DriverDate -is [DateTime]){$taskGpuSelected['driverDate']=$_.DriverDate.ToString('yyyy-MM-dd')};$taskGpuSelected
    });Write-ReportJson 'system.json' ([ordered]@{os=$taskOSSelected;gpu=$taskGPU})
}catch{$taskWarnings.Add('System information unavailable')}
function Event-Fields($Event){
    $taskFields=@{}
    try{[xml]$taskXml=$Event.ToXml();foreach($taskData in $taskXml.Event.EventData.Data){if($taskData.Name){$taskFields[[string]$taskData.Name]=[string]$taskData.'#text'}}}catch{}
    return $taskFields
}
try{
    $taskEvents=New-Object 'System.Collections.Generic.List[object]'
    foreach($taskEvent in (Get-WinEvent -FilterHashtable @{LogName='Application';Id=1000,1001;StartTime=[DateTime]::Now.AddDays(-3)} -MaxEvents 200 -ErrorAction Stop)){
        $taskFields=Event-Fields $taskEvent;$taskApp=if($taskEvent.Id -eq 1000){$taskFields['AppName']}else{$taskFields['P1']}
        if($taskApp -ine 'HitmanContracts.exe'){continue};$taskEntry=[ordered]@{id=[int]$taskEvent.Id;application='HitmanContracts.exe'}
        $taskModule=if($taskEvent.Id -eq 1000){$taskFields['ModuleName']}else{$taskFields['P4']};$taskModule=[IO.Path]::GetFileName([string]$taskModule)
        $taskEntry['module']=Module-Value $taskModule
        $taskCode=if($taskEvent.Id -eq 1000){$taskFields['ExceptionCode']}else{$taskFields['P7']};if([string]$taskCode -match '^(?:0x)?([0-9a-fA-F]{8})$'){$taskEntry['exceptionCode']='0x'+$Matches[1].ToLowerInvariant()}
        $taskOffset=if($taskEvent.Id -eq 1000){$taskFields['FaultingOffset']}else{$taskFields['P8']};if([string]$taskOffset -match '^(?:0x)?([0-9a-fA-F]{1,16})$'){$taskEntry['offset']='0x'+$Matches[1].ToLowerInvariant()}
        $taskEvents.Add($taskEntry);if($taskEvents.Count -ge 20){break}
    };Write-ReportJson 'windows-crash-events.json' ([ordered]@{events=$taskEvents.ToArray()})
}catch{$taskWarnings.Add('Recent Windows crash events unavailable')}
Write-ReportJson 'collection.json' ([ordered]@{formatVersion=2;privacy='allowlisted_technical_fields_only';warnings=@($taskWarnings);gameStarted=$false;settingsChanged=$false;uploaded=$false})
$taskReadme=@"
Contracts VR technical diagnostic report

Created locally by your request. Nothing is uploaded automatically.
Collected: mod/game/renderer hashes and sizes; selected numeric graphics
settings; recognized startup stages and API error codes; rendering/readiness
counters; Windows build, GPU model/driver, physical and system commit memory
available/totals; recent Contracts fault module basenames, exception codes and
offsets (up to 20 events/3 days).

When available, a recognized DXVK log device model and driver version are
included. They describe the last logged device, which may be a temporary probe
or belong to a previous launch; they do not prove the active gameplay GPU.

Raw logs/configuration/status files and Windows event messages are NOT included.
Unknown free-form lines/fields are omitted. Account/computer names, local paths,
emails, network addresses, device IDs, tracking poses, process lists, game assets,
saves, recordings and memory dumps are NOT collected. No game was started and
no settings were changed. No memory dump was created.

Review this report before sharing the ZIP. Only the files in this report folder
are included. Share it manually with the mod developer if you choose to do so.
"@
[IO.File]::WriteAllText((Join-Path $taskFolder 'README.txt'),$taskReadme,$taskUtf8)
$taskZip=$taskFolder+'.zip';Compress-Archive -LiteralPath $taskFolder -DestinationPath $taskZip
if($ResultFile){[IO.File]::WriteAllText([IO.Path]::GetFullPath($ResultFile),([ordered]@{archive=$taskZip}|ConvertTo-Json),$taskUtf8)}
Write-Output ('Diagnostics saved: '+$taskZip)
Write-Output 'Technical fields only; no raw logs or personal paths. Nothing was uploaded.'
