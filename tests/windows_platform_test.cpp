#include <SDL3/SDL.h>
#include <windows.h>
#include <dwmapi.h>
#include <cstdio>
#include "platform/WindowInputShape.h"
#include "platform/WindowLayeredSurface.h"

namespace {
int failures = 0;
void check(bool ok, const char* description) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s (%s)\n", description, SDL_GetError());
        ++failures;
    }
}

void testRegions() {
    SDL_Window* window = SDL_CreateWindow("region test", 37, 29,
        SDL_WINDOW_HIDDEN | SDL_WINDOW_BORDERLESS | SDL_WINDOW_TRANSPARENT);
    check(window != nullptr, "create region window");
    if (!window) return;
    HWND hwnd = static_cast<HWND>(SDL_GetPointerProperty(SDL_GetWindowProperties(window),
        SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
    // Empty, opaque, holes, partial alpha, and changing row runs. Compare every
    // pixel, including points just outside the client rectangle, after resize.
    for (int pattern = 0; pattern < 5; ++pattern) {
        tts::RgbaImage mask;
        mask.width = 37 + pattern * 3;
        mask.height = 29 + pattern * 2;
        mask.pixels.resize((size_t)mask.width * mask.height * 4, 255);
        for (int y = 0; y < mask.height; ++y) {
            for (int x = 0; x < mask.width; ++x) {
                uint8_t alpha = 0;
                if (pattern == 1) alpha = 255;
                if (pattern == 2 && x > 2 && y > 3 && !(x > 10 && x < 18 && y > 9 && y < 20)) alpha = 127;
                if (pattern == 3 && ((x / 3 + y / 4) % 2)) alpha = 1;
                if (pattern == 4 && x >= y / 2 && x < mask.width - y / 3) alpha = 255;
                mask.pixels[((size_t)y * mask.width + x) * 4 + 3] = alpha;
            }
        }
        SDL_SetWindowSize(window, mask.width, mask.height);
        check(tts::applyWindowInputShape(window, mask) == tts::WindowInputShapeResult::Applied,
              "apply alpha region");
        HRGN region = CreateRectRgn(0, 0, 0, 0);
        check(GetWindowRgn(hwnd, region) != ERROR, "retrieve installed region");
        bool matches = true;
        for (int y = -1; y <= mask.height; ++y) {
            for (int x = -1; x <= mask.width; ++x) {
                const bool expected = x >= 0 && y >= 0 && x < mask.width && y < mask.height &&
                    mask.pixels[((size_t)y * mask.width + x) * 4 + 3] != 0;
                matches &= (PtInRegion(region, x, y) != 0) == expected;
            }
        }
        check(matches, "native region matches alpha at every pixel");
        DeleteObject(region);
        check(SDL_GetPointerProperty(SDL_GetWindowProperties(window),
              SDL_PROP_WINDOW_SHAPE_POINTER, nullptr) == nullptr, "no duplicate SDL compositor shape");
    }
    check(tts::clearWindowInputShape(window) == tts::WindowInputShapeResult::Applied, "clear region");
    HRGN region = CreateRectRgn(0, 0, 0, 0);
    check(GetWindowRgn(hwnd, region) == ERROR, "clear restores default rectangular window");
    DeleteObject(region);
    SDL_DestroyWindow(window);
}

void testLayeredGrowth() {
    SDL_Window* window = SDL_CreateWindow("layered test", 100, 100,
        SDL_WINDOW_HIDDEN | SDL_WINDOW_BORDERLESS);
    check(window != nullptr, "create layered window");
    if (!window) return;
    {
        tts::LayeredPresenter presenter;
        check(presenter.attach(window, 100, 100), "attach layered presenter");
        SDL_Renderer* first = presenter.renderer();
        SDL_Texture* texture = SDL_CreateTexture(first, SDL_PIXELFORMAT_ARGB8888,
            SDL_TEXTUREACCESS_STATIC, 4, 4);
        check(texture != nullptr, "create cached texture");
        check(!presenter.willRebuild(127, 127) && presenter.resize(127, 127), "reuse initial capacity");
        check(presenter.renderer() == first, "renderer survives resize within capacity");
        SDL_FRect dst{0, 0, 4, 4};
        check(SDL_RenderTexture(presenter.renderer(), texture, nullptr, &dst), "cached texture still usable");
        SDL_DestroyTexture(texture);
        check(presenter.resize(129, 100), "grow width");
        check(!presenter.willRebuild(250, 100), "width growth has spare capacity");
        check(presenter.resize(100, 300), "grow height after reducing width");
        check(!presenter.willRebuild(250, 300), "height growth preserves width capacity");
        check(presenter.resize(250, 300), "publish expanded area");
        SDL_SetRenderDrawColor(presenter.renderer(), 30, 60, 90, 127);
        SDL_RenderClear(presenter.renderer());
        SDL_RenderPresent(presenter.renderer());
        check(presenter.present(), "publish layered pixels");
        // Present must premultiply into the DIB, not mutate its render target.
        SDL_Surface* before = SDL_RenderReadPixels(presenter.renderer(), nullptr);
        check(presenter.present(), "repeat layered present");
        SDL_Surface* after = SDL_RenderReadPixels(presenter.renderer(), nullptr);
        bool stable = before && after && before->w == after->w && before->h == after->h;
        if (stable) {
            for (int y = 0; y < before->h; ++y) {
                stable &= SDL_memcmp(static_cast<const char*>(before->pixels) + y * before->pitch,
                    static_cast<const char*>(after->pixels) + y * after->pitch, before->w * 4) == 0;
            }
        }
        check(stable, "present preserves straight-alpha backing pixels");
        SDL_DestroySurface(before);
        SDL_DestroySurface(after);
    }
    SDL_DestroyWindow(window);
}

void testRetainedMove() {
    BOOL composited = FALSE;
    if (FAILED(DwmIsCompositionEnabled(&composited)) || !composited) {
        std::printf("retained move: skipped (DWM unavailable)\n");
        return;
    }
    SDL_Window* window = SDL_CreateWindow("retained DX11 test", 96, 80,
        SDL_WINDOW_HIDDEN | SDL_WINDOW_BORDERLESS | SDL_WINDOW_TRANSPARENT);
    check(window != nullptr, "create retained DX11 window");
    if (!window) return;
    SDL_Renderer* renderer = SDL_CreateRenderer(window, "direct3d11");
    check(renderer != nullptr, "create retained DX11 renderer");
    if (!renderer) { SDL_DestroyWindow(window); return; }
    const auto props = SDL_GetWindowProperties(window);
    HWND hwnd = static_cast<HWND>(SDL_GetPointerProperty(props,
        SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
    SDL_SetWindowPosition(window, 80, 80);
    SDL_ShowWindow(window);
    SDL_SetRenderDrawColor(renderer, 220, 40, 60, 255);
    SDL_RenderClear(renderer);
    SDL_RenderPresent(renderer);
    SDL_Delay(50);
    SDL_Event event;
    while (SDL_PollEvent(&event)) {}
    if (!SDL_GetBooleanProperty(props, "ttplayer.windows.retained_move_supported", false)) {
        std::printf("retained move: skipped (stock SDL, apply cmake/PatchSDLWindowsMove.cmake)\n");
        SDL_DestroyRenderer(renderer);
        SDL_DestroyWindow(window);
        return;
    }
    auto sample = [&]() {
        DwmFlush();
        POINT p{40, 40};
        ClientToScreen(hwnd, &p);
        HDC dc = GetDC(nullptr);
        COLORREF color = GetPixel(dc, p.x, p.y);
        ReleaseDC(nullptr, dc);
        return color;
    };
    const COLORREF before = sample();
    check(GetRValue(before) > 180 && GetGValue(before) < 80,
          "DX11 initial image visible on desktop");
    SDL_SetBooleanProperty(props, "ttplayer.windows.retain_during_move", true);
    const UINT moveFlags = SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE;
    ValidateRect(hwnd, nullptr);
    check(SetWindowPos(hwnd, nullptr, 100, 95, 0, 0, moveFlags) != 0, "native pure move");
    check(!GetUpdateRect(hwnd, nullptr, FALSE), "pure move creates no synthetic damage");
    check(sample() == before, "DX11 displayed image survives move without redraw");

    RECT damage{5, 7, 20, 23};
    InvalidateRect(hwnd, &damage, FALSE);
    SetWindowPos(hwnd, nullptr, 110, 100, 0, 0, moveFlags);
    RECT remaining{};
    check(GetUpdateRect(hwnd, &remaining, FALSE) &&
          remaining.left <= damage.left && remaining.top <= damage.top &&
          remaining.right >= damage.right && remaining.bottom >= damage.bottom,
          "real damage pending before move is preserved");
    int exposed = 0;
    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_WINDOW_EXPOSED && event.window.windowID == SDL_GetWindowID(window)) ++exposed;
    }
    check(exposed > 0, "real damage still emits exposure");
    ValidateRect(hwnd, nullptr);
    SetWindowPos(hwnd, nullptr, 0, 0, 108, 90, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    check(GetUpdateRect(hwnd, nullptr, FALSE), "resize still invalidates");
    ValidateRect(hwnd, nullptr);
    SDL_SetBooleanProperty(props, "ttplayer.windows.retain_during_move", false);
    SetWindowPos(hwnd, nullptr, 115, 105, 0, 0, moveFlags);
    check(GetUpdateRect(hwnd, nullptr, FALSE), "unscoped moves retain stock SDL invalidation");
    ValidateRect(hwnd, nullptr);
    SDL_SetBooleanProperty(props, "ttplayer.windows.retain_during_move", true);
    ShowWindow(hwnd, SW_HIDE);
    ShowWindow(hwnd, SW_SHOWNOACTIVATE);
    check(GetUpdateRect(hwnd, nullptr, FALSE), "show restores exposure even with opt-in");
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
}
}

int main() {
    if (!SDL_Init(SDL_INIT_VIDEO)) return 1;
    testRegions();
    testLayeredGrowth();
    testRetainedMove();
    SDL_Quit();
    std::printf("windows_platform_test failures=%d\n", failures);
    return failures ? 1 : 0;
}
