; Inno Setup 6.3+ script used by scripts/package-windows.ps1.
; Required defines (ISCC /D...): AppVersion, NumericVersion, Arch (x64|arm64),
; AppSource (deployed application folder), OutputDir, OutputBaseFilename.

#if Arch == "arm64"
  #define ArchSpec "arm64"
#elif Arch == "x64"
  #define ArchSpec "x64compatible"
#else
  #error Arch must be x64 or arm64
#endif

[Setup]
AppId={{D0A50DF0-7347-467C-BB0D-8FEEB87199B6}
AppName=OpenForkMeasure
AppVersion={#AppVersion}
AppPublisher=OpenForkMeasure contributors
AppPublisherURL=https://github.com/speedy3wk/OpenForkMeasure
AppSupportURL=https://github.com/speedy3wk/OpenForkMeasure/issues
VersionInfoVersion={#NumericVersion}
DefaultDirName={autopf}\OpenForkMeasure
DefaultGroupName=OpenForkMeasure
DisableProgramGroupPage=yes
PrivilegesRequired=admin
PrivilegesRequiredOverridesAllowed=dialog commandline
ArchitecturesAllowed={#ArchSpec}
ArchitecturesInstallIn64BitMode={#ArchSpec}
MinVersion=10.0
LicenseFile=..\LICENSE
SetupIconFile=..\icons\openforkmeasure.ico
UninstallDisplayIcon={app}\OpenForkMeasure.exe
OutputDir={#OutputDir}
OutputBaseFilename={#OutputBaseFilename}
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
CloseApplications=yes

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[Files]
Source: "{#AppSource}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{autoprograms}\OpenForkMeasure"; Filename: "{app}\OpenForkMeasure.exe"
Name: "{autodesktop}\OpenForkMeasure"; Filename: "{app}\OpenForkMeasure.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\OpenForkMeasure.exe"; Description: "{cm:LaunchProgram,OpenForkMeasure}"; Flags: nowait postinstall skipifsilent
