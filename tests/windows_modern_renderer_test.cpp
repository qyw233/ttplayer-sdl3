#include "platform/WindowsRenderer.h"
#include <SDL3/SDL.h>
#include <windows.h>
#include <dwmapi.h>
#include <cstdio>
#include <cstdlib>

namespace {
int failures = 0;
void check(bool ok, const char* message) {
    if (!ok) { ++failures; std::fprintf(stderr, "FAIL %s: %s\n", message, SDL_GetError()); }
}
COLORREF desktopPixel(SDL_Window* window, int x, int y) {
    HWND hwnd = static_cast<HWND>(SDL_GetPointerProperty(SDL_GetWindowProperties(window),
        SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
    POINT point{x, y};
    ClientToScreen(hwnd, &point);
    HDC dc = GetDC(nullptr);
    const COLORREF pixel = GetPixel(dc, point.x, point.y);
    ReleaseDC(nullptr, dc);
    return pixel;
}
bool nearColor(COLORREF actual, int r, int g, int b) {
    return actual != CLR_INVALID && std::abs(int(GetRValue(actual)) - r) <= 4 &&
        std::abs(int(GetGValue(actual)) - g) <= 4 && std::abs(int(GetBValue(actual)) - b) <= 4;
}
void draw(SDL_Renderer* renderer, int frame) {
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 0);
    SDL_RenderClear(renderer);
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(renderer, 255, 0, 0, 128);
    SDL_FRect partial{0, 0, 32, 32};
    SDL_RenderFillRect(renderer, &partial);
    SDL_SetRenderDrawColor(renderer, 60 + frame * 5, 100, 180, 255);
    SDL_FRect animated{50, 35, 40, 30};
    SDL_RenderFillRect(renderer, &animated);
}
}

int main(int argc, char** argv) {
    const char* driver = argc > 1 ? argv[1] : "direct3d12";
    if (!SDL_Init(SDL_INIT_VIDEO)) return 1;
    SDL_Window* background = SDL_CreateWindow("renderer alpha test background", 220, 170,
        SDL_WINDOW_HIDDEN | SDL_WINDOW_BORDERLESS);
    SDL_Window* window = SDL_CreateWindow("renderer alpha and animation test", 128, 96,
        SDL_WINDOW_HIDDEN | SDL_WINDOW_BORDERLESS | SDL_WINDOW_TRANSPARENT | SDL_WINDOW_RESIZABLE);
    if (!background || !window) { SDL_Quit(); return 1; }
    tts::prepareWindowsRenderer(window, driver);
    // Deliberately bypass fallback: a passing DX12 test must really use DX12.
    SDL_Renderer* renderer = SDL_CreateRenderer(window, driver);
    if (!renderer) {
        std::printf("composition=%s\n", SDL_GetStringProperty(SDL_GetWindowProperties(window), "ttplayer.windows.composition_error", ""));
        std::printf("SKIP backend=%s unavailable=%s detail=%s d3d12=%s\n", driver, SDL_GetError(),
            SDL_GetStringProperty(SDL_GetWindowProperties(window), "ttplayer.windows.vulkan_error", ""),
            SDL_GetStringProperty(SDL_GetWindowProperties(window), "ttplayer.windows.d3d12_error", ""));
        SDL_DestroyWindow(window);
        SDL_DestroyWindow(background);
        SDL_Quit();
        return 77;
    }
    check(SDL_strcmp(SDL_GetRendererName(renderer), driver) == 0, "requested backend is active");
    SDL_SetWindowPosition(background, 80, 80);
    SDL_ShowWindow(background);
    SDL_Event startupEvent;
    while (SDL_PollEvent(&startupEvent)) {}
    SDL_Surface* surface = SDL_GetWindowSurface(background);
    check(surface != nullptr, "background surface");
    if (surface) {
        SDL_FillSurfaceRect(surface, nullptr, SDL_MapSurfaceRGB(surface, 20, 80, 160));
        SDL_UpdateWindowSurface(background);
    }
    SDL_SetWindowPosition(window, 100, 100);
    SDL_ShowWindow(window);
    for (int frame = 0; frame < 24; ++frame) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {}
        draw(renderer, frame);
        SDL_Surface* pixels = SDL_RenderReadPixels(renderer, nullptr);
        check(pixels != nullptr, "read animated frame");
        if (pixels) {
            Uint8 r = 0, g = 0, b = 0, a = 0;
            SDL_ReadSurfacePixel(pixels, 70, 50, &r, &g, &b, &a);
            check(std::abs(int(r) - (60 + frame * 5)) <= 1 && a == 255,
                  "animation produces every new frame without stale pixels");
            SDL_ReadSurfacePixel(pixels, 10, 10, &r, &g, &b, &a);
            check(std::abs(int(a) - 128) <= 1, "partial alpha is preserved");
            SDL_DestroySurface(pixels);
        }
        check(SDL_RenderPresent(renderer), "present animated frame");
    }
    SDL_Delay(30);
    DwmFlush();
    std::printf("desktop colors background=%06lx partial=%06lx hole=%06lx solid=%06lx\n",
        (unsigned long)desktopPixel(background, 5, 5), (unsigned long)desktopPixel(window, 10, 10),
        (unsigned long)desktopPixel(window, 110, 80), (unsigned long)desktopPixel(window, 70, 50));
    check(nearColor(desktopPixel(window, 10, 10), 138, 40, 80), "desktop composites partial alpha correctly");
    check(nearColor(desktopPixel(window, 110, 80), 20, 80, 160), "fully transparent pixels reveal background");
    check(nearColor(desktopPixel(window, 70, 50), 175, 100, 180), "latest animated frame reaches desktop");
    SDL_SetWindowSize(window, 144, 108);
    SDL_Event event;
    while (SDL_PollEvent(&event)) {}
    draw(renderer, 0);
    check(SDL_RenderPresent(renderer), "present after resize");
    SDL_Delay(30);
    DwmFlush();
    check(nearColor(desktopPixel(window, 70, 50), 60, 100, 180), "resized animation reaches desktop");
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_DestroyWindow(background);
    SDL_Quit();
    std::printf("modern_renderer_test backend=%s failures=%d\n", driver, failures);
    return failures ? 1 : 0;
}
