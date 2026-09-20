#include "platform/WindowInputShape.h"

#include <SDL3/SDL_properties.h>
#include <SDL3/SDL_video.h>

#ifdef _WIN32
#include <windows.h>
#include <algorithm>
#include <cstring>
#include <limits>
#include <utility>
#include <vector>
#endif

#if defined(TTPLAYER_HAS_X11_INPUT_SHAPE)
#include <X11/Xlib.h>
#include <X11/extensions/shape.h>

#include <cstring>
#include <limits>
#include <utility>
#include <vector>
#endif

namespace tts {

#ifdef _WIN32
namespace {
HWND shapeWindowHandle(SDL_Window* window) {
    return static_cast<HWND>(SDL_GetPointerProperty(SDL_GetWindowProperties(window),
        SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
}

// Merge equal runs vertically before crossing into GDI. SDL 3.2's fallback
// creates and combines a GDI region for every scanline, then also installs a
// renderer shape texture. The pixels already contain their correct alpha.
HRGN alphaRegion(const RgbaImage& image) {
    std::vector<RECT> rectangles;
    std::vector<std::pair<int, int>> previousRuns, runs;
    size_t previousStart = 0;
    for (int y = 0; y < image.height; ++y) {
        runs.clear();
        const uint8_t* row = image.pixels.data() + (size_t)y * image.width * 4;
        for (int x = 0; x < image.width;) {
            while (x < image.width && row[(size_t)x * 4 + 3] == 0) ++x;
            const int start = x;
            while (x < image.width && row[(size_t)x * 4 + 3] != 0) ++x;
            if (x > start) runs.emplace_back(start, x);
        }
        if (runs == previousRuns && !runs.empty()) {
            for (size_t i = 0; i < runs.size(); ++i) rectangles[previousStart + i].bottom = y + 1;
        } else {
            previousStart = rectangles.size();
            for (const auto& run : runs) rectangles.push_back(RECT{run.first, y, run.second, y + 1});
        }
        previousRuns.swap(runs);
    }
    // An entirely transparent skin needs an empty region, not a NULL region
    // (which would restore the full rectangular window).
    if (rectangles.empty()) return CreateRectRgn(0, 0, 0, 0);
    if (rectangles.size() == 1) {
        const RECT& r = rectangles.front();
        return CreateRectRgn(r.left, r.top, r.right, r.bottom);
    }
    const size_t bytes = sizeof(RGNDATAHEADER) + rectangles.size() * sizeof(RECT);
    if (bytes > std::numeric_limits<DWORD>::max()) return nullptr;
    std::vector<DWORD> storage((bytes + sizeof(DWORD) - 1) / sizeof(DWORD));
    auto* data = reinterpret_cast<RGNDATA*>(storage.data());
    data->rdh.dwSize = sizeof(RGNDATAHEADER);
    data->rdh.iType = RDH_RECTANGLES;
    data->rdh.nCount = static_cast<DWORD>(rectangles.size());
    data->rdh.nRgnSize = static_cast<DWORD>(rectangles.size() * sizeof(RECT));
    data->rdh.rcBound = RECT{0, 0, image.width, image.height};
    std::memcpy(data->Buffer, rectangles.data(), rectangles.size() * sizeof(RECT));
    return ExtCreateRegion(nullptr, static_cast<DWORD>(bytes), data);
}
} // namespace
#endif

#if defined(TTPLAYER_HAS_X11_INPUT_SHAPE)
namespace {

bool x11WindowHandles(SDL_Window* window, Display*& display, Window& xwindow) {
    display = nullptr;
    xwindow = 0;
    if (!window) return false;
    const char* driver = SDL_GetCurrentVideoDriver();
    if (!driver || std::strcmp(driver, "x11") != 0) return false;

    const SDL_PropertiesID props = SDL_GetWindowProperties(window);
    display = static_cast<Display*>(SDL_GetPointerProperty(
        props, SDL_PROP_WINDOW_X11_DISPLAY_POINTER, nullptr));
    xwindow = static_cast<Window>(SDL_GetNumberProperty(
        props, SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0));
    return display && xwindow;
}

bool hasInputShapeExtension(Display* display) {
    // Shape updates also run during interactive resize.  Querying the server's
    // extension/version on every mouse motion adds an avoidable round trip.
    static Display* cachedDisplay = nullptr;
    static bool cachedSupported = false;
    if (display == cachedDisplay) return cachedSupported;

    int eventBase = 0;
    int errorBase = 0;
    cachedDisplay = display;
    if (!XShapeQueryExtension(display, &eventBase, &errorBase)) {
        cachedSupported = false;
        return false;
    }
    int major = 0;
    int minor = 0;
    cachedSupported = XShapeQueryVersion(display, &major, &minor) &&
                      (major > 1 || (major == 1 && minor >= 1));
    return cachedSupported;
}

std::vector<XRectangle> opaqueRectangles(const RgbaImage& image) {
    std::vector<XRectangle> rectangles;
    if (!image.valid()) return rectangles;

    // Rows with the same runs are folded into taller rectangles.  Most skins
    // consequently need only a handful of rectangles instead of one per row.
    std::vector<std::pair<int, int>> previousRuns;
    size_t previousStart = 0;
    for (int y = 0; y < image.height; ++y) {
        std::vector<std::pair<int, int>> runs;
        const uint8_t* row = &image.pixels[(size_t)y * image.width * 4];
        for (int x = 0; x < image.width;) {
            while (x < image.width && row[(size_t)x * 4 + 3] == 0) ++x;
            const int start = x;
            while (x < image.width && row[(size_t)x * 4 + 3] != 0) ++x;
            if (x > start) runs.emplace_back(start, x - start);
        }

        if (runs == previousRuns && !runs.empty() && previousStart + runs.size() <= rectangles.size()) {
            bool canExtend = true;
            for (size_t i = 0; i < runs.size(); ++i) {
                if (rectangles[previousStart + i].height ==
                    std::numeric_limits<unsigned short>::max()) {
                    canExtend = false;
                    break;
                }
            }
            if (canExtend) {
                for (size_t i = 0; i < runs.size(); ++i) {
                    ++rectangles[previousStart + i].height;
                }
                continue;
            }
        }

        previousRuns = std::move(runs);
        previousStart = rectangles.size();
        for (const auto& [x, width] : previousRuns) {
            // X Shape coordinates are 16-bit. SDL/X11 windows use this same
            // protocol limit, so rejecting an unrepresentable mask is safer
            // than silently wrapping its input region.
            if (x > std::numeric_limits<short>::max() ||
                y > std::numeric_limits<short>::max() ||
                width > std::numeric_limits<unsigned short>::max()) {
                return {};
            }
            XRectangle rect{};
            rect.x = static_cast<short>(x);
            rect.y = static_cast<short>(y);
            rect.width = static_cast<unsigned short>(width);
            rect.height = 1;
            rectangles.push_back(rect);
        }
    }
    return rectangles;
}

}  // namespace
#endif

WindowInputShapeResult applyWindowInputShape(SDL_Window* window,
                                             const RgbaImage& alphaMask) {
    if (!window || !alphaMask.valid()) return WindowInputShapeResult::Failed;

#if defined(_WIN32)
    HWND hwnd = shapeWindowHandle(window);
    if (!hwnd) return WindowInputShapeResult::Unsupported;
    HRGN region = alphaRegion(alphaMask);
    if (!region) return WindowInputShapeResult::Failed;
    if (!SetWindowRgn(hwnd, region, TRUE)) {
        DeleteObject(region);
        return WindowInputShapeResult::Failed;
    }
    // Windows owns region after a successful SetWindowRgn. Keeping this out of
    // SDL_PROP_WINDOW_SHAPE_POINTER also prevents SDL from re-stretching the
    // previous mask on the next resize before we submit the new nine-slice mask.
    return WindowInputShapeResult::Applied;
#elif defined(TTPLAYER_HAS_X11_INPUT_SHAPE)
    Display* display = nullptr;
    Window xwindow = 0;
    if (!x11WindowHandles(window, display, xwindow)) {
        return WindowInputShapeResult::Unsupported;
    }
    if (!hasInputShapeExtension(display)) return WindowInputShapeResult::Unsupported;

    std::vector<XRectangle> rectangles = opaqueRectangles(alphaMask);
    if (rectangles.empty()) {
        bool anyOpaque = false;
        for (size_t i = 3; i < alphaMask.pixels.size(); i += 4) {
            if (alphaMask.pixels[i] != 0) {
                anyOpaque = true;
                break;
            }
        }
        if (anyOpaque) return WindowInputShapeResult::Failed;
    }

    XShapeCombineRectangles(display, xwindow, ShapeInput, 0, 0,
                            rectangles.empty() ? nullptr : rectangles.data(),
                            static_cast<int>(rectangles.size()), ShapeSet, Unsorted);
    XFlush(display);
    return WindowInputShapeResult::Applied;
#else
    // Other platforms intentionally use this same interface. Until their
    // native input-only backends are supplied, SkinSurface can retain SDL's
    // accelerated-renderer fallback without coupling platform code to the UI.
    (void)alphaMask;
    return WindowInputShapeResult::Unsupported;
#endif
}

WindowInputShapeResult clearWindowInputShape(SDL_Window* window) {
    if (!window) return WindowInputShapeResult::Failed;

#if defined(_WIN32)
    HWND hwnd = shapeWindowHandle(window);
    if (!hwnd) return WindowInputShapeResult::Unsupported;
    return SetWindowRgn(hwnd, nullptr, TRUE)
        ? WindowInputShapeResult::Applied : WindowInputShapeResult::Failed;
#elif defined(TTPLAYER_HAS_X11_INPUT_SHAPE)
    Display* display = nullptr;
    Window xwindow = 0;
    if (!x11WindowHandles(window, display, xwindow)) {
        return WindowInputShapeResult::Unsupported;
    }
    if (!hasInputShapeExtension(display)) return WindowInputShapeResult::Unsupported;

    // A None mask removes the client input shape.  The effective input region
    // then follows the window's default rectangle, including future resizes.
    XShapeCombineMask(display, xwindow, ShapeInput, 0, 0, None, ShapeSet);
    XFlush(display);
    return WindowInputShapeResult::Applied;
#else
    return WindowInputShapeResult::Unsupported;
#endif
}

}  // namespace tts
