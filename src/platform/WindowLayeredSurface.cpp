#include "platform/WindowLayeredSurface.h"

#include "core/Log.h"

#ifdef _WIN32
#include "platform/WindowsPremultiply.h"
#include <windows.h>
#include <algorithm>
#endif

namespace tts {

#ifdef _WIN32

namespace {
// Round backing allocations for geometric growth during drag-resize.
constexpr int kSizeStep = 64;

int roundUp(int value, int step) { return ((value + step - 1) / step) * step; }
}  // namespace

LayeredPresenter::~LayeredPresenter() { detach(); }

bool LayeredPresenter::attach(SDL_Window* window, int w, int h) {
    detach();
    if (!window || w <= 0 || h <= 0) return false;

    HWND hwnd = static_cast<HWND>(SDL_GetPointerProperty(
        SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
    if (!hwnd) return false;

    const LONG_PTR style = GetWindowLongPtr(hwnd, GWL_EXSTYLE);
    if (!(style & WS_EX_LAYERED)) {
        SetLastError(0);
        if (SetWindowLongPtr(hwnd, GWL_EXSTYLE, style | WS_EX_LAYERED) == 0 &&
            GetLastError() != 0) {
            return false;
        }
    }

    window_ = window;
    hwnd_ = hwnd;
    if (!build(w, h)) {
        detach();
        return false;
    }
    return true;
}

void LayeredPresenter::detach() {
    releaseBackingStore();
    window_ = nullptr;
    hwnd_ = nullptr;
    w_ = 0;
    h_ = 0;
}

bool LayeredPresenter::willRebuild(int w, int h) const {
    if (!renderer_) return true;
    return w > capacityW_ || h > capacityH_;
}

bool LayeredPresenter::resize(int w, int h) {
    if (!hwnd_ || w <= 0 || h <= 0) return false;
    if (!willRebuild(w, h)) {
        // Still inside the backing store: only the published region changes,
        // so the renderer and every texture bound to it stay alive.
        w_ = w;
        h_ = h;
        return true;
    }
    return build(w, h);
}

bool LayeredPresenter::build(int w, int h) {
    // Grow only the overflowing axis, geometrically. Repeatedly crossing a
    // 64-pixel boundary used to destroy the renderer and all text/skin textures.
    // Never shrink the other axis when rebuilding for a taller/wider window.
    auto capacity = [](int requested, int current) {
        if (requested <= current) return current;
        const int reserve = current > 0 ? current + std::max(current / 2, 128) : requested;
        return roundUp(std::max(requested, reserve), kSizeStep);
    };
    const int capacityW = capacity(w, capacityW_);
    const int capacityH = capacity(h, capacityH_);

    BITMAPINFO info;
    SDL_zero(info);
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = capacityW;
    // Negative height: a top-down DIB has the same row order as an SDL surface,
    // so the renderer can draw straight into these bits.
    info.bmiHeader.biHeight = -capacityH;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;

    HDC screen = GetDC(nullptr);
    HDC dc = CreateCompatibleDC(screen);
    if (screen) ReleaseDC(nullptr, screen);
    if (!dc) return false;

    void* pixels = nullptr;
    HBITMAP bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
    if (!bitmap || !pixels) {
        if (bitmap) DeleteObject(bitmap);
        DeleteDC(dc);
        return false;
    }
    HGDIOBJ previousBitmap = SelectObject(dc, bitmap);

    // The renderer keeps drawing with straight alpha, exactly like every other
    // backend, and present() converts into the DIB.  Rendering straight into
    // the DIB would work too, but premultiplying it in place would make a
    // frame's pixels depend on how often it was presented.
    SDL_Surface* surface = SDL_CreateSurface(capacityW, capacityH, SDL_PIXELFORMAT_ARGB8888);
    if (!surface) {
        if (previousBitmap) SelectObject(dc, previousBitmap);
        DeleteObject(bitmap);
        DeleteDC(dc);
        return false;
    }
    SDL_Renderer* renderer = SDL_CreateSoftwareRenderer(surface);
    if (!renderer) {
        SDL_DestroySurface(surface);
        if (previousBitmap) SelectObject(dc, previousBitmap);
        DeleteObject(bitmap);
        DeleteDC(dc);
        return false;
    }

    // Only now that the replacement is known good.
    releaseBackingStore();

    dc_ = dc;
    bitmap_ = bitmap;
    previousBitmap_ = previousBitmap;
    pixels_ = pixels;
    surface_ = surface;
    renderer_ = renderer;
    capacityW_ = capacityW;
    capacityH_ = capacityH;
    w_ = w;
    h_ = h;
    return true;
}

void LayeredPresenter::releaseBackingStore() {
    if (renderer_) {
        SDL_DestroyRenderer(renderer_);
        renderer_ = nullptr;
    }
    if (surface_) {
        SDL_DestroySurface(surface_);
        surface_ = nullptr;
    }
    if (dc_) {
        if (previousBitmap_) {
            SelectObject(static_cast<HDC>(dc_), static_cast<HGDIOBJ>(previousBitmap_));
        }
        DeleteDC(static_cast<HDC>(dc_));
        dc_ = nullptr;
    }
    if (bitmap_) {
        DeleteObject(static_cast<HBITMAP>(bitmap_));
        bitmap_ = nullptr;
    }
    previousBitmap_ = nullptr;
    pixels_ = nullptr;
    capacityW_ = 0;
    capacityH_ = 0;
}

bool LayeredPresenter::present() {
    if (!renderer_ || !hwnd_ || !pixels_ || !dc_ || !surface_ || w_ <= 0 || h_ <= 0) {
        return false;
    }

    // UpdateLayeredWindow takes premultiplied alpha; the renderer produced
    // straight alpha.  One pass converts and copies the published region into
    // the DIB, so the render target itself keeps GPU-identical pixels.
    if (!premultiplyWindowsPixels(w_, h_, surface_->pixels, surface_->pitch,
                                   pixels_, capacityW_ * 4)) {
        return false;
    }

    // The bits were written by the CPU; make sure GDI sees them.
    GdiFlush();

    POINT source{0, 0};
    SIZE size{w_, h_};
    BLENDFUNCTION blend;
    SDL_zero(blend);
    blend.BlendOp = AC_SRC_OVER;
    blend.SourceConstantAlpha = 255;
    blend.AlphaFormat = AC_SRC_ALPHA;

    // psize must be passed on every call.  On Windows 11 builds 26200+ a
    // content-only update (psize == nullptr) returns success but never
    // reaches the screen: the window keeps showing its first frame while
    // every control looks dead.  Re-passing the same size costs ~0.1 ms per
    // call and does not bounce back as WM_SIZE.
    HDC screen = GetDC(nullptr);
    const BOOL updated = UpdateLayeredWindow(static_cast<HWND>(hwnd_), screen, nullptr,
                                             &size,
                                             static_cast<HDC>(dc_), &source, 0, &blend,
                                             ULW_ALPHA);
    if (screen) ReleaseDC(nullptr, screen);
    return updated != 0;
}

#else  // !_WIN32

// Linux and macOS keep SDL's own presentation; these stubs exist so the file
// compiles everywhere and the call sites need no extra conditionals.
LayeredPresenter::~LayeredPresenter() = default;
bool LayeredPresenter::attach(SDL_Window*, int, int) { return false; }
void LayeredPresenter::detach() {}
bool LayeredPresenter::willRebuild(int, int) const { return false; }
bool LayeredPresenter::resize(int, int) { return false; }
bool LayeredPresenter::present() { return false; }
bool LayeredPresenter::build(int, int) { return false; }
void LayeredPresenter::releaseBackingStore() {}

#endif  // _WIN32

}  // namespace tts
