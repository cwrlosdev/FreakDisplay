#include "Renderer.h"

using namespace FreakDisplay;

bool Renderer::Initialize(SDL_Window* window)
{
    m_renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!m_renderer)
    {
        // Some minimal/virtual-display environments lack an accelerated
        // renderer; fall back to software rendering rather than failing
        // outright (still fully functional, just more CPU-hungry) -- but
        // see UploadFrameSoftwarePath for why this path needs an extra
        // conversion step.
        m_renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE);
        m_softwareFallback = true;
    }
    return m_renderer != nullptr;
}

bool Renderer::EnsureTexture(int width, int height, Uint32 sdlFormat)
{
    if (m_texture && m_texWidth == width && m_texHeight == height && m_texFormat == sdlFormat)
        return true;

    if (m_texture) { SDL_DestroyTexture(m_texture); m_texture = nullptr; }

    m_texture = SDL_CreateTexture(m_renderer, sdlFormat, SDL_TEXTUREACCESS_STREAMING, width, height);
    if (!m_texture) return false;

    m_texWidth = width; m_texHeight = height; m_texFormat = sdlFormat;
    return true;
}

void Renderer::UploadFrameSoftwarePath(AVFrame* frame)
{
    if (!EnsureTexture(frame->width, frame->height, SDL_PIXELFORMAT_RGB24)) return;

    if (!m_swsCtx || m_swsSrcFormat != frame->format)
    {
        if (m_swsCtx) sws_freeContext(m_swsCtx);
        m_swsCtx = sws_getContext(
            frame->width, frame->height, static_cast<AVPixelFormat>(frame->format),
            frame->width, frame->height, AV_PIX_FMT_RGB24,
            SWS_BILINEAR, nullptr, nullptr, nullptr);
        m_swsSrcFormat = frame->format;
    }
    if (!m_swsCtx) return;

    const int dstStride = frame->width * 3;
    m_rgbBuffer.resize(static_cast<size_t>(dstStride) * frame->height);
    uint8_t* dstPlanes[1] = { m_rgbBuffer.data() };
    int dstStrides[1] = { dstStride };

    sws_scale(m_swsCtx, frame->data, frame->linesize, 0, frame->height, dstPlanes, dstStrides);
    SDL_UpdateTexture(m_texture, nullptr, m_rgbBuffer.data(), dstStride);
    m_haveFrame = true;
}

void Renderer::UploadFrame(AVFrame* frame)
{
    if (m_softwareFallback)
    {
        UploadFrameSoftwarePath(frame);
        return;
    }

    if (frame->format == AV_PIX_FMT_YUV420P)
    {
        if (!EnsureTexture(frame->width, frame->height, SDL_PIXELFORMAT_IYUV)) return;
        SDL_UpdateYUVTexture(m_texture, nullptr,
            frame->data[0], frame->linesize[0],
            frame->data[1], frame->linesize[1],
            frame->data[2], frame->linesize[2]);
        m_haveFrame = true;
    }
    else if (frame->format == AV_PIX_FMT_NV12)
    {
        if (!EnsureTexture(frame->width, frame->height, SDL_PIXELFORMAT_NV12)) return;
        SDL_UpdateNVTexture(m_texture, nullptr,
            frame->data[0], frame->linesize[0],
            frame->data[1], frame->linesize[1]);
        m_haveFrame = true;
    }
    // Any other format is unexpected for H.264 output on this pipeline and
    // is silently skipped rather than risking a misinterpreted upload.
}

void Renderer::Present()
{
    SDL_SetRenderDrawColor(m_renderer, 0, 0, 0, 255);
    SDL_RenderClear(m_renderer);

    if (m_haveFrame && m_texture)
    {
        int winW = 0, winH = 0;
        SDL_GetRendererOutputSize(m_renderer, &winW, &winH);

        float srcAspect = (float)m_texWidth / (float)m_texHeight;
        float dstAspect = (float)winW / (float)winH;

        SDL_Rect dst;
        if (srcAspect > dstAspect)
        {
            dst.w = winW;
            dst.h = (int)(winW / srcAspect);
        }
        else
        {
            dst.h = winH;
            dst.w = (int)(winH * srcAspect);
        }
        dst.x = (winW - dst.w) / 2;
        dst.y = (winH - dst.h) / 2;

        SDL_RenderCopy(m_renderer, m_texture, nullptr, &dst);
    }

    // Caller (main.cpp) renders the ImGui overlay on top, then calls
    // SDL_RenderPresent / SDL_GL_SwapWindow once for the whole frame.
}

void Renderer::Shutdown()
{
    if (m_swsCtx) { sws_freeContext(m_swsCtx); m_swsCtx = nullptr; }
    if (m_texture) { SDL_DestroyTexture(m_texture); m_texture = nullptr; }
    if (m_renderer) { SDL_DestroyRenderer(m_renderer); m_renderer = nullptr; }
}
