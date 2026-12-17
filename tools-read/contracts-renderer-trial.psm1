Set-StrictMode -Version 2
$script:RendererFiles=@('d3d8.dll','d3d9.dll','dxvk.conf')
$script:SupportedExeProfiles=@{
    '51a17df39de3d725484c6b4b4a96bf0d45b4ab6e82effc80230e58ca7859f09d'='retail-174'
    '189f8ce2e40603db1387266e960fcf102c479ad4de83d31b1cbfe3647b6cd702'='steam-175'
    # Add a new executable only after its native VR profile is validated.
}
$script:InstalledHashes=@{
    'd3d8.dll'='9152ba43386e756790a66f61cdcee01b3287d156d4161c7456d816faa82fc364'
    'd3d9.dll'='265888c31ca78dffa290c39cb7e50bfb02762590e41927906e46fb32f01497fa'
    'dxvk.conf'='fb7a92abe57007512c0e847a9386f569077fc9211da1f58a19707a2f746df612'
}

function Get-RendererHash([string]$Path){
    if(-not(Test-Path -LiteralPath $Path -PathType Leaf)){return $null}
    return (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash.ToLowerInvariant()
}
function Get-RendererRunningProcesses {
    @(Get-Process HitmanContracts,ContractsVRHost,ContractsOpenXRHost -ErrorAction SilentlyContinue | Select-Object Id,ProcessName,Path)
}
function Assert-RendererStopped {
    $running=@(Get-RendererRunningProcesses)
    if($running.Count){throw ('Close Hitman Contracts and its VR host before switching the renderer. Running PIDs: '+(($running | ForEach-Object {$_.Id}) -join ', '))}
}
function New-RendererContext([string]$GameDirectory,[string]$BundleDirectory,[string]$BackupDirectory){
    $game=(Resolve-Path -LiteralPath $GameDirectory -ErrorAction Stop).Path.TrimEnd('\')
    if($game -match '^[A-Za-z]:$'){throw 'GameDirectory must name the game folder, not a drive root.'}
    if(-not(Test-Path -LiteralPath $game -PathType Container)){throw 'GameDirectory must be an existing directory.'}
    $exe=Join-Path $game 'HitmanContracts.exe'
    $exeHash=Get-RendererHash $exe
    if(-not $exeHash -or -not $script:SupportedExeProfiles.ContainsKey($exeHash)){throw 'The game EXE does not match a supported Contracts build.'}
    if(-not $BackupDirectory){$BackupDirectory=Join-Path $game '.contracts-vr-renderer-backup'}
    $backup=[IO.Path]::GetFullPath($BackupDirectory).TrimEnd('\')
    if($backup -eq $game -or -not $backup.StartsWith($game+'\',[StringComparison]::OrdinalIgnoreCase)){
        throw 'BackupDirectory must be a child directory inside the explicitly selected game directory.'
    }
    $bundle=if($BundleDirectory){[IO.Path]::GetFullPath($BundleDirectory).TrimEnd('\')}else{$null}
    [pscustomobject]@{Game=$game;Exe=$exe;ExeSha256=$exeHash;Profile=$script:SupportedExeProfiles[$exeHash];Bundle=$bundle;Backup=$backup;Manifest=(Join-Path $backup 'manifest.json');State=(Join-Path $backup 'state.json')}
}
function Assert-RendererBundle($Context){
    if(-not $Context.Bundle){throw 'BundleDirectory is required to enable the DXVK trial.'}
    foreach($name in $script:RendererFiles){
        $file=Join-Path $Context.Bundle $name
        if((Get-RendererHash $file) -ne $script:InstalledHashes[$name]){throw "Unverified DXVK bundle file: $name"}
        if($name.EndsWith('.dll')){
            $data=[IO.File]::ReadAllBytes($file)
            $pe=[BitConverter]::ToInt32($data,0x3C)
            if($data[0] -ne 0x4D -or $data[1] -ne 0x5A -or $pe -lt 0 -or $pe -gt $data.Length-6 -or
               [BitConverter]::ToUInt32($data,$pe) -ne 0x4550 -or [BitConverter]::ToUInt16($data,$pe+4) -ne 0x14C){
                throw "The verified renderer DLL must be a PE32 x86 image: $name"
            }
        }
    }
}
function Read-RendererManifest($Context){
    if(-not(Test-Path -LiteralPath $Context.Manifest -PathType Leaf)){return $null}
    $manifest=Get-Content -LiteralPath $Context.Manifest -Raw | ConvertFrom-Json
    if($manifest.schema -ne 1 -or $manifest.gameDirectory -ne $Context.Game -or $manifest.gameExeSha256 -ne $Context.ExeSha256){
        throw 'The immutable renderer backup manifest belongs to another directory/build.'
    }
    $entries=@($manifest.files)
    if($entries.Count -ne $script:RendererFiles.Count){throw 'Unexpected backup file count.'}
    foreach($name in $script:RendererFiles){
        $entry=@($entries | Where-Object {$_.name -eq $name})
        if($entry.Count -ne 1 -or $entry[0].installedSha256 -ne $script:InstalledHashes[$name]){throw "Invalid backup entry: $name"}
        if($entry[0].existed){
            $copy=Join-Path (Join-Path $Context.Backup 'originals') $name
            if(-not $entry[0].originalSha256 -or (Get-RendererHash $copy) -ne $entry[0].originalSha256){throw "Original renderer backup is missing or changed: $name"}
        }elseif($entry[0].originalSha256){throw "Absent original unexpectedly has a hash: $name"}
    }
    return $manifest
}
function Get-RendererFileState($Context,$Manifest){
    foreach($name in $script:RendererFiles){
        $hash=Get-RendererHash (Join-Path $Context.Game $name)
        $kind=if($hash -eq $script:InstalledHashes[$name]){'dxvk-trial'}elseif(-not $hash){'absent'}else{'original-or-other'}
        if($Manifest){
            $entry=@($Manifest.files | Where-Object {$_.name -eq $name})[0]
            if($entry.existed -and $hash -eq $entry.originalSha256){$kind='original'}
            elseif(-not $entry.existed -and -not $hash){$kind='original-absent'}
            elseif($hash -and $hash -ne $entry.installedSha256){$kind='changed'}
        }
        [pscustomobject]@{name=$name;sha256=$hash;state=$kind}
    }
}
function Assert-RendererKnownState($Context,$Manifest,[switch]$InstalledOnly){
    foreach($entry in $Manifest.files){
        $hash=Get-RendererHash (Join-Path $Context.Game $entry.name)
        if($InstalledOnly){
            if($hash -ne $entry.installedSha256){throw "The active DXVK trial file is missing or changed: $($entry.name)"}
        }elseif($hash -and $hash -ne $entry.installedSha256 -and (-not $entry.existed -or $hash -ne $entry.originalSha256)){
            throw "Renderer file changed outside this trial; it has been left untouched: $($entry.name)"
        }
    }
}
function Write-RendererState($Context,[string]$Phase){
    $state=[ordered]@{schema=1;phase=$Phase;updatedUtc=[DateTime]::UtcNow.ToString('o')}
    [IO.File]::WriteAllText($Context.State,($state | ConvertTo-Json),(New-Object Text.UTF8Encoding($false)))
}
function New-RendererLogDirectory($Context){
    $logs=Join-Path $Context.Backup 'trial-logs'
    [IO.Directory]::CreateDirectory($logs) | Out-Null
    return $logs
}
function Save-RendererBackup($Context){
    if(Test-Path -LiteralPath $Context.Backup){
        if(@(Get-ChildItem -LiteralPath $Context.Backup -Force).Count){throw 'Backup directory already contains files without a valid manifest; no backup will be overwritten.'}
    }
    $originals=Join-Path $Context.Backup 'originals'
    New-Item -ItemType Directory -Path $originals -Force | Out-Null
    $entries=@(foreach($name in $script:RendererFiles){
        $source=Join-Path $Context.Game $name
        $hash=Get-RendererHash $source
        if($name.EndsWith('.dll') -and $hash -eq $script:InstalledHashes[$name]){throw "DXVK is already present without an original backup: $name"}
        if($hash){
            $copy=Join-Path $originals $name
            if(Test-Path -LiteralPath $copy){throw "Refusing to overwrite backup: $name"}
            Copy-Item -LiteralPath $source -Destination $copy
            if((Get-RendererHash $copy) -ne $hash){throw "Original backup verification failed: $name"}
        }
        [pscustomobject]@{name=$name;existed=[bool]$hash;originalSha256=$hash;installedSha256=$script:InstalledHashes[$name]}
    })
    $manifest=[ordered]@{schema=1;release='DXVK 3.1.1';gameDirectory=$Context.Game;gameExeSha256=$Context.ExeSha256;createdUtc=[DateTime]::UtcNow.ToString('o');files=$entries}
    $bytes=(New-Object Text.UTF8Encoding($false)).GetBytes(($manifest | ConvertTo-Json -Depth 5))
    $stream=[IO.File]::Open($Context.Manifest,[IO.FileMode]::CreateNew,[IO.FileAccess]::Write,[IO.FileShare]::None)
    try{$stream.Write($bytes,0,$bytes.Length)}finally{$stream.Dispose()}
    return Read-RendererManifest $Context
}

function Invoke-RendererSwitch($Context,$Manifest,[bool]$Enable,[bool]$SystemD3D8=$false){
    # Stage and verify the complete set before changing the first file. A
    # failed copy rolls back the set so a mixed DXVK pair cannot be launched.
    $transaction=Join-Path $Context.Backup ('switch-'+[Guid]::NewGuid().ToString('N'))
    New-Item -ItemType Directory -Path $transaction | Out-Null
    $steps=@()
    try{
        foreach($entry in $Manifest.files){
            $target=Join-Path $Context.Game $entry.name
            if((Test-Path -LiteralPath $target) -and ((Get-Item -LiteralPath $target -Force).Attributes -band [IO.FileAttributes]::ReparsePoint)){throw "Renderer file is a link and was not changed: $($entry.name)"}
            $beforeHash=Get-RendererHash $target
            $before=Join-Path $transaction ($entry.name+'.before')
            if($beforeHash){Copy-Item -LiteralPath $target -Destination $before;if((Get-RendererHash $before) -ne $beforeHash){throw 'Could not verify renderer transaction backup.'}}
            $after=Join-Path $transaction ($entry.name+'.after')
            $afterHash=$null
            if($Enable){$source=Join-Path $Context.Bundle $entry.name;$afterHash=$entry.installedSha256}
            elseif($entry.existed -and (-not $SystemD3D8 -or $entry.name -ne 'd3d8.dll')){$source=Join-Path (Join-Path $Context.Backup 'originals') $entry.name;$afterHash=$entry.originalSha256}
            if($afterHash){Copy-Item -LiteralPath $source -Destination $after;if((Get-RendererHash $after) -ne $afterHash){throw 'Could not verify staged renderer file.'}}
            $steps+=@([pscustomobject]@{target=$target;before=$before;beforeHash=$beforeHash;after=$after;afterHash=$afterHash})
        }
        Assert-RendererStopped
        Assert-RendererKnownState $Context $Manifest
        Write-RendererState $Context $(if($Enable){'changing'}else{'restoring'})
        try{
            foreach($step in $steps){
                Assert-RendererStopped
                if($step.afterHash){Copy-Item -LiteralPath $step.after -Destination $step.target -Force -ErrorAction Stop}
                elseif(Test-Path -LiteralPath $step.target){Remove-Item -LiteralPath $step.target -Force -ErrorAction Stop}
                if((Get-RendererHash $step.target) -ne $step.afterHash){throw 'Renderer switch verification failed.'}
            }
            Write-RendererState $Context $(if($Enable){'enabled'}elseif($SystemD3D8){'system-d3d8'}else{'restored'})
        }catch{
            $cause=$_.Exception.Message;$rollbackOkay=$true
            foreach($step in $steps){
                try{
                    if((Get-RendererHash $step.target) -eq $step.beforeHash){continue}
                    if($step.beforeHash){Copy-Item -LiteralPath $step.before -Destination $step.target -Force -ErrorAction Stop}
                    elseif(Test-Path -LiteralPath $step.target){Remove-Item -LiteralPath $step.target -Force -ErrorAction Stop}
                    if((Get-RendererHash $step.target) -ne $step.beforeHash){$rollbackOkay=$false}
                }catch{$rollbackOkay=$false}
            }
            if($rollbackOkay){Write-RendererState $Context 'rolled-back';throw ('Renderer switch failed; the previous renderer was restored. '+$cause)}
            Write-RendererState $Context 'recovery-required'
            throw ('Renderer switch failed and could not fully restore the previous files. Do not launch until the file lock/permissions problem is resolved. '+$cause)
        }
    }finally{
        # Remove exact files in our new transaction only, without recursion.
        # Preserve recovery material if rollback failed.
        $state=if(Test-Path -LiteralPath $Context.State){Get-Content -LiteralPath $Context.State -Raw|ConvertFrom-Json}else{$null}
        if(-not $state -or $state.phase -ne 'recovery-required'){
            foreach($entry in $Manifest.files){foreach($suffix in @('.before','.after')){$temporary=Join-Path $transaction ($entry.name+$suffix);if(Test-Path -LiteralPath $temporary){Remove-Item -LiteralPath $temporary -Force}}}
            Remove-Item -LiteralPath $transaction
        }
    }
}

function Invoke-ContractsRendererTrial {
    [CmdletBinding(SupportsShouldProcess=$true,ConfirmImpact='Medium')]
    param(
        [ValidateSet('Preflight','Enable','Restore','Original','System','Launch')][string]$Action='Preflight',
        [string]$GameDirectory,
        [string]$BundleDirectory,
        [string]$BackupDirectory,
        [string]$LauncherPath
    )
    $context=New-RendererContext $GameDirectory $BundleDirectory $BackupDirectory
    $manifest=Read-RendererManifest $context
    $running=@(Get-RendererRunningProcesses)
    if($Action -eq 'Preflight'){
        $bundleVerified=$false
        if($context.Bundle){Assert-RendererBundle $context;$bundleVerified=$true}
        return [pscustomobject]@{gameDirectory=$context.Game;gameExeSha256=$context.ExeSha256;gameProfile=$context.Profile;backupDirectory=$context.Backup;bundleVerified=$bundleVerified;backupExists=[bool]$manifest;runningProcesses=$running;canSwitch=($running.Count -eq 0);files=@(Get-RendererFileState $context $manifest)}
    }
    Assert-RendererStopped
    if($Action -eq 'Original'){
        if($manifest){$Action='Restore'}else{
            foreach($name in @('d3d8.dll','d3d9.dll')){
                if((Get-RendererHash (Join-Path $context.Game $name)) -eq $script:InstalledHashes[$name]){
                    throw 'Managed DXVK files exist without the original backup. Restore the complete backup or verify the game before selecting Original.'
                }
            }
            # A clean installation requires no backup and no changes. Existing
            # third-party originals are retained rather than replaced by DLLs
            # copied from another installation.
            return [pscustomobject]@{action='Original';gameDirectory=$context.Game;backupDirectory=$context.Backup;files=@(Get-RendererFileState $context $null)}
        }
    }
    if($Action -eq 'Enable'){
        Assert-RendererBundle $context
        if($manifest){Assert-RendererKnownState $context $manifest}
        elseif(Test-Path -LiteralPath $context.Backup){
            if(@(Get-ChildItem -LiteralPath $context.Backup -Force).Count){throw 'Existing backup directory has no valid immutable manifest.'}
        }
        if(-not $manifest){
            foreach($name in @('d3d8.dll','d3d9.dll')){
                if((Get-RendererHash (Join-Path $context.Game $name)) -eq $script:InstalledHashes[$name]){throw "DXVK is already present without an original backup: $name"}
            }
        }
        if($PSCmdlet.ShouldProcess($context.Game,'Back up original renderer files and enable the verified x86 DXVK trial')){
            if(-not $manifest){$manifest=Save-RendererBackup $context}
            Invoke-RendererSwitch $context $manifest $true
            try{New-RendererLogDirectory $context | Out-Null}
            catch{Write-Warning ('Could not create the DXVK log directory. '+$_.Exception.Message)}
        }
    }elseif($Action -eq 'System'){
        if($manifest){Assert-RendererKnownState $context $manifest}
        else{
            foreach($name in @('d3d8.dll','d3d9.dll')){
                if((Get-RendererHash (Join-Path $context.Game $name)) -eq $script:InstalledHashes[$name]){
                    throw 'Managed DXVK files exist without an original backup. Restore the backup before selecting system DirectX 8.'
                }
            }
            if(-not(Test-Path -LiteralPath (Join-Path $context.Game 'd3d8.dll') -PathType Leaf)){
                return [pscustomobject]@{action='System';gameDirectory=$context.Game;backupDirectory=$context.Backup;files=@(Get-RendererFileState $context $null)}
            }
        }
        if($PSCmdlet.ShouldProcess($context.Game,'Preserve the original renderer backup and select system DirectX 8')){
            if(-not $manifest){$manifest=Save-RendererBackup $context}
            Invoke-RendererSwitch $context $manifest $false $true
        }
    }elseif($Action -eq 'Restore'){
        if(-not $manifest){throw 'No original renderer backup exists for this directory.'}
        Assert-RendererKnownState $context $manifest
        if($PSCmdlet.ShouldProcess($context.Game,'Restore exact original renderer files and original absence of trial-only files')){
            Invoke-RendererSwitch $context $manifest $false
        }
    }elseif($Action -eq 'Launch'){
        if(-not $manifest){throw 'Enable the verified DXVK trial before launching it.'}
        Assert-RendererKnownState $context $manifest -InstalledOnly
        if(-not $LauncherPath){throw 'LauncherPath must name the selected VR package LaunchVR.exe.'}
        $launcher=(Resolve-Path -LiteralPath $LauncherPath -ErrorAction Stop).Path
        if([IO.Path]::GetFileName($launcher) -ne 'LaunchVR.exe'){throw 'LauncherPath must name LaunchVR.exe.'}
        if($PSCmdlet.ShouldProcess($context.Exe,"Launch with DXVK through $launcher")){
            $previousConfig=[Environment]::GetEnvironmentVariable('DXVK_CONFIG_FILE','Process')
            $previousLogs=[Environment]::GetEnvironmentVariable('DXVK_LOG_PATH','Process')
            try{
                $logs=New-RendererLogDirectory $context
                [Environment]::SetEnvironmentVariable('DXVK_CONFIG_FILE',(Join-Path $context.Game 'dxvk.conf'),'Process')
                [Environment]::SetEnvironmentVariable('DXVK_LOG_PATH',$logs,'Process')
                & $launcher $context.Exe
                if($LASTEXITCODE -ne 0){throw "VR launcher exited with code $LASTEXITCODE"}
            }finally{
                [Environment]::SetEnvironmentVariable('DXVK_CONFIG_FILE',$previousConfig,'Process')
                [Environment]::SetEnvironmentVariable('DXVK_LOG_PATH',$previousLogs,'Process')
            }
        }
    }
    return [pscustomobject]@{action=$Action;gameDirectory=$context.Game;backupDirectory=$context.Backup;files=@(Get-RendererFileState $context (Read-RendererManifest $context))}
}
Export-ModuleMember -Function Invoke-ContractsRendererTrial
