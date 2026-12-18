; Inno Setup script for smooly. Compile with ISCC:  iscc installer\smooly.iss
; Pass the version on the command line:  iscc /DAppVersion=1.0.0 installer\smooly.iss

#ifndef AppVersion
  #define AppVersion "1.0.0"
#endif
#define AppName "smooly"
#define AppPublisher "Nischal Dahal"
#define AppExe "smooly.exe"
#define AppUrl "https://github.com/panelab/smooly"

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
Compression=lzma2/ultra64
SolidCompression=yes
WizardStyle=modern
ArchitecturesInstallIn64BitMode=x64compatible
ArchitecturesAllowed=x64compatible
CloseApplications=force
; The Run section already launches the updated app.
RestartApplications=no
MinVersion=10.0

[Files]
; ..\stage is smooly.exe plus the Qt runtime windeployqt collected next to it, the
; cursor themes, README and LICENSE (see .github/workflows/release.yml).
Source: "..\stage\*";     DestDir: "{app}"; Flags: recursesubdirs ignoreversion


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
; The 0.x Win32 build shipped Inter for its hand-drawn UI; the Qt UI doesn't use it.
Type: filesandordirs; Name: "{app}\fonts"
; Up to 0.6.16 every cursor theme shipped as 120 MB of .cur / .ani files. They are drawn on
; first use now (into %LOCALAPPDATA%\smooly\cursors), so the old copies go.
Type: filesandordirs; Name: "{app}\cursors"
Type: files; Name: "{commonstartup}\smooly.lnk"
Type: files; Name: "{userstartup}\smooly.lnk"

[Run]
Filename: "{app}\{#AppExe}"; Description: "Launch smooly now"; Flags: nowait postinstall skipifsilent
; Silent installs are in-app updates and the one-line installer: bring smooly back.
Filename: "{app}\{#AppExe}"; Flags: nowait runasoriginaluser; Check: WizardSilent

[UninstallDelete]
Type: filesandordirs; Name: "{userappdata}\smooly"
Type: filesandordirs; Name: "{localappdata}\smooly"
Type: files; Name: "{commonstartup}\smooly.lnk"
Type: files; Name: "{userstartup}\smooly.lnk"
