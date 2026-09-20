#pragma once
#ifdef _WIN32
#include <SDL3/SDL.h>

namespace tts {
// Registers the application side of the optional SDL Windows backend patches.
// Composition objects are owned by the SDL window properties, not raw HWNDs.
bool prepareWindowsRenderer(SDL_Window* window, const char* driver);
SDL_Renderer* createWindowsRenderer(SDL_Window* window, const char* driver);
} // namespace tts
#endif
