#include "platform/WindowsVisualBatch.h"
#include <cstdio>
#include <cmath>
#include <cstring>

namespace {
using namespace tts;
Color gradient(float t) {
    return Color(Uint8(std::lround(17 + 220 * t)), Uint8(std::lround(231 - 170 * t)), 93, 255);
}
void rect(SDL_Renderer* renderer, int x, int y, int w, Color color) {
    SDL_SetRenderDrawColor(renderer, color.r, color.g, color.b, color.a);
    SDL_FRect dst{float(x), float(y), float(w), 1};
    SDL_RenderFillRect(renderer, &dst);
}
void frame(SDL_Renderer* renderer, bool batch, int index, bool scope) {
    SDL_SetRenderDrawColor(renderer, 31, 67, 101, 137);
    SDL_RenderClear(renderer);
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    const Rect area{7, 9, index % 7 == 0 ? 13 : 247, index % 5 == 0 ? 1 : 89};
    const int gap = index % 2 ? 2 : 1;
    const int bands = std::clamp((area.w + gap) / (index % 2 ? 6 : 4), 8, 48);
    const int width = std::max(2, (area.w - (bands - 1) * gap) / bands);
    std::vector<float> values(bands), peaks(bands);
    for (int i = 0; i < bands; ++i) {
        values[i] = index % 11 == 0 ? 0 : float((i * 37 + index * 13) % 101) / 100;
        peaks[i] = float((i * 23 + index * 19) % 101) / 100;
    }
    // Include peaks inside bars and partial alpha, not just opaque top peaks.
    const Color peak(213, 139, 37, index % 2 ? 103 : 255);
    if (!scope && batch) drawWindowsSpectrum(renderer, area, bands, width, gap, values, peaks, peak, gradient);
    if (!scope && !batch) {
        for (int i = 0; i < bands; ++i) {
            const int x = area.x + i * (width + gap);
            const int bw = std::min(width, area.x + area.w - x);
            if (bw <= 0) break;
            const int height = int(std::clamp(values[i], 0.0f, 1.0f) * float(area.h));
            for (int y = 0; y < height; ++y)
                rect(renderer, x, area.y + area.h - 1 - y, bw,
                     gradient(area.h > 1 ? float(y) / float(area.h - 1) : 0));
            if (peaks[i] > 0.005f)
                rect(renderer, x, area.y + std::clamp(area.h - int(peaks[i] * float(area.h)), 0, area.h - 1), bw, peak);
        }
    }
    if (scope) {
        for (int layer = 0; layer < 8; ++layer) {
            std::vector<float> wave(256);
            for (int i = 0; i < 256; ++i) wave[i] = std::sin(float(i + index * 3) * 0.13f + float(layer) * 0.02f);
            const Color color(23, 219, 145, Uint8((layer + 1) * 200 / 8));
            if (batch) drawWindowsScopeLayer(renderer, area, wave, color);
            else for (int i = 0; i < std::min<int>(wave.size(), area.w); ++i)
                rect(renderer, area.x + i,
                     std::clamp(area.y + area.h / 2 - int(wave[i] * float(std::max(1, area.h / 2))),
                                area.y, area.y + area.h - 1), 1, color);
        }
    }
}
bool equal(SDL_Surface* a, SDL_Surface* b) {
    if (!a || !b || a->format != b->format || a->w != b->w || a->h != b->h) return false;
    const int bytes = a->w * SDL_BYTESPERPIXEL(a->format);
    for (int y = 0; y < a->h; ++y)
        if (std::memcmp((char*)a->pixels + y * a->pitch, (char*)b->pixels + y * b->pitch, bytes)) return false;
    return true;
}
}

int main(int argc, char** argv) {
    const char* driver = argc > 1 ? argv[1] : "software";
    if (!SDL_Init(SDL_INIT_VIDEO)) return 1;
    SDL_Window* window = nullptr;
    SDL_Surface* surface = nullptr;
    SDL_Renderer* renderer = nullptr;
    if (SDL_strcmp(driver, "software") == 0) {
        surface = SDL_CreateSurface(320, 180, SDL_PIXELFORMAT_ARGB8888);
        renderer = SDL_CreateSoftwareRenderer(surface);
    } else {
        window = SDL_CreateWindow("visual batch regression", 320, 180, SDL_WINDOW_HIDDEN | SDL_WINDOW_TRANSPARENT);
        renderer = SDL_CreateRenderer(window, driver);
    }
    if (!renderer) { std::fprintf(stderr, "%s\n", SDL_GetError()); SDL_Quit(); return 1; }
    int failures = 0;
    for (int mode = 0; mode < 2; ++mode) {
        for (int n = 0; n < 36; ++n) {
            const float scale = n % 3 == 0 ? 0.75f : n % 3 == 1 ? 1.0f : 1.25f;
            SDL_SetRenderScale(renderer, scale, scale);
            SDL_Rect clip{12, 13, 220, 90};
            SDL_SetRenderClipRect(renderer, n % 2 ? &clip : nullptr);
            frame(renderer, false, n, mode != 0);
            SDL_Surface* reference = SDL_RenderReadPixels(renderer, nullptr);
            frame(renderer, true, n, mode != 0);
            SDL_Surface* actual = SDL_RenderReadPixels(renderer, nullptr);
            if (!equal(reference, actual)) { ++failures; std::printf("FAIL mode=%d frame=%d\n", mode, n); }
            SDL_DestroySurface(reference);
            SDL_DestroySurface(actual);
        }
    }
    SDL_SetRenderScale(renderer, 1, 1);
    SDL_SetRenderClipRect(renderer, nullptr);
    // Measure command submission + rendering, excluding readback/presentation.
    // Alternating order avoids assigning all warm-up cost to the reference.
    for (int mode = 0; mode < 2; ++mode) {
        for (int round = 0; round < 2; ++round) {
            for (int slot = 0; slot < 2; ++slot) {
                const bool batch = (slot ^ round) != 0;
                for (int i = 1; i < 25; ++i) { frame(renderer, batch, i, mode != 0); SDL_FlushRenderer(renderer); }
                const Uint64 start = SDL_GetPerformanceCounter();
                for (int i = 1; i <= 240; ++i) { frame(renderer, batch, i, mode != 0); SDL_FlushRenderer(renderer); }
                const double ms = double(SDL_GetPerformanceCounter() - start) * 1000 / SDL_GetPerformanceFrequency();
                std::printf("bench backend=%s mode=%s round=%d batch=%d ms_per_frame=%.6f\n",
                            driver, mode ? "scope" : "spectrum", round, batch, ms / 240);
            }
        }
    }
    SDL_DestroyRenderer(renderer);
    SDL_DestroySurface(surface);
    SDL_DestroyWindow(window);
    SDL_Quit();
    std::printf("visual_batch backend=%s comparisons=72 failures=%d\n", driver, failures);
    return failures ? 1 : 0;
}
