// test_decode.cpp -- NOT shipped in the .deb. A development-time self-test
// that proves VideoDecoder actually decodes real H.264 Annex-B data end to
// end (as opposed to merely "doesn't crash on empty input"). Usage:
//   test_decode <path-to-raw.h264> <pos,size pairs from ffprobe...>
// See docs/BUILD_LINUX.md for how this was used to validate the pipeline.
#include "VideoDecoder.h"
#include <cstdio>
#include <vector>
#include <fstream>
#include <sstream>

using namespace FreakDisplay;

int main(int argc, char** argv)
{
    if (argc < 3) { fprintf(stderr, "usage: %s file.h264 pos:size [pos:size ...]\n", argv[0]); return 1; }

    std::ifstream file(argv[1], std::ios::binary);
    std::vector<uint8_t> data((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());

    VideoDecoder decoder;
    if (!decoder.Initialize()) { fprintf(stderr, "decoder init failed\n"); return 1; }

    int framesDecoded = 0;
    long long nonZeroPixelTotal = 0;

    for (int i = 2; i < argc; i++)
    {
        std::string arg = argv[i];
        auto colon = arg.find(':');
        size_t pos = std::stoul(arg.substr(0, colon));
        size_t size = std::stoul(arg.substr(colon + 1));
        if (pos + size > data.size()) { fprintf(stderr, "bad range\n"); return 1; }

        decoder.DecodeAnnexB(data.data() + pos, size, [&](AVFrame* f)
        {
            framesDecoded++;
            printf("frame %d: %dx%d format=%d\n", framesDecoded, f->width, f->height, f->format);
            if (f->data[0])
            {
                for (int y = 0; y < f->height; y += 8)
                    for (int x = 0; x < f->width; x += 8)
                        if (f->data[0][y * f->linesize[0] + x] != 0) nonZeroPixelTotal++;
            }
        });
    }

    printf("Decodificação: %s\n", decoder.IsHardwareAccelerated() ? "hardware (VAAPI)" : "software");
    printf("Frames decodificados: %d\n", framesDecoded);
    printf("Amostras de pixel não-zero: %lld\n", nonZeroPixelTotal);

    if (framesDecoded == 0) { fprintf(stderr, "FALHA: nenhum frame decodificado\n"); return 1; }
    if (nonZeroPixelTotal == 0) { fprintf(stderr, "FALHA: frames decodificados parecem todos pretos/vazios\n"); return 1; }

    printf("OK\n");
    return 0;
}
