#include "VideoDecoder.h"
#include <cstdio>

using namespace FreakDisplay;

namespace
{
    AVPixelFormat g_hwPixFmt = AV_PIX_FMT_NONE;

    AVPixelFormat GetFormatCallback(AVCodecContext*, const AVPixelFormat* pixFmts)
    {
        for (const AVPixelFormat* p = pixFmts; *p != AV_PIX_FMT_NONE; p++)
        {
            if (*p == g_hwPixFmt) return *p;
        }
        return pixFmts[0]; // fall back to whatever the decoder offered first
    }
}

bool VideoDecoder::Initialize()
{
    m_codec = avcodec_find_decoder(AV_CODEC_ID_H264);
    if (!m_codec) return false;

    m_codecCtx = avcodec_alloc_context3(m_codec);
    if (!m_codecCtx) return false;

    m_codecCtx->thread_count = 2;
    m_codecCtx->thread_type = FF_THREAD_SLICE;

    // Try VAAPI first. av_hwdevice_ctx_create with a null device string
    // lets FFmpeg pick the first usable DRM render node itself.
    if (av_hwdevice_ctx_create(&m_hwDeviceCtx, AV_HWDEVICE_TYPE_VAAPI, nullptr, nullptr, 0) == 0)
    {
        m_codecCtx->hw_device_ctx = av_buffer_ref(m_hwDeviceCtx);

        // Find the hw pixel format this decoder+hwdevice combination
        // actually exposes (for H.264/VAAPI this is AV_PIX_FMT_VAAPI).
        for (int i = 0;; i++)
        {
            const AVCodecHWConfig* cfg = avcodec_get_hw_config(m_codec, i);
            if (!cfg) break;
            if (cfg->device_type == AV_HWDEVICE_TYPE_VAAPI && (cfg->methods & AV_CODEC_HW_CONFIG_METHOD_HW_DEVICE_CTX))
            {
                g_hwPixFmt = cfg->pix_fmt;
                break;
            }
        }
        m_codecCtx->get_format = GetFormatCallback;
    }
    // else: m_hwDeviceCtx stays null, hw_device_ctx stays unset, decoder
    // silently runs in pure software mode -- this is the expected, fully
    // supported path on hardware without a working VAAPI stack.

    if (avcodec_open2(m_codecCtx, m_codec, nullptr) < 0)
    {
        Shutdown();
        return false;
    }

    m_packet = av_packet_alloc();
    m_hwFrame = av_frame_alloc();
    m_swFrame = av_frame_alloc();
    return true;
}

void VideoDecoder::DecodeAnnexB(const uint8_t* data, size_t len, FrameCallback onFrame)
{
    if (!m_codecCtx) return;

    m_packet->data = const_cast<uint8_t*>(data);
    m_packet->size = static_cast<int>(len);

    int sendResult = avcodec_send_packet(m_codecCtx, m_packet);
    if (sendResult < 0 && sendResult != AVERROR(EAGAIN)) return;

    for (;;)
    {
        int recvResult = avcodec_receive_frame(m_codecCtx, m_hwFrame);
        if (recvResult == AVERROR(EAGAIN) || recvResult == AVERROR_EOF) break;
        if (recvResult < 0) break;

        if (m_hwFrame->format == g_hwPixFmt && m_hwDeviceCtx)
        {
            // VAAPI frames live in GPU memory (as an opaque VA surface) --
            // transfer to system memory (NV12) before handing to the
            // renderer, which only understands normal pixel buffers.
            if (av_hwframe_transfer_data(m_swFrame, m_hwFrame, 0) == 0)
            {
                if (onFrame) onFrame(m_swFrame);
                av_frame_unref(m_swFrame);
            }
        }
        else
        {
            if (onFrame) onFrame(m_hwFrame);
        }
        av_frame_unref(m_hwFrame);
    }
}

void VideoDecoder::Shutdown()
{
    if (m_packet) { av_packet_free(&m_packet); m_packet = nullptr; }
    if (m_hwFrame) { av_frame_free(&m_hwFrame); m_hwFrame = nullptr; }
    if (m_swFrame) { av_frame_free(&m_swFrame); m_swFrame = nullptr; }
    if (m_codecCtx) { avcodec_free_context(&m_codecCtx); m_codecCtx = nullptr; }
    if (m_hwDeviceCtx) { av_buffer_unref(&m_hwDeviceCtx); m_hwDeviceCtx = nullptr; }
}
