#pragma once
// Encoder.h
//
// Wraps a Media Foundation H.264 encoder MFT. We deliberately go through
// Media Foundation's generic transform category (MFT_CATEGORY_VIDEO_ENCODER)
// rather than a vendor SDK (NVENC/Quick Sync Video/AMF) directly: Windows
// itself enumerates whichever hardware encoder the installed GPU driver
// exposes as an MFT, so this one code path gets hardware acceleration on
// NVIDIA, Intel and AMD alike with no vendor-specific linking, and the
// built-in "Microsoft H.264 Video Encoder MFT" is always available as a
// software fallback if no hardware transform is found (e.g. remote desktop,
// some older GPUs, or GPU driver without MFT support). This matches the
// brief: "codificação por hardware quando disponível", without hard-coding
// to one vendor.

#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mftransform.h>
#include <wrl/client.h>
#include <vector>
#include <cstdint>

namespace FreakDisplay
{
    class H264Encoder
    {
    public:
        // bitrateBps <= 0 picks a reasonable default scaled from resolution.
        bool Initialize(uint32_t width, uint32_t height, uint32_t fps, int32_t bitrateBps = 0);
        void Shutdown();

        // Pushes one already-converted NV12 frame at exactly the resolution
        // passed to Initialize() (see ColorConvert.h -- nearly every H.264
        // encoder MFT, hardware or software, only reliably advertises NV12
        // as a supported input subtype, so the BGRA->NV12 conversion/scale
        // happens once, upstream of the encoder, rather than here).
        // On success, fills outAnnexB with zero or more complete encoded
        // access units that became available (an encoder may buffer
        // internally, so a given call can yield no output, exactly one, or
        // rarely more than one).
        bool EncodeFrame(const uint8_t* yPlane, uint32_t yStride,
                          const uint8_t* uvPlane, uint32_t uvStride,
                          uint64_t qpcTimestamp,
                          std::vector<uint8_t>& outAnnexB, bool& outIsKeyFrame);

        // Request a synchronous keyframe on the next EncodeFrame call (e.g.
        // right after a client (re)connects, so it has something to decode
        // immediately instead of waiting for the next GOP boundary).
        void RequestKeyFrame() { m_forceKeyFrameNext = true; }

        bool IsHardwareAccelerated() const { return m_isHardware; }

        ~H264Encoder() { Shutdown(); }

    private:
        bool TryCreateTransform(bool hardwareOnly);
        bool ConfigureTypes(uint32_t width, uint32_t height, uint32_t fps, int32_t bitrateBps);

        Microsoft::WRL::ComPtr<IMFTransform> m_transform;
        DWORD m_inputStreamId = 0;
        DWORD m_outputStreamId = 0;
        bool m_outputProvidesSamples = false;
        bool m_isHardware = false;
        bool m_mfStarted = false;
        bool m_forceKeyFrameNext = false;

        uint32_t m_width = 0, m_height = 0, m_fps = 60;
        LONGLONG m_frameDuration100ns = 0;
        LONGLONG m_nextTimestamp100ns = 0;
    };
}
