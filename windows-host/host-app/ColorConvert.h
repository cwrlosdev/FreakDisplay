#pragma once
// ColorConvert.h
//
// BGRA8 (the driver's staging-texture format) -> NV12 (what H.264 encoder
// MFTs actually want -- see Encoder.h for why), with an integrated
// nearest-neighbor resize so the "resolução" setting in the Host UI (which
// controls the STREAMED resolution, independent of the virtual monitor's
// native resolution -- see Driver.cpp's comment on s_DefaultModes) is one
// pass instead of two. Nearest-neighbor is a deliberate simplicity/CPU-cost
// trade-off: it's visually soft on large downscales but costs a fraction of
// a bilinear/Lanczos pass, which matters because this runs on every frame at
// up to 60 FPS on the CPU. A quality-over-cost follow-up could swap this for
// a GPU compute-shader resize+convert (ID3D11) feeding the encoder's D3D
// surface directly, avoiding the CPU round-trip entirely -- noted as a
// polish item in docs/PROTOCOL.md.

#include <cstdint>
#include <algorithm>
#include <vector>

namespace FreakDisplay
{
    inline uint8_t ClampByte(int v) { return static_cast<uint8_t>((std::min)(255, (std::max)(0, v))); }

    // dstY: dstWidth*dstHeight bytes, stride == dstWidth
    // dstUV: interleaved U,V at half resolution, dstWidth*dstHeight/2 bytes, stride == dstWidth
    inline void ConvertAndScaleBGRAToNV12(
        const uint8_t* src, uint32_t srcStride, uint32_t srcWidth, uint32_t srcHeight,
        uint8_t* dstY, uint8_t* dstUV, uint32_t dstWidth, uint32_t dstHeight)
    {
        const uint32_t evenW = dstWidth & ~1u;
        const uint32_t evenH = dstHeight & ~1u;

        for (uint32_t y = 0; y < evenH; y += 2)
        {
            const uint32_t srcY0 = (y * srcHeight) / dstHeight;
            const uint32_t srcY1 = ((y + 1) * srcHeight) / dstHeight;

            for (uint32_t x = 0; x < evenW; x += 2)
            {
                const uint32_t srcX0 = (x * srcWidth) / dstWidth;
                const uint32_t srcX1 = ((x + 1) * srcWidth) / dstWidth;

                const uint8_t* p00 = src + static_cast<uint64_t>(srcY0) * srcStride + srcX0 * 4;
                const uint8_t* p10 = src + static_cast<uint64_t>(srcY0) * srcStride + srcX1 * 4;
                const uint8_t* p01 = src + static_cast<uint64_t>(srcY1) * srcStride + srcX0 * 4;
                const uint8_t* p11 = src + static_cast<uint64_t>(srcY1) * srcStride + srcX1 * 4;

                auto luma = [](const uint8_t* bgra) -> int {
                    // BT.601 full-range, memory order is B,G,R,A (BGRA8 / DXGI_FORMAT_B8G8R8A8_UNORM)
                    int b = bgra[0], g = bgra[1], r = bgra[2];
                    return (77 * r + 150 * g + 29 * b) >> 8; // ~0.299R+0.587G+0.114B
                };

                dstY[y * dstWidth + x]             = ClampByte(luma(p00));
                dstY[y * dstWidth + (x + 1)]        = ClampByte(luma(p10));
                dstY[(y + 1) * dstWidth + x]        = ClampByte(luma(p01));
                dstY[(y + 1) * dstWidth + (x + 1)]  = ClampByte(luma(p11));

                // One chroma sample per 2x2 block, averaged from the four
                // source corners actually used above (cheap, good enough
                // for a desktop-content stream).
                int rSum = p00[2] + p10[2] + p01[2] + p11[2];
                int gSum = p00[1] + p10[1] + p01[1] + p11[1];
                int bSum = p00[0] + p10[0] + p01[0] + p11[0];
                int r = rSum / 4, g = gSum / 4, b = bSum / 4;

                int u = ((-43 * r - 85 * g + 128 * b) >> 8) + 128;
                int v = ((128 * r - 107 * g - 21 * b) >> 8) + 128;

                uint8_t* uvRow = dstUV + (y / 2) * dstWidth;
                uvRow[x]     = ClampByte(u);
                uvRow[x + 1] = ClampByte(v);
            }
        }
    }
}
