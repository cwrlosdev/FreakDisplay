#pragma once
// VideoDecoder.h
//
// Wraps libavcodec's H.264 decoder. Tries to attach a VAAPI hw device
// (the Intel/AMD integrated-GPU acceleration path on Linux) first; if that
// fails for any reason (no GPU driver with VAAPI support, no render node,
// etc.) it transparently continues with the normal software decoder --
// there is no error path visible to the caller for "no hardware available",
// only IsHardwareAccelerated() for the status display in the UI. This
// matters a lot for the notebook fraco use case: an old AMD APU without a
// working VAAPI stack still gets a fully functional (just more CPU-hungry)
// client instead of a hard failure.

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/hwcontext.h>
}

#include <cstdint>
#include <functional>

namespace FreakDisplay
{
    class VideoDecoder
    {
    public:
        // Called synchronously from DecodeAnnexB for each frame produced.
        // The AVFrame is owned by VideoDecoder and only valid for the
        // duration of the callback -- Renderer must finish uploading it to
        // a texture before returning.
        using FrameCallback = std::function<void(AVFrame* frame)>;

        bool Initialize();
        void Shutdown();

        // data/len: one complete Annex-B access unit, exactly as received
        // from NetworkClient's onVideoFrame callback.
        void DecodeAnnexB(const uint8_t* data, size_t len, FrameCallback onFrame);

        bool IsHardwareAccelerated() const { return m_hwDeviceCtx != nullptr; }

        ~VideoDecoder() { Shutdown(); }

    private:
        const AVCodec* m_codec = nullptr;
        AVCodecContext* m_codecCtx = nullptr;
        AVBufferRef* m_hwDeviceCtx = nullptr;
        AVFrame* m_hwFrame = nullptr;
        AVFrame* m_swFrame = nullptr; // target of av_hwframe_transfer_data when hw-accelerated
        AVPacket* m_packet = nullptr;
    };
}
