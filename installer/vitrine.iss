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
OutputBaseFilename=Vitrine-{#Version}-x64-setup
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
Name: "{autoprograms}\Restore Explorer (Vitrine recovery)"; Filename: "{app}\VitrineGuard.exe"; Parameters: "--restore"
Name: "{autodesktop}\Vitrine"; Filename: "{app}\Vitrine.exe"; Tasks: desktopicon

[Registry]
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "Vitrine"; ValueData: """{app}\Vitrine.exe"""; Tasks: startup
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: none; ValueName: "Vitrine"; Flags: uninsdeletevalue
Root: HKCU; Subkey: "Software\Classes\.vwidget"; ValueType: string; ValueData: "Vitrine.Widget"; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\Vitrine.Widget"; ValueType: string; ValueData: "Vitrine widget"; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\Vitrine.Widget\DefaultIcon"; ValueType: string; ValueData: """{app}\Vitrine.exe"",0"
Root: HKCU; Subkey: "Software\Classes\Vitrine.Widget\shell\open\command"; ValueType: string; ValueData: """{app}\Vitrine.exe"" --import ""%1"""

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
begin
  if Step = usPostUninstall then
  begin
    RegDeleteKeyIncludingSubkeys(HKCU, 'Software\Vitrine');
    if DirExists(ExpandConstant('{localappdata}\Vitrine')) then
      if SuppressibleMsgBox('Remove your Vitrine settings and imported widgets too?', mbConfirmation, MB_YESNO or MB_DEFBUTTON2, IDNO) = IDYES then
        DelTree(ExpandConstant('{localappdata}\Vitrine'), True, True, True);
  end;
end;
