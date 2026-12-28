// SharedFrameLayout.h
//
// This header is the contract between two SEPARATE Windows binaries:
//   - FreakDisplayIdd.dll   (the IddCx driver, runs inside Windows' UMDF host process)
//   - FreakDisplayHost.exe  (the user-facing app: encodes frames and streams them)
//
// Why two processes talk via shared memory instead of the driver doing the
// encoding/networking itself: IddCx drivers run inside a shared UMDF host
// process (WUDFHost.exe) alongside other drivers. Doing heavy, crash-prone
// work there (Media Foundation, Winsock, GUI) risks taking down unrelated
// drivers and fights Microsoft's own guidance to keep the swap-chain
// processing loop as short as possible (see SwapChainProcessor::RunCore in
// Microsoft's public IddSampleDriver, which we based Driver.cpp on). So the
// driver's ONLY job is: pull a frame from the swap-chain, copy it into one
// slot of this ring buffer, signal an event, release the frame. Everything
// else (encode, network, audio, GUI, reconnection) lives in Host.exe, a
// normal, crashable-and-restartable user-mode process.
//
// Both the driver project and the host-app project #include this exact file.

#pragma once

#include <cstdint>

namespace FreakDisplay
{
    // ---- Well-known OS object names (session-local; both processes run in
    // the same interactive session, so the "Local\" namespace is sufficient
    // and does not require admin-only "Global\" naming) ----
    constexpr wchar_t kSharedMemName[]      = L"Local\\FreakDisplay_FrameRing_v1";
    constexpr wchar_t kFrameReadyEventName[] = L"Local\\FreakDisplay_FrameReady_v1";
    // Signaled by Host.exe when it wants the driver to stop writing (e.g. on
    // clean shutdown of Host.exe) so the driver can idle instead of spinning.
    constexpr wchar_t kConsumerGoneEventName[] = L"Local\\FreakDisplay_ConsumerGone_v1";

    // Triple-buffered ring: the driver always writes to the slot after the
    // one it last completed; the consumer always reads the most recently
    // completed slot. This avoids needing a full producer/consumer lock at
    // the cost of occasionally reading a half-old frame under extreme load,
    // which is the correct trade-off for a real-time video path (never block
    // the display pipeline to wait on a slow consumer).
    constexpr uint32_t kRingSlotCount = 3;

    // Upper bound the ring buffer is sized for. The IddCx driver advertises
    // modes up to this; Host.exe allocates the mapping at this size once.
    constexpr uint32_t kMaxWidth  = 3840;
    constexpr uint32_t kMaxHeight = 2160;
    constexpr uint32_t kBytesPerPixel = 4; // BGRA8, matches D3D11_CREATE_DEVICE_BGRA_SUPPORT
    constexpr uint64_t kSlotCapacityBytes =
        static_cast<uint64_t>(kMaxWidth) * kMaxHeight * kBytesPerPixel;

    // Each slot is a header followed immediately by kSlotCapacityBytes of
    // raw BGRA8 pixel data (tightly packed, no padding beyond `stride`).
    #pragma pack(push, 1)
    struct SlotHeader
    {
        uint64_t frameNumber;   // 0 = slot never written; monotonically increasing
        uint32_t width;
        uint32_t height;
        uint32_t strideBytes;   // row pitch actually used (<= width * kBytesPerPixel)
        uint64_t qpcTimestamp;  // QueryPerformanceCounter() at capture time, for latency stats
        uint32_t writeInProgress; // 1 while the driver is mid-copy; consumer must skip such a slot
    };
    #pragma pack(pop)

    inline uint64_t SlotStride()
    {
        return sizeof(SlotHeader) + kSlotCapacityBytes;
    }

    inline uint64_t TotalMappingBytes()
    {
        return SlotStride() * kRingSlotCount;
    }
}
