# FreakDisplay

Turns a Linux notebook into a real **extended** Windows monitor (not a
mirror) over Ethernet or Wi-Fi: low latency, hardware-accelerated H.264
where available, optional audio, auto-discovery, and automatic reconnection.

Two components:

- **FreakDisplay Host** (Windows) -- `windows-host/`. Creates a genuine
  virtual monitor using Microsoft's Indirect Display Driver (IddCx) API,
  encodes it with Media Foundation (hardware encoder when the GPU driver
  exposes one, software otherwise), and streams it.
- **FreakDisplay Client** (Linux, Lubuntu x86_64/AMD64) -- `linux-client/`.
  Receives the stream, decodes it (VAAPI hardware decode when available,
  software otherwise) and displays it full-window/full-screen.

## What's been built and tested, and what hasn't

Being upfront about this because it matters for a project with a real
kernel-adjacent Windows driver in it:

- **`linux-client/` is compiled, packaged, and tested end to end in this
  session**: it builds clean with zero warnings-as-errors issues, a
  from-scratch decode self-test proves the H.264 decode path produces real,
  correct image data (not just "doesn't crash"), and a from-scratch
  independent mock implementation of the wire protocol (`test_assets/
  mock_host.py`) was used to validate the full connect -> handshake ->
  video delivery -> disconnect -> reconnect cycle against the *actual*
  compiled client binary. One real bug (a crash in SDL2's software renderer
  path with YUV textures) was found and fixed this way -- see
  `linux-client/src/Renderer.cpp`'s comments. A real, installable
  `.deb` is included in `linux-client/dist/`.
- **`windows-host/` (including the IddCx driver) could not be compiled or
  run in this session** -- this environment is a Linux container with no
  Windows Driver Kit, no Visual Studio, and no Windows SDK, and none of
  those can be installed here (driver compilation and signing fundamentally
  require a real Windows toolchain). The driver code is a close, careful
  adaptation of Microsoft's own public sample
  (`microsoft/Windows-driver-samples`, `video/IndirectDisplay`) -- see
  `windows-host/driver/Driver.cpp`'s header comment for exactly what was
  changed and why -- and the Host app's Media Foundation/WASAPI/Winsock
  code follows well-established, standard patterns for those APIs. But none
  of it has been compiled, so treat first compilation on your machine as
  the real first test, and see `docs/BUILD_WINDOWS.md` for the exact,
  tested-pattern steps to build and (test-)sign it.

## Layout

```
shared/              Wire protocol + shared-memory layout (used by BOTH sides)
windows-host/driver/  The IddCx virtual-display driver (FreakDisplayIdd.dll)
windows-host/host-app/  FreakDisplayHost.exe -- capture, encode, network, GUI
windows-host/installer/ Inno Setup script for the Windows installer
linux-client/src/     freakdisplay-client source
linux-client/debian/  .deb packaging (control/postinst/.desktop)
linux-client/dist/    the prebuilt .deb (see version caveat in BUILD_LINUX.md)
docs/                 protocol reference + build guides for both sides
test_assets/          the mock host + sample clip used to validate the client
```

## Quick start

- **Windows**: open `docs/BUILD_WINDOWS.md`, build the driver with the WDK,
  build `FreakDisplayHost.exe` with CMake, run the installer script (or run
  both manually), launch `FreakDisplayHost.exe` as Administrator.
- **Linux**: `sudo apt install ./linux-client/dist/freakdisplay-client_1.0.0_amd64.deb`,
  or run `linux-client/build.sh` to build fresh for your exact Lubuntu
  release (recommended -- see the version note in `docs/BUILD_LINUX.md`).
  Then launch `freakdisplay-client` from the app menu or a terminal.

## Design decisions worth knowing about

- **Resolution/FPS in the UI controls the *streamed* resolution, not the
  virtual monitor's own resolution.** Windows' Display Settings controls
  the monitor's native mode as usual; the Host/Client resolution controls
  independently scale what gets *encoded and sent*, so a weak client can
  ask for 720p even while the virtual monitor itself runs at 1080p. See the
  comment above `s_DefaultModes` in `Driver.cpp`.
- **TCP, not UDP**, for the video stream -- a deliberate stability-over-
  theoretical-latency trade-off for a LAN use case. See the header comment
  in `shared/Protocol.h`.
- **One client at a time.** Multi-client would mean multiple encoder
  instances for a scenario nobody asked for.
- Nearest-neighbor scaling and a straightforward BT.601 color conversion
  are used on the Host's downscale path (`ColorConvert.h`) -- CPU-cheap,
  intentionally not the highest possible quality; noted as a polish item if
  you want to swap in a GPU compute-shader pass later.
