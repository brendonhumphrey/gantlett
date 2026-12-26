; Gantlett's Windows installer (Inno Setup 6). packaging/build-windows.ps1 runs it, giving
; AppVersion, Stage (the folder to install), and OutputDir.
;
; It installs for the person alone unless they ask for everyone, so it needs no administrator.

#define AppName "Gantlett"

[Setup]
; What makes a later version replace this one. Never change it.
AppId={{7D0C2B0E-5B0B-4C53-9A55-0C6A3B9E6F41}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion}
AppPublisher=Brendon Humphrey
AppPublisherURL=https://brendonhumphrey.github.io/gantlett/
AppSupportURL=https://github.com/brendonhumphrey/gantlett
VersionInfoVersion={#AppVersion}
DefaultDirName={autopf}\{#AppName}
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
; Qt 6 needs Windows 10 1809 or later. Windows on ARM runs it through emulation.
MinVersion=10.0.17763
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
ChangesAssociations=yes
SetupIconFile=gantlett.ico
UninstallDisplayIcon={app}\bin\gantlett.exe
WizardStyle=modern
Compression=lzma2/max
SolidCompression=yes
OutputDir={#OutputDir}
OutputBaseFilename=Gantlett-{#AppVersion}-windows-x64

[Tasks]
Name: desktopicon; Description: "{cm:CreateDesktopIcon}"; Flags: unchecked

[Files]
Source: "{#Stage}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{autoprograms}\{#AppName}"; Filename: "{app}\bin\gantlett.exe"
Name: "{autodesktop}\{#AppName}"; Filename: "{app}\bin\gantlett.exe"; Tasks: desktopicon

[Registry]
; .gantt files are Gantlett charts, and open in it. HKA is the person's own classes, or
; everyone's when it's installed for everyone. Uninstalling works from the last of these to the
; first, so .gantt's own key is empty, and goes, once OpenWithProgids has. It stays if another
; program has put something in it.
Root: HKA; Subkey: "Software\Classes\.gantt"; ValueType: string; ValueData: "Gantlett.Chart"; Flags: uninsdeletevalue uninsdeletekeyifempty
Root: HKA; Subkey: "Software\Classes\.gantt\OpenWithProgids"; ValueType: string; ValueName: "Gantlett.Chart"; ValueData: ""; Flags: uninsdeletevalue uninsdeletekeyifempty
Root: HKA; Subkey: "Software\Classes\Gantlett.Chart"; ValueType: string; ValueData: "Gantlett chart"; Flags: uninsdeletekey
Root: HKA; Subkey: "Software\Classes\Gantlett.Chart\DefaultIcon"; ValueType: string; ValueData: "{app}\bin\gantlett.exe,0"
Root: HKA; Subkey: "Software\Classes\Gantlett.Chart\shell\open\command"; ValueType: string; ValueData: """{app}\bin\gantlett.exe"" ""%1"""

[Run]
Filename: "{app}\bin\gantlett.exe"; Description: "{cm:LaunchProgram,{#AppName}}"; Flags: nowait postinstall skipifsilent
