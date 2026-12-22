; Inno Setup: one gifparty-setup.exe that needs no administrator.
; iscc /DVersion=1.2.3 windows-setup.iss, with the ready program in gifparty\
[Setup]
AppId={{6E1C0B52-3C55-4F0B-9B57-6A1B0E6B4D11}
AppName=GIF Party
AppVersion={#Version}
AppPublisher=GIF Party
DefaultDirName={autopf}\GIF Party
DisableProgramGroupPage=yes
DisableDirPage=yes
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0.17763
OutputDir=.
OutputBaseFilename=gifparty-setup
SetupIconFile=gifparty.ico
UninstallDisplayIcon={app}\gifparty.exe
UninstallDisplayName=GIF Party
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
; force: a running copy hides in the tray instead of closing
CloseApplications=force
RestartApplications=no

[Languages]
Name: "en"; MessagesFile: "compiler:Default.isl"
Name: "ru"; MessagesFile: "compiler:Languages\Russian.isl"
Name: "uk"; MessagesFile: "compiler:Languages\Ukrainian.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"

[Files]
Source: "gifparty\*"; DestDir: "{app}"; Flags: recursesubdirs ignoreversion

[Icons]
Name: "{autoprograms}\GIF Party"; Filename: "{app}\gifparty.exe"
Name: "{autodesktop}\GIF Party"; Filename: "{app}\gifparty.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\gifparty.exe"; Description: "{cm:LaunchProgram,GIF Party}"; Flags: nowait postinstall skipifsilent
; started by the program itself: open it again
Filename: "{app}\gifparty.exe"; Flags: nowait; Check: Updating

[Code]
function Updating: Boolean;
begin
  Result := ExpandConstant('{param:UPDATE|0}') = '1';
end;
