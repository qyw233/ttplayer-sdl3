#include "ui/SkinSurface.h"
#include "ui/WindowManager.h"
#include "core/Log.h"
#include "core/RenderConfig.h"
#include "platform/WindowInputShape.h"

#include <SDL3/SDL_render.h>
#include <SDL3/SDL_surface.h>
#include <SDL3_ttf/SDL_ttf.h>
#include <algorithm>
#include <cstring>
#include <utility>
#include <vector>

#ifdef _WIN32
#include "platform/WindowsRenderer.h"
#include <windows.h>
#include <dwmapi.h>
#endif

#ifdef TTPLAYER_HAS_X11_CURSORS
#include <X11/Xlib.h>
#endif

namespace tts {

#ifdef _WIN32
namespace {
struct PendingMove {
    SDL_Window* window;
    HWND hwnd;
    int x, y;
};
std::vector<PendingMove> pendingWindowsMoves;

HWND geometryWindowHandle(SDL_Window* window) {
    if (!(SDL_GetWindowFlags(window) & SDL_WINDOW_BORDERLESS)) return nullptr;
    HWND hwnd = static_cast<HWND>(SDL_GetPointerProperty(SDL_GetWindowProperties(window),
        SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
    if (!hwnd || (GetWindowLongPtr(hwnd, GWL_STYLE) & WS_CHILD)) return nullptr;
    return hwnd;
}

// Windows CPU mode presents through UpdateLayeredWindow instead of SDL's
// window framebuffer, which has no alpha channel (see WindowLayeredSurface.h).
// TTPLAYER_WIN_PRESENT=sdl restores the old path for an A/B comparison.
bool layeredPresentRequested() {
    if (renderBackend() != RenderBackend::Software) return false;
    const char* mode = getenv("TTPLAYER_WIN_PRESENT");
    if (mode && (SDL_strcasecmp(mode, "sdl") == 0 || SDL_strcasecmp(mode, "off") == 0)) {
        return false;
    }
    return true;
}
}  // namespace
#endif


namespace {
#ifdef TTPLAYER_HAS_X11_CURSORS
// Set by setPositionBatched(), consumed by flushWindowGeometryRequests().
Display* pendingFlushDisplay = nullptr;

bool x11Handles(SDL_Window* window, Display*& display, Window& xwindow) {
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

// Submits position and size as a single X request so the window cannot
// briefly move without resizing (or vice versa) while the WM processes the
// configure.  This only *submits*: it never waits for the WM to answer, so it
// is safe to call from the interactive resize path.
bool submitX11Geometry(SDL_Window* window, const Rect& geometry) {
    Display* display = nullptr;
    Window xwindow = 0;
    if (!geometry.valid() || !x11Handles(window, display, xwindow)) return false;
    XMoveResizeWindow(display, xwindow, geometry.x, geometry.y,
                      static_cast<unsigned int>(geometry.w),
                      static_cast<unsigned int>(geometry.h));
    // A separate flush is required because SDL does not know about this
    // direct ConfigureWindow request and will not flush it for us.
    XFlush(display);
    return true;
}

// Explicit, bounded wait for a previously submitted geometry.  SDL cannot
// track the direct ConfigureWindow request above, so SDL_SyncWindow() has
// nothing to wait for; this is the only place that is allowed to block, and
// it is reached from syncToWindow() (session end / tests), never from a
// mouse-motion update.  Returns whether the backend caught up.
bool waitForX11Geometry(SDL_Window* window, const Rect& geometry) {
    Display* display = nullptr;
    Window xwindow = 0;
    if (!geometry.valid() || !x11Handles(window, display, xwindow)) return false;
    XSync(display, False);
    for (int attempt = 0; attempt < 16; ++attempt) {
        int x = 0, y = 0, w = 0, h = 0;
        SDL_GetWindowPosition(window, &x, &y);
        SDL_GetWindowSize(window, &w, &h);
        if (x == geometry.x && y == geometry.y && w == geometry.w && h == geometry.h) return true;
        SDL_PumpEvents();
        SDL_Delay(1);
    }
    return false;
}
#endif

void copyAlphaBlock(RgbaImage& dst, int dx, int dy, const RgbaImage& src,
                    int sx, int sy, int w, int h) {
    if (w <= 0 || h <= 0) return;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            int dyy = dy + y, dxx = dx + x;
            if (dxx < 0 || dyy < 0 || dxx >= dst.width || dyy >= dst.height) continue;
            int syy = sy + y, sxx = sx + x;
            if (sxx < 0 || syy < 0 || sxx >= src.width || syy >= src.height) continue;
            uint8_t a = src.pixels[((size_t)syy * src.width + sxx) * 4 + 3];
            uint8_t* d = &dst.pixels[((size_t)dyy * dst.width + dxx) * 4];
            d[0] = d[1] = d[2] = 255;
            d[3] = a;
        }
    }
}

ImagePtr makeScaledAlphaImage(const ImagePtr& src, int dstW, int dstH) {
    if (!src || !src->valid() || dstW <= 0 || dstH <= 0) return nullptr;
    auto out = std::make_shared<RgbaImage>();
    out->width = dstW;
    out->height = dstH;
    out->pixels.assign((size_t)dstW * dstH * 4, 0);
    for (int y = 0; y < dstH; ++y) {
        const int sy = (int)((int64_t)y * src->height / dstH);
        for (int x = 0; x < dstW; ++x) {
            const int sx = (int)((int64_t)x * src->width / dstW);
            copyAlphaBlock(*out, x, y, *src, sx, sy, 1, 1);
        }
    }
    return out;
}
}  // namespace

ImagePtr makeNineSliceImage(const ImagePtr& src, int dstW, int dstH,
                            const Rect& resizeRect, bool tile) {
    if (!src || !src->valid() || dstW <= 0 || dstH <= 0) return nullptr;
    int left = std::max(0, resizeRect.x);
    int top = std::max(0, resizeRect.y);
    int right = std::max(0, src->width - (resizeRect.x + resizeRect.w));
    int bottom = std::max(0, src->height - (resizeRect.y + resizeRect.h));
    if (left + right >= src->width || top + bottom >= src->height) {
        return makeScaledAlphaImage(src, dstW, dstH);
    }
    int cw = src->width - left - right;
    int ch = src->height - top - bottom;
    int dw = dstW - left - right;
    int dh = dstH - top - bottom;
    if (dw < 0 || dh < 0) return makeScaledAlphaImage(src, dstW, dstH);

    auto out = std::make_shared<RgbaImage>();
    out->width = dstW; out->height = dstH;
    out->pixels.assign((size_t)dstW * dstH * 4, 0);

    auto fill = [&](int dx, int dy, int dw_, int dh_, int sx, int sy, int sw, int sh) {
        if (tile) {
            for (int y = 0; y < dh_; y += sh) {
                for (int x = 0; x < dw_; x += sw) {
                    copyAlphaBlock(*out, dx + x, dy + y, *src, sx, sy,
                                   std::min(sw, dw_ - x), std::min(sh, dh_ - y));
                }
            }
        } else {
            // Nearest-ish stretch by sampling source alpha per destination pixel.
            for (int y = 0; y < dh_; ++y) {
                for (int x = 0; x < dw_; ++x) {
                    int sxx = sx + (int)((int64_t)x * sw / dw_);
                    int syy = sy + (int)((int64_t)y * sh / dh_);
                    copyAlphaBlock(*out, dx + x, dy + y, *src, sxx, syy, 1, 1);
                }
            }
        }
    };

    copyAlphaBlock(*out, 0, 0, *src, 0, 0, left, top);
    fill(left, 0, dw, top, left, 0, cw, top);
    copyAlphaBlock(*out, dstW - right, 0, *src, src->width - right, 0, right, top);

    fill(0, top, left, dh, 0, top, left, ch);
    fill(left, top, dw, dh, left, top, cw, ch);
    fill(dstW - right, top, right, dh, src->width - right, top, right, ch);

    copyAlphaBlock(*out, 0, dstH - bottom, *src, 0, src->height - bottom, left, bottom);
    fill(left, dstH - bottom, dw, bottom, left, src->height - bottom, cw, bottom);
    copyAlphaBlock(*out, dstW - right, dstH - bottom, *src, src->width - right,
                   src->height - bottom, right, bottom);
    return out;
}

SkinSurface::SkinSurface(WindowKind kind, WindowManager* owner)
    : owner_(owner), kind_(kind), textures_(nullptr) {}

SkinSurface::~SkinSurface() { destroy(); }

bool SkinSurface::create(const std::string& title, int w, int h, bool resizable, bool utility) {
    logicalW_ = w;
    logicalH_ = h;
    logicalGeometry_ = Rect(0, 0, w, h);
    resizable_ = resizable;

#ifdef _WIN32
    const bool wantLayered = layeredPresentRequested();
#else
    const bool wantLayered = false;
#endif

    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetStringProperty(props, SDL_PROP_WINDOW_CREATE_TITLE_STRING, title.c_str());
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, w);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, h);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_X_NUMBER, SDL_WINDOWPOS_UNDEFINED);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_Y_NUMBER, SDL_WINDOWPOS_UNDEFINED);
    SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_BORDERLESS_BOOLEAN, true);
    // A transparent window makes DWM composite the framebuffer's fourth byte
    // as per-pixel alpha.  The layered path owns that byte itself and must not
    // have blur-behind enabled underneath it.
    SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_TRANSPARENT_BOOLEAN, !wantLayered);
    SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_RESIZABLE_BOOLEAN, resizable);
    SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_HIDDEN_BOOLEAN, true);
    if (utility) {
        SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_UTILITY_BOOLEAN, true);
    }

    window_ = SDL_CreateWindowWithProperties(props);
    SDL_DestroyProperties(props);
    if (!window_) {
        TTS_WARN("create window failed: %s", SDL_GetError());
        return false;
    }
    windowId_ = SDL_GetWindowID(window_);
#ifdef _WIN32
    if (wantLayered) {
        int pixelW = w, pixelH = h;
        SDL_GetWindowSizeInPixels(window_, &pixelW, &pixelH);
        if (pixelW != w || pixelH != h) {
            // The layered surface is published in physical pixels.  A scaled
            // window would need a second mapping, so leave those to SDL until
            // the rest of the code grows a pixel/logical distinction.
            TTS_WARN("layered present needs a 1:1 window (logical %dx%d, pixels %dx%d); "
                     "using SDL presentation", w, h, pixelW, pixelH);
        } else if (layered_.attach(window_, w, h)) {
            renderer_ = layered_.renderer();
            layeredActive_ = true;
        } else {
            TTS_WARN("layered present unavailable (%s); using SDL presentation",
                     SDL_GetError());
        }
    }
#endif
    // nullptr => SDL picks the best backend (GPU first); "software" forces the
    // CPU renderer.  Selection is shared by every window.
    if (!renderer_) {
#ifdef _WIN32
        renderer_ = createWindowsRenderer(window_, renderDriverName());
#else
        renderer_ = SDL_CreateRenderer(window_, renderDriverName());
#endif
    }
#ifndef _WIN32
    if (!renderer_ && renderDriverName()) {
        TTS_WARN("renderer '%s' unavailable (%s); falling back to automatic selection",
                 renderDriverName(), SDL_GetError());
        renderer_ = SDL_CreateRenderer(window_, nullptr);
    }
#endif
    if (!renderer_) {
        TTS_WARN("create renderer failed: %s", SDL_GetError());
        return false;
    }
    if (const char* name = SDL_GetRendererName(renderer_)) {
        softwareRenderer_ = SDL_strcmp(name, SDL_SOFTWARE_RENDERER) == 0;
    }
    textures_.setRenderer(renderer_);
#ifdef _WIN32
    if (layeredActive_) {
        // The backing store is rounded up so a resize can reuse it, so the
        // drawable area is set with a viewport instead of logical presentation.
        // Both are 1:1 here, so drawing coordinates are unchanged.
        const SDL_Rect viewport{0, 0, w, h};
        SDL_SetRenderViewport(renderer_, &viewport);
    } else
#endif
    {
        SDL_SetRenderLogicalPresentation(renderer_, w, h, SDL_LOGICAL_PRESENTATION_STRETCH);
    }
    rendererW_ = w;
    rendererH_ = h;
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
    return true;
}

void SkinSurface::destroy() {
    clearTextCache();
    if (renderer_) {
        textures_.clear();
#ifdef _WIN32
        // The presenter owns its renderer (and the DIB it draws into).
        if (!layeredActive_)
#endif
        SDL_DestroyRenderer(renderer_);
        renderer_ = nullptr;
    }
#ifdef _WIN32
    // Before the HWND goes away: the presenter still holds GDI objects for it.
    layered_.detach();
    layeredActive_ = false;
#endif
    if (window_) { SDL_DestroyWindow(window_); window_ = nullptr; }
    shapeSource_.reset();
    shapeBackend_ = ShapeBackend::Inactive;
    windowId_ = 0;
}

void SkinSurface::setVisible(bool v) {
    visible_ = v;
    if (!window_) return;
    if (v) {
        dirty_ = true;
#ifdef _WIN32
        if (nativeShowDeferred_) return;
#endif
        SDL_ShowWindow(window_);
    }
    else SDL_HideWindow(window_);
}

#ifdef _WIN32
void SkinSurface::setNativeShowDeferred(bool deferred) {
    nativeShowDeferred_ = deferred;
    if (deferred || !window_) return;
    if (visible_) {
        SDL_ShowWindow(window_);
    } else {
        SDL_HideWindow(window_);
    }
}
#endif

void SkinSurface::setAlwaysOnTop(bool v) {
    if (window_) SDL_SetWindowAlwaysOnTop(window_, v);
}

void SkinSurface::raise() {
    if (window_) SDL_RaiseWindow(window_);
}

Rect SkinSurface::systemGeometry() const {
    int x = 0, y = 0, w = 0, h = 0;
    if (window_) {
        SDL_GetWindowPosition(window_, &x, &y);
        SDL_GetWindowSize(window_, &w, &h);
    }
    return Rect(x, y, w, h);
}

void SkinSurface::setPosition(int x, int y) {
    logicalGeometry_.x = x;
    logicalGeometry_.y = y;
    if (window_) SDL_SetWindowPosition(window_, x, y);
    lastSubmitted_ = logicalGeometry_;
}

void SkinSurface::setPositionBatched(int x, int y) {
    logicalGeometry_.x = x;
    logicalGeometry_.y = y;
    lastSubmitted_ = logicalGeometry_;
    if (!window_) return;
#ifdef _WIN32
    if (HWND hwnd = geometryWindowHandle(window_)) {
        pendingWindowsMoves.push_back({window_, hwnd, x, y});
        return;
    }
#endif
#ifdef TTPLAYER_HAS_X11_CURSORS
    // Queue the move without flushing: a group drag moves up to four windows
    // per frame, and sending them as one batch keeps them in lockstep instead
    // of letting the compositor apply them in different frames.
    Display* display = nullptr;
    Window xwindow = 0;
    if (x11Handles(window_, display, xwindow)) {
        XMoveWindow(display, xwindow, x, y);
        pendingFlushDisplay = display;
        return;
    }
#endif
    SDL_SetWindowPosition(window_, x, y);
}

void flushWindowGeometryRequests() {
#ifdef _WIN32
    if (!pendingWindowsMoves.empty()) {
        std::vector<PendingMove> moves;
        moves.swap(pendingWindowsMoves);
        BOOL composited = FALSE;
        const bool retain = SUCCEEDED(DwmIsCompositionEnabled(&composited)) && composited &&
            !getenv("TTPLAYER_DISABLE_RETAINED_MOVE");
        for (const auto& move : moves) {
            SDL_Renderer* renderer = SDL_GetRenderer(move.window);
            const char* driver = renderer ? SDL_GetRendererName(renderer) : nullptr;
            // The optional SDL Windows patch recognizes this scoped opt-in.
            // CPU already retains its ULW bitmap; other renderers keep their
            // existing behavior. An unpatched SDL simply ignores the property.
            SDL_SetBooleanProperty(SDL_GetWindowProperties(move.window),
                "ttplayer.windows.retain_during_move",
                retain && driver && SDL_strcmp(driver, "direct3d11") == 0);
        }
        // These are owned top-level windows, all with the desktop as parent.
        // Native WM_WINDOWPOSCHANGED notifications still update SDL's geometry.
        // Unlike SDL_SetWindowPosition on the leader, this does not recursively
        // resubmit all owned windows before we move each of them again.
        HDWP batch = BeginDeferWindowPos(static_cast<int>(moves.size()));
        for (const auto& move : moves) {
            if (!batch) break;
            batch = DeferWindowPos(batch, move.hwnd, nullptr, move.x, move.y, 0, 0,
                SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_NOACTIVATE);
        }
        if (!batch || !EndDeferWindowPos(batch)) {
            for (const auto& move : moves) SDL_SetWindowPosition(move.window, move.x, move.y);
        }
        for (const auto& move : moves) {
            SDL_SetBooleanProperty(SDL_GetWindowProperties(move.window),
                "ttplayer.windows.retain_during_move", false);
        }
    }
#endif
#ifdef TTPLAYER_HAS_X11_CURSORS
    if (pendingFlushDisplay) {
        XFlush(pendingFlushDisplay);
        pendingFlushDisplay = nullptr;
    }
#endif
}

void SkinSurface::setSize(int w, int h) {
    logicalW_ = w;
    logicalH_ = h;
    logicalGeometry_.w = w;
    logicalGeometry_.h = h;
    if (window_) SDL_SetWindowSize(window_, w, h);
    lastSubmitted_ = logicalGeometry_;
    dirty_ = true;
}

void SkinSurface::handleWindowResized(int w, int h) {
    if (w <= 0 || h <= 0) return;
    logicalW_ = w;
    logicalH_ = h;
    logicalGeometry_.w = w;
    logicalGeometry_.h = h;
    if (w == rendererW_ && h == rendererH_) return;
#ifdef _WIN32
    if (layeredActive_) {
        // Growing past the backing store rebuilds the renderer, and SDL
        // destroys a renderer's textures with it: drop every handle we own
        // before that happens.
        const bool rebuilt = layered_.willRebuild(w, h);
        if (rebuilt) {
            clearTextCache();
            textures_.clear();
        }
        if (!layered_.resize(w, h)) {
            TTS_WARN("layered resize failed: %s", SDL_GetError());
            return;
        }
        if (rebuilt || renderer_ != layered_.renderer()) {
            renderer_ = layered_.renderer();
            textures_.setRenderer(renderer_);
            SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
        }
        const SDL_Rect viewport{0, 0, w, h};
        SDL_SetRenderViewport(renderer_, &viewport);
        rendererW_ = w;
        rendererH_ = h;
        // No shape to follow: a layered window hit-tests by alpha.
        dirty_ = true;
        return;
    }
#endif
    if (renderer_ &&
        SDL_SetRenderLogicalPresentation(renderer_, w, h,
                                         SDL_LOGICAL_PRESENTATION_STRETCH)) {
        rendererW_ = w;
        rendererH_ = h;
    }
    // Windows startup A/B probe: SDL already reapplies its stored window shape
    // when the native window is resized.  Skip this app-side second submission
    // only when explicitly requested, so we can measure the duplicate work
    // without changing normal behavior or the Linux native-input-shape path.
#ifdef _WIN32
    if (shapeSource_ && !getenv("TTPLAYER_WIN_SKIP_RESIZE_SHAPE_TEST")) {
        refreshWindowInputShape();
    }
#else
    if (shapeSource_) refreshWindowInputShape();
#endif
    dirty_ = true;
}

void SkinSurface::handleWindowMoved(int x, int y) {
    logicalGeometry_.x = x;
    logicalGeometry_.y = y;
    if (lastSubmitted_.valid() && lastSubmitted_.x == x && lastSubmitted_.y == y &&
        lastSubmitted_.w == logicalGeometry_.w && lastSubmitted_.h == logicalGeometry_.h) {
        lastSubmitted_ = {};
    }
}

void SkinSurface::syncToWindow() {
    if (!window_) return;
    SDL_SyncWindow(window_);
    bool confirmed = true;
#ifdef TTPLAYER_HAS_X11_CURSORS
    // The only place allowed to block: a direct XMoveResizeWindow request is
    // invisible to SDL_SyncWindow(), so wait for it explicitly here.
    if (lastSubmitted_.valid()) confirmed = waitForX11Geometry(window_, lastSubmitted_);
#endif
    int x = 0, y = 0, w = 0, h = 0;
    SDL_GetWindowPosition(window_, &x, &y);
    SDL_GetWindowSize(window_, &w, &h);
    Rect actual(x, y, w, h);
    if (!confirmed && lastSubmitted_.valid() && actual != lastSubmitted_) {
        // The backend has not caught up with a request we know we made.
        // Adopting its cache here would regress the geometry to a stale value
        // (the window on screen already has the submitted size), so keep the
        // submitted one and let the later WINDOW_RESIZED / WINDOW_MOVED event
        // correct it if the window manager really refused.
        actual = lastSubmitted_;
    } else {
        lastSubmitted_ = {};
    }
    logicalGeometry_ = actual;
    handleWindowResized(actual.w, actual.h);
}

void SkinSurface::setGeometry(const Rect& r) {
    setPosition(r.x, r.y);
    setSize(r.w, r.h);
}

void SkinSurface::beginGeometrySession() {
    lastSubmitted_ = {};
    inGeometrySession_ = true;
    hasCachedUsable_ = false;
}

void SkinSurface::endGeometrySession() {
    inGeometrySession_ = false;
}

// Submits one geometry request.  Never blocks and never syncs: the caller is
// expected to call this at most once per frame.
//
// Inside a gesture the submitted geometry is authoritative: the surface adopts
// it immediately so the content keeps repainting at the size the user is
// dragging, and WINDOW_RESIZED / WINDOW_MOVED only correct it afterwards.
// Waiting for confirmation instead would freeze the picture (and the magnetic
// math) for as long as the window system is late.
void SkinSurface::submitGeometry(const Rect& r) {
    if (!window_ || !r.valid()) return;

    const Rect ref = lastSubmitted_.valid() ? lastSubmitted_ : logicalGeometry_;
    if (r == ref) return;
    const bool sizeChanged = r.w != ref.w || r.h != ref.h;
    const bool positionChanged = r.x != ref.x || r.y != ref.y;

    bool submitted = false;
#ifdef _WIN32
    if (HWND hwnd = geometryWindowHandle(window_)) {
        UINT flags = SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_NOACTIVATE;
        if (!sizeChanged) flags |= SWP_NOSIZE;
        if (!positionChanged) flags |= SWP_NOMOVE;
        // Left/top resize must move and resize atomically to keep the opposite
        // edge fixed. SDL receives the normal native geometry notifications.
        submitted = SetWindowPos(hwnd, nullptr, r.x, r.y, r.w, r.h, flags) != 0;
    }
#endif
#ifdef TTPLAYER_HAS_X11_CURSORS
    // One XMoveResizeWindow for the whole gesture: position and size travel in
    // a single request (so the opposite edge cannot jump for a frame), and the
    // gesture never mixes direct X requests with SDL's pending-operation
    // bookkeeping, which can otherwise swallow the confirmation.
    submitted = submitX11Geometry(window_, r);
#endif
    if (!submitted) {
        if (sizeChanged) SDL_SetWindowSize(window_, r.w, r.h);
        if (positionChanged) SDL_SetWindowPosition(window_, r.x, r.y);
    }
    lastSubmitted_ = r;

    if (inGeometrySession_) {
        logicalGeometry_.x = r.x;
        logicalGeometry_.y = r.y;
        handleWindowResized(r.w, r.h);
    }
}

RenderContext SkinSurface::renderContext() {
    RenderContext ctx;
    ctx.renderer = renderer_;
    ctx.textures = &textures_;
    ctx.fonts = fontManager();
    return ctx;
}

FontManager* SkinSurface::fontManager() const { return owner_ ? owner_->fontManager() : nullptr; }

bool SkinSurface::saveScreenshot(const std::string& path) {
    if (!renderer_) return false;
    int lw=0,lh=0; SDL_RendererLogicalPresentation pres;
    if (SDL_GetRenderLogicalPresentation(renderer_, &lw, &lh, &pres)) {
        SDL_Rect vp; int ow=0, oh=0;
        SDL_GetRenderViewport(renderer_, &vp);
        SDL_GetCurrentRenderOutputSize(renderer_, &ow, &oh);
        TTS_LOG("surface %p logical=%dx%d pres=%d vp=%d,%d,%dx%d out=%dx%d path=%s", (void*)this, lw, lh, (int)pres, vp.x, vp.y, vp.w, vp.h, ow, oh, path.c_str());
    }
    SDL_Surface* shot = SDL_RenderReadPixels(renderer_, nullptr);
    if (!shot) return false;
    bool ok = SDL_SaveBMP(shot, path.c_str());
    SDL_DestroySurface(shot);
    return ok;
}

int SkinSurface::countOpaquePixels() {
    if (!renderer_) return 0;
    SDL_Surface* shot = SDL_RenderReadPixels(renderer_, nullptr);
    if (!shot) return 0;
    int count = 0;
    SDL_LockSurface(shot);
    for (int y = 0; y < shot->h; ++y) {
        for (int x = 0; x < shot->w; ++x) {
            Uint8 r, g, b, a;
            SDL_ReadSurfacePixel(shot, x, y, &r, &g, &b, &a);
            (void)r; (void)g; (void)b;
            if (a > 0) ++count;
        }
    }
    SDL_UnlockSurface(shot);
    SDL_DestroySurface(shot);
    return count;
}

void SkinSurface::present() {
#ifdef _WIN32
    if (layeredActive_) {
        if (renderer_) {
            // Flush the frame into the DIB, then publish it.  This runs even
            // while the HWND is still hidden, which is what lets the Windows
            // startup path show a complete first frame.
            SDL_RenderPresent(renderer_);
            if (!layered_.present()) {
                TTS_WARN("layered present failed: %s", SDL_GetError());
            }
        }
        dirty_ = false;
        return;
    }
#endif
    if (renderer_ && visible_) SDL_RenderPresent(renderer_);
    dirty_ = false;
}

#ifdef _WIN32
void SkinSurface::handleWindowExposed() {
    // UpdateLayeredWindow retains its published bitmap through moves and
    // occlusion. Repainting it for SDL's synthetic move exposure only repeats
    // software drawing, premultiplication and uploading identical pixels.
    // Content changes and resize still set dirty_ through their normal paths.
    if (!layeredActive_) markDirty();
}
#endif

void SkinSurface::drawImage(const ImagePtr& img, const Rect& dst) {
    if (!img || !dst.valid() || !renderer_) return;
    SDL_Texture* tex = textures_.get(img);
    if (!tex) return;
    SDL_FRect d{(float)dst.x, (float)dst.y, (float)dst.w, (float)dst.h};
    SDL_RenderTexture(renderer_, tex, nullptr, &d);
}

void SkinSurface::drawImageSrc(const ImagePtr& img, const Rect& src, const Rect& dst) {
    if (!img || !src.valid() || !dst.valid() || !renderer_) return;
    SDL_Texture* tex = textures_.get(img);
    if (!tex) return;
    SDL_FRect s{(float)src.x, (float)src.y, (float)src.w, (float)src.h};
    SDL_FRect d{(float)dst.x, (float)dst.y, (float)dst.w, (float)dst.h};
    SDL_RenderTexture(renderer_, tex, &s, &d);
}

void SkinSurface::drawNineGrid(const ImagePtr& img, const Rect& dst, const Rect& resizeRect, bool tile) {
    if (!img || !dst.valid() || !resizeRect.valid() || !renderer_) return;
    SDL_Texture* tex = textures_.get(img);
    if (!tex) return;

    int left = std::max(0, resizeRect.x);
    int top = std::max(0, resizeRect.y);
    int right = std::max(0, img->width - (resizeRect.x + resizeRect.w));
    int bottom = std::max(0, img->height - (resizeRect.y + resizeRect.h));
    if (left + right >= img->width || top + bottom >= img->height) {
        SDL_FRect d{(float)dst.x, (float)dst.y, (float)dst.w, (float)dst.h};
        SDL_RenderTexture(renderer_, tex, nullptr, &d);
        return;
    }
    int centerW = img->width - left - right;
    int centerH = img->height - top - bottom;

    auto render = [&](Rect src, Rect d) {
        if (!src.valid() || !d.valid()) return;
        SDL_FRect s{(float)src.x, (float)src.y, (float)src.w, (float)src.h};
        SDL_FRect dd{(float)d.x, (float)d.y, (float)d.w, (float)d.h};
        SDL_RenderTexture(renderer_, tex, &s, &dd);
    };
    auto renderTiled = [&](Rect src, Rect d) {
        if (!src.valid() || !d.valid() || src.w <= 0 || src.h <= 0) return;
        for (int y = d.y; y < d.y + d.h; y += src.h) {
            int h = std::min(src.h, d.y + d.h - y);
            for (int x = d.x; x < d.x + d.w; x += src.w) {
                int w = std::min(src.w, d.x + d.w - x);
                SDL_FRect s{(float)src.x, (float)src.y, (float)w, (float)h};
                SDL_FRect dd{(float)x, (float)y, (float)w, (float)h};
                SDL_RenderTexture(renderer_, tex, &s, &dd);
            }
        }
    };
    auto side = [&](Rect src, Rect d) { if (tile) renderTiled(src, d); else render(src, d); };

    int dstCenterW = dst.w - left - right;
    int dstCenterH = dst.h - top - bottom;
    if (dstCenterW < 0 || dstCenterH < 0) {
        SDL_FRect d{(float)dst.x, (float)dst.y, (float)dst.w, (float)dst.h};
        SDL_RenderTexture(renderer_, tex, nullptr, &d);
        return;
    }

    render(Rect(0, 0, left, top), Rect(dst.x, dst.y, left, top));
    render(Rect(left, 0, centerW, top), Rect(dst.x + left, dst.y, dstCenterW, top));
    render(Rect(img->width - right, 0, right, top), Rect(dst.x + dst.w - right, dst.y, right, top));

    side(Rect(0, top, left, centerH), Rect(dst.x, dst.y + top, left, dstCenterH));
    side(Rect(left, top, centerW, centerH), Rect(dst.x + left, dst.y + top, dstCenterW, dstCenterH));
    side(Rect(img->width - right, top, right, centerH), Rect(dst.x + dst.w - right, dst.y + top, right, dstCenterH));

    render(Rect(0, img->height - bottom, left, bottom), Rect(dst.x, dst.y + dst.h - bottom, left, bottom));
    render(Rect(left, img->height - bottom, centerW, bottom), Rect(dst.x + left, dst.y + dst.h - bottom, dstCenterW, bottom));
    render(Rect(img->width - right, img->height - bottom, right, bottom), Rect(dst.x + dst.w - right, dst.y + dst.h - bottom, right, bottom));
}

void SkinSurface::drawRect(Rect r, Color c) {
    if (!renderer_ || !r.valid()) return;
    SDL_SetRenderDrawColor(renderer_, c.r, c.g, c.b, c.a);
    SDL_FRect f{(float)r.x, (float)r.y, (float)r.w, (float)r.h};
    SDL_RenderFillRect(renderer_, &f);
}

void SkinSurface::drawText(const std::string& utf8, const FontDesc& font, Color fg, Rect area,
                           int alignH, int alignV) {
    drawTextClipped(utf8, font, fg, area, alignH, alignV);
}

void SkinSurface::clearTextCache() {
    for (auto& [key, entry] : textCache_) {
        if (entry.texture) SDL_DestroyTexture(entry.texture);
    }
    textCache_.clear();
}

// A/B profiling switch: TTPLAYER_NO_TEXT_CACHE=1 restores the old behaviour of
// rasterizing and uploading every string on every frame.
static bool textCacheEnabled() {
    static const bool enabled = getenv("TTPLAYER_NO_TEXT_CACHE") == nullptr;
    return enabled;
}

SDL_Texture* SkinSurface::renderTextTexture(const std::string& utf8, const std::string& family,
                                            int px, Color fg, int& w, int& h) {
    if (!renderer_ || !fontManager() || utf8.empty()) return nullptr;
    TTF_Font* f = fontManager()->font(family, px);
    if (!f) return nullptr;
    int tw = 0, th = 0;
    // Measured (not surface) size: the uncached path sized the destination
    // rectangle from TTF_GetStringSize, so keep using it.
    if (!fontManager()->measureUtf8(f, utf8, tw, th)) return nullptr;
    SDL_Surface* surf = fontManager()->renderUtf8(f, utf8, fg);
    if (!surf) return nullptr;
    SDL_Texture* tex = SDL_CreateTextureFromSurface(renderer_, surf);
    SDL_DestroySurface(surf);
    if (!tex) return nullptr;
    w = tw;
    h = th;
    return tex;
}

SDL_Texture* SkinSurface::cachedText(const std::string& utf8, const FontDesc& font, Color fg,
                                     int& w, int& h) {
    if (!renderer_ || !fontManager() || utf8.empty()) return nullptr;
    const std::string_view family = font.family.empty() ? std::string_view("SimSun")
                                                        : std::string_view(font.family);
    const int px = font.pixelSize > 0 ? font.pixelSize : 12;
    const uint32_t color = ((uint32_t)fg.r << 24) | ((uint32_t)fg.g << 16) |
                           ((uint32_t)fg.b << 8) | (uint32_t)fg.a;

    // GCC 9's libstdc++ does not implement C++20 heterogeneous lookup for
    // unordered_map, so use the owning key type here.
    if (auto it = textCache_.find(TextCacheKey{utf8, std::string(family), px, color});
        it != textCache_.end()) {
        it->second.used = ++textCacheClock_;
        w = it->second.w;
        h = it->second.h;
        return it->second.texture;
    }

    int tw = 0, th = 0;
    SDL_Texture* tex = renderTextTexture(utf8, std::string(family), px, fg, tw, th);
    if (!tex) return nullptr;

    if (textCache_.size() >= kTextCacheCap) {
        // Drop the least recently used quarter in one pass.
        std::vector<std::pair<uint64_t, const TextCacheKey*>> ages;
        ages.reserve(textCache_.size());
        for (const auto& [k, e] : textCache_) ages.emplace_back(e.used, &k);
        std::sort(ages.begin(), ages.end(),
                  [](const auto& a, const auto& b) { return a.first < b.first; });
        const size_t drop = std::max<size_t>(1, ages.size() / 4);
        std::vector<TextCacheKey> victims;
        victims.reserve(drop);
        for (size_t i = 0; i < drop; ++i) victims.push_back(*ages[i].second);
        for (const auto& victim : victims) {
            if (auto it = textCache_.find(victim); it != textCache_.end()) {
                if (it->second.texture) SDL_DestroyTexture(it->second.texture);
                textCache_.erase(it);
            }
        }
    }

    textCache_.emplace(TextCacheKey{utf8, std::string(family), px, color},
                       TextCacheEntry{tex, tw, th, ++textCacheClock_});
    w = tw;
    h = th;
    return tex;
}

void SkinSurface::drawTextClipped(const std::string& utf8, const FontDesc& font, Color fg, Rect area,
                                  int alignH, int alignV) {
    if (!renderer_ || utf8.empty() || !area.valid()) return;
    int tw = 0, th = 0;
    SDL_Texture* tex = nullptr;
    bool owned = false;
    if (textCacheEnabled()) {
        tex = cachedText(utf8, font, fg, tw, th);
    } else {
        tex = renderTextTexture(utf8, font.family.empty() ? std::string("SimSun") : font.family,
                                font.pixelSize > 0 ? font.pixelSize : 12, fg, tw, th);
        owned = tex != nullptr;
    }
    if (!tex) return;
    int x = area.x, y = area.y;
    if (alignH == 1) x += (area.w - tw) / 2;
    else if (alignH == 2) x += area.w - tw;
    if (alignV == 1) y += (area.h - th) / 2;
    else if (alignV == 2) y += area.h - th;

    bool hadClip = SDL_RenderClipEnabled(renderer_);
    SDL_Rect oldClip{};
    if (hadClip) SDL_GetRenderClipRect(renderer_, &oldClip);
    SDL_Rect clip{area.x, area.y, area.w, area.h};
    SDL_SetRenderClipRect(renderer_, &clip);
    SDL_FRect d{(float)x, (float)y, (float)tw, (float)th};
    SDL_RenderTexture(renderer_, tex, nullptr, &d);
    if (hadClip) SDL_SetRenderClipRect(renderer_, &oldClip);
    else SDL_SetRenderClipRect(renderer_, nullptr);
    if (owned) SDL_DestroyTexture(tex);
}

Rect SkinSurface::usableBoundsForWindow() const {
    // Queried once per interactive session (and on display changes) instead of
    // once per mouse motion: on X11 this reads the WM work area from the
    // server, which is far too expensive for a per-event code path.
    if (hasCachedUsable_) return cachedUsable_;
    SDL_Rect usable{};
    SDL_DisplayID display = SDL_GetPrimaryDisplay();
    if (window_) display = SDL_GetDisplayForWindow(window_);
    cachedUsable_ = SDL_GetDisplayUsableBounds(display, &usable)
        ? Rect(usable.x, usable.y, usable.w, usable.h)
        : Rect(0, 0, 1920, 1080);
    hasCachedUsable_ = true;
    return cachedUsable_;
}

Rect SkinSurface::contentRectLocal() const {
    if (hasContentRectLocal_ && contentRectFor_ == skinWindow_) return contentRectLocal_;
    contentRectLocal_ = Rect(0, 0, logicalW_, logicalH_);
    if (skinWindow_ && skinWindow_->background && skinWindow_->background->valid()) {
        const ImagePtr& img = skinWindow_->background;
        int minX = img->width, minY = img->height, maxX = -1, maxY = -1;
        for (int y = 0; y < img->height; ++y) {
            const uint8_t* row = &img->pixels[(size_t)y * img->width * 4];
            for (int x = 0; x < img->width; ++x) {
                if (row[(size_t)x * 4 + 3] == 0) continue;  // fully transparent
                if (x < minX) minX = x;
                if (x > maxX) maxX = x;
                if (y < minY) minY = y;
                if (y > maxY) maxY = y;
            }
        }
        if (maxX >= minX && maxY >= minY) {
            // Report the visible area.  For a window resized away from the base
            // this is approximate (the nine-slice borders are constant in pixels),
            // which is good enough for debugging drag offsets.
            contentRectLocal_ = Rect(minX, minY, maxX - minX + 1, maxY - minY + 1);
        }
    }
    contentRectFor_ = skinWindow_;
    hasContentRectLocal_ = true;
    return contentRectLocal_;
}

bool SkinSurface::shapeSupported() const {
    static const bool disabled = getenv("TTPLAYER_NO_SHAPE") != nullptr;
    return !disabled;
}

ImagePtr SkinSurface::shapeImageForCurrentSize() const {
    if (!shapeSource_ || !shapeSource_->valid() || logicalW_ <= 0 || logicalH_ <= 0) {
        return nullptr;
    }
    if (shapeSource_->width == logicalW_ && shapeSource_->height == logicalH_) {
        return shapeSource_;
    }
    if (skinWindow_ && skinWindow_->resizeRect.valid()) {
        return makeNineSliceImage(shapeSource_, logicalW_, logicalH_,
                                  skinWindow_->resizeRect, skinWindow_->resizeTile);
    }

    // drawImage() does not stretch a non-resizable skin background.  Preserve
    // that top-left placement and leave any extra window area transparent.
    auto out = std::make_shared<RgbaImage>();
    out->width = logicalW_;
    out->height = logicalH_;
    out->pixels.assign((size_t)logicalW_ * logicalH_ * 4, 0);
    copyAlphaBlock(*out, 0, 0, *shapeSource_, 0, 0,
                   std::min(logicalW_, shapeSource_->width),
                   std::min(logicalH_, shapeSource_->height));
    return out;
}

void SkinSurface::refreshWindowInputShape() {
    if (!window_ || !shapeSupported()) return;
#ifdef _WIN32
    // A layered window clips nothing and hit-tests by alpha, so it needs no
    // shape at all -- and skipping this also skips the nine-slice mask work on
    // every resize step.
    if (layeredActive_) return;
#endif
    ImagePtr mask = shapeImageForCurrentSize();
    if (!mask || !mask->valid()) return;

    if (getenv("TTPLAYER_SHAPE_DEBUG")) {
        int minX = mask->width, minY = mask->height, maxX = -1, maxY = -1;
        for (int y = 0; y < mask->height; ++y) {
            for (int x = 0; x < mask->width; ++x) {
                if (mask->pixels[((size_t)y * mask->width + x) * 4 + 3] == 0) continue;
                minX = std::min(minX, x);
                minY = std::min(minY, y);
                maxX = std::max(maxX, x);
                maxY = std::max(maxY, y);
            }
        }
        TTS_LOG("input shape win=%s mask=%dx%d opaque=%d,%d %dx%d",
                SDL_GetWindowTitle(window_), mask->width, mask->height,
                minX, minY, maxX >= minX ? maxX - minX + 1 : 0,
                maxY >= minY ? maxY - minY + 1 : 0);
    }

    const WindowInputShapeResult nativeResult = applyWindowInputShape(window_, *mask);
    if (nativeResult == WindowInputShapeResult::Applied) {
        shapeBackend_ = ShapeBackend::NativeInput;
        return;
    }
    if (nativeResult == WindowInputShapeResult::Failed) {
        TTS_WARN("native input shape failed");
        return;
    }

    // SDL 3.4.x applies its shape texture during RenderPresent.  Its software
    // renderer cannot execute the required custom blend mode and would paint
    // the background over all dynamic controls, so only accelerated renderers
    // may use this compatibility fallback on platforms without a native hook.
    if (softwareRenderer_) return;
    SDL_Surface* shape = SDL_CreateSurface(mask->width, mask->height, SDL_PIXELFORMAT_RGBA8888);
    if (!shape) return;
    SDL_LockSurface(shape);
    Uint32* dst = (Uint32*)shape->pixels;
    int pitch = shape->pitch / 4;
    for (int y = 0; y < mask->height; ++y) {
        for (int x = 0; x < mask->width; ++x) {
            const uint8_t* p = &mask->pixels[((size_t)y * mask->width + x) * 4];
            dst[y * pitch + x] = SDL_MapSurfaceRGBA(shape, p[0], p[1], p[2], p[3]);
        }
    }
    SDL_UnlockSurface(shape);
    const bool applied = SDL_SetWindowShape(window_, shape);
    SDL_DestroySurface(shape);
    if (applied) shapeBackend_ = ShapeBackend::SdlFallback;
    else TTS_WARN("SDL window shape fallback failed: %s", SDL_GetError());
}

void SkinSurface::applyShapeFromImage(const ImagePtr& img) {
    if (!window_ || !img || !img->valid()) return;
    shapeSource_ = img;
    refreshWindowInputShape();
}

void SkinSurface::clearShape() {
    if (!window_) return;
    shapeSource_.reset();
#ifdef _WIN32
    if (layeredActive_) return;
#endif
    if (shapeBackend_ == ShapeBackend::Inactive) return;

    if (shapeBackend_ == ShapeBackend::NativeInput) {
        if (clearWindowInputShape(window_) == WindowInputShapeResult::Failed) {
            TTS_WARN("clearing native input shape failed");
        }
        shapeBackend_ = ShapeBackend::Inactive;
        return;
    }

    // SDL 3.4.2's X11 backend can crash on a NULL shape, so install a 1x1
    // *opaque* shape instead: the shape's alpha says which pixels belong to the
    // window, so "no shape" is fully opaque.  A fully transparent one would
    // mean "no pixel belongs to the window" and blank it out.
    SDL_Surface* shape = SDL_CreateSurface(1, 1, SDL_PIXELFORMAT_RGBA8888);
    if (!shape) return;
    Uint32 opaque = SDL_MapSurfaceRGBA(shape, 255, 255, 255, 255);
    SDL_memcpy(shape->pixels, &opaque, sizeof(opaque));
    SDL_SetWindowShape(window_, shape);
    SDL_DestroySurface(shape);
    shapeBackend_ = ShapeBackend::Inactive;
}

}  // namespace tts
