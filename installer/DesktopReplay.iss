#define AppVersion "1.12.0"
#ifndef StageDir
#define StageDir "..\out\installer-stage"
#endif
[Setup]
AppId={{8C44943A-9D7B-4A88-A0EF-9105A1B53A33}
AppName=DesktopReplay
AppVersion={#AppVersion}
VersionInfoVersion={#AppVersion}.0
AppPublisher=iammaivseee • HABIT
DefaultDirName={autopf}\DesktopReplay
DefaultGroupName=DesktopReplay
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
OutputDir=..\out\installer
OutputBaseFilename=DesktopReplay-Setup-{#AppVersion}
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
ShowLanguageDialog=yes
SetupIconFile=DesktopReplay.ico
UninstallDisplayIcon={app}\DesktopReplay.exe
CloseApplications=yes

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"
Name: "russian"; MessagesFile: "compiler:Languages\Russian.isl"

[CustomMessages]
english.Autostart=Start DesktopReplay in the background when Windows starts
russian.Autostart=Запускать DesktopReplay в фоне при запуске Windows

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked
Name: "autostart"; Description: "{cm:Autostart}"; Flags: unchecked

[Registry]
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "DesktopReplay"; ValueData: """{app}\DesktopReplay.exe"" --background"; Tasks: autostart; Flags: uninsdeletevalue

[Files]
Source: "licenses\*.txt"; DestDir: "{app}\licenses"; Flags: ignoreversion
Source: "..\THIRD_PARTY_NOTICES.md"; DestDir: "{app}\licenses"; Flags: ignoreversion
Source: "..\speexdsp-1.2.1\COPYING"; DestDir: "{app}\licenses"; DestName: "SpeexDSP.txt"; Flags: ignoreversion
Source: "{#StageDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{group}\DesktopReplay"; Filename: "{app}\DesktopReplay.exe"
Name: "{autodesktop}\DesktopReplay"; Filename: "{app}\DesktopReplay.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\DesktopReplay.exe"; Description: "{cm:LaunchProgram,DesktopReplay}"; Flags: nowait postinstall skipifsilent
