#pragma once

#include "skin/SkinTypes.h"

#include <SDL3/SDL_video.h>

namespace tts {

// Platform-neutral contract for changing only a native window's input region.
// It deliberately does not alter the renderer or the visible window contents.
// Platform backends can be added independently without leaking their native
// handles into SkinSurface.
enum class WindowInputShapeResult {
    Applied,
    Unsupported,
    Failed,
};

WindowInputShapeResult applyWindowInputShape(SDL_Window* window,
                                             const RgbaImage& alphaMask);
WindowInputShapeResult clearWindowInputShape(SDL_Window* window);

}  // namespace tts
