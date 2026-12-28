// Protocol.h
//
// FreakDisplay wire protocol. Shared verbatim (byte-for-byte struct layout)
// between windows-host/host-app and linux-client. Keep this file identical
// on both sides -- it is the only thing that has to agree between a Windows
// compiler and a Linux/GCC compiler.
//
// Design choices, and why:
//
//  * Single TCP connection, not UDP. A custom UDP reliability/ordering/FEC
//    layer is where most "home-grown streaming protocol" projects get stuck
//    for weeks and end up unstable. On a LAN (the stated use case: a second
//    monitor a few meters away over Ethernet or Wi-Fi), TCP_NODELAY removes
//    Nagle's algorithm delay and gives perfectly adequate latency (typically
//    low single-digit milliseconds of added latency vs. raw UDP on a LAN),
//    while TCP's built-in ordering/retransmission means the decoder never
//    has to deal with corrupt/missing H.264 NAL units. This trades a little
//    theoretical best-case latency for a LOT of real-world stability, which
//    matches the brief: "Priorize funcionamento real, estabilidade [...]
//    não apenas um protótipo".
//  * One control connection carries everything: video, audio, and control
//    messages are multiplexed as typed, length-prefixed frames on the same
//    socket. Simpler than managing multiple sockets / ports, and avoids
//    head-of-line blocking between audio and video because messages are
//    small and interleaved by the sender as soon as each is ready.
//  * All multi-byte integers are little-endian (both x86_64 Windows and
//    x86_64 Linux are little-endian, so this is a no-op memcpy on both ends
//    -- no htons/ntohs needed, keeping the hot path cheap).

#pragma once

#include <cstdint>
#include <cstring>

namespace FreakDisplay::Protocol
{
    constexpr uint32_t kMagic = 0x46524B44; // "FRKD"
    constexpr uint16_t kProtocolVersion = 1;
    constexpr uint16_t kDefaultPort = 7624;
    // UDP broadcast port used only for LAN auto-discovery (see DiscoveryPacket).
    constexpr uint16_t kDiscoveryPort = 7625;

    enum class MessageType : uint8_t
    {
        Hello           = 1, // client -> host, after TCP connect
        HelloAck        = 2, // host -> client, accept/reject + stream params
        VideoFrame      = 3, // host -> client, one encoded access unit (may span multiple NALs)
        AudioFrame      = 4, // host -> client, one PCM chunk
        SetResolution   = 5, // client -> host, request encode resolution/fps change
        Heartbeat       = 6, // either direction, keep-alive + RTT measurement
        Goodbye         = 7, // either direction, clean disconnect notice
    };

    #pragma pack(push, 1)

    // Every message on the wire is: FrameHeader, then `length` bytes of
    // payload whose shape depends on `type` (structs below).
    struct FrameHeader
    {
        uint32_t magic;     // kMagic, lets the receiver resync after a bad parse
        uint8_t  type;      // MessageType
        uint32_t length;    // bytes following this header
    };
    static_assert(sizeof(FrameHeader) == 9, "FrameHeader must not be padded");

    struct HelloPayload
    {
        uint16_t protocolVersion;
        char     clientName[64]; // e.g. "lubuntu-notebook", null-terminated, informational only
    };

    enum class VideoCodec : uint8_t { H264 = 1 };

    struct HelloAckPayload
    {
        uint8_t    accepted;        // 0 = rejected (e.g. already has a client), 1 = accepted
        VideoCodec codec;
        uint32_t   width;
        uint32_t   height;
        uint32_t   fps;
        uint8_t    audioEnabled;
        uint32_t   audioSampleRate; // e.g. 48000, meaningful only if audioEnabled
        uint8_t    audioChannels;   // e.g. 2
    };

    struct VideoFramePayload
    {
        uint64_t frameNumber;
        uint64_t captureQpcTimestamp; // for end-to-end latency measurement/logging
        uint8_t  keyFrame;            // 1 if this access unit starts with an IDR
        // Followed immediately by `length - sizeof(VideoFramePayload)` bytes
        // of raw Annex-B H.264 bitstream (start codes included) for one
        // access unit. FFmpeg's AVCodecParserContext on the client consumes
        // this directly with no extra framing needed.
    };

    struct AudioFramePayload
    {
        uint64_t captureQpcTimestamp;
        uint32_t sampleRate;
        uint8_t  channels;
        uint8_t  bitsPerSample; // always 16 in this version (see AudioCapture.cpp)
        // Followed by `length - sizeof(AudioFramePayload)` bytes of
        // interleaved little-endian PCM samples.
    };

    struct SetResolutionPayload
    {
        uint32_t width;  // 0 = "native" (don't scale the captured frame)
        uint32_t height; // 0 = "native"
        uint32_t fps;    // target cap, e.g. 30 or 60
    };

    struct HeartbeatPayload
    {
        uint64_t senderQpcTimestamp;
        uint8_t  isReply; // 0 = ping, 1 = pong (echo of the ping's timestamp)
    };

    #pragma pack(pop)

    // --- LAN auto-discovery (UDP broadcast) ---
    // Client broadcasts a DiscoveryRequest to kDiscoveryPort on the subnet
    // broadcast address; any Host currently accepting connections replies
    // directly (unicast) with a DiscoveryResponse containing its TCP port
    // and a friendly name. This is what satisfies "conexão automática" --
    // manual IP entry (SetResolution-style direct connect) remains available
    // as a fallback for networks that block broadcast (e.g. some Wi-Fi APs
    // with client isolation), per the brief's "automática ou por IP".
    constexpr uint32_t kDiscoveryMagic = 0x46524B51; // "FRKQ"

    #pragma pack(push, 1)
    struct DiscoveryRequest
    {
        uint32_t magic; // kDiscoveryMagic
    };
    struct DiscoveryResponse
    {
        uint32_t magic; // kDiscoveryMagic
        uint16_t tcpPort;
        char     hostName[64]; // null-terminated
    };
    #pragma pack(pop)
}
