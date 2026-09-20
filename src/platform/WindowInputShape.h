#pragma once

#include "skin/SkinTypes.h"

#include <SDL3/SDL_video.h>

namespace tts {

// Native shape without involving SDL's renderer-composited shape texture.
// X11 changes only input. Windows uses a window region, clipping fully
// transparent pixels as well; partial alpha remains the renderer's responsibility.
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
