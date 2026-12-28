#pragma once
// Renderer.h
//
// Takes decoded AVFrames straight to the screen via SDL2's native YUV
// texture support -- SDL_PIXELFORMAT_IYUV for planar 4:2:0 (software
// decode's usual output) and SDL_PIXELFORMAT_NV12 for the semi-planar
// layout av_hwframe_transfer_data produces from VAAPI. Going through
// SDL's YUV texture path means the GPU (via SDL's renderer backend) does
// the YUV->RGB conversion during scan-out, so there's no extra sws_scale
// CPU pass anywhere in the pipeline -- important on the stated weak
// notebook target.

extern "C" {
#include <libavutil/frame.h>
#include <libswscale/swscale.h>
}
#include <SDL.h>
#include <vector>
#include <cstdint>

namespace FreakDisplay
{
    class Renderer
    {
    public:
        bool Initialize(SDL_Window* window);
        void UploadFrame(AVFrame* frame); // IYUV (YUV420P) or NV12
        void Present(); // draws the last uploaded frame, letterboxed to the window
        void Shutdown();

        SDL_Renderer* Raw() { return m_renderer; }

        ~Renderer() { Shutdown(); }

    private:
        bool EnsureTexture(int width, int height, Uint32 sdlFormat);
        void UploadFrameSoftwarePath(AVFrame* frame); // RGB24 via swscale -- see .cpp for why

        SDL_Renderer* m_renderer = nullptr;
        SDL_Texture* m_texture = nullptr;
        int m_texWidth = 0, m_texHeight = 0;
        Uint32 m_texFormat = 0;
        bool m_haveFrame = false;

        // True when SDL_RENDERER_ACCELERATED was unavailable (e.g. no GPU
        // driver, or a headless/virtual display). SDL2's software renderer
        // backend does not reliably support native YUV (IYUV/NV12) texture
        // blits -- discovered via this project's own end-to-end test
        // harness, which crashed inside libSDL2 on that path. When this is
        // true we convert every frame to packed RGB24 via libswscale before
        // upload instead, which the software backend handles correctly.
        bool m_softwareFallback = false;
        SwsContext* m_swsCtx = nullptr;
        int m_swsSrcFormat = -1;
        std::vector<uint8_t> m_rgbBuffer;
    };
}
