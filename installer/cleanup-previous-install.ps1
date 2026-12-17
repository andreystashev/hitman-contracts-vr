param(
    [ValidateSet('Preflight','Migrate','Cleanup')][string]$Phase='Preflight',
    [string]$PreviousDirectory='',
    [Parameter(Mandatory=$true)][string]$NewDirectory,
    [Parameter(Mandatory=$true)][string]$GameExe,
    [Parameter(Mandatory=$true)][string]$AppId,
    [string]$UninstallerPath='',
    [string]$ResultFile=''
)
$ErrorActionPreference='Stop'
# This helper never executes an old uninstaller or deletes a directory tree.
# Old ownership is a scoped local marker, never authority for arbitrary paths.
if(-not ('ContractsCleanupPaths' -as [type])){
Add-Type -TypeDefinition @"
using System;
using System.IO;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using Microsoft.Win32.SafeHandles;
public static class ContractsCleanupPaths {
    [StructLayout(LayoutKind.Sequential)] struct FileInfo {
        public uint Attributes; public System.Runtime.InteropServices.ComTypes.FILETIME Created,Accessed,Written;
        public uint Serial,SizeHigh,SizeLow,Links,IndexHigh,IndexLow;
    }
    [StructLayout(LayoutKind.Sequential)] struct Disposition { public byte DeleteFile; }
    [DllImport("kernel32.dll",CharSet=CharSet.Unicode,SetLastError=true)] static extern IntPtr CreateFileW(string p,uint access,uint share,IntPtr security,uint creation,uint flags,IntPtr template);
    [DllImport("kernel32.dll",SetLastError=true)] static extern bool GetFileInformationByHandle(IntPtr h,out FileInfo info);
    [DllImport("kernel32.dll",CharSet=CharSet.Unicode,SetLastError=true)] static extern uint GetFinalPathNameByHandleW(IntPtr h,System.Text.StringBuilder p,uint count,uint flags);
    [DllImport("kernel32.dll",CharSet=CharSet.Unicode,SetLastError=true)] static extern uint GetFileAttributesW(string p);
    [DllImport("kernel32.dll",SetLastError=true)] static extern bool SetFileInformationByHandle(IntPtr h,int kind,ref Disposition data,uint bytes);
    [DllImport("kernel32.dll")] static extern bool CloseHandle(IntPtr h);
    static readonly IntPtr Invalid=new IntPtr(-1);
    static string Final(IntPtr h) {
        var value=new System.Text.StringBuilder(32768);uint count=GetFinalPathNameByHandleW(h,value,32768,0);
        if(count==0||count>=32768)throw new IOException("Could not resolve a filesystem handle.");
        string p=value.ToString();if(p.StartsWith(@"\\?\UNC\",StringComparison.OrdinalIgnoreCase))return @"\\"+p.Substring(8);
        return p.StartsWith(@"\\?\",StringComparison.Ordinal)?p.Substring(4):p;
    }
    public static bool Under(string path,string root) {return path.StartsWith(root.TrimEnd('\\')+@"\",StringComparison.OrdinalIgnoreCase);}
    public static string Resolve(string requested,bool missing,bool file) {
        if(String.IsNullOrEmpty(requested)||requested.IndexOfAny(new[]{'\r','\n','\0','"','*','?','<','>','|'})>=0||requested.StartsWith(@"\\.\")||requested.StartsWith(@"\\?\"))throw new IOException("Unsafe filesystem path.");
        string value=requested.Replace('/','\\');
        bool drive=value.Length>=3&&Char.IsLetter(value[0])&&value[1]==':'&&value[2]=='\\';
        if(!drive&&!value.StartsWith(@"\\"))throw new IOException("An absolute filesystem path is required.");
        if(value.IndexOf(':',drive?2:0)>=0)throw new IOException("Alternate data streams are refused.");
        string full=Path.GetFullPath(value),root=Path.GetPathRoot(full);
        var parts=full.Substring(root.Length).Split(new[]{'\\'},StringSplitOptions.RemoveEmptyEntries);
        foreach(string part in value.Substring(Path.GetPathRoot(value).Length).Split(new[]{'\\'},StringSplitOptions.RemoveEmptyEntries))if(part=="."||part==".."||part.EndsWith(".")||part.EndsWith(" "))throw new IOException("Ambiguous filesystem path refused.");
        string current=root;
        for(int i=-1;i<parts.Length;i++) {
            if(i>=0)current=Path.Combine(current,parts[i]);
            uint attributes=GetFileAttributesW(current);
            if(attributes==0xffffffff) {int error=Marshal.GetLastWin32Error();if(missing&&(error==2||error==3))return full.TrimEnd('\\');throw new IOException("A path cannot be inspected.");}
            if((attributes&0x400)!=0)throw new IOException("Filesystem links and junctions are refused.");
            if((i<parts.Length-1||!file)&&(attributes&0x10)==0)throw new IOException("A path component is not a directory.");
            IntPtr handle=CreateFileW(current,0x80,7,IntPtr.Zero,3,0x02200000,IntPtr.Zero);
            if(handle==Invalid)throw new IOException("Could not inspect a filesystem component.");
            try {FileInfo info;if(!GetFileInformationByHandle(handle,out info)||(info.Attributes&0x400)!=0)throw new IOException("Filesystem link refused.");if(!String.Equals(Final(handle).TrimEnd('\\'),current.TrimEnd('\\'),StringComparison.OrdinalIgnoreCase))throw new IOException("Filesystem alias refused.");} finally {CloseHandle(handle);}
        }
        return full.TrimEnd('\\');
    }
    public static string DeleteMatching(string path,string root,string expected) {
        Resolve(path,false,true);
        IntPtr handle=CreateFileW(path,0x80010000,1,IntPtr.Zero,3,0x00200000,IntPtr.Zero);
        if(handle==Invalid)return "retained";
        try {
            FileInfo info;if(!GetFileInformationByHandle(handle,out info)||(info.Attributes&0x410)!=0||info.Links!=1||!Under(Final(handle),root))return "retained";
            string digest;using(var stream=new FileStream(new SafeFileHandle(handle,false),FileAccess.Read))using(var hash=SHA256.Create())digest=BitConverter.ToString(hash.ComputeHash(stream)).Replace("-","").ToLowerInvariant();
            if(!String.Equals(digest,expected,StringComparison.OrdinalIgnoreCase))return "modified";
            var disposition=new Disposition{DeleteFile=1};return SetFileInformationByHandle(handle,4,ref disposition,1)?"deleted":"retained";
        }finally {CloseHandle(handle);}
    }
    public static bool CopyConfig(string source,string oldRoot,string destination,string newRoot) {
        Resolve(source,false,true);Resolve(destination,true,true);
        IntPtr handle=CreateFileW(source,0x80000000,1,IntPtr.Zero,3,0x00200000,IntPtr.Zero);
        if(handle==Invalid)return false;
        try {
            FileInfo info;if(!GetFileInformationByHandle(handle,out info)||(info.Attributes&0x410)!=0||info.Links!=1||info.SizeHigh!=0||info.SizeLow>4194304||!Under(Final(handle),oldRoot))return false;
            using(var input=new FileStream(new SafeFileHandle(handle,false),FileAccess.Read))using(var output=new FileStream(destination,FileMode.CreateNew,FileAccess.Write,FileShare.Read)) {
                if(!Under(Final(output.SafeFileHandle.DangerousGetHandle()),newRoot))throw new IOException("Migration destination escaped its folder.");
                input.CopyTo(output);output.Flush(true);
            };return true;
        }finally {CloseHandle(handle);}
    }
}
"@
}
$taskReport=[ordered]@{phase=$Phase;success=$true;stalePrevious=$false;sameDirectory=$false;skippedUnsafePrevious=$false;recognizedPrevious=$false;ownership='none';migrated=@();deleted=@();preserved=@();warnings=@()}
$taskFailure=''
function Same-Path([string]$A,[string]$B){return [string]::Equals($A.TrimEnd('\'),$B.TrimEnd('\'),[StringComparison]::OrdinalIgnoreCase)}
function Protected-Directory([string]$Value,[string]$Game){
    if(Same-Path $Value ([IO.Path]::GetPathRoot($Value))){return $true}
    $taskGameFolder=[IO.Path]::GetDirectoryName($Game)
    if((Same-Path $Value $taskGameFolder) -or [ContractsCleanupPaths]::Under($Value,$taskGameFolder) -or [ContractsCleanupPaths]::Under($taskGameFolder,$Value)){return $true}
    # A previous registration may refer to a different Steam/legacy game copy.
    # Never treat that game directory or any of its children as a mod folder.
    $taskAncestor=$Value
    while($taskAncestor){
        if(Test-Path -LiteralPath (Join-Path $taskAncestor 'HitmanContracts.exe') -PathType Leaf){return $true}
        $taskParent=[IO.Path]::GetDirectoryName($taskAncestor)
        if(-not $taskParent -or (Same-Path $taskParent $taskAncestor)){break};$taskAncestor=$taskParent
    }
    if($env:WINDIR -and ((Same-Path $Value $env:WINDIR) -or [ContractsCleanupPaths]::Under($Value,$env:WINDIR))){return $true}
    foreach($taskProtected in @($env:USERPROFILE,$env:LOCALAPPDATA,$env:APPDATA,[Environment]::GetFolderPath('Desktop'),[Environment]::GetFolderPath('MyDocuments'),$env:ProgramFiles,${env:ProgramFiles(x86)})){
        if($taskProtected -and (Same-Path $Value $taskProtected)){return $true}
    };return $false
}
$taskAllowed=@('ContractsVR.exe','ContractsVR.dll','ContractsVRHost.exe','ContractsOpenXRHost.exe','ContractsVRAudio.dll','ContractsVRSetupGuard.exe','LaunchVR.exe','openxr_loader.dll','OPENXR-LICENSE','JSONCPP-LICENSE','Play-Contracts-VR.cmd','Settings-Contracts-VR.cmd','Launch-Contracts-VR.cmd','Record-Contracts-VR.cmd','Collect-Contracts-Diagnostics.cmd','Restore-Contracts-WineD3D.cmd','Record-VR.ps1','Check-VR.ps1','LICENSE','README.md','CONTROLS.md','INSTALLATION.md','TROUBLESHOOTING.md','RELEASE-NOTES.md','THIRD-PARTY-NOTICES.md','renderer-dxvk-x86/d3d8.dll','renderer-dxvk-x86/d3d9.dll','renderer-dxvk-x86/dxvk.conf','renderer-dxvk-x86/LICENSE','renderer-dxvk-x86/provenance.json','tools-read/contracts-renderer-trial.ps1','tools-read/contracts-renderer-trial.psm1','scripts/record-vr.py','scripts/collect-contracts-diagnostics.ps1','ContractsVRSetupCleanup.ps1','tools-read/contracts-on12-renderer.ps1','Restore-Contracts-On12.cmd','renderer-on12-x86/d3d8.dll','renderer-on12-x86/CheckOn12.exe','renderer-on12-x86/LICENSE-d3d8to9.md','renderer-on12-x86/upstream.json','renderer-on12-x86/provenance.json')
foreach($taskLicense in @('compiler-rt','DXVK','JsonCpp','libcxx','libcxxabi','libunwind','LLVM','MinGW-w64-runtime','MinHook','Oculus-SDK','OpenVR','OpenXR','winpthreads')){$taskAllowed+=('licenses/'+$taskLicense+'-LICENSE.txt')}
function Read-Ownership([string]$Old,[string]$Id,[string]$Uninstaller){
    $taskOwned=[ordered]@{recognized=$false;kind='none';records=@();core=@();uninstaller='';dat='';manifest='';manifestHash=''}
    $taskManifest=Join-Path $Old 'payload-manifest.json'
    if(Test-Path -LiteralPath $taskManifest -PathType Leaf){
        [void][ContractsCleanupPaths]::Resolve($taskManifest,$false,$true)
        if((Get-Item -LiteralPath $taskManifest).Length -gt 4194304){throw 'Old ownership manifest is too large.'}
        $taskData=Get-Content -LiteralPath $taskManifest -Raw -Encoding UTF8|ConvertFrom-Json
        if($taskData.product -cne 'Contracts VR' -or [string]$taskData.version -notmatch '^\d{1,5}(?:\.\d{1,5}){3}$' -or [string]$taskData.sourceCommit -notmatch '^[a-fA-F0-9]{40}$' -or $null -eq $taskData.files -or @($taskData.files).Count -gt 256){throw 'Old ownership manifest is not a Contracts VR payload.'}
        $taskSeen=@{};$taskCoreMatches=0
        foreach($taskRecord in $taskData.files){
            $taskName=[string]$taskRecord.file;$taskName=$taskName.Replace('\','/')
            if(-not $taskName -or $taskName -match '[:\x00-\x1f<>"|?*]' -or $taskName.StartsWith('/') -or @($taskName.Split('/')|Where-Object {$_ -in @('','.','..') -or $_.EndsWith('.') -or $_.EndsWith(' ')}).Count -or $taskSeen.ContainsKey($taskName)){throw 'Unsafe or duplicate manifest entry refused.'}
            $taskSeen[$taskName]=$true
            if($taskName -in @('vr.ini','mod.ini','launcher.ini')){continue}
            if($taskName -notin $taskAllowed){continue}
            if([string]$taskRecord.sha256 -notmatch '^[a-fA-F0-9]{64}$'){throw 'Old ownership digest is invalid.'}
            $taskPath=Join-Path $Old $taskName
            [void][ContractsCleanupPaths]::Resolve($taskPath,$true,$true)
            $taskOwned.records+=,[ordered]@{file=$taskName;sha256=([string]$taskRecord.sha256).ToLowerInvariant()}
            if($taskName -in @('ContractsVR.exe','ContractsVR.dll','ContractsVRHost.exe','ContractsOpenXRHost.exe') -and (Test-Path -LiteralPath $taskPath -PathType Leaf) -and (Get-Item -LiteralPath $taskPath).Length -gt 0 -and (Get-FileHash -LiteralPath $taskPath -Algorithm SHA256).Hash -ieq $taskRecord.sha256){
                $taskOwned.core+=$taskName;if($taskName -in @('ContractsVR.exe','ContractsVR.dll')){$taskCoreMatches++}
            }
        }
        if($taskCoreMatches){$taskOwned.recognized=$true;$taskOwned.kind='manifest';$taskOwned.manifest=$taskManifest;$taskOwned.manifestHash=(Get-FileHash -LiteralPath $taskManifest -Algorithm SHA256).Hash}
    }
    if($Uninstaller){
        try{
            $taskUnins=[ContractsCleanupPaths]::Resolve($Uninstaller,$false,$true)
            if(-not(Same-Path ([IO.Path]::GetDirectoryName($taskUnins)) $Old) -or [IO.Path]::GetFileName($taskUnins) -notmatch '^unins\d{3}\.exe$'){throw 'Uninstaller is outside its installation.'}
            $taskDat=[IO.Path]::ChangeExtension($taskUnins,'.dat');[void][ContractsCleanupPaths]::Resolve($taskDat,$false,$true)
            if((Get-Item -LiteralPath $taskDat).Length -gt 4194304){throw 'Uninstall record is too large.'}
            $taskBytes=[IO.File]::ReadAllBytes($taskDat)
            if($taskBytes.Length -lt 192 -or [Text.Encoding]::ASCII.GetString($taskBytes,0,64).TrimEnd([char]0) -cne 'Inno Setup Uninstall Log (b)' -or [Text.Encoding]::ASCII.GetString($taskBytes,64,128).TrimEnd([char]0) -ine $Id){throw 'Uninstall ownership marker does not match.'}
            $taskText=[Text.Encoding]::Unicode.GetString($taskBytes)
            if($taskText.IndexOf($Old+'\',[StringComparison]::OrdinalIgnoreCase) -lt 0){throw 'Uninstall ownership record belongs to another folder.'}
            $taskOwned.recognized=$true;if($taskOwned.kind -eq 'none'){$taskOwned.kind='uninstall-record'}
            $taskOwned.uninstaller=$taskUnins;$taskOwned.dat=$taskDat
        }catch{$script:taskReport.warnings+='Old uninstaller pair was not verified and was retained.'}
    };return $taskOwned
}
try{
    $taskId='{'+([guid]$AppId).ToString().ToUpperInvariant()+'}'
    $taskGame=[ContractsCleanupPaths]::Resolve($GameExe,$false,$true)
    if([IO.Path]::GetFileName($taskGame) -ine 'HitmanContracts.exe'){throw 'Select the Contracts game executable.'}
    $taskNew=[ContractsCleanupPaths]::Resolve($NewDirectory,$true,$false)
    if(Protected-Directory $taskNew $taskGame){throw 'Choose a separate dedicated mod folder, outside protected folders and the game.'}
    $taskOld='';$taskOwned=$null
    if($PreviousDirectory){
        try{
            $taskOld=[ContractsCleanupPaths]::Resolve($PreviousDirectory,$true,$false)
            if(Protected-Directory $taskOld $taskGame){throw 'Previous folder is protected.'}
        }catch{$taskOld='';$taskReport.skippedUnsafePrevious=$true;$taskReport.warnings+='Unsafe previous installation location was ignored; no old files were changed.'}
    }
    if($taskOld){
        if(Same-Path $taskOld $taskNew){$taskReport.sameDirectory=$true}
        elseif([ContractsCleanupPaths]::Under($taskOld,$taskNew) -or [ContractsCleanupPaths]::Under($taskNew,$taskOld)){throw 'Previous and new mod folders must be separate, without nesting.'}
        elseif(-not(Test-Path -LiteralPath $taskOld -PathType Container)){$taskReport.stalePrevious=$true}
        else{
            try{$taskOwned=Read-Ownership $taskOld $taskId $UninstallerPath}catch{$taskReport.skippedUnsafePrevious=$true;$taskReport.warnings+='Invalid previous ownership data was ignored; no old files were changed.'}
            if($taskOwned -and $taskOwned.recognized){$taskReport.recognizedPrevious=$true;$taskReport.ownership=$taskOwned.kind}else{$taskReport.warnings+='Unrecognized previous folder retained. No settings or files were taken from it.'}
        }
    }
    if($taskReport.recognizedPrevious -and $Phase -eq 'Migrate'){
        if(-not(Test-Path -LiteralPath $taskNew -PathType Container)){New-Item -ItemType Directory -Path $taskNew -Force|Out-Null}
        [void][ContractsCleanupPaths]::Resolve($taskNew,$false,$false)
        foreach($taskName in @('vr.ini','mod.ini','launcher.ini')){
            $taskSource=Join-Path $taskOld $taskName;$taskDestination=Join-Path $taskNew $taskName
            if(-not(Test-Path -LiteralPath $taskSource -PathType Leaf)){continue}
            if(Test-Path -LiteralPath $taskDestination){$taskReport.preserved+=('destination/'+$taskName);continue}
            try{if([ContractsCleanupPaths]::CopyConfig($taskSource,$taskOld,$taskDestination,$taskNew)){$taskReport.migrated+=$taskName}else{$taskReport.warnings+=('Could not safely copy '+$taskName+'; original retained.')}}catch{$taskReport.warnings+=('Could not safely copy '+$taskName+'; original retained.')}
        }
    }
    if($taskReport.recognizedPrevious -and $Phase -eq 'Cleanup'){
        # Never remove an old runnable copy before a complete replacement has
        # actually been copied. This also protects accidental direct invocation.
        try{$taskReplacement=Read-Ownership $taskNew $taskId ''}catch{throw 'The replacement payload could not be verified. Previous files were retained.'}
        foreach($taskRequired in @('ContractsVR.exe','ContractsVR.dll')){
            if($taskRequired -notin $taskReplacement.core){throw 'The replacement payload is incomplete or modified. Previous files were retained.'}
        }
        if('ContractsOpenXRHost.exe' -notin $taskReplacement.core -and 'ContractsVRHost.exe' -notin $taskReplacement.core){
            throw 'The replacement payload has no verified compositor. Previous files were retained.'
        }
        foreach($taskRecord in $taskOwned.records){
            $taskPath=Join-Path $taskOld $taskRecord.file
            if(-not(Test-Path -LiteralPath $taskPath -PathType Leaf)){continue}
            try{$taskOutcome=[ContractsCleanupPaths]::DeleteMatching($taskPath,$taskOld,$taskRecord.sha256)}catch{$taskOutcome='retained'}
            if($taskOutcome -eq 'deleted'){$taskReport.deleted+=$taskRecord.file}else{$taskReport.preserved+=$taskRecord.file}
        }
        # A verified uninstall log proves only its named pair, not wildcard
        # unins*.exe or another application's uninstall registration.
        foreach($taskPath in @($taskOwned.uninstaller,$taskOwned.dat)){
            if(-not $taskPath){continue}
            if($taskPath -eq $taskOwned.dat -and (Test-Path -LiteralPath $taskOwned.uninstaller)){
                $taskReport.preserved+=[IO.Path]::GetFileName($taskPath);continue
            }
            try{$taskDigest=(Get-FileHash -LiteralPath $taskPath -Algorithm SHA256).Hash;$taskOutcome=[ContractsCleanupPaths]::DeleteMatching($taskPath,$taskOld,$taskDigest)}catch{$taskOutcome='retained'}
            if($taskOutcome -eq 'deleted'){$taskReport.deleted+=[IO.Path]::GetFileName($taskPath)}else{$taskReport.preserved+=[IO.Path]::GetFileName($taskPath)}
        }
        if($taskOwned.manifest){
            try{$taskOutcome=[ContractsCleanupPaths]::DeleteMatching($taskOwned.manifest,$taskOld,$taskOwned.manifestHash)}catch{$taskOutcome='retained'}
            if($taskOutcome -eq 'deleted'){$taskReport.deleted+='payload-manifest.json'}else{$taskReport.preserved+='payload-manifest.json'}
        }
        $taskReport.warnings+='Original settings, recordings, changed files and unknown files remain in the previous folder.'
    }
}catch{$taskReport.success=$false;$taskFailure=$_.Exception.Message;$taskReport.warnings+=$taskFailure}
$taskJson=$taskReport|ConvertTo-Json -Depth 8
if($ResultFile){[IO.File]::WriteAllText([IO.Path]::GetFullPath($ResultFile),$taskJson,(New-Object Text.UTF8Encoding($false)))}
Write-Output $taskJson
if($taskFailure){throw $taskFailure}
