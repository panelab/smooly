; Inno Setup script for smooly. Compile with ISCC:  iscc installer\smooly.iss
; Pass the version on the command line:  iscc /DAppVersion=1.0.0 installer\smooly.iss

#ifndef AppVersion
  #define AppVersion "1.0.0"
#endif
#define AppName "smooly"
#define AppPublisher "Nischal Dahal"
#define AppExe "smooly.exe"
#define AppUrl "https://github.com/broisnischal/smooly"

[Setup]
AppId={{B2E9A6C4-3F1D-4A8E-9C7B-2D5E1F0A6B33}
AppName={#AppName}
AppVersion={#AppVersion}
AppPublisher={#AppPublisher}
AppPublisherURL={#AppUrl}
AppSupportURL={#AppUrl}/issues
DefaultDirName={autopf}\smooly
DefaultGroupName=smooly
DisableProgramGroupPage=yes
DisableDirPage=auto
UninstallDisplayIcon={app}\{#AppExe}
UninstallDisplayName=smooly
OutputDir=..\dist
OutputBaseFilename=smooly-{#AppVersion}-setup
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
ArchitecturesInstallIn64BitMode=x64compatible
ArchitecturesAllowed=x64compatible
CloseApplications=force
MinVersion=10.0

[Files]
Source: "..\smooly.exe";  DestDir: "{app}"; Flags: ignoreversion
Source: "..\cursors\*";   DestDir: "{app}\cursors"; Flags: recursesubdirs ignoreversion
Source: "..\fonts\*";     DestDir: "{app}\fonts";   Flags: recursesubdirs ignoreversion
Source: "..\README.md";   DestDir: "{app}"; Flags: ignoreversion isreadme
Source: "..\LICENSE";     DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{group}\smooly";            Filename: "{app}\{#AppExe}"

[Tasks]
Name: "startup"; Description: "Start smooly automatically when Windows starts"; GroupDescription: "Startup:"

; Autostart goes through the HKCU Run value ONLY — the same one the app's own
; "Launch when Windows starts" toggle writes. Earlier versions ALSO created a
; {autostartup} shortcut, so both fired at login and Windows started two copies.
; --startup keeps the login launch in the tray instead of opening the window.
[Registry]
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; \
    ValueName: "smooly"; ValueData: """{app}\{#AppExe}"" --startup"; \
    Tasks: startup; Flags: uninsdeletevalue

; Clear the legacy shortcut on upgrade so an existing install stops double-launching.
[InstallDelete]
Type: files; Name: "{commonstartup}\smooly.lnk"
Type: files; Name: "{userstartup}\smooly.lnk"

[Run]
Filename: "{app}\{#AppExe}"; Description: "Launch smooly now"; Flags: nowait postinstall skipifsilent

[UninstallDelete]
Type: filesandordirs; Name: "{userappdata}\smooly"
Type: files; Name: "{commonstartup}\smooly.lnk"
Type: files; Name: "{userstartup}\smooly.lnk"
