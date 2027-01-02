; Per-user installer. Build: iscc /DBin=<folder with Vitrine.exe> installer\vitrine.iss
#ifndef Bin
  #define Bin "..\build\bin"
#endif
#define Version GetStringFileInfo(AddBackslash(Bin) + "Vitrine.exe", "ProductVersion")

[Setup]
AppId={{6F0B6C0B-7E5B-4D1E-9B53-3C3A6E1B6D52}
AppName=Vitrine
AppVersion={#Version}
AppPublisher=Vitrine contributors
AppPublisherURL=https://github.com/PANDA-8888/vitrine
AppSupportURL=https://github.com/PANDA-8888/vitrine/issues
DefaultDirName={localappdata}\Programs\Vitrine
DisableProgramGroupPage=yes
DisableDirPage=yes
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0.22000
LicenseFile=..\LICENSE
SetupIconFile=..\res\vitrine.ico
UninstallDisplayIcon={app}\Vitrine.exe
OutputBaseFilename=Vitrine-Setup
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
ChangesAssociations=yes
CloseApplications=yes
RestartApplications=no

[Tasks]
Name: startup; Description: "Start Vitrine when I sign in"; Flags: unchecked
Name: desktopicon; Description: "Add a desktop shortcut"; Flags: unchecked

[Files]
Source: "{#Bin}\Vitrine.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#Bin}\VitrineFiles.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#Bin}\VitrineText.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#Bin}\VitrineCalculator.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#Bin}\VitrinePhotos.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#Bin}\VitrineActivity.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#Bin}\VitrineSettings.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#Bin}\VitrineGuard.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#Bin}\widgets\*"; DestDir: "{app}\widgets"; Flags: ignoreversion recursesubdirs
Source: "..\LICENSE"; DestDir: "{app}"; DestName: "LICENSE.txt"; Flags: ignoreversion
Source: "..\third_party\miniz\LICENSE"; DestDir: "{app}"; DestName: "miniz-LICENSE.txt"; Flags: ignoreversion
Source: "..\third_party\inter\OFL.txt"; DestDir: "{app}"; DestName: "Inter-LICENSE.txt"; Flags: ignoreversion

[InstallDelete]
Type: files; Name: "{autoprograms}\Vitrine Files.lnk"

[Icons]
Name: "{autoprograms}\Vitrine"; Filename: "{app}\Vitrine.exe"
Name: "{autoprograms}\Files"; Filename: "{app}\VitrineFiles.exe"
Name: "{autoprograms}\Text Editor"; Filename: "{app}\VitrineText.exe"
Name: "{autoprograms}\Calculator"; Filename: "{app}\VitrineCalculator.exe"
Name: "{autoprograms}\Photos"; Filename: "{app}\VitrinePhotos.exe"
Name: "{autoprograms}\Activity Monitor"; Filename: "{app}\VitrineActivity.exe"
Name: "{autoprograms}\Settings"; Filename: "{app}\VitrineSettings.exe"
Name: "{autoprograms}\Restore Explorer (Vitrine recovery)"; Filename: "{app}\VitrineGuard.exe"; Parameters: "--restore"
Name: "{autodesktop}\Vitrine"; Filename: "{app}\Vitrine.exe"; Tasks: desktopicon

[Registry]
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "Vitrine"; ValueData: """{app}\Vitrine.exe"""; Tasks: startup
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: none; ValueName: "Vitrine"; Flags: uninsdeletevalue
Root: HKCU; Subkey: "Software\Classes\.vwidget"; ValueType: string; ValueData: "Vitrine.Widget"; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\Vitrine.Widget"; ValueType: string; ValueData: "Vitrine widget"; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\Vitrine.Widget\DefaultIcon"; ValueType: string; ValueData: """{app}\Vitrine.exe"",0"
Root: HKCU; Subkey: "Software\Classes\Vitrine.Widget\shell\open\command"; ValueType: string; ValueData: """{app}\Vitrine.exe"" --import ""%1"""

; Lets Windows offer these apps under "Open with" and on its Default apps page. Nothing is taken over here: only the user can choose there.
Root: HKCU; Subkey: "Software\RegisteredApplications"; ValueType: string; ValueName: "Vitrine"; ValueData: "Software\Vitrine\Capabilities"; Flags: uninsdeletevalue
Root: HKCU; Subkey: "Software\Vitrine\Capabilities"; ValueType: string; ValueName: "ApplicationName"; ValueData: "Vitrine"; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Vitrine\Capabilities"; ValueType: string; ValueName: "ApplicationDescription"; ValueData: "Text Editor and Photos from Vitrine"
Root: HKCU; Subkey: "Software\Classes\Vitrine.TextFile"; ValueType: string; ValueData: "Text file"; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\Vitrine.TextFile\Application"; ValueType: string; ValueName: "ApplicationName"; ValueData: "Text Editor"
Root: HKCU; Subkey: "Software\Classes\Vitrine.TextFile\DefaultIcon"; ValueType: string; ValueData: """{app}\VitrineText.exe"",0"
Root: HKCU; Subkey: "Software\Classes\Vitrine.TextFile\shell\open\command"; ValueType: string; ValueData: """{app}\VitrineText.exe"" ""%1"""
Root: HKCU; Subkey: "Software\Classes\Vitrine.Picture"; ValueType: string; ValueData: "Picture"; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\Vitrine.Picture\Application"; ValueType: string; ValueName: "ApplicationName"; ValueData: "Photos (Vitrine)"
Root: HKCU; Subkey: "Software\Classes\Vitrine.Picture\DefaultIcon"; ValueType: string; ValueData: """{app}\VitrinePhotos.exe"",0"
Root: HKCU; Subkey: "Software\Classes\Vitrine.Picture\shell\open\command"; ValueType: string; ValueData: """{app}\VitrinePhotos.exe"" ""%1"""
Root: HKCU; Subkey: "Software\Vitrine\Capabilities\FileAssociations"; ValueType: string; ValueName: ".txt"; ValueData: "Vitrine.TextFile"
Root: HKCU; Subkey: "Software\Classes\.txt\OpenWithProgids"; ValueType: string; ValueName: "Vitrine.TextFile"; ValueData: ""; Flags: uninsdeletevalue
Root: HKCU; Subkey: "Software\Vitrine\Capabilities\FileAssociations"; ValueType: string; ValueName: ".log"; ValueData: "Vitrine.TextFile"
Root: HKCU; Subkey: "Software\Classes\.log\OpenWithProgids"; ValueType: string; ValueName: "Vitrine.TextFile"; ValueData: ""; Flags: uninsdeletevalue
Root: HKCU; Subkey: "Software\Vitrine\Capabilities\FileAssociations"; ValueType: string; ValueName: ".md"; ValueData: "Vitrine.TextFile"
Root: HKCU; Subkey: "Software\Classes\.md\OpenWithProgids"; ValueType: string; ValueName: "Vitrine.TextFile"; ValueData: ""; Flags: uninsdeletevalue
Root: HKCU; Subkey: "Software\Vitrine\Capabilities\FileAssociations"; ValueType: string; ValueName: ".ini"; ValueData: "Vitrine.TextFile"
Root: HKCU; Subkey: "Software\Classes\.ini\OpenWithProgids"; ValueType: string; ValueName: "Vitrine.TextFile"; ValueData: ""; Flags: uninsdeletevalue
Root: HKCU; Subkey: "Software\Vitrine\Capabilities\FileAssociations"; ValueType: string; ValueName: ".cfg"; ValueData: "Vitrine.TextFile"
Root: HKCU; Subkey: "Software\Classes\.cfg\OpenWithProgids"; ValueType: string; ValueName: "Vitrine.TextFile"; ValueData: ""; Flags: uninsdeletevalue
Root: HKCU; Subkey: "Software\Vitrine\Capabilities\FileAssociations"; ValueType: string; ValueName: ".conf"; ValueData: "Vitrine.TextFile"
Root: HKCU; Subkey: "Software\Classes\.conf\OpenWithProgids"; ValueType: string; ValueName: "Vitrine.TextFile"; ValueData: ""; Flags: uninsdeletevalue
Root: HKCU; Subkey: "Software\Vitrine\Capabilities\FileAssociations"; ValueType: string; ValueName: ".json"; ValueData: "Vitrine.TextFile"
Root: HKCU; Subkey: "Software\Classes\.json\OpenWithProgids"; ValueType: string; ValueName: "Vitrine.TextFile"; ValueData: ""; Flags: uninsdeletevalue
Root: HKCU; Subkey: "Software\Vitrine\Capabilities\FileAssociations"; ValueType: string; ValueName: ".xml"; ValueData: "Vitrine.TextFile"
Root: HKCU; Subkey: "Software\Classes\.xml\OpenWithProgids"; ValueType: string; ValueName: "Vitrine.TextFile"; ValueData: ""; Flags: uninsdeletevalue
Root: HKCU; Subkey: "Software\Vitrine\Capabilities\FileAssociations"; ValueType: string; ValueName: ".yml"; ValueData: "Vitrine.TextFile"
Root: HKCU; Subkey: "Software\Classes\.yml\OpenWithProgids"; ValueType: string; ValueName: "Vitrine.TextFile"; ValueData: ""; Flags: uninsdeletevalue
Root: HKCU; Subkey: "Software\Vitrine\Capabilities\FileAssociations"; ValueType: string; ValueName: ".yaml"; ValueData: "Vitrine.TextFile"
Root: HKCU; Subkey: "Software\Classes\.yaml\OpenWithProgids"; ValueType: string; ValueName: "Vitrine.TextFile"; ValueData: ""; Flags: uninsdeletevalue
Root: HKCU; Subkey: "Software\Vitrine\Capabilities\FileAssociations"; ValueType: string; ValueName: ".toml"; ValueData: "Vitrine.TextFile"
Root: HKCU; Subkey: "Software\Classes\.toml\OpenWithProgids"; ValueType: string; ValueName: "Vitrine.TextFile"; ValueData: ""; Flags: uninsdeletevalue
Root: HKCU; Subkey: "Software\Vitrine\Capabilities\FileAssociations"; ValueType: string; ValueName: ".csv"; ValueData: "Vitrine.TextFile"
Root: HKCU; Subkey: "Software\Classes\.csv\OpenWithProgids"; ValueType: string; ValueName: "Vitrine.TextFile"; ValueData: ""; Flags: uninsdeletevalue
Root: HKCU; Subkey: "Software\Vitrine\Capabilities\FileAssociations"; ValueType: string; ValueName: ".nfo"; ValueData: "Vitrine.TextFile"
Root: HKCU; Subkey: "Software\Classes\.nfo\OpenWithProgids"; ValueType: string; ValueName: "Vitrine.TextFile"; ValueData: ""; Flags: uninsdeletevalue
Root: HKCU; Subkey: "Software\Vitrine\Capabilities\FileAssociations"; ValueType: string; ValueName: ".jpg"; ValueData: "Vitrine.Picture"
Root: HKCU; Subkey: "Software\Classes\.jpg\OpenWithProgids"; ValueType: string; ValueName: "Vitrine.Picture"; ValueData: ""; Flags: uninsdeletevalue
Root: HKCU; Subkey: "Software\Vitrine\Capabilities\FileAssociations"; ValueType: string; ValueName: ".jpeg"; ValueData: "Vitrine.Picture"
Root: HKCU; Subkey: "Software\Classes\.jpeg\OpenWithProgids"; ValueType: string; ValueName: "Vitrine.Picture"; ValueData: ""; Flags: uninsdeletevalue
Root: HKCU; Subkey: "Software\Vitrine\Capabilities\FileAssociations"; ValueType: string; ValueName: ".jfif"; ValueData: "Vitrine.Picture"
Root: HKCU; Subkey: "Software\Classes\.jfif\OpenWithProgids"; ValueType: string; ValueName: "Vitrine.Picture"; ValueData: ""; Flags: uninsdeletevalue
Root: HKCU; Subkey: "Software\Vitrine\Capabilities\FileAssociations"; ValueType: string; ValueName: ".png"; ValueData: "Vitrine.Picture"
Root: HKCU; Subkey: "Software\Classes\.png\OpenWithProgids"; ValueType: string; ValueName: "Vitrine.Picture"; ValueData: ""; Flags: uninsdeletevalue
Root: HKCU; Subkey: "Software\Vitrine\Capabilities\FileAssociations"; ValueType: string; ValueName: ".bmp"; ValueData: "Vitrine.Picture"
Root: HKCU; Subkey: "Software\Classes\.bmp\OpenWithProgids"; ValueType: string; ValueName: "Vitrine.Picture"; ValueData: ""; Flags: uninsdeletevalue
Root: HKCU; Subkey: "Software\Vitrine\Capabilities\FileAssociations"; ValueType: string; ValueName: ".webp"; ValueData: "Vitrine.Picture"
Root: HKCU; Subkey: "Software\Classes\.webp\OpenWithProgids"; ValueType: string; ValueName: "Vitrine.Picture"; ValueData: ""; Flags: uninsdeletevalue
Root: HKCU; Subkey: "Software\Vitrine\Capabilities\FileAssociations"; ValueType: string; ValueName: ".tif"; ValueData: "Vitrine.Picture"
Root: HKCU; Subkey: "Software\Classes\.tif\OpenWithProgids"; ValueType: string; ValueName: "Vitrine.Picture"; ValueData: ""; Flags: uninsdeletevalue
Root: HKCU; Subkey: "Software\Vitrine\Capabilities\FileAssociations"; ValueType: string; ValueName: ".tiff"; ValueData: "Vitrine.Picture"
Root: HKCU; Subkey: "Software\Classes\.tiff\OpenWithProgids"; ValueType: string; ValueName: "Vitrine.Picture"; ValueData: ""; Flags: uninsdeletevalue
Root: HKCU; Subkey: "Software\Vitrine\Capabilities\FileAssociations"; ValueType: string; ValueName: ".heic"; ValueData: "Vitrine.Picture"
Root: HKCU; Subkey: "Software\Classes\.heic\OpenWithProgids"; ValueType: string; ValueName: "Vitrine.Picture"; ValueData: ""; Flags: uninsdeletevalue
Root: HKCU; Subkey: "Software\Vitrine\Capabilities\FileAssociations"; ValueType: string; ValueName: ".heif"; ValueData: "Vitrine.Picture"
Root: HKCU; Subkey: "Software\Classes\.heif\OpenWithProgids"; ValueType: string; ValueName: "Vitrine.Picture"; ValueData: ""; Flags: uninsdeletevalue
Root: HKCU; Subkey: "Software\Vitrine\Capabilities\FileAssociations"; ValueType: string; ValueName: ".ico"; ValueData: "Vitrine.Picture"
Root: HKCU; Subkey: "Software\Classes\.ico\OpenWithProgids"; ValueType: string; ValueName: "Vitrine.Picture"; ValueData: ""; Flags: uninsdeletevalue
Root: HKCU; Subkey: "Software\Vitrine\Capabilities\FileAssociations"; ValueType: string; ValueName: ".gif"; ValueData: "Vitrine.Picture"
Root: HKCU; Subkey: "Software\Classes\.gif\OpenWithProgids"; ValueType: string; ValueName: "Vitrine.Picture"; ValueData: ""; Flags: uninsdeletevalue

[Run]
Filename: "{app}\Vitrine.exe"; Description: "Start Vitrine now"; Flags: nowait postinstall skipifsilent

[Code]
function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  Code: Integer;
begin
  Result := '';
  if FileExists(ExpandConstant('{app}\Vitrine.exe')) then
  begin
    Exec(ExpandConstant('{app}\Vitrine.exe'), '--quit', '', SW_HIDE, ewWaitUntilTerminated, Code);
    Sleep(2000);
  end;
end;

// The files may only go once Explorer is back and is the sign-in shell again. Otherwise the
// next sign-in would point at a program that no longer exists.
function InitializeUninstall(): Boolean;
var
  Code: Integer;
  Guard: String;
begin
  Result := True;
  Guard := ExpandConstant('{app}\VitrineGuard.exe');
  if not FileExists(Guard) then Exit;
  if (not Exec(Guard, '--restore --quiet', '', SW_HIDE, ewWaitUntilTerminated, Code)) or (Code <> 0) then
  begin
    SuppressibleMsgBox('Explorer could not be set as your sign-in desktop again, so Vitrine was not removed. Run the uninstaller again and approve the administrator prompt.', mbError, MB_OK, IDOK);
    Result := False;
  end;
end;

procedure CurUninstallStepChanged(Step: TUninstallStep);
var
  Code: Integer;
begin
  // Open windows are asked to close, as their close button would. The editor keeps unsaved text.
  if Step = usUninstall then
  begin
    Exec(ExpandConstant('{sys}\taskkill.exe'), '/IM VitrineFiles.exe /IM VitrineText.exe /IM VitrineCalculator.exe /IM VitrinePhotos.exe /IM VitrineActivity.exe /IM VitrineSettings.exe', '', SW_HIDE, ewWaitUntilTerminated, Code);
    Sleep(1000);
  end;
  if Step = usPostUninstall then
  begin
    RegDeleteKeyIncludingSubkeys(HKCU, 'Software\Vitrine');
    if DirExists(ExpandConstant('{localappdata}\Vitrine')) then
      if SuppressibleMsgBox('Remove your Vitrine settings and imported widgets too?', mbConfirmation, MB_YESNO or MB_DEFBUTTON2, IDNO) = IDYES then
        DelTree(ExpandConstant('{localappdata}\Vitrine'), True, True, True);
  end;
end;
