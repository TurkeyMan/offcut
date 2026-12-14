; Offcut's Windows installer (Inno Setup 6).
;   cmake --install build --config Release --component offcut --prefix build/stage
;   iscc /DAppVersion=0.1.0 /DStage=build\stage /DOutDir=build\installer packaging\offcut.iss
; Installs for the current user by default (no admin prompt); the user can
; choose all users instead. Everything Offcut needs is in the stage folder
; except the depth model (99 MB), which the installer downloads from Hugging
; Face and checks against its SHA-256. If that fails, Offcut still installs and
; works (it splits layers by brightness); installing again fetches the model.

#define ModelFile "depth-anything-v2-small.onnx"
#define ModelUrl "https://huggingface.co/onnx-community/depth-anything-v2-small/resolve/main/onnx/model.onnx"
#define ModelSha256 "afb6a5c28f3b6bf1618c6e43f02073ef9dfdc70e937502d51603e57b0a1df10c"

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
Source: "{#Stage}\*"; Excludes: "data\models\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs
; Downloaded on the Ready page (see [Code]); left alone if that failed.
Source: "{tmp}\{#ModelFile}"; DestDir: "{app}\data\models"; Flags: external ignoreversion skipifsourcedoesntexist

[UninstallDelete]
Type: files; Name: "{app}\data\models\{#ModelFile}"
Type: dirifempty; Name: "{app}\data\models"
Type: dirifempty; Name: "{app}\data"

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

[Code]
var
  DownloadPage: TDownloadWizardPage;

function OnDownloadProgress(const Url, FileName: String; const Progress, ProgressMax: Int64): Boolean;
begin
  Result := True;
end;

procedure InitializeWizard;
begin
  DownloadPage := CreateDownloadPage('Downloading the depth model',
    'Offcut uses it to sort a picture into layers by distance (99 MB).', @OnDownloadProgress);
end;

// On Ready → Install: fetch the model unless this install already has it.
function NextButtonClick(CurPageID: Integer): Boolean;
begin
  Result := True;
  if (CurPageID <> wpReady) or FileExists(ExpandConstant('{app}\data\models\{#ModelFile}')) then
    Exit;
  DownloadPage.Clear;
  DownloadPage.Add('{#ModelUrl}', '{#ModelFile}', '{#ModelSha256}');
  DownloadPage.Show;
  try
    try
      DownloadPage.Download;
    except
      SuppressibleMsgBox('The depth model couldn''t be downloaded:' + #13#10 + GetExceptionMessage + #13#10#13#10 +
        'Offcut will still install and work, splitting pictures into layers by brightness. ' +
        'Run this installer again when you''re online to add the model.', mbInformation, MB_OK, IDOK);
    end;
  finally
    DownloadPage.Hide;
  end;
end;
