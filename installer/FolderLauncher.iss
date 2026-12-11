#ifndef AppVersion
  #error AppVersion must be supplied with /DAppVersion.
#endif

[Setup]
AppId={{8E5C40D7-0CFA-4D0A-81DE-06985F88697C}
AppName=Folder Launcher
AppVersion={#AppVersion}
VersionInfoVersion={#AppVersion}
AppPublisher=Folder Launcher
AppPublisherURL=https://github.com/sillubox-png/folder-launcher
DefaultDirName={localappdata}\Programs\FolderLauncher
DisableDirPage=yes
UsePreviousAppDir=no
DirExistsWarning=no
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
MinVersion=10.0.22000
CloseApplications=yes
CloseApplicationsFilter=FolderLauncher.exe
RestartApplications=no
UninstallDisplayIcon={app}\FolderLauncher.exe
SetupIconFile=..\assets\FolderLauncher.ico
OutputDir=..\release
OutputBaseFilename=FolderLauncher-Setup

[Dirs]
Name: "{localappdata}\FolderLauncher"; Flags: uninsneveruninstall

[Files]
Source: "..\release\FolderLauncher.exe"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{userprograms}\Folder Launcher"; Filename: "{app}\FolderLauncher.exe"

[Run]
Filename: "{app}\FolderLauncher.exe"; Description: "Choose a folder to pin"; Flags: postinstall nowait skipifsilent
