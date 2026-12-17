[CmdletBinding(SupportsShouldProcess=$true,ConfirmImpact='Medium')]
param(
    [ValidateSet('Preflight','Enable','Restore','Original','System','Launch')][string]$Action='Preflight',
    [string]$GameDirectory,
    [string]$BundleDirectory,
    [string]$BackupDirectory,
    [string]$LauncherPath
)
$ErrorActionPreference='Stop'
if(-not $GameDirectory){
    $configuration=Join-Path (Split-Path $PSScriptRoot) 'launcher.ini'
    $selectedExe=$null
    if(Test-Path -LiteralPath $configuration -PathType Leaf){
        # Read the launcher's selection as text, including UTF-16/UTF-8 BOMs.
        # Paths must never be expanded or evaluated as PowerShell expressions.
        $reader=[IO.File]::OpenText($configuration)
        try{
            $inLauncher=$false
            while($null -ne ($line=$reader.ReadLine())){
                $line=$line.Trim()
                if($line -match '^\[([^\]]+)\]\s*$'){$inLauncher=$Matches[1] -ieq 'Launcher';continue}
                if($inLauncher -and $line -match '^GameExe\s*=(.*)$'){
                    $selectedExe=$Matches[1].Trim()
                    if($selectedExe.Length -ge 2 -and $selectedExe[0] -eq '"' -and $selectedExe[$selectedExe.Length-1] -eq '"'){
                        $selectedExe=$selectedExe.Substring(1,$selectedExe.Length-2)
                    }
                    break
                }
            }
        }finally{$reader.Dispose()}
    }
    if($selectedExe){
        if($selectedExe -notmatch '^(?:[A-Za-z]:[\\/]|\\\\[^\\/]+[\\/][^\\/]+[\\/])'){
            throw 'The launcher.ini GameExe selection must be an absolute executable path.'
        }
        $selectedExe=[IO.Path]::GetFullPath($selectedExe)
        if([IO.Path]::GetFileName($selectedExe) -ine 'HitmanContracts.exe'){
            throw 'The launcher.ini GameExe selection must name HitmanContracts.exe.'
        }
        $GameDirectory=[IO.Path]::GetDirectoryName($selectedExe)
    }else{throw 'Choose HitmanContracts.exe in Contracts VR settings first, or pass -GameDirectory explicitly. No game directory was guessed.'}
}
if(-not $BundleDirectory){
    $BundleDirectory=Join-Path (Split-Path $PSScriptRoot) 'renderer-dxvk-x86'
}
Import-Module (Join-Path $PSScriptRoot 'contracts-renderer-trial.psm1') -Force
$arguments=@{Action=$Action;GameDirectory=$GameDirectory;BundleDirectory=$BundleDirectory}
if($BackupDirectory){$arguments.BackupDirectory=$BackupDirectory}
if($LauncherPath){$arguments.LauncherPath=$LauncherPath}
if($WhatIfPreference){$arguments.WhatIf=$true}
if($PSBoundParameters.ContainsKey('Confirm')){$arguments.Confirm=$PSBoundParameters.Confirm}
Invoke-ContractsRendererTrial @arguments
