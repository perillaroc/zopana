[Setup]
AppId={{B042FC9A-BC18-4E80-BDC6-73E6BD6916A2}
AppName=zopana
AppVersion={#AppVersion}
AppPublisher=perillaroc
AppPublisherURL=https://github.com/perillaroc/zopana
DefaultDirName={localappdata}\Programs\zopana
DisableProgramGroupPage=yes
UninstallDisplayName=zopana
UninstallDisplayIcon={app}\zopana.exe
MinVersion=10.0.22000
ArchitecturesAllowed=x64os
ArchitecturesInstallIn64BitMode=x64os
PrivilegesRequired=lowest
RestartApplications=no
WizardStyle=modern
SetupIconFile=..\resources\brand\zopana.ico
OutputBaseFilename=zopana-windows-x64-setup-{#AppVersion}
VersionInfoVersion={#AppVersion}
VersionInfoTextVersion={#AppVersion}
VersionInfoProductTextVersion={#AppVersion}
Compression=lzma2
SolidCompression=yes

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"
Name: "chinesesimplified"; MessagesFile: "compiler:Languages\ChineseSimplified.isl"

[Files]
Source: "{#PackageDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs

[Icons]
Name: "{autoprograms}\zopana"; Filename: "{app}\zopana.exe"; WorkingDir: "{app}"

[Run]
Filename: "{app}\zopana.exe"; WorkingDir: "{app}"; Description: "{cm:LaunchProgram,zopana}"; Flags: nowait postinstall skipifsilent
