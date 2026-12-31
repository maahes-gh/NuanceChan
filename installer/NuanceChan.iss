; Makes NuanceChan-<version>-Setup.exe. Run "./build.ps1 -Installer".
#ifndef Version
  #error Run build.ps1 -Installer, which passes the version and the folder.
#endif

[Setup]
AppId={{7D6968D0-B958-4E9B-9ECD-62127D84C57A}
AppName=NuanceChan
AppVersion={#Version}
AppVerName=NuanceChan {#Version}
AppPublisher=Maahes
AppPublisherURL=https://github.com/maahes-gh/NuanceChan
AppUpdatesURL=https://github.com/maahes-gh/NuanceChan/releases
UninstallDisplayName=NuanceChan
UninstallDisplayIcon={app}\NuanceChan.exe
SetupIconFile=..\src\app.ico
; Installs for the current user, so no administrator password is needed.
PrivilegesRequired=lowest
DefaultDirName={autopf}\NuanceChan
DisableProgramGroupPage=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0.17763
CloseApplications=yes
WizardStyle=modern
Compression=lzma2/ultra64
LZMAUseSeparateProcess=yes
SolidCompression=yes
OutputDir={#Out}
OutputBaseFilename=NuanceChan-{#Version}-Setup
VersionInfoVersion={#Version}

[Languages]
; The language of Windows decides. The first one is for all others.
Name: "en"; MessagesFile: "compiler:Default.isl"
Name: "ja"; MessagesFile: "compiler:Languages\Japanese.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"

[InstallDelete]
; Version 0.2.0 and earlier brought these along. Nothing uses them.
#define Unused(str Name) 'Type: files; Name: "{app}\' + Name + '"'
#emit Unused("Qt6Svg.dll")
#emit Unused("concrt140.dll")
#emit Unused("imageformats\qgif.dll")
#emit Unused("imageformats\qjpeg.dll")
#emit Unused("imageformats\qsvg.dll")
#emit Unused("msvcp140_atomic_wait.dll")
#emit Unused("msvcp140_codecvt_ids.dll")
#emit Unused("styles\qmodernwindowsstyle.dll")
#emit Unused("vccorlib140.dll")
#emit Unused("vcruntime140_threads.dll")
Type: dirifempty; Name: "{app}\styles"

[Files]
; Replace only the files we ship. A custom install folder can contain other files.
Source: "{#Out}\app\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs
Source: "THIRD-PARTY.txt"; DestDir: "{app}\licenses"; Flags: ignoreversion
Source: "..\LICENSE"; DestDir: "{app}\licenses"; DestName: "NuanceChan.txt"; Flags: ignoreversion
Source: "licenses\*.txt"; DestDir: "{app}\licenses"; Flags: ignoreversion

[Icons]
Name: "{autoprograms}\NuanceChan"; Filename: "{app}\NuanceChan.exe"
Name: "{autodesktop}\NuanceChan"; Filename: "{app}\NuanceChan.exe"; Tasks: desktopicon

[UninstallDelete]
; What the program downloads to transcribe videos. The MIDI files are the user's and stay.
Type: filesandordirs; Name: "{localappdata}\NuanceChan\NuanceChan\tools"
Type: dirifempty; Name: "{localappdata}\NuanceChan\NuanceChan"
Type: dirifempty; Name: "{localappdata}\NuanceChan"

[Run]
Filename: "{app}\NuanceChan.exe"; Description: "{cm:LaunchProgram,NuanceChan}"; Flags: nowait postinstall skipifsilent
