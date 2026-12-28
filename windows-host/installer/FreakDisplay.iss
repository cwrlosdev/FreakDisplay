; FreakDisplay.iss -- Inno Setup script for FreakDisplaySetup.exe
;
; Open this in the Inno Setup Compiler (https://jrsoftware.org/isinfo.php)
; and fix up the source paths below (#define Src...) to match where your
; own build actually produced FreakDisplayHost.exe / FreakDisplayIdd.dll
; before compiling. Not compiled/tested in this session -- see
; docs/BUILD_WINDOWS.md.

#define AppName "FreakDisplay"
#define AppVersion "1.0.0"
#define AppPublisher "Atlas Dev"

; ---- Adjust these four paths to your actual build output ----
#define SrcHostExe "..\host-app\build\Release\FreakDisplayHost.exe"
#define SrcSdl2Dll "..\host-app\build\Release\SDL2.dll"
#define SrcDriverDir "..\driver\x64\Release"   ; contains FreakDisplayIdd.dll/.inf/.cat
#define SrcDriverInf "FreakDisplayIdd.inf"

[Setup]
AppId={{B6F2E1C4-8C2A-4E7A-9A2D-3F7B6F0D8E21}
AppName={#AppName}
AppVersion={#AppVersion}
AppPublisher={#AppPublisher}
DefaultDirName={autopf}\{#AppName}
DefaultGroupName={#AppName}
OutputBaseFilename=FreakDisplaySetup
Compression=lzma2
SolidCompression=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
; SwDeviceCreate and pnputil /add-driver both need admin rights.
PrivilegesRequired=admin
DisableProgramGroupPage=yes
WizardStyle=modern

[Files]
Source: "{#SrcHostExe}"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#SrcSdl2Dll}"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#SrcDriverDir}\*"; DestDir: "{app}\driver"; Flags: ignoreversion recursesubdirs

[Icons]
Name: "{group}\{#AppName}"; Filename: "{app}\FreakDisplayHost.exe"
Name: "{group}\Uninstall {#AppName}"; Filename: "{uninstallexe}"

[Run]
; Stage the driver into the Driver Store. This does NOT create the virtual
; monitor (see DeviceController.h) -- FreakDisplayHost.exe does that on
; demand via SwDeviceCreate when the user clicks "Conectar".
Filename: "pnputil.exe"; Parameters: "/add-driver ""{app}\driver\{#SrcDriverInf}"" /install"; \
    Flags: runhidden waituntilterminated; StatusMsg: "Instalando o driver de monitor virtual..."
Filename: "{app}\FreakDisplayHost.exe"; Description: "Abrir o FreakDisplay Host"; \
    Flags: postinstall nowait skipifsilent

[UninstallRun]
; Best-effort cleanup; harmless if the device isn't currently present.
Filename: "pnputil.exe"; Parameters: "/delete-driver ""{#SrcDriverInf}"" /uninstall /force"; \
    Flags: runhidden waituntilterminated
