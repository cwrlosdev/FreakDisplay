#pragma once
// SharedFrameReader.h
//
// Host.exe side (consumer) of the ring buffer described in
// shared/SharedFrameLayout.h. Host.exe creates the mapping/events (it is
// normally the first of the two processes to run), and the driver attaches
// to the same names once Windows loads it after SwDeviceCreate succeeds.

#include "../../shared/SharedFrameLayout.h"
#include <windows.h>
#include <vector>

namespace FreakDisplay
{
    struct ReadFrame
    {
        uint64_t frameNumber = 0;
        uint32_t width = 0;
        uint32_t height = 0;
        uint32_t strideBytes = 0;
        uint64_t qpcTimestamp = 0;
        const uint8_t* pixels = nullptr; // valid only until the next call to TryReadLatest
    };

    class SharedFrameReader
    {
    public:
        bool Open()
        {
            m_hMapping = CreateFileMappingW(
                INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE,
                static_cast<DWORD>(TotalMappingBytes() >> 32),
                static_cast<DWORD>(TotalMappingBytes() & 0xFFFFFFFFu),
                kSharedMemName);
            if (!m_hMapping) return false;

            m_pBase = static_cast<uint8_t*>(MapViewOfFile(
                m_hMapping, FILE_MAP_ALL_ACCESS, 0, 0,
                static_cast<SIZE_T>(TotalMappingBytes())));
            if (!m_pBase) return false;

            m_hFrameReady = CreateEventW(nullptr, FALSE, FALSE, kFrameReadyEventName);
            m_hConsumerGone = CreateEventW(nullptr, TRUE, FALSE, kConsumerGoneEventName);
            ResetEvent(m_hConsumerGone); // we ARE the consumer and we're here
            return m_hFrameReady != nullptr;
        }

        void Close()
        {
            // Tell the driver nobody is listening so it can skip readback work.
            if (m_hConsumerGone) SetEvent(m_hConsumerGone);
            if (m_pBase) UnmapViewOfFile(m_pBase);
            if (m_hMapping) CloseHandle(m_hMapping);
            if (m_hFrameReady) CloseHandle(m_hFrameReady);
            if (m_hConsumerGone) CloseHandle(m_hConsumerGone);
            m_pBase = nullptr; m_hMapping = m_hFrameReady = m_hConsumerGone = nullptr;
        }

        ~SharedFrameReader() { Close(); }

        // Blocks up to timeoutMs for a new frame, then returns the most
        // recently completed slot (which may not be the one that just
        // triggered the event, under heavy load -- that's fine, we always
        // want "latest", never a queue, for a real-time video path).
        bool TryReadLatest(DWORD timeoutMs, ReadFrame& out)
        {
            if (!m_pBase) return false;
            WaitForSingleObject(m_hFrameReady, timeoutMs);

            // Scan all slots, pick the highest frameNumber that isn't
            // mid-write. With only kRingSlotCount==3 slots this is cheap.
            uint64_t bestFrame = 0;
            uint32_t bestSlot = UINT32_MAX;
            for (uint32_t s = 0; s < kRingSlotCount; ++s)
            {
                auto* header = reinterpret_cast<SlotHeader*>(m_pBase + s * SlotStride());
                if (header->writeInProgress) continue;
                if (header->frameNumber > bestFrame)
                {
                    bestFrame = header->frameNumber;
                    bestSlot = s;
                }
            }
            if (bestSlot == UINT32_MAX || bestFrame == m_lastDeliveredFrame) return false;

            auto* header = reinterpret_cast<SlotHeader*>(m_pBase + bestSlot * SlotStride());
            out.frameNumber = header->frameNumber;
            out.width = header->width;
            out.height = header->height;
            out.strideBytes = header->strideBytes;
            out.qpcTimestamp = header->qpcTimestamp;
            out.pixels = m_pBase + bestSlot * SlotStride() + sizeof(SlotHeader);

            m_lastDeliveredFrame = bestFrame;
            return true;
        }

    private:
        HANDLE m_hMapping = nullptr;
        HANDLE m_hFrameReady = nullptr;
        HANDLE m_hConsumerGone = nullptr;
        uint8_t* m_pBase = nullptr;
        uint64_t m_lastDeliveredFrame = 0;
    };
}
