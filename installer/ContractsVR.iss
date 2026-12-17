#ifndef PayloadDir
  #error PayloadDir is required; use build-installer.ps1
#endif
#ifndef ModVersion
  #error ModVersion is required
#endif
#ifndef OutputDir
  #error OutputDir is required
#endif

[Setup]
#ifdef InstallerSmoke
AppId={{D16DEBFA-A60B-40BF-892F-65223F2D6158}
AppName=Contracts VR Installer Test
DefaultDirName={localappdata}\ContractsVR-Installer-Test
DefaultGroupName=Contracts VR Installer Test
#else
AppId={{A6D8D174-C751-4627-844A-27F06346130C}
AppName=Hitman: Contracts VR - Review Version
DefaultDirName={localappdata}\ContractsVR
DefaultGroupName=Contracts VR
#endif
AppVersion={#ModVersion}
AppPublisher=Contracts VR project
AppComments=Hitman: Contracts VR - Review Version
UsePreviousAppDir=yes
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
MinVersion=10.0
ArchitecturesAllowed=x64compatible
OutputDir={#OutputDir}
OutputBaseFilename=ContractsVR-{#ModVersion}-Setup
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
UninstallDisplayName=Hitman: Contracts VR - Review Version
UninstallDisplayIcon={app}\ContractsVR.exe
CloseApplications=no
RestartApplications=no
SetupLogging=yes
DisableDirPage=no

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "Create launch and settings shortcuts on the desktop"

[Files]
Source: "{#PayloadDir}\*"; DestDir: "{app}"; Excludes: "*.ini"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#PayloadDir}\vr.ini"; DestDir: "{app}"; Flags: ignoreversion uninsneveruninstall
Source: "{#PayloadDir}\mod.ini"; DestDir: "{app}"; Flags: ignoreversion uninsneveruninstall
Source: "{#PayloadDir}\launcher.ini"; DestDir: "{app}"; Flags: ignoreversion uninsneveruninstall

[Icons]
#ifdef InstallerSmoke
Name: "{userprograms}\Contracts VR Installer Test"; Filename: "{app}\ContractsVR.exe"; WorkingDir: "{app}"
Name: "{userprograms}\Contracts VR Installer Test Settings"; Filename: "{app}\ContractsVR.exe"; Parameters: "--settings"; WorkingDir: "{app}"
Name: "{userdesktop}\Contracts VR Installer Test"; Filename: "{app}\ContractsVR.exe"; WorkingDir: "{app}"; Tasks: desktopicon
Name: "{userdesktop}\Contracts VR Installer Test Settings"; Filename: "{app}\ContractsVR.exe"; Parameters: "--settings"; WorkingDir: "{app}"; Tasks: desktopicon
#else
Name: "{userprograms}\Contracts VR"; Filename: "{app}\ContractsVR.exe"; WorkingDir: "{app}"
Name: "{userprograms}\Contracts VR Settings"; Filename: "{app}\ContractsVR.exe"; Parameters: "--settings"; WorkingDir: "{app}"
Name: "{userdesktop}\Contracts VR"; Filename: "{app}\ContractsVR.exe"; WorkingDir: "{app}"; Tasks: desktopicon
Name: "{userdesktop}\Contracts VR Settings"; Filename: "{app}\ContractsVR.exe"; Parameters: "--settings"; WorkingDir: "{app}"; Tasks: desktopicon
#endif

[Run]
Filename: "{app}\ContractsVR.exe"; Description: "Open Contracts VR settings"; Parameters: "--settings"; Flags: postinstall nowait skipifsilent unchecked
Filename: "{app}\README.md"; Description: "Read the installation and controls guide"; Flags: shellexec postinstall skipifsilent unchecked

[Code]
const
  SteamHash = '189f8ce2e40603db1387266e960fcf102c479ad4de83d31b1cbfe3647b6cd702';
  LegacyHash = '51a17df39de3d725484c6b4b4a96bf0d45b4ab6e82effc80230e58ca7859f09d';
var
  GamePage: TInputFileWizardPage;
  SelectedGame: String;
  PreviousInstall, PreviousUninstaller, SetupHelper: String;

function ModAppId: String;
begin
#ifdef InstallerSmoke
  Result := 'D16DEBFA-A60B-40BF-892F-65223F2D6158';
#else
  Result := 'A6D8D174-C751-4627-844A-27F06346130C';
#endif
end;

function UninstallKey: String;
begin
#ifdef InstallerSmoke
  Result := 'Software\Microsoft\Windows\CurrentVersion\Uninstall\{D16DEBFA-A60B-40BF-892F-65223F2D6158}_is1';
#else
  Result := 'Software\Microsoft\Windows\CurrentVersion\Uninstall\{A6D8D174-C751-4627-844A-27F06346130C}_is1';
#endif
end;

function InitializeSetup: Boolean;
begin
#ifdef InstallerSmoke
  Result := CompareText(ExpandConstant('{param:FIXTUREAPPID|}'), 'D16DEBFA-A60B-40BF-892F-65223F2D6158') = 0;
#else
  Result := ExpandConstant('{param:FIXTUREAPPID|}') = '';
#endif
end;

function AbsolutePath(const Value: String): Boolean;
begin
  Result := False;
  if (Length(Value) < 3) or (Length(Value) >= 260) or (Pos('"', Value) <> 0) or
     (Pos(#13, Value) <> 0) or (Pos(#10, Value) <> 0) then Exit;
  Result := ((Value[2] = ':') and ((Value[3] = '\') or (Value[3] = '/'))) or (Copy(Value, 1, 2) = '\\');
end;

function CanonicalFolder(const Value: String): String;
begin
  Result := RemoveBackslashUnlessRoot(ExpandFileName(Value));
  StringChangeEx(Result, '/', '\', True);
end;

function CheckIdle(const Helper, Folder: String): String;
var ExitCode: Integer;
begin
  Result := '';
  if not Exec(Helper, '--check-install-path "' + Folder + '"', ExpandConstant('{tmp}'), SW_HIDE, ewWaitUntilTerminated, ExitCode) then
    Result := 'Could not inspect running mod processes. Close Contracts and its VR launcher, then retry.'
  else if ExitCode = 4 then
    Result := 'Contracts VR is running from this folder. Save your progress and close the game and launcher, then retry. The installer does not close them.'
  else if ExitCode <> 0 then
    Result := 'Could not inspect running mod processes. Close Contracts and its VR launcher, then retry.';
end;

function QuotedToken(const Line: String; var At: Integer; var Token: String): Boolean;
var Ch: Char;
begin
  Result := False; Token := '';
  while (At <= Length(Line)) and (Line[At] <= ' ') do At := At + 1;
  if At > Length(Line) then Exit;
  if Line[At] <> '"' then Exit;
  At := At + 1;
  while At <= Length(Line) do begin
    Ch := Line[At]; At := At + 1;
    if Ch = '"' then begin Result := True; Exit; end;
    if (Ch = '\') and (At <= Length(Line)) then
      if (Line[At] = '\') or (Line[At] = '"') then begin Ch := Line[At]; At := At + 1; end;
    Token := Token + Ch;
  end;
end;

function EntryValue(const FileName, Key: String): String;
var Lines: TArrayOfString; I, At: Integer; Name, Value: String;
begin
  Result := '';
  if not LoadStringsFromFile(FileName, Lines) then Exit;
  for I := 0 to GetArrayLength(Lines) - 1 do begin
    At := 1;
    if QuotedToken(Lines[I], At, Name) and QuotedToken(Lines[I], At, Value) then
      if CompareText(Name, Key) = 0 then begin Result := Value; Exit; end;
  end;
end;

function LibraryGame(const LibraryPath: String): String;
var Folder, Candidate: String;
begin
  Result := '';
  Folder := EntryValue(AddBackslash(LibraryPath) + 'steamapps\appmanifest_247430.acf', 'installdir');
  if (Folder = '') or (Pos('\', Folder) <> 0) or (Pos('/', Folder) <> 0) or (Folder = '.') or (Folder = '..') then Folder := 'Hitman Contracts';
  Candidate := AddBackslash(LibraryPath) + 'steamapps\common\' + Folder + '\HitmanContracts.exe';
  if FileExists(Candidate) then Result := Candidate;
end;

function FindSteamGame: String;
var SteamPath, Installed, Name, Value: String; Lines: TArrayOfString; I, At: Integer;
begin
  Result := '';
  if RegQueryStringValue(HKLM32, 'Software\Microsoft\Windows\CurrentVersion\Uninstall\Steam App 247430', 'InstallLocation', Installed) then begin
    Installed := AddBackslash(Installed) + 'HitmanContracts.exe';
    if FileExists(Installed) then begin Result := Installed; Exit; end;
  end;
  if not RegQueryStringValue(HKCU, 'Software\Valve\Steam', 'SteamPath', SteamPath) then
    if not RegQueryStringValue(HKLM32, 'Software\Valve\Steam', 'InstallPath', SteamPath) then Exit;
  Result := LibraryGame(SteamPath); if Result <> '' then Exit;
  if not LoadStringsFromFile(AddBackslash(SteamPath) + 'steamapps\libraryfolders.vdf', Lines) then Exit;
  for I := 0 to GetArrayLength(Lines) - 1 do begin
    At := 1;
    if QuotedToken(Lines[I], At, Name) and QuotedToken(Lines[I], At, Value) then
      if (CompareText(Name, 'path') = 0) or ((StrToIntDef(Name, -1) >= 0) and AbsolutePath(Value)) then begin
        Result := LibraryGame(Value); if Result <> '' then Exit;
      end;
  end;
end;

function ExistingFolder: String;
begin
  Result := '';
  if not RegQueryStringValue(HKCU32, UninstallKey, 'InstallLocation', Result) then
    RegQueryStringValue(HKCU64, UninstallKey, 'InstallLocation', Result);
end;

function ExistingUninstaller: String;
var Value: String; At: Integer;
begin
  Result := '';
  if not RegQueryStringValue(HKCU32, UninstallKey, 'UninstallString', Value) then
    RegQueryStringValue(HKCU64, UninstallKey, 'UninstallString', Value);
  Value := Trim(Value);
  if Value = '' then Exit;
  if Value[1] = '"' then begin
    At := 2;
    while (At <= Length(Value)) and (Value[At] <> '"') do At := At + 1;
    if At <= Length(Value) then Result := Copy(Value, 2, At - 2);
  end else if AbsolutePath(Value) then Result := Value;
  if not AbsolutePath(Result) then Result := '';
end;

function ManagePrevious(const Phase: String): String;
var PowerShell, Arguments, Report: String; ExitCode: Integer;
begin
  Result := '';
  PowerShell := ExpandConstant('{sys}\WindowsPowerShell\v1.0\powershell.exe');
  Report := ExpandConstant('{tmp}\ContractsVR-migration-' + Phase + '.json');
  Arguments := '-NoLogo -NoProfile -NonInteractive -ExecutionPolicy Bypass -File "' + SetupHelper + '"' +
    ' -Phase ' + Phase + ' -NewDirectory "' + CanonicalFolder(WizardDirValue) + '"' +
    ' -GameExe "' + SelectedGame + '" -AppId ' + ModAppId + ' -ResultFile "' + Report + '"';
  if PreviousInstall <> '' then Arguments := Arguments + ' -PreviousDirectory "' + PreviousInstall + '"';
  if PreviousUninstaller <> '' then Arguments := Arguments + ' -UninstallerPath "' + PreviousUninstaller + '"';
  if not Exec(PowerShell, Arguments, ExpandConstant('{tmp}'), SW_HIDE, ewWaitUntilTerminated, ExitCode) then
    Result := 'Could not prepare the previous installation safely. Check folder permissions and retry.'
  else if ExitCode <> 0 then
    Result := 'Could not safely process the selected mod folders. Use separate, non-nested folders outside the game and Windows folders; avoid folder links. Your previous installation has not been replaced.';
  Log('Previous-installation phase ' + Phase + '; report: ' + Report + '; result: ' + Result);
end;

function ExistingGame: String;
var Folder, Line: String; Lines: TArrayOfString; I, EqualsAt: Integer; Inside: Boolean;
begin
  Result := ''; Folder := ExistingFolder;
  if not AbsolutePath(Folder) then Exit;
  if not LoadStringsFromFile(AddBackslash(Folder) + 'launcher.ini', Lines) then Exit;
  Inside := False;
  for I := 0 to GetArrayLength(Lines) - 1 do begin
    Line := Trim(Lines[I]);
    if Copy(Line, 1, 1) = '[' then Inside := CompareText(Line, '[Launcher]') = 0;
    EqualsAt := Pos('=', Line);
    if Inside and (EqualsAt > 0) and (CompareText(Trim(Copy(Line, 1, EqualsAt - 1)), 'GameExe') = 0) then
      Result := Trim(Copy(Line, EqualsAt + 1, Length(Line)));
  end;
end;

function ValidateGame: Boolean;
var Hash: String;
begin
  Result := False; SelectedGame := Trim(GamePage.Values[0]);
  if not AbsolutePath(SelectedGame) or not FileExists(SelectedGame) or
     (CompareText(ExtractFileName(SelectedGame), 'HitmanContracts.exe') <> 0) then begin
    SuppressibleMsgBox('Select an existing HitmanContracts.exe. Quotes, relative paths and line breaks are not allowed.', mbError, MB_OK, IDOK); Exit;
  end;
  try Hash := Lowercase(GetSHA256OfFile(SelectedGame));
  except SuppressibleMsgBox('Could not read the game executable.', mbError, MB_OK, IDOK); Exit; end;
  if (Hash <> SteamHash) and (Hash <> LegacyHash) then begin
    SuppressibleMsgBox('This game executable is not supported. Select a supported original Contracts executable.' + #13#10 + 'SHA256: ' + Hash, mbError, MB_OK, IDOK); Exit;
  end;
  Result := True;
end;

procedure InitializeWizard;
var Candidate: String;
begin
  GamePage := CreateInputFilePage(wpWelcome, 'Select Hitman: Contracts',
    'Steam libraries are searched automatically. You can select the game executable yourself.',
    'Choose HitmanContracts.exe from your installed game. The mod will be installed separately on the next page.');
  GamePage.Add('Game executable:', 'Hitman: Contracts executable|HitmanContracts.exe|Executable files|*.exe', '.exe');
  Candidate := ExpandConstant('{param:GAMEEXE|}');
  if Candidate = '' then Candidate := ExistingGame;
  if Candidate = '' then Candidate := GetPreviousData('GameExe', '');
  if Candidate = '' then Candidate := FindSteamGame;
  GamePage.Values[0] := Candidate;
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
var Helper, ModPath, GamePath: String;
begin
  Result := '';
  if not ValidateGame then begin Result := 'Select a supported HitmanContracts.exe.'; Exit; end;
  ModPath := CanonicalFolder(WizardDirValue); GamePath := CanonicalFolder(ExtractFileDir(SelectedGame));
  if (CompareText(ModPath, GamePath) = 0) or (Pos(Lowercase(AddBackslash(GamePath)), Lowercase(AddBackslash(ModPath))) = 1) or
     (Pos(Lowercase(AddBackslash(ModPath)), Lowercase(AddBackslash(GamePath))) = 1) then begin
    Result := 'Choose a separate folder for the mod, outside the game folder.'; Exit;
  end;
  if Length(ModPath) >= 220 then begin Result := 'Choose a shorter mod installation path (under 220 characters).'; Exit; end;
  PreviousInstall := ExistingFolder; PreviousUninstaller := ExistingUninstaller;
  if not AbsolutePath(PreviousInstall) then begin PreviousInstall := ''; PreviousUninstaller := ''; end
  else PreviousInstall := CanonicalFolder(PreviousInstall);
  ExtractTemporaryFile('ContractsVRSetupGuard.exe'); Helper := ExpandConstant('{tmp}\ContractsVRSetupGuard.exe');
  Result := CheckIdle(Helper, ModPath);
  if Result <> '' then Exit;
  if (PreviousInstall <> '') and (CompareText(PreviousInstall, ModPath) <> 0) then begin
    Result := CheckIdle(Helper, PreviousInstall); if Result <> '' then Exit;
  end;
  ExtractTemporaryFile('ContractsVRSetupCleanup.ps1'); SetupHelper := ExpandConstant('{tmp}\ContractsVRSetupCleanup.ps1');
  Result := ManagePrevious('Preflight');
end;

procedure SaveGameSelection;
var Lines: TArrayOfString; I, Count, EqualsAt: Integer; Inside, Found: Boolean; Line, FileName: String;
begin
  FileName := ExpandConstant('{app}\launcher.ini');
  if FileExists(FileName) then if not LoadStringsFromFile(FileName, Lines) then RaiseException('Could not read launcher.ini.');
  Inside := False; Found := False;
  for I := 0 to GetArrayLength(Lines) - 1 do begin
    Line := Trim(Lines[I]);
    if Copy(Line, 1, 1) = '[' then Inside := CompareText(Line, '[Launcher]') = 0;
    EqualsAt := Pos('=', Line);
    if Inside and (EqualsAt > 0) and (CompareText(Trim(Copy(Line, 1, EqualsAt - 1)), 'GameExe') = 0) then begin
      Lines[I] := 'GameExe=' + SelectedGame; Found := True;
    end;
  end;
  if not Found then begin
    Count := GetArrayLength(Lines); SetArrayLength(Lines, Count + 3);
    Lines[Count] := ''; Lines[Count + 1] := '[Launcher]'; Lines[Count + 2] := 'GameExe=' + SelectedGame;
  end;
  if not SaveStringsToUTF8FileWithoutBOM(FileName, Lines, False) then RaiseException('Could not save launcher.ini.');
end;

procedure CurStepChanged(CurStep: TSetupStep);
var Message: String;
begin
  if CurStep = ssPostInstall then begin
    SaveGameSelection;
    if (PreviousInstall <> '') and (CompareText(PreviousInstall, CanonicalFolder(WizardDirValue)) <> 0) then begin
      Message := CheckIdle(ExpandConstant('{app}\ContractsVRSetupGuard.exe'), PreviousInstall);
      if Message = '' then Message := ManagePrevious('Cleanup');
      if Message <> '' then begin
        Log('The new mod is installed, but some previous files were retained: ' + Message);
        SuppressibleMsgBox('The new mod is installed. Some old files could not be removed safely and were retained. ' + Message, mbInformation, MB_OK, IDOK);
      end;
    end;
  end;
end;

procedure RegisterPreviousData(PreviousDataKey: Integer);
begin
  SetPreviousData(PreviousDataKey, 'GameExe', SelectedGame);
end;

function UpdateReadyMemo(Space, NewLine, MemoUserInfoInfo, MemoDirInfo, MemoTypeInfo, MemoComponentsInfo, MemoGroupInfo, MemoTasksInfo: String): String;
begin
  Result := 'Game:' + NewLine + Space + SelectedGame + NewLine + NewLine + MemoDirInfo + NewLine + NewLine +
    'Connect the headset through Quest Link / Air Link, Virtual Desktop / VDXR, SteamVR, or your active OpenXR runtime. Choose the matching connection profile in settings. Audio and game resolution are automatic.' + NewLine +
    'Installation resets mod settings to defaults. Choosing a new folder removes verified old mod files after installation succeeds. Recordings and unknown files remain untouched.' + NewLine +
    'The game and saved games are not changed by this installer.' + NewLine + NewLine + MemoTasksInfo;
end;

function InitializeUninstall: Boolean;
var Message: String;
begin
  Message := CheckIdle(ExpandConstant('{app}\ContractsVRSetupGuard.exe'), ExpandConstant('{app}'));
  Result := Message = '';
  if not Result then SuppressibleMsgBox(Message, mbError, MB_OK, IDOK);
end;
