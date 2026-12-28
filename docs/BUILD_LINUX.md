# Building the Linux client

## Option A -- use the prebuilt .deb

`linux-client/dist/freakdisplay-client_1.0.0_amd64.deb` was built and
tested in this session on **Ubuntu 24.04 (noble)**, which is what current
Lubuntu releases are based on. Install it with:

```
sudo apt install ./linux-client/dist/freakdisplay-client_1.0.0_amd64.deb
```

(using `apt install ./file.deb` rather than `dpkg -i` so apt resolves
`Depends:` automatically.)

**Version caveat**: this prebuilt binary links against this build
environment's SDL2/FFmpeg/PulseAudio shared libraries by exact SONAME. If
your Lubuntu is **not** a 24.04-based release, `apt` may refuse to install
it (unmet dependencies) because your repos ship different library
versions/sonames. This is a normal, expected limitation of a
non-statically-linked C++ binary moved between distro releases -- it is
not something a differently-written Depends line can fully solve. Use
Option B in that case; it takes under a minute.

## Option B -- build fresh on your machine (recommended)

This is the robust option for any Debian/Ubuntu/Lubuntu x86_64 release,
because it detects and depends on whatever your system actually has:

```bash
sudo apt-get update && sudo apt-get install -y \
  build-essential cmake pkg-config \
  libsdl2-dev libavcodec-dev libavutil-dev libavformat-dev libswscale-dev \
  libva-dev libpulse-dev dpkg-dev fakeroot

cd linux-client
./build.sh
sudo apt install ./dist/freakdisplay-client_1.0.0_amd64.deb
```

`build.sh` compiles with CMake, then inspects the resulting binary's actual
linked libraries (`ldd`) and maps each to the real package name/version
installed on *your* system (`dpkg -S`) before writing the `.deb`'s
`Depends:` field -- so the package it produces is always correct for the
machine that built it.

## Running without packaging it at all

```bash
cd linux-client
cmake -B build -S . -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"
./build/freakdisplay-client
```

Set `FREAKDISPLAY_DEBUG=1` in the environment for connection/frame
diagnostics on stderr (connection state, each video frame's size/keyframe
flag, decoded resolution/format) -- useful when troubleshooting a
network or GPU-driver issue on an unfamiliar machine.

## Hardware-accelerated decode (VAAPI)

Works automatically if your notebook's GPU driver exposes a VAAPI render
node (`/dev/dri/renderD*`) -- common on Intel iGPUs and modern AMD/Mesa
drivers. No action needed either way: the client falls back to software
decode transparently if VAAPI isn't available (this is the expected path
on an older AMD APU without a current Mesa stack), and the overlay (press
F1) shows which mode is active ("VAAPI (GPU)" vs "Software (CPU)").

For hardware decode, your user needs to be in the `render` group:
`sudo usermod -aG render $USER` then log out/in. The package's `postinst`
prints this reminder automatically when it detects you're not already in
that group.

## What's already validated (see also docs/PROTOCOL.md)

- Clean compile with zero errors against Ubuntu 24.04's stock
  SDL2 2.30 / FFmpeg 6.1 / PulseAudio 16.1 dev packages.
- `apt install ./…deb` installs cleanly and resolves all runtime
  dependencies automatically (confirmed in this session, including the
  `mesa-va-drivers` Recommends).
- A standalone decode self-test (`test_decode`, built via
  `cmake --build build --target test_decode`) feeds a real H.264 elementary
  stream through `VideoDecoder` and checks the output frames are the
  right size *and* contain real, non-blank pixel data -- not just "didn't
  crash".
- A full protocol round-trip (handshake, 10 real video frames, clean
  disconnect, automatic-reconnect entry) against an independent Python
  implementation of the Host side of the protocol (`test_assets/
  mock_host.py`), which is how a real crash (SDL2's software renderer
  backend choking on YUV textures) was caught and fixed before delivery --
  see the comment in `linux-client/src/Renderer.cpp`.
