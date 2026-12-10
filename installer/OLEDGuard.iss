; Inno Setup 6 script for OLED Guard. Build it with build_installer.bat,
; which writes dist\OLEDGuardSetup.exe.
;
; The installer is per-user (no administrator rights): the program goes to
; %LocalAppData%\Programs\OLED Guard, which the app can write to. That is what
; lets it keep its ini next to the exe and update itself.

#define AppExe "..\bin\OLEDGuard.exe"
#define AppVersion GetStringFileInfo(AppExe, "ProductVersion")
#define RepoUrl "https://github.com/kosherplay-betatester/OLED_GAURD"

[Setup]
; The app looks this key up after an update (src/main.cpp): do not change it.
AppId={{6C0B6E0E-3C0B-4C55-9B5E-0F1D6A7E21A4}
AppName=OLED Guard
AppVersion={#AppVersion}
AppVerName=OLED Guard {#AppVersion}
AppPublisher=OLED Guard
AppPublisherURL={#RepoUrl}
AppSupportURL={#RepoUrl}/issues
AppUpdatesURL={#RepoUrl}/releases
VersionInfoVersion={#AppVersion}
DefaultDirName={localappdata}\Programs\OLED Guard
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0.17763
OutputDir=..\dist
OutputBaseFilename=OLEDGuardSetup
SetupIconFile=..\res\app.ico
UninstallDisplayIcon={app}\OLEDGuard.exe
UninstallDisplayName=OLED Guard
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
; The app is stopped by the code below (it has no visible window to close).
CloseApplications=no

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "autostart"; Description: "Start OLED Guard when I sign in to Windows"
Name: "autoupdate"; Description: "Install updates automatically (asks GitHub once a day)"; Flags: unchecked
Name: "desktopicon"; Description: "Create a desktop shortcut"; Flags: unchecked

[Files]
Source: "{#AppExe}"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{autoprograms}\OLED Guard"; Filename: "{app}\OLEDGuard.exe"
Name: "{autodesktop}\OLED Guard"; Filename: "{app}\OLEDGuard.exe"; Tasks: desktopicon

[Registry]
; The same value the app's own "Start with Windows" option writes.
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; \
    ValueName: "OLEDGuard"; ValueData: """{app}\OLEDGuard.exe"""; Tasks: autostart

[INI]
Filename: "{app}\OLEDGuard.ini"; Section: "Update"; Key: "AutoUpdate"; String: "1"; Tasks: autoupdate

[Run]
Filename: "{app}\OLEDGuard.exe"; Description: "Start OLED Guard now"; Flags: nowait postinstall skipifsilent

[UninstallDelete]
Type: files; Name: "{app}\OLEDGuard.ini"
Type: files; Name: "{app}\OLEDGuard.log"
Type: files; Name: "{app}\OLEDGuard.exe.old"
Type: files; Name: "{app}\OLEDGuard.exe.new"

[Code]
// "OLEDGuard.exe --exit" asks whichever copy is running to quit and waits for it.
procedure StopRunningCopy(Exe: String);
var
  ResultCode: Integer;
begin
  if FileExists(Exe) then
    Exec(Exe, '--exit', '', SW_HIDE, ewWaitUntilTerminated, ResultCode);
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
begin
  // The copy inside the installer can stop a running one wherever that lives
  // (an earlier install, or a portable copy).
  ExtractTemporaryFile('OLEDGuard.exe');
  StopRunningCopy(ExpandConstant('{tmp}\OLEDGuard.exe'));
  Result := '';
end;

function InitializeUninstall(): Boolean;
begin
  StopRunningCopy(ExpandConstant('{app}\OLEDGuard.exe'));
  Result := True;
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  Value: String;
begin
  // "Start with Windows" may have been switched on in the app, not here.
  // Remove it only if it points at the copy being uninstalled.
  if CurUninstallStep = usPostUninstall then
    if RegQueryStringValue(HKEY_CURRENT_USER, 'Software\Microsoft\Windows\CurrentVersion\Run',
                           'OLEDGuard', Value) then
      if Pos(Lowercase(ExpandConstant('{app}')), Lowercase(Value)) > 0 then
        RegDeleteValue(HKEY_CURRENT_USER, 'Software\Microsoft\Windows\CurrentVersion\Run', 'OLEDGuard');
end;
