; Makes the Windows installer, with Inno Setup 6.3 or later.
;
; First gather cells.exe and everything it needs in dist\cells. Then, in the project folder:
;
;     ISCC /DAppVersion=0.20.0 packaging\cells.iss
;
; The installer is written to dist\cells-<version>-setup.exe.

#ifndef AppVersion
  #error Give the version, such as /DAppVersion=0.20.0
#endif
#if !FileExists(SourcePath + "..\dist\cells\cells.exe") || !FileExists(SourcePath + "..\dist\cells\Qt6Widgets.dll") || !FileExists(SourcePath + "..\dist\cells\platforms\qwindows.dll")
  #error Gather cells.exe and the Qt files in dist\cells first
#endif

[Setup]
; Never change AppId: Windows uses it to recognize an earlier version and replace it.
AppId={{3B8E0D0A-6B0F-4C43-9C55-7C1E6A5D2F14}
AppName=Cells
AppVersion={#AppVersion}
AppVerName=Cells {#AppVersion}
AppPublisher=Cells contributors
DefaultDirName={autopf}\Cells
DisableProgramGroupPage=yes
; For one person, so no administrator is needed
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
; Windows 10 1809, the oldest that Qt 6.8 supports
MinVersion=10.0.17763
SourceDir=..
OutputDir=dist
OutputBaseFilename=cells-{#AppVersion}-setup
LicenseFile=LICENSE
SetupIconFile=packaging\cells.ico
UninstallDisplayIcon={app}\cells.ico
UninstallDisplayName=Cells
ChangesAssociations=yes
CloseApplications=yes
Compression=lzma2
SolidCompression=yes
WizardStyle=modern

[Tasks]
Name: desktopicon; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[Files]
Source: "dist\cells\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "packaging\cells.ico"; DestDir: "{app}"; Flags: ignoreversion
Source: "LICENSE"; DestDir: "{app}"; DestName: "LICENSE.txt"; Flags: ignoreversion
Source: "packaging\copyright"; DestDir: "{app}"; DestName: "copyright.txt"; Flags: ignoreversion

[Icons]
Name: "{autoprograms}\Cells"; Filename: "{app}\cells.exe"; IconFilename: "{app}\cells.ico"
Name: "{autodesktop}\Cells"; Filename: "{app}\cells.exe"; IconFilename: "{app}\cells.ico"; Tasks: desktopicon

[Registry]
; Opens .cells files with a double-click
Root: HKA; Subkey: "Software\Classes\.cells"; ValueType: string; ValueData: "Cells.Workbook"; Flags: uninsdeletevalue
Root: HKA; Subkey: "Software\Classes\.cells\OpenWithProgids"; ValueType: string; ValueName: "Cells.Workbook"; ValueData: ""; Flags: uninsdeletevalue
Root: HKA; Subkey: "Software\Classes\Cells.Workbook"; ValueType: string; ValueData: "Cells workbook"; Flags: uninsdeletekey
Root: HKA; Subkey: "Software\Classes\Cells.Workbook\DefaultIcon"; ValueType: string; ValueData: "{app}\cells.ico"
Root: HKA; Subkey: "Software\Classes\Cells.Workbook\shell\open\command"; ValueType: string; ValueData: """{app}\cells.exe"" ""%1"""

[Run]
Filename: "{app}\cells.exe"; Description: "{cm:LaunchProgram,Cells}"; Flags: nowait postinstall skipifsilent
