#pragma once
// SharedFrameWriter.h
//
// Driver-side (producer) half of the shared-memory frame ring described in
// shared/SharedFrameLayout.h. Lives entirely inside the swap-chain
// processing thread (SwapChainProcessor::RunCore) -- see the design note at
// the top of SharedFrameLayout.h for why the driver hands frames off here
// instead of encoding/networking them itself.

#include "../../shared/SharedFrameLayout.h"
#include <windows.h>

namespace FreakDisplay
{
    class SharedFrameWriter
    {
    public:
        SharedFrameWriter()
        {
            m_hMapping = CreateFileMappingW(
                INVALID_HANDLE_VALUE,
                nullptr,
                PAGE_READWRITE,
                static_cast<DWORD>(TotalMappingBytes() >> 32),
                static_cast<DWORD>(TotalMappingBytes() & 0xFFFFFFFFu),
                kSharedMemName);
            // CreateFileMappingW is idempotent-by-name: if Host.exe already
            // created this mapping (normal order of operations -- Host.exe
            // starts first and creates the mapping before ever calling
            // SwDeviceCreate), GetLastError() == ERROR_ALREADY_EXISTS here
            // and we get a handle to the SAME mapping, which is exactly what
            // we want. If the driver happens to start first for some reason,
            // we create it, and Host.exe's own CreateFileMappingW call will
            // likewise attach to ours.
            if (m_hMapping)
            {
                m_pBase = static_cast<uint8_t*>(MapViewOfFile(
                    m_hMapping, FILE_MAP_ALL_ACCESS, 0, 0,
                    static_cast<SIZE_T>(TotalMappingBytes())));
            }

            m_hFrameReady = CreateEventW(nullptr, FALSE /*auto-reset*/, FALSE, kFrameReadyEventName);
            m_hConsumerGone = CreateEventW(nullptr, TRUE /*manual-reset*/, FALSE, kConsumerGoneEventName);
        }

        ~SharedFrameWriter()
        {
            if (m_pBase) UnmapViewOfFile(m_pBase);
            if (m_hMapping) CloseHandle(m_hMapping);
            if (m_hFrameReady) CloseHandle(m_hFrameReady);
            if (m_hConsumerGone) CloseHandle(m_hConsumerGone);
        }

        bool IsValid() const { return m_pBase != nullptr && m_hFrameReady != nullptr; }

        // Returns false if Host.exe has signalled it's going away (so the
        // driver can skip the memcpy work entirely while no one is reading).
        bool HasConsumer() const
        {
            return m_hConsumerGone == nullptr ||
                   WaitForSingleObject(m_hConsumerGone, 0) != WAIT_OBJECT_0;
        }

        // srcStride/srcHeight describe the CPU-mapped staging texture row
        // pitch and row count; width/height are the logical frame size
        // (<= kMaxWidth/kMaxHeight, enforced by the caller via the mode list).
        void WriteFrame(uint32_t width, uint32_t height, uint32_t srcStrideBytes, const uint8_t* srcData)
        {
            if (!IsValid()) return;
            if (width > kMaxWidth || height > kMaxHeight) return; // should never happen; modes are capped

            const uint32_t slot = static_cast<uint32_t>(m_nextSlot % kRingSlotCount);
            m_nextSlot++;

            uint8_t* slotBase = m_pBase + slot * SlotStride();
            auto* header = reinterpret_cast<SlotHeader*>(slotBase);

            header->writeInProgress = 1;
            MemoryBarrier();

            uint8_t* pixels = slotBase + sizeof(SlotHeader);
            const uint32_t dstStride = width * kBytesPerPixel;
            const uint32_t copyStride = (dstStride < srcStrideBytes) ? dstStride : srcStrideBytes;
            for (uint32_t row = 0; row < height; ++row)
            {
                memcpy(pixels + static_cast<uint64_t>(row) * dstStride,
                       srcData + static_cast<uint64_t>(row) * srcStrideBytes,
                       copyStride);
            }

            LARGE_INTEGER qpc;
            QueryPerformanceCounter(&qpc);

            header->width = width;
            header->height = height;
            header->strideBytes = dstStride;
            header->qpcTimestamp = static_cast<uint64_t>(qpc.QuadPart);
            MemoryBarrier();
            header->frameNumber = ++m_frameCounter;
            MemoryBarrier();
            header->writeInProgress = 0;

            if (m_hFrameReady) SetEvent(m_hFrameReady);
        }

    private:
        HANDLE m_hMapping = nullptr;
        HANDLE m_hFrameReady = nullptr;
        HANDLE m_hConsumerGone = nullptr;
        uint8_t* m_pBase = nullptr;
        uint64_t m_nextSlot = 0;
        uint64_t m_frameCounter = 0;
    };
}
