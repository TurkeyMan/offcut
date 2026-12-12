; Offcut's Windows installer (Inno Setup 6).
;   cmake --install build --config Release --component offcut --prefix build/stage
;   iscc /DAppVersion=0.1.0 /DStage=build\stage /DOutDir=build\installer packaging\offcut.iss
; Installs for the current user by default (no admin prompt); the user can
; choose all users instead. Everything Offcut needs is in the stage folder:
; nothing is downloaded at install or run time.

#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif
#ifndef Stage
  #define Stage "..\build\stage"
#endif
#ifndef OutDir
  #define OutDir "..\build\installer"
#endif

[Setup]
AppId={{6F1C2E1B-6C4B-4E0A-9B5E-0FFC07000001}
AppName=Offcut
AppVersion={#AppVersion}
AppVerName=Offcut {#AppVersion}
AppPublisher=Offcut
AppPublisherURL=https://github.com/TurkeyMan/offcut
AppSupportURL=https://github.com/TurkeyMan/offcut/issues
DefaultDirName={autopf}\Offcut
DefaultGroupName=Offcut
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
OutputDir={#OutDir}
OutputBaseFilename=offcut-{#AppVersion}-setup
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
UninstallDisplayIcon={app}\offcut.exe
ChangesAssociations=yes

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[Files]
Source: "{#Stage}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{group}\Offcut"; Filename: "{app}\offcut.exe"
Name: "{autodesktop}\Offcut"; Filename: "{app}\offcut.exe"; Tasks: desktopicon

[Registry]
; .offcut projects open in Offcut.
Root: HKA; Subkey: "Software\Classes\.offcut"; ValueType: string; ValueName: ""; ValueData: "Offcut.Project"; Flags: uninsdeletevalue
Root: HKA; Subkey: "Software\Classes\Offcut.Project"; ValueType: string; ValueName: ""; ValueData: "Offcut project"; Flags: uninsdeletekey
Root: HKA; Subkey: "Software\Classes\Offcut.Project\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{app}\offcut.exe,0"
Root: HKA; Subkey: "Software\Classes\Offcut.Project\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{app}\offcut.exe"" ""%1"""

[Run]
Filename: "{app}\offcut.exe"; Description: "{cm:LaunchProgram,Offcut}"; Flags: nowait postinstall skipifsilent
