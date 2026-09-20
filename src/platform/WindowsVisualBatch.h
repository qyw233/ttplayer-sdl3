#pragma once
#ifdef _WIN32
#include "core/Geometry.h"
#include <SDL3/SDL.h>
#include <array>
#include <cstdlib>

namespace tts {
inline bool windowsVisualBatchEnabled(SDL_Renderer* renderer) {
    static const bool enabled = std::getenv("TTPLAYER_LEGACY_VISUAL_SUBMIT") == nullptr;
    const char* name = SDL_GetRendererName(renderer);
    return enabled && name && (SDL_strcmp(name, "software") == 0 ||
                              SDL_strcmp(name, "direct3d11") == 0);
}

// Bands occupy disjoint columns. Draw the same horizontal strips together,
// then their peaks; this preserves overlap within each band, including alpha.
// ColorAt is the existing skin gradient calculation, evaluated once per row.
template<class ColorAt>
void drawWindowsSpectrum(SDL_Renderer* renderer, const Rect& r, int bands,
                         int barWidth, int gap, const std::vector<float>& values,
                         const std::vector<float>& peaks, Color peakColor, ColorAt colorAt) {
    std::array<int, 48> heights{};
    std::array<SDL_FRect, 48> columns{}, strips{}, peakRects{};
    int count = 0, maxHeight = 0, peakCount = 0;
    for (int i = 0; i < bands && i < 48; ++i) {
        const int x = r.x + i * (barWidth + gap);
        const int width = std::min(barWidth, r.x + r.w - x);
        if (width <= 0) break;
        columns[count] = SDL_FRect{float(x), 0, float(width), 1};
        heights[count] = int(std::clamp(values[i], 0.0f, 1.0f) * float(r.h));
        maxHeight = std::max(maxHeight, heights[count]);
        if (peaks[i] > 0.005f) {
            const int offset = std::clamp(r.h - int(peaks[i] * float(r.h)), 0, r.h - 1);
            peakRects[peakCount++] = SDL_FRect{float(x), float(r.y + offset), float(width), 1};
        }
        ++count;
    }
    for (int row = 0; row < maxHeight; ++row) {
        int stripCount = 0;
        for (int i = 0; i < count; ++i) {
            if (row < heights[i]) {
                strips[stripCount] = columns[i];
                strips[stripCount++].y = float(r.y + r.h - 1 - row);
            }
        }
        const Color color = colorAt(r.h > 1 ? float(row) / float(r.h - 1) : 0.0f);
        SDL_SetRenderDrawColor(renderer, color.r, color.g, color.b, color.a);
        SDL_RenderFillRects(renderer, strips.data(), stripCount);
    }
    if (peakCount) {
        SDL_SetRenderDrawColor(renderer, peakColor.r, peakColor.g, peakColor.b, peakColor.a);
        SDL_RenderFillRects(renderer, peakRects.data(), peakCount);
    }
}

// Keep layers in their original order: their translucent pixels can overlap.
// Only independent points within one layer are submitted together.
inline void drawWindowsScopeLayer(SDL_Renderer* renderer, const Rect& r,
                                  const std::vector<float>& wave, Color color) {
    std::array<SDL_FRect, 256> points{};
    const int count = std::min<int>(wave.size(), r.w);
    SDL_SetRenderDrawColor(renderer, color.r, color.g, color.b, color.a);
    for (int first = 0; first < count; first += int(points.size())) {
        const int size = std::min<int>(points.size(), count - first);
        for (int j = 0; j < size; ++j) {
            const int i = first + j;
            const int y = std::clamp(r.y + r.h / 2 - int(wave[i] * float(std::max(1, r.h / 2))),
                                     r.y, r.y + r.h - 1);
            points[j] = SDL_FRect{float(r.x + i), float(y), 1, 1};
        }
        SDL_RenderFillRects(renderer, points.data(), size);
    }
}
} // namespace tts
#endif
