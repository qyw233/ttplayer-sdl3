#include "platform/WindowsPremultiply.h"
#include <vector>
#include <cstdio>

int main() {
    int failures = 0;
    for (int width : {1, 2, 3, 4, 5, 17, 257}) {
        const int height = 256, sourcePitch = width * 4 + 13, destinationPitch = width * 4 + 29;
        std::vector<Uint8> source(sourcePitch * height + 17, 0x5c);
        std::vector<Uint8> reference(destinationPitch * height + 19, 0xa7), actual = reference;
        for (int y = 0; y < height; ++y) for (int x = 0; x < width; ++x) {
            Uint8* p = source.data() + 1 + y * sourcePitch + x * 4;
            p[0] = Uint8(x); p[1] = Uint8(255 - x); p[2] = Uint8(x * 73); p[3] = Uint8(y);
        }
        const auto original = source;
        bool ok = SDL_PremultiplyAlpha(width, height, SDL_PIXELFORMAT_ARGB8888, source.data() + 1,
            sourcePitch, SDL_PIXELFORMAT_ARGB8888, reference.data() + 3, destinationPitch, false);
        ok &= tts::premultiplyWindowsPixels(width, height, source.data() + 1, sourcePitch,
                                            actual.data() + 3, destinationPitch);
        if (!ok || reference != actual || source != original) {
            ++failures;
            std::printf("FAIL conversion width=%d (pixels, padding or source changed)\n", width);
        }
    }
    const int width = 1024, height = 768, pitch = width * 4;
    std::vector<Uint8> source(pitch * height), dst(source.size());
    for (size_t i = 0; i < source.size(); ++i) source[i] = Uint8(i * 37 + i / 7);
    for (int round = 0; round < 2; ++round) for (int slot = 0; slot < 2; ++slot) {
        const bool optimized = (round ^ slot) != 0;
        const Uint64 start = SDL_GetPerformanceCounter();
        for (int i = 0; i < 160; ++i) {
            if (optimized) tts::premultiplyWindowsPixels(width, height, source.data(), pitch, dst.data(), pitch);
            else SDL_PremultiplyAlpha(width, height, SDL_PIXELFORMAT_ARGB8888, source.data(), pitch,
                    SDL_PIXELFORMAT_ARGB8888, dst.data(), pitch, false);
        }
        const double ms = double(SDL_GetPerformanceCounter() - start) * 1000 / SDL_GetPerformanceFrequency() / 160;
        std::printf("premultiply 1024x768 round=%d optimized=%d ms_per_frame=%.6f checksum=%u\n",
                    round, optimized, ms, unsigned(dst[123]));
    }
    std::printf("premultiply SSE2=%d failures=%d\n", SDL_HasSSE2(), failures);
    return failures ? 1 : 0;
}
