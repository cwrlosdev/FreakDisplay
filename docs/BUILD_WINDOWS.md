# Building the Windows Host (driver + app)

**This is the one part of FreakDisplay that has not been compiled or run
anywhere** -- this project was built inside a Linux container with no
Windows toolchain available. Treat your first build here as the real first
test of this code, not a formality. The code follows well-established,
standard patterns (the driver is a close adaptation of Microsoft's own
public IddCx sample; the Host app's Media Foundation/WASAPI/Winsock usage
follows standard, widely-documented patterns for those APIs), but please
budget time for first-build troubleshooting.

## Prerequisites

1. **Visual Studio 2022** with the "Desktop development with C++" workload.
2. **Windows Driver Kit (WDK)**, matching your installed Windows SDK
   version -- install from
   https://learn.microsoft.com/windows-hardware/drivers/download-the-wdk
   (this installs both the standalone WDK and its Visual Studio extension;
   install the extension when prompted).
3. A machine running **Windows 10 or 11** to actually test the driver on
   (a VM works for everything except GPU hardware-encoder testing, which
   needs the physical GPU passed through or a real machine).

## Part 1: the IddCx driver (FreakDisplayIdd.dll)

Driver projects are not hand-written `.vcxproj` files in practice -- the
WDK's Visual Studio template wires up a lot of build-system plumbing
(the IddCx NuGet package reference, INF stamping, driver signing
integration) that is impractical and risky to reproduce by hand outside
the template. So:

1. **File > New > Project**, search for **"UMDF"**, and pick the empty
   UMDF v2 driver template (exact wording has varied slightly across
   WDK/Visual Studio versions -- look for "User-Mode Driver" / "UMDF v2" /
   "Empty" in the name; Microsoft's current naming is authoritative over
   this document if it's changed again). This gives you a working,
   correctly configured driver project with a placeholder `Driver.cpp`,
   `.inf`, and the IddCx NuGet package reference already added.
2. **Delete** the template's placeholder `Driver.cpp`/`Driver.h`/`.inf`
   and **add this repo's** `windows-host/driver/Driver.cpp`,
   `windows-host/driver/Driver.h`, `windows-host/driver/Trace.h`,
   `windows-host/driver/SharedFrameWriter.h`, and
   `windows-host/driver/FreakDisplayIdd.inf` to the project instead.
   Also add `shared/SharedFrameLayout.h` (either add the existing file
   from its path, or copy it in) and make sure the project's **Additional
   Include Directories** can find it (`..\..\shared` relative to the
   driver project, adjust to your actual folder layout).
3. **Project Properties > Linker > Input > Additional Dependencies**: add
   `d3d11.lib`, `dxgi.lib`, `avrt.lib` (the template already links
   `iddcx.lib` and the UMDF libs).
4. **Check the IddCx NuGet package version** the template installed
   (Solution Explorer > Dependencies, or the `.vcxproj`'s
   `PackageReference`) against `UmdfExtensions = IddCx0102` in
   `FreakDisplayIdd.inf`. If the template gave you a newer IddCx (e.g.
   1.4), change that line to match (e.g. `IddCx0104`) -- a mismatch here
   is a common cause of the device failing to come up.
5. **Build** (x64, Debug first). Output lands in the project's
   `x64\Debug\` folder as `FreakDisplayIdd.dll` + a generated `.inf` + an
   (unsigned) `.cat`.

### Signing (required -- Windows will not load an unsigned driver)

For your own use (not distributing to other people), **test signing** is
the standard, fully supported path -- this is exactly what Microsoft's own
IddSampleDriver documentation recommends for development:

```powershell
# Once, as Administrator, then reboot:
bcdedit /set testsigning on

# Create a test certificate (once):
New-SelfSignedCertificate -Type Custom -Subject "CN=FreakDisplay Test Cert" `
  -KeyUsage DigitalSignature -FriendlyName "FreakDisplay Test Cert" `
  -CertStoreLocation "Cert:\CurrentUser\My" `
  -TextExtension @("2.5.29.37={text}1.3.6.1.5.5.7.3.3","2.5.29.19={text}")

# Sign the catalog (adjust paths/thumbprint; the WDK's Inf2Cat/SignTool
# are on PATH from a "Developer Command Prompt for VS"):
Inf2Cat /driver:x64\Debug /os:10_X64
signtool sign /a /v /s My /n "FreakDisplay Test Cert" x64\Debug\FreakDisplayIdd.cat
```

If you later want to distribute this to other people (not just run it on
your own machine), you need Microsoft's **attestation signing** via the
Windows Hardware Dashboard (a (free) hardware developer account plus an EV
code-signing certificate to submit the driver), which is a separate,
longer process outside this guide's scope -- test signing is the right
starting point either way.

### Staging the driver (no device yet -- see Part 2 for why)

```powershell
pnputil /add-driver FreakDisplayIdd.inf /install
```

This puts the driver in the Driver Store so Windows can match it when
`FreakDisplayHost.exe` calls `SwDeviceCreate` at runtime -- it does **not**
create the virtual monitor by itself (see the comment at the top of
`DeviceController.h` for why this two-step design exists: it's what makes
the Host app's Connect/Disconnect buttons work without a reboot).

## Part 2: FreakDisplayHost.exe

This is a normal Win32 app -- no WDK project template needed, just CMake +
MSVC + vcpkg:

```powershell
git clone https://github.com/microsoft/vcpkg
.\vcpkg\bootstrap-vcpkg.bat
.\vcpkg\vcpkg install sdl2:x64-windows

cd windows-host\host-app
cmake -B build -S . -G "Visual Studio 17 2022" -A x64 `
  -DCMAKE_TOOLCHAIN_FILE=..\..\..\vcpkg\scripts\buildsystems\vcpkg.cmake
cmake --build build --config Release
```

Use the **Visual Studio generator** (not Ninja) so the `app.manifest` file
listed in `CMakeLists.txt` gets embedded automatically by MSVC's normal
manifest handling; with Ninja you'd need to wire up `/MANIFESTINPUT`
yourself.

The resulting `FreakDisplayHost.exe` needs `SDL2.dll` next to it at runtime
(vcpkg's dynamic triplet builds it as a separate DLL) -- either copy it
from `vcpkg\installed\x64-windows\bin\SDL2.dll`, or switch to the
`x64-windows-static` triplet for a self-contained exe.

## Running it

1. Launch `FreakDisplayHost.exe` -- Windows should show a UAC prompt
   automatically (the manifest requests elevation, needed for
   `SwDeviceCreate`).
2. Click **Conectar**. Within a second or two, "FreakDisplay Virtual
   Monitor" should appear in Windows' Display Settings as a new monitor you
   can extend your desktop onto.
3. On the Linux side, launch `freakdisplay-client` (see
   `docs/BUILD_LINUX.md`) -- it should auto-discover the Host on the LAN
   and connect.

## Troubleshooting

- **SwDeviceCreate fails / monitor never appears**: confirm
  `pnputil /add-driver ... /install` succeeded (`pnputil /enum-drivers`
  should list `FreakDisplayIdd.inf`), confirm test signing is on
  (`bcdedit /enum | findstr testsigning`), and check Device Manager for a
  "FreakDisplay Virtual Monitor" entry with a yellow warning icon (double-
  click it for the exact error code).
- **Driver loads but no frames arrive**: install Sysinternals **DebugView**
  (run as Administrator) to see the `[FreakDisplayIdd] ...` trace lines
  from `Trace.h` -- this is the fastest way to see how far the driver got
  (adapter init, monitor arrival, swap-chain assignment, frame copies).
- **Encoder fails to initialize** (Host UI shows the red error text): some
  GPU driver + Windows version combinations don't expose a hardware H.264
  MFT; `Encoder.cpp` already falls back to the built-in Microsoft software
  encoder automatically, so this would only happen if *no* H.264 encoder
  MFT at all is registered, which would be unusual -- check with
  `MFTEnumEx` via a tool like Microsoft's `mftrace` or GraphStudioNext if
  you hit this.

## Part 3: the installer (optional, once you have a working build)

`windows-host/installer/FreakDisplay.iss` is an Inno Setup script (install
https://jrsoftware.org/isinfo.php, free) that packages both halves into one
`FreakDisplaySetup.exe`: it copies `FreakDisplayHost.exe` + `SDL2.dll` +
the driver files, runs `pnputil /add-driver ... /install` as a post-install
step, and creates a Start Menu shortcut. Open it in the Inno Setup
Compiler, fix up the source paths at the top to match where your build
output actually landed, and compile. This hasn't been compiled in this
session either (Inno Setup is Windows-only) -- check the paths before
relying on it.
