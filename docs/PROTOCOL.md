# Architecture & protocol reference

## End-to-end pipeline

```
Windows                                              Linux (notebook)
--------                                             -----------------
Desktop compositor
   v
IddCx virtual monitor (FreakDisplayIdd.dll)
   | (swap-chain frames, DXGI surface)
   v
SharedFrameWriter --[shared memory ring, 3 slots]--> SharedFrameReader
                                                         (both live inside FreakDisplayHost.exe,
                                                          driver process vs. app process)
FreakDisplayHost.exe:
   ReadFrame (BGRA8)
   -> ColorConvert.h: scale + BGRA->NV12
   -> Encoder.h: Media Foundation H.264 (hw MFT preferred, sw MFT fallback)
   -> NetworkServer.h: TCP, framed per shared/Protocol.h        --TCP-->   NetworkClient.h
                                                                              -> VideoDecoder.h (FFmpeg,
                                                                                 VAAPI preferred, sw fallback)
                                                                              -> Renderer.h (SDL2 YUV texture,
                                                                                 or RGB24 via swscale if the
                                                                                 renderer isn't accelerated)
   AudioCapture.h: WASAPI loopback (optional)                   --TCP-->   AudioPlayback.h (PulseAudio simple)
```

LAN discovery: the client's `Discovery.h` broadcasts a UDP packet on port
7625; `NetworkServer`'s discovery responder answers with the Host's TCP
port and name. Manual IP entry in the client UI bypasses this.

## Why resolution/FPS settings are independent on each side

The virtual monitor's own resolution (what Windows' Display Settings shows,
and what games/apps render at) is controlled entirely by Windows itself,
through the mode list `Driver.cpp` advertises (`s_DefaultModes`). The
Host app's "resolução de envio" setting and the client's "preferred
resolution" setting both control a *separate* thing: how much the captured
frame is downscaled before encoding. This split exists specifically for the
notebook-fraco scenario this project was built for: the Windows PC can run
its desktop at a crisp 1080p or higher, while the stream sent to a weak
notebook is scaled down to 720p or lower to keep decode and network cost
low, with no compromise on the desktop side.

If both the client's `preferredWidth/Height/Fps` (sent via `SetResolution`
right after the handshake) and the Host's own UI setting are non-zero, the
client's request wins (it overwrites the Host's preset) -- the idea being
that the machine actually doing the decoding/rendering knows its own limits
best. Leave the client's preference at 0/0/0 (the default) to just accept
whatever the Host offers.

## Known simplifications / good next steps

These are deliberate scope cuts for a first working version, not
unknown bugs -- each is called out in a code comment at its exact
location too:

- **Video over TCP, not UDP+FEC.** Simpler and more stable on a LAN; a
  custom UDP reliability layer would be the single highest-risk piece of
  a hand-rolled streaming protocol and isn't needed for the stated
  "notebook a few meters away over Ethernet/Wi-Fi" use case.
- **Nearest-neighbor scaling + a straightforward BT.601 conversion**
  (`ColorConvert.h`) instead of a GPU compute shader -- cheap and correct,
  not the highest achievable quality on heavy downscales.
- **No custom EDID** for the virtual monitor -- it shows up as a generic
  non-PnP monitor rather than branded "FreakDisplay" in Windows' monitor
  list. Cosmetic only.
- **Single client at a time.** See `NetworkServer.h`'s header comment.
- **No WPP/ETW tracing in the driver** -- plain `OutputDebugString`
  instead, viewable with Sysinternals DebugView. See `Trace.h`.
- Dynamic resolution changes mid-session (`SetResolution` after the
  handshake) re-initialize the encoder, which briefly interrupts the
  stream for a frame or two -- acceptable for a user-initiated settings
  change, not something that should happen continuously.

## Validating a full Host <-> Client session without two physical machines

`test_assets/mock_host.py` is a small, dependency-free Python
re-implementation of the Host side of the protocol (handshake, discovery
response, sending the bundled `sample.h264` clip as a sequence of
`VideoFrame` messages). It's how the client's protocol handling, decode
path, and rendering were validated end to end in this project without a
real Windows machine. It is **not** a stand-in for the real Host (no actual
screen capture/encoding), just a protocol-compatibility and regression
testing tool. Run it with the real client to sanity-check any future
changes to `shared/Protocol.h` or `linux-client/src/NetworkClient.cpp`:

```
cd linux-client && ./build.sh      # or: cmake --build build
cd ../test_assets && python3 mock_host.py &
cd ../linux-client && FREAKDISPLAY_DEBUG=1 ./build/freakdisplay-client
```
