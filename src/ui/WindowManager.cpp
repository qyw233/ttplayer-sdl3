#include "ui/WindowManager.h"
#include "ui/DockManager.h"
#include "ui/MainWindowSurface.h"
#include "ui/EqualizerWindowSurface.h"
#include "ui/PlaylistWindowSurface.h"
#include "ui/LyricWindowSurface.h"
#include "ui/SkinSurface.h"
#include "ui/DefaultIcon.h"
#include "skin/SkinLoader.h"
#include "core/Log.h"
#include "core/RenderConfig.h"
#include <SDL3/SDL_mouse.h>
#include <SDL3/SDL_video.h>
#ifdef TTPLAYER_HAS_X11_CURSORS
#include <X11/Xcursor/Xcursor.h>
#endif
#include <algorithm>
#include <cstring>

namespace tts {

#ifdef TTPLAYER_HAS_X11_CURSORS
namespace {
const char* x11CursorName(int slot) {
    switch (slot) {
        // Use the canonical Xcursor names.  Many themes (including KDE's
        // aero-drop theme) do not provide the CSS-style ew/ns/nwse aliases.
        case 1: return "e-resize";
        case 2: return "n-resize";
        case 3: return "nw-resize";
        case 4: return "ne-resize";
        case 5: return "nw-resize";
        case 6: return "ne-resize";
        case 7: return "sw-resize";
        case 8: return "se-resize";
        case 9: return "hand2";
        default: return "left_ptr";
    }
}

SDL_Cursor* createSdlCursorFromXcursor(Display* display, const char* name) {
    if (!display || !name) return nullptr;
    XcursorImage* image = XcursorLibraryLoadImage(
        name, XcursorGetTheme(display), XcursorGetDefaultSize(display));
    if (!image || !image->pixels || image->width == 0 || image->height == 0) {
        if (image) XcursorImageDestroy(image);
        return nullptr;
    }

    // XcursorPixel and SDL_PIXELFORMAT_ARGB8888 use the same packed ARGB32
    // representation. SDL_CreateColorCursor copies the surface image.
    SDL_Surface* surface = SDL_CreateSurfaceFrom(
        (int)image->width, (int)image->height, SDL_PIXELFORMAT_ARGB8888,
        image->pixels, (int)image->width * (int)sizeof(XcursorPixel));
    SDL_Cursor* cursor = surface
        ? SDL_CreateColorCursor(surface, (int)image->xhot, (int)image->yhot)
        : nullptr;
    if (surface) SDL_DestroySurface(surface);
    XcursorImageDestroy(image);
    return cursor;
}
}  // namespace
#endif

namespace {
constexpr int kFallbackW = 275;
constexpr int kFallbackH = 116;
constexpr int kStackGap = 1;

// Debug switches are read once.  These are consulted from per-event code
// paths (cursor updates run for every mouse-motion event), and getenv() walks
// the whole environment on every call.
bool envOnce(const char* name) {
    return getenv(name) != nullptr;
}
bool cursorDebug() {
    static const bool on = envOnce("TTPLAYER_CURSOR_DEBUG");
    return on;
}
bool dragDebug() {
    static const bool on = envOnce("TTPLAYER_DRAG_DEBUG");
    return on;
}
// Diagnosing "the window I drag is not the one that moves": dump, on every
// drag move, the pointer position and the top-left corner of the window that
// actually moves.  Enabled by TTPLAYER_POS_DEBUG=1.
bool posDebug() {
    static const bool on = envOnce("TTPLAYER_POS_DEBUG");
    return on;
}
bool resizeDebug() {
    static const bool on = envOnce("TTPLAYER_RESIZE_DEBUG");
    return on;
}

const char* cursorSlotName(int slot) {
    switch (slot) {
        case 0: return "default";
        case 1: return "ew-resize";
        case 2: return "ns-resize";
        case 3: return "nwse-resize";
        case 4: return "nesw-resize";
        case 5: return "nw-resize";
        case 6: return "ne-resize";
        case 7: return "sw-resize";
        case 8: return "se-resize";
        case 9: return "pointer";
        default: return "invalid";
    }
}
}  // namespace

WindowManager::WindowManager() {
    dock_ = std::make_unique<DockManager>();
}

WindowManager::~WindowManager() { shutdown(); }

bool WindowManager::initialize() {
    if (!fonts_.init()) return false;
    menus_.initialize(&fonts_, [this](SDL_Window* window, bool force) {
        applyDefaultCursorToWindow(window, "menu", force);
    });
    menus_.setActionHandler(this);
    cursors_[CurDefault] = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_DEFAULT);
    cursors_[CurEW] = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_EW_RESIZE);
    cursors_[CurNS] = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_NS_RESIZE);
    cursors_[CurNWSE] = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_NWSE_RESIZE);
    cursors_[CurNESW] = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_NESW_RESIZE);
    cursors_[CurNW] = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_NW_RESIZE);
    cursors_[CurNE] = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_NE_RESIZE);
    cursors_[CurSW] = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_SW_RESIZE);
    cursors_[CurSE] = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_SE_RESIZE);
    cursors_[CurPointingHand] = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_POINTER);
#ifdef TTPLAYER_HAS_X11_CURSORS
    x11Display_ = XOpenDisplay(nullptr);
    if (x11Display_) {
        for (int i = 0; i < CurCount; ++i) {
            x11Cursors_[i] = XcursorLibraryLoadCursor(x11Display_, x11CursorName(i));
        }
        // SDL redraws its own current cursor whenever mouse focus changes.
        // Popup creation triggers that path, so its SDL cursor must use the
        // exact same themed image as our native X11 per-window cursor.
        if (SDL_Cursor* themedDefault =
                createSdlCursorFromXcursor(x11Display_, x11CursorName(CurDefault))) {
            SDL_DestroyCursor(cursors_[CurDefault]);
            cursors_[CurDefault] = themedDefault;
        }
        if (cursorDebug()) {
            TTS_LOG("x11 cursors default=%lu ew=%lu ns=%lu nwse=%lu nesw=%lu nw=%lu ne=%lu sw=%lu se=%lu",
                    (unsigned long)x11Cursors_[0], (unsigned long)x11Cursors_[1],
                    (unsigned long)x11Cursors_[2], (unsigned long)x11Cursors_[3],
                    (unsigned long)x11Cursors_[4], (unsigned long)x11Cursors_[5],
                    (unsigned long)x11Cursors_[6], (unsigned long)x11Cursors_[7],
                    (unsigned long)x11Cursors_[8]);
        }
    }
#endif
    // Keep SDL's focus-redraw state synchronized with the native default.
    // This matters for popup windows even though normal X11 surfaces use
    // per-window XDefineCursor calls below.
    if (cursors_[CurDefault]) SDL_SetCursor(cursors_[CurDefault]);
    player_ = std::make_unique<MainWindowSurface>(this);
    eq_ = std::make_unique<EqualizerWindowSurface>(this);
    playlist_ = std::make_unique<PlaylistWindowSurface>(this);
    lyric_ = std::make_unique<LyricWindowSurface>(this);

    bool ok = player_->create("TTPlayer", kFallbackW, kFallbackH, false) &&
              eq_->create("均衡器", kFallbackW, kFallbackH, false, true) &&
              playlist_->create("播放列表", kFallbackW, kFallbackH, true, true) &&
              lyric_->create("歌词秀", kFallbackW, kFallbackH, true, true);
    if (!ok) return false;
    TTS_LOG("renderer: %s (requested %s)",
            player_->renderer() ? SDL_GetRendererName(player_->renderer()) : "(none)",
            renderBackendDescription().c_str());

    // The auxiliary windows belong to the main window: this is the owner/
    // transient relationship the original TTPlayer establishes for every
    // auxiliary window (Qt setTransientParent).  The window manager then
    // guarantees the group stays stacked together with the auxiliary windows
    // above the main window, restores and minimises them as one unit, and
    // keeps them out of the task bar on most platforms.
    bindAuxWindowsToMain();

    // Give every native X11 window the themed default cursor immediately.
    // Otherwise it keeps X11's black core cursor until the first SDL cursor
    // update, which is visibly different from the desktop cursor on XWayland.
    applyCursorForSurface(player_.get(), CurDefault, "init");
    applyCursorForSurface(eq_.get(), CurDefault, "init");
    applyCursorForSurface(playlist_.get(), CurDefault, "init");
    applyCursorForSurface(lyric_.get(), CurDefault, "init");

    dock_->setMainWindow(player_.get());
    dock_->addSubWindow(eq_.get());
    dock_->addSubWindow(playlist_.get());
    dock_->addSubWindow(lyric_.get());
    return true;
}

void WindowManager::bindAuxWindowsToMain() {
    if (!player_ || !player_->window()) return;
    struct Aux { SkinSurface* surface; const char* name; };
    const Aux aux[] = {
        {eq_.get(), "equalizer"},
        {playlist_.get(), "playlist"},
        {lyric_.get(), "lyric"},
    };
    for (const Aux& a : aux) {
        if (!a.surface || !a.surface->window()) continue;
        if (!SDL_SetWindowParent(a.surface->window(), player_->window())) {
            TTS_WARN("SDL_SetWindowParent(%s) failed: %s", a.name, SDL_GetError());
        }
    }
}

void WindowManager::unbindAuxWindowsFromMain() {
    struct Aux { SkinSurface* surface; const char* name; };
    const Aux aux[] = {
        {eq_.get(), "equalizer"},
        {playlist_.get(), "playlist"},
        {lyric_.get(), "lyric"},
    };
    for (const Aux& a : aux) {
        // SDL destroys child windows together with their parent, so the
        // ownership must be released before the main window dies, or the
        // later explicit destroy of an auxiliary window double-frees it.
        if (a.surface && a.surface->window()) {
            SDL_SetWindowParent(a.surface->window(), nullptr);
        }
    }
}

void WindowManager::shutdown() {
    finishActiveResize();
    endWindowDrag();
    menus_.shutdown();
    // Release the owner relationship before the main window is destroyed:
    // SDL destroys child windows together with their parent.
    unbindAuxWindowsFromMain();
    for (int i = 0; i < CurCount; ++i) {
        if (cursors_[i]) SDL_DestroyCursor(cursors_[i]);
        cursors_[i] = nullptr;
    }
#ifdef TTPLAYER_HAS_X11_CURSORS
    if (x11Display_) XCloseDisplay(x11Display_);
    x11Display_ = nullptr;
#endif
    cursorWindowId_ = 0;
    cursorSlot_ = CurCount;
    player_.reset();
    eq_.reset();
    playlist_.reset();
    lyric_.reset();
    // The icon surface lives only as long as the windows (SDL may keep a
    // reference), so free it after they are destroyed.
    if (windowIcon_) SDL_DestroySurface(windowIcon_);
    windowIcon_ = nullptr;
    dock_.reset();
}

bool WindowManager::loadSkin(const std::string& path, std::string& error) {
    SkinData loaded;
    if (!loadSkinPackage(path, loaded, error)) return false;
    skin_ = std::move(loaded);
    skinPath_ = path;
    return true;
}

void WindowManager::applySkin() {
    player_->applySkin(skin_);
    eq_->applySkin(skin_);
    playlist_->applySkin(skin_);
    lyric_->applySkin(skin_);

    // Auxiliary windows with no skin background stay hidden.
    bool hasEq = skin_.equalizerWindow.background && skin_.equalizerWindow.background->valid();
    bool hasPl = skin_.playlistWindow.background && skin_.playlistWindow.background->valid();
    bool hasLy = skin_.lyricWindow.background && skin_.lyricWindow.background->valid();
    eq_->setVisible(hasEq && auxVisible(WindowKind::Equalizer));
    playlist_->setVisible(hasPl && auxVisible(WindowKind::Playlist));
    lyric_->setVisible(hasLy && auxVisible(WindowKind::Lyric));
    player_->setVisible(true);
    syncAuxToggleStates();

    dock_->clearAll();
    applyWindowIcon();
    setAllDirty();
}

// Builds one shared SDL_Surface from an RGBA image and sets it as the icon on
// every window (the whole software's icon, not per-window distinct icons).
// Each window is utility/transient except the main one, but they are the same
// app so they share a single icon.
void WindowManager::applyWindowIcon() {
    if (!player_ || !player_->window()) return;

    // Prefer the skin's <icon> image, else fall back to the embedded logo.
    ImagePtr iconImg;
    for (const auto& e : skin_.playerWindow.elements) {
        if (e.type == "icon" && e.states[0]) { iconImg = e.states[0]; break; }
    }
    if (!iconImg) {
        iconImg = decodeImage(kDefaultIconPng, kDefaultIconPngLen, "icon.png");
    }
    if (!iconImg || iconImg->width <= 0 || iconImg->height <= 0) return;

    SDL_Surface* surf = SDL_CreateSurface(iconImg->width, iconImg->height,
                                          SDL_PIXELFORMAT_RGBA32);
    if (!surf) {
        TTS_WARN("create icon surface failed: %s", SDL_GetError());
        return;
    }
    const int pitch = iconImg->width * 4;
    for (int y = 0; y < iconImg->height; ++y) {
        SDL_memcpy((uint8_t*)surf->pixels + (size_t)y * surf->pitch,
                   iconImg->pixels.data() + (size_t)y * pitch, pitch);
    }

    // Set the new icon first (so every window sees it), then release the old.
    SkinSurface* surfaces[] = {player_.get(), eq_.get(), playlist_.get(), lyric_.get()};
    for (SkinSurface* s : surfaces) {
        if (s && s->window()) SDL_SetWindowIcon(s->window(), surf);
    }
    if (windowIcon_) SDL_DestroySurface(windowIcon_);
    windowIcon_ = surf;
}

void WindowManager::onMenuAction(MenuContext context, MenuId id) {
    if (!playlist_) return;
    // Test-only actions that grow/shrink the fake data so the overflow-driven
    // scrollbars can be exercised.  Context disambiguates the left (tabs) vs
    // right (song list) panel.
    switch (context) {
        case MenuContext::PlaylistList:
            if (id == MenuId::PlaylistAddFakeItem) playlist_->addFakeSong();
            else if (id == MenuId::PlaylistDeleteFakeItem) playlist_->removeFakeSong();
            break;
        case MenuContext::PlaylistTabs:
            if (id == MenuId::PlaylistAddFakeItem) playlist_->addFakeTab();
            else if (id == MenuId::PlaylistDeleteFakeItem) playlist_->removeFakeTab();
            break;
        default:
            break;
    }
}

void WindowManager::layoutFromSkin(int playerX, int playerY) {
    const SkinWindow& pw = skin_.playerWindow;
    Rect playerSize = pw.background && pw.background->valid()
        ? Rect(0, 0, pw.background->width, pw.background->height)
        : Rect(0, 0, kFallbackW, kFallbackH);
    player_->setGeometry(Rect(playerX, playerY, playerSize.w, playerSize.h));

    const auto& layout = skin_.layoutConfig;
    Rect sidecarOrigin = layout.playerWindow.hasGeometry ? layout.playerWindow.geometry
                                                         : Rect(playerX, playerY, playerSize.w, playerSize.h);

    auto place = [&](SkinSurface* surf, const SkinWindow& w, const WindowLayout& l, const Rect& fallback) {
        Rect geo;
        if (l.hasGeometry) {
            geo = Rect(playerX + (l.geometry.x - sidecarOrigin.x),
                       playerY + (l.geometry.y - sidecarOrigin.y),
                       l.geometry.w, l.geometry.h);
        } else if (w.defaultPosition.valid()) {
            geo = Rect(playerX + w.defaultPosition.x, playerY + w.defaultPosition.y,
                       w.defaultPosition.w, w.defaultPosition.h);
        } else {
            geo = fallback;
        }
        Rect min = (w.background && w.background->valid())
            ? Rect(0, 0, w.background->width, w.background->height)
            : Rect(0, 0, 1, 1);
        // NOTE (tight-fit fix): a window with no resize_rect cannot scale its
        // background beyond the image's native size.  The layout position
        // (sidecar / <window> position) may declare a larger size than the
        // background — e.g. the "Media Player" (win11_mp) lyric window is
        // declared 416 tall but its background is only 246, leaving ~170px of
        // blank space.  The original TTPlayer fits such a window to the skin
        // content, so when there is no resize_rect we use the background (base)
        // size instead of inflating to the layout size.  Windows with a
        // resize_rect (nine-grid) still grow/shrink as usual.
        if (!w.resizeRect.valid()) {
            geo.w = min.w;
            geo.h = min.h;
        } else {
            geo.w = std::max(geo.w, min.w);
            geo.h = std::max(geo.h, min.h);
        }
        surf->setGeometry(geo);
    };

    Rect belowEq(playerX, playerY + playerSize.h + kStackGap, playerSize.w, 100);
    Rect belowPl = belowEq; belowPl.y += belowEq.h + kStackGap;
    Rect belowLy = belowPl; belowLy.y += belowPl.h + kStackGap;
    place(eq_.get(), skin_.equalizerWindow, layout.equalizerWindow, belowEq);
    place(playlist_.get(), skin_.playlistWindow, layout.playlistWindow, belowPl);
    place(lyric_.get(), skin_.lyricWindow, layout.lyricWindow, belowLy);


    bool hasEq = skin_.equalizerWindow.background && skin_.equalizerWindow.background->valid();
    bool hasPl = skin_.playlistWindow.background && skin_.playlistWindow.background->valid();
    bool hasLy = skin_.lyricWindow.background && skin_.lyricWindow.background->valid();
    bool wantEq = layout.equalizerWindow.hasVisible ? layout.equalizerWindow.visible : true;
    bool wantPl = layout.playlistWindow.hasVisible ? layout.playlistWindow.visible : true;
    bool wantLy = layout.lyricWindow.hasVisible ? layout.lyricWindow.visible : true;
    eq_->setVisible(hasEq && wantEq);
    playlist_->setVisible(hasPl && wantPl);
    lyric_->setVisible(hasLy && wantLy);
    syncAuxToggleStates();

    player_->raise();
    setAllDirty();
}

bool WindowManager::auxVisible(WindowKind kind) const {
    switch (kind) {
        case WindowKind::Equalizer: return eq_ && eq_->visible();
        case WindowKind::Playlist: return playlist_ && playlist_->visible();
        case WindowKind::Lyric: return lyric_ && lyric_->visible();
        default: return false;
    }
}

void WindowManager::syncAuxToggleStates() {
    if (player_) player_->setAuxWindowToggleStates(auxVisible(WindowKind::Lyric),
                                                   auxVisible(WindowKind::Equalizer),
                                                   auxVisible(WindowKind::Playlist));
}

void WindowManager::setAuxVisible(WindowKind kind, bool visible) {
    SkinSurface* s = nullptr;
    switch (kind) {
        case WindowKind::Equalizer: s = eq_.get(); break;
        case WindowKind::Playlist: s = playlist_.get(); break;
        case WindowKind::Lyric: s = lyric_.get(); break;
        default: return;
    }
    if (kind == WindowKind::Equalizer && !(skin_.equalizerWindow.background && skin_.equalizerWindow.background->valid())) return;
    if (kind == WindowKind::Playlist && !(skin_.playlistWindow.background && skin_.playlistWindow.background->valid())) return;
    if (kind == WindowKind::Lyric && !(skin_.lyricWindow.background && skin_.lyricWindow.background->valid())) return;
    if (s->visible() == visible) return;

    // Remember where the window was before it goes away, and put it back there
    // when it returns.  Re-mapping a window lets the window manager choose a
    // position again, so without this the window reappeared somewhere else.
    if (!visible) windowStates_.capture(*s);
    s->setVisible(visible);
    if (visible) windowStates_.restore(*s);
    windowStates_.capture(*s);
    // Rebuild relationships from the actual geometry but never move a window:
    // rebuildGraph() would snap every window again on each show/hide, which is
    // what scrambled the layout.
    dock_->rebuildGraphInPlace();
    syncAuxToggleStates();
    setAllDirty();
}

SkinSurface* WindowManager::surfaceForWindow(SDL_WindowID id) {
    if (player_ && player_->windowId() == id) return player_.get();
    if (eq_ && eq_->windowId() == id) return eq_.get();
    if (playlist_ && playlist_->windowId() == id) return playlist_.get();
    if (lyric_ && lyric_->windowId() == id) return lyric_.get();
    return nullptr;
}

void WindowManager::applyDefaultCursorToWindow(SDL_Window* window, const char* reason,
                                               bool force) {
    if (!window) return;
    // SDL_SetMouseFocus() redraws this cursor before it queues the popup enter
    // event. Make the SDL state authoritative instead of racing it from a
    // separate Xlib connection.
    if (cursors_[CurDefault]) SDL_SetCursor(cursors_[CurDefault]);
    const SDL_WindowID windowId = SDL_GetWindowID(window);
    if (!force && cursorWindowId_ == windowId && cursorSlot_ == CurDefault) {
        if (cursorDebug() && reason && strcmp(reason, "motion") != 0) {
            TTS_LOG("cursor menu apply skipped win=%u reason=%s cache=same",
                    (unsigned)windowId, reason);
        }
        return;
    }

#ifdef TTPLAYER_HAS_X11_CURSORS
    if (x11Display_ && x11Cursors_[CurDefault]) {
        const unsigned long xwin = (unsigned long)SDL_GetNumberProperty(
            SDL_GetWindowProperties(window), SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0);
        if (xwin) {
            XDefineCursor(x11Display_, (Window)xwin, x11Cursors_[CurDefault]);
            XFlush(x11Display_);
            cursorWindowId_ = windowId;
            cursorSlot_ = CurDefault;
            if (cursorDebug()) {
                TTS_LOG("cursor menu applied reason=%s backend=x11 win=%u xwin=%lu force=%d",
                        reason ? reason : "unknown", (unsigned)windowId, xwin,
                        force ? 1 : 0);
            }
            return;
        }
    }
#endif

    if (cursors_[CurDefault] && SDL_SetCursor(cursors_[CurDefault])) {
        cursorWindowId_ = windowId;
        cursorSlot_ = CurDefault;
    }
    if (cursorDebug()) {
        TTS_LOG("cursor menu applied reason=%s backend=sdl win=%u force=%d",
                reason ? reason : "unknown", (unsigned)windowId, force ? 1 : 0);
    }
}

void WindowManager::applyCursorForSurface(SkinSurface* surface, CursorSlot slot,
                                          const char* reason) {
    if (!surface || slot < CurDefault || slot >= CurCount) return;
    const SDL_WindowID windowId = surface->windowId();
    if (cursorWindowId_ == windowId && cursorSlot_ == slot) {
        if (cursorDebug() && reason && strcmp(reason, "motion") != 0) {
            TTS_LOG("cursor apply skipped reason=%s win=%s id=%u slot=%s cache=same",
                    reason, SDL_GetWindowTitle(surface->window()), (unsigned)windowId,
                    cursorSlotName(slot));
        }
        return;
    }

#ifdef TTPLAYER_HAS_X11_CURSORS
    if (x11Display_ && x11Cursors_[slot]) {
        const unsigned long xwin = (unsigned long)SDL_GetNumberProperty(
            SDL_GetWindowProperties(surface->window()), SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0);
        if (xwin) {
            XDefineCursor(x11Display_, (Window)xwin, x11Cursors_[slot]);
            // x11Display_ is a separate Xlib connection from SDL's.  Without
            // an explicit flush the cursor request may remain buffered until
            // shutdown, so edge cursors never become visible.
            XFlush(x11Display_);
            cursorWindowId_ = windowId;
            cursorSlot_ = slot;
            if (cursorDebug()) {
                TTS_LOG("cursor applied reason=%s backend=x11 win=%s id=%u xwin=%lu slot=%s cursor=%lu",
                        reason ? reason : "unknown", SDL_GetWindowTitle(surface->window()),
                        (unsigned)windowId, xwin, cursorSlotName(slot),
                        (unsigned long)x11Cursors_[slot]);
            }
            return;
        }
    }
#endif

    const bool applied = cursors_[slot] && SDL_SetCursor(cursors_[slot]);
    if (applied) {
        cursorWindowId_ = windowId;
        cursorSlot_ = slot;
    }
    if (cursorDebug()) {
        TTS_LOG("cursor applied reason=%s backend=sdl win=%s id=%u slot=%s ok=%d error=%s",
                reason ? reason : "unknown", SDL_GetWindowTitle(surface->window()),
                (unsigned)windowId, cursorSlotName(slot), applied ? 1 : 0,
                applied ? "" : SDL_GetError());
    }
}

void WindowManager::refreshCursorForSurface(SkinSurface* surface) {
    if (!surface || !surface->window()) return;
    float gx = 0, gy = 0;
    SDL_GetGlobalMouseState(&gx, &gy);
    int wx = 0, wy = 0;
    SDL_GetWindowPosition(surface->window(), &wx, &wy);
    updateCursorForSurfaceAt(surface, (int)(gx - wx), (int)(gy - wy), "refresh");
}

void WindowManager::updateCursorForSurfaceAt(SkinSurface* surface, int x, int y,
                                             const char* reason) {
    if (!surface) return;
    const int edges = surface->resizeEdgesAt(x, y);
    CursorSlot slot = CurDefault;
    const bool left = edges & ResizeEdges::Left;
    const bool top = edges & ResizeEdges::Top;
    const bool right = edges & ResizeEdges::Right;
    const bool bottom = edges & ResizeEdges::Bottom;
    if (left && top) slot = CurNW;
    else if (right && top) slot = CurNE;
    else if (left && bottom) slot = CurSW;
    else if (right && bottom) slot = CurSE;
    else if (left || right) slot = CurEW;
    else if (top || bottom) slot = CurNS;
    else if (surface->wantsHorizontalResizeAt(x, y)) slot = CurEW;
    else if (surface->wantsPointingHandAt(x, y)) slot = CurPointingHand;
    const bool changing = cursorWindowId_ != surface->windowId() || cursorSlot_ != slot;
    if (cursorDebug() &&
        (changing || !reason || strcmp(reason, "motion") != 0)) {
        TTS_LOG("cursor event=%s win=%s id=%u local=%d,%d logical=%dx%d edges=%d slot=%s previous_win=%u previous_slot=%s changing=%d",
                reason ? reason : "unknown", SDL_GetWindowTitle(surface->window()),
                (unsigned)surface->windowId(), x, y, surface->logicalWidth(),
                surface->logicalHeight(), edges, cursorSlotName(slot),
                (unsigned)cursorWindowId_, cursorSlotName(cursorSlot_), changing ? 1 : 0);
    }
    applyCursorForSurface(surface, slot, reason);
}

bool WindowManager::handleEvent(const SDL_Event& e) {
    if (e.type == SDL_EVENT_QUIT) return false;

    // Any display-layout change (including SDL_EVENT_DISPLAY_USABLE_BOUNDS_CHANGED)
    // invalidates the cached work areas the snap search and the resize clamp use.
    if ((e.type >= SDL_EVENT_DISPLAY_FIRST && e.type <= SDL_EVENT_DISPLAY_LAST) ||
        e.type == SDL_EVENT_WINDOW_DISPLAY_CHANGED) {
        invalidateDisplayCaches();
    }

    if (menus_.isOpen() && menus_.handleEvent(e)) return true;

    // A resize owns pointer motion until the left button is released. Do not
    // route by event.windowID here: capture can be lost when an X11 window is
    // reconfigured, and events outside the old bounds can carry windowID=0.
    if (resizingSurface_) {
        if (e.type == SDL_EVENT_MOUSE_MOTION) {
            // Only mark the session dirty.  updateInteractive() resolves the
            // pointer once per frame, so N queued motion events produce one
            // geometry request instead of N blocking ones.
            pendingResizeMotion_ = true;
            return true;
        }
        if (e.type == SDL_EVENT_MOUSE_BUTTON_UP && e.button.button == SDL_BUTTON_LEFT) {
            // The release event belongs to the resize session.  Consume it
            // here so the surface's normal mouse-up handler does not mark the
            // just-presented final frame dirty again (which caused a second
            // present immediately after release).
            finishActiveResize();
            return true;
        } else if (e.type == SDL_EVENT_WINDOW_FOCUS_LOST) {
            finishActiveResize();
        }
    }

    if (e.type == SDL_EVENT_MOUSE_BUTTON_UP && e.button.button == SDL_BUTTON_LEFT && dragging_) {
        endWindowDrag();
    }

    SDL_WindowID wid = 0;
    switch (e.type) {
        case SDL_EVENT_MOUSE_MOTION: wid = e.motion.windowID; break;
        case SDL_EVENT_MOUSE_WHEEL: wid = e.wheel.windowID; break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP: wid = e.button.windowID; break;
        case SDL_EVENT_WINDOW_MOUSE_ENTER:
        case SDL_EVENT_WINDOW_MOUSE_LEAVE: wid = e.window.windowID; break;
        case SDL_EVENT_WINDOW_EXPOSED:
        case SDL_EVENT_WINDOW_RESIZED:
        case SDL_EVENT_WINDOW_MOVED:
        case SDL_EVENT_WINDOW_FOCUS_GAINED:
        case SDL_EVENT_WINDOW_FOCUS_LOST: wid = e.window.windowID; break;
        default: break;
    }
    SkinSurface* surf = surfaceForWindow(wid);
    if (surf) {
        if (e.type == SDL_EVENT_MOUSE_MOTION) {
            updateCursorForSurfaceAt(surf, (int)e.motion.x, (int)e.motion.y, "motion");
        } else if (e.type == SDL_EVENT_WINDOW_MOUSE_ENTER) {
            // WINDOW_MOUSE_ENTER has no local coordinates. Query SDL's
            // current mouse position now that this window owns mouse focus,
            // so entering directly through a resize edge does not retain the
            // window's default arrow until a second motion event arrives.
            float mouseX = 0.0f, mouseY = 0.0f;
            SDL_GetMouseState(&mouseX, &mouseY);
            updateCursorForSurfaceAt(surf, (int)mouseX, (int)mouseY, "enter");
        } else if (e.type == SDL_EVENT_WINDOW_MOUSE_LEAVE) {
            // The desktop/SDL backend may replace the native cursor while the
            // pointer is outside our windows.  The cached slot then no longer
            // describes what is actually displayed.  Invalidate it so a
            // subsequent enter always re-applies the requested edge cursor.
            if (cursorDebug()) {
                TTS_LOG("cursor event=leave win=%s id=%u invalidate previous_win=%u previous_slot=%s",
                        SDL_GetWindowTitle(surf->window()), (unsigned)surf->windowId(),
                        (unsigned)cursorWindowId_, cursorSlotName(cursorSlot_));
            }
            cursorWindowId_ = 0;
            cursorSlot_ = CurCount;
        }
        if (e.type == SDL_EVENT_WINDOW_RESIZED) {
            surf->handleWindowResized(e.window.data1, e.window.data2);
            // A WINDOW_RESIZED notification may arrive after an interactive
            // resize session has already been closed. Rebuild the dock graph
            // in place here: re-establish relationships from the actual
            // geometry but never move another window, otherwise a late
            // ConfigureNotify after release can pull a neighbouring window
            // back and make it appear to float.
            if (!surf->isResizing()) dock_->rebuildGraphInPlace();
        } else if (e.type == SDL_EVENT_WINDOW_MOVED) {
            // Position confirmation. Without it the cached x/y stayed stale
            // for the whole gesture, which is what made left/top resizing and
            // dragging jitter against the magnetic dead zone.
            surf->handleWindowMoved(e.window.data1, e.window.data2);
        } else if (e.type == SDL_EVENT_WINDOW_EXPOSED) {
#ifdef _WIN32
            surf->handleWindowExposed();
#else
            surf->markDirty();
#endif
        }
        return surf->handleEvent(e);
    }
    return true;
}

void WindowManager::invalidateDisplayCaches() {
    if (dock_) dock_->invalidateScreenCache();
    if (player_) player_->invalidateUsableBounds();
    if (eq_) eq_->invalidateUsableBounds();
    if (playlist_) playlist_->invalidateUsableBounds();
    if (lyric_) lyric_->invalidateUsableBounds();
}

void WindowManager::beginWindowDrag(SkinSurface* surface, float globalX, float globalY) {
    if (!surface || dragging_) return;
    dragging_ = true;
    draggingSurface_ = surface;
    dragStartMouse_ = {globalX, globalY};
    dragStartGeom_ = surface->geometry();
    lastDragDelta_ = {0, 0};
    hasLastDragDelta_ = true;
    invalidateDisplayCaches();
    dock_->startDrag(surface);
    SDL_CaptureMouse(true);
    surface->beginUserDrag();
    if (dragDebug()) {
        TTS_LOG("drag begin win=%s mouse=%.0f,%.0f geom=%d,%d %dx%d",
                SDL_GetWindowTitle(surface->window()), globalX, globalY,
                dragStartGeom_.x, dragStartGeom_.y, dragStartGeom_.w, dragStartGeom_.h);
    }
}

void WindowManager::beginResizeSession(SkinSurface* surface, int edges) {
    if (!surface) return;
    if (resizingSurface_ && resizingSurface_ != surface) finishActiveResize();
    if (dragging_) endWindowDrag();
    resizingSurface_ = surface;
    pendingResizeMotion_ = false;
    invalidateDisplayCaches();
    dock_->startResize(surface, edges);
    const bool captured = SDL_CaptureMouse(true);
    if (resizeDebug()) {
        TTS_LOG("resize capture begin win=%s ok=%d error=%s",
                surface->window() ? SDL_GetWindowTitle(surface->window()) : "?",
                captured ? 1 : 0, captured ? "" : SDL_GetError());
    }
}

Rect WindowManager::snapResizeGeometry(SkinSurface* surface, const Rect& rawGeometry,
                                       int minWidth, int minHeight) {
    if (!surface || resizingSurface_ != surface) return rawGeometry;
    return dock_->resizeLeaderTo(rawGeometry, minWidth, minHeight);
}

void WindowManager::endResizeSession(SkinSurface* surface) {
    if (resizingSurface_ != surface) return;
    dock_->endResize(surface);
    resizingSurface_ = nullptr;
    pendingResizeMotion_ = false;
    const bool released = SDL_CaptureMouse(false);
    if (resizeDebug()) {
        TTS_LOG("resize capture end win=%s ok=%d error=%s",
                surface && surface->window() ? SDL_GetWindowTitle(surface->window()) : "?",
                released ? 1 : 0, released ? "" : SDL_GetError());
    }
}

void WindowManager::finishActiveResize() {
    SkinSurface* surface = resizingSurface_;
    if (!surface) return;
    // A release can arrive in the same batch as the last motion event. Resolve
    // that motion before closing the session so the final size is not lost.
    if (pendingResizeMotion_) {
        pendingResizeMotion_ = false;
        float gx = 0.0f, gy = 0.0f;
        SDL_GetGlobalMouseState(&gx, &gy);
        surface->updateUserResize(gx, gy);
    }
    surface->finishUserResize();
    // Defensive fallback for an incomplete surface implementation.
    if (resizingSurface_ == surface) endResizeSession(surface);
}

int WindowManager::snapThreshold() const {
    return dock_ ? dock_->snapThreshold() : 0;
}



void WindowManager::endWindowDrag() {
    if (!dragging_ || !draggingSurface_) return;
    // A button-up event can carry the last pointer position before the normal
    // frame update. Resolve it once before closing the magnetic drag session.
    updateDrag();
    if (dragDebug()) {
        TTS_LOG("drag end win=%s geom=%d,%d %dx%d",
                SDL_GetWindowTitle(draggingSurface_->window()),
                draggingSurface_->geometry().x, draggingSurface_->geometry().y,
                draggingSurface_->geometry().w, draggingSurface_->geometry().h);
    }
    dock_->endDrag(draggingSurface_);
    SDL_CaptureMouse(false);
    draggingSurface_->finishUserDrag();
    draggingSurface_ = nullptr;
    hasLastDragDelta_ = false;
    dragging_ = false;
    setAllDirty();
}

// One interactive geometry update per frame.  This is the only place that
// samples the pointer for drag/resize, so the number of window-system requests
// is bound by the frame rate instead of by the mouse event rate.
//
// The update is *poll driven*, not event driven: motion events can stop
// arriving in the middle of a gesture (the window is reconfigured under the
// pointer, the pointer leaves the old bounds, the grab is re-established), and
// an event-driven resize then freezes until the button is released.  A motion
// event only forces an extra update, which is what lets the headless tests
// drive a session without holding a real mouse button.
void WindowManager::updateInteractive() {
    if (resizingSurface_) {
        float gx = 0.0f, gy = 0.0f;
        const SDL_MouseButtonFlags buttons = SDL_GetGlobalMouseState(&gx, &gy);
        const bool buttonHeld = (buttons & SDL_BUTTON_LMASK) != 0;
        if (buttonHeld || pendingResizeMotion_) {
            pendingResizeMotion_ = false;
            resizingSurface_->updateUserResize(gx, gy);
        }
    }
    updateDrag();
}

void WindowManager::updateDrag() {
    if (!dragging_ || !draggingSurface_) return;
    float gx = 0, gy = 0;
    SDL_GetGlobalMouseState(&gx, &gy);
    int dx = (int)std::lround(gx - dragStartMouse_.x);
    int dy = (int)std::lround(gy - dragStartMouse_.y);
    if (hasLastDragDelta_ && lastDragDelta_.x == dx && lastDragDelta_.y == dy) return;
    lastDragDelta_ = {dx, dy};
    hasLastDragDelta_ = true;
    Rect target(dragStartGeom_.x + dx, dragStartGeom_.y + dy,
                dragStartGeom_.w, dragStartGeom_.h);
    if (dragDebug()) {
        TTS_LOG("drag move win=%s mouse=%.0f,%.0f delta=%d,%d target=%d,%d geom=%d,%d",
                SDL_GetWindowTitle(draggingSurface_->window()), gx, gy, dx, dy,
                target.x, target.y, draggingSurface_->geometry().x,
                draggingSurface_->geometry().y);
    }
    dock_->dragLeaderTo(target);
    if (posDebug()) {
        // Report where the window's *visible* (colored) content is, not just the
        // window rectangle: for transparent-padded skins they differ a lot.
        const Rect geom = draggingSurface_->geometry();
        const Rect content = draggingSurface_->contentRectLocal();
        TTS_LOG("pos_debug win=%s mouse=%.0f,%.0f "
                "winTopLeft=%d,%d (win=%dx%d) contentTopLeft=%d,%d (content=%dx%d) "
                "winToContentOffset=%d,%d",
                SDL_GetWindowTitle(draggingSurface_->window()), gx, gy,
                geom.x, geom.y, geom.w, geom.h,
                geom.x + content.x, geom.y + content.y, content.w, content.h,
                content.x, content.y);
    }
}

void WindowManager::tickAll(uint32_t deltaMs) {
    // Geometry is driven by updateInteractive(); this only detects a release
    // that never reached us as an event (lost capture / focus change).
    if (resizingSurface_) {
        float gx = 0.0f, gy = 0.0f;
        const SDL_MouseButtonFlags buttons = SDL_GetGlobalMouseState(&gx, &gy);
        if (!(buttons & SDL_BUTTON_LMASK)) finishActiveResize();
    }
    if (player_) player_->onTick(deltaMs);
    if (eq_) eq_->onTick(deltaMs);
    if (playlist_) playlist_->onTick(deltaMs);
    if (lyric_) lyric_->onTick(deltaMs);
}

void WindowManager::renderAll() {
    menus_.render();
    const bool renderPlayer = player_ && player_->visible() && player_->needsRender();
    const bool renderEq = eq_ && eq_->visible() && eq_->needsRender();
    const bool renderPlaylist = playlist_ && playlist_->visible() && playlist_->needsRender();
    const bool renderLyric = lyric_ && lyric_->visible() && lyric_->needsRender();

    if (renderPlayer) player_->render();
    if (renderEq) eq_->render();
    if (renderPlaylist) playlist_->render();
    if (renderLyric) lyric_->render();
    if (renderPlayer) player_->present();
    if (renderEq) eq_->present();
    if (renderPlaylist) playlist_->present();
    if (renderLyric) lyric_->present();
}

void WindowManager::setAllDirty() {
    if (player_) player_->markDirty();
    if (eq_) eq_->markDirty();
    if (playlist_) playlist_->markDirty();
    if (lyric_) lyric_->markDirty();
}

#ifdef _WIN32
void WindowManager::setNativeShowDeferred(bool deferred) {
    if (deferred) {
        if (player_) player_->setNativeShowDeferred(true);
        if (eq_) eq_->setNativeShowDeferred(true);
        if (playlist_) playlist_->setNativeShowDeferred(true);
        if (lyric_) lyric_->setNativeShowDeferred(true);
        return;
    }
    // Release owned utility windows first and the taskbar/owner window last.
    // This minimizes the interval in which the externally observable main HWND
    // is visible before Application performs its immediate cached repaint.
    if (eq_) eq_->setNativeShowDeferred(false);
    if (playlist_) playlist_->setNativeShowDeferred(false);
    if (lyric_) lyric_->setNativeShowDeferred(false);
    if (player_) player_->setNativeShowDeferred(false);
}
#endif

void WindowManager::setCursorForResize(int, int) {
    // Cursor switching is handled during mouse motion dispatch.
}

void WindowManager::syncWindowGeometriesAfterResize() {
    if (dragging_) return;
    if (player_) player_->syncToWindow();
    if (eq_) eq_->syncToWindow();
    if (playlist_) playlist_->syncToWindow();
    if (lyric_) lyric_->syncToWindow();
    // Update docking relationships based on the final resize geometry,
    // but do not move windows again (moving them here causes top edges
    // to jump when the bottom edge approaches a screen/work-area edge).
    dock_->rebuildGraphInPlace();
    captureWindowStates();
}

void WindowManager::minimizeAll() {
    if (player_) SDL_MinimizeWindow(player_->window());
    if (eq_ && eq_->visible()) SDL_MinimizeWindow(eq_->window());
    if (playlist_ && playlist_->visible()) SDL_MinimizeWindow(playlist_->window());
    if (lyric_ && lyric_->visible()) SDL_MinimizeWindow(lyric_->window());
}

void WindowManager::syncWindowGeometries() {
    if (dragging_) return;
    if (player_) player_->syncToWindow();
    if (eq_) eq_->syncToWindow();
    if (playlist_) playlist_->syncToWindow();
    if (lyric_) lyric_->syncToWindow();
    dock_->rebuildGraph();
    captureWindowStates();
}

void WindowManager::captureWindowStates() {
    if (player_) windowStates_.capture(*player_);
    if (eq_) windowStates_.capture(*eq_);
    if (playlist_) windowStates_.capture(*playlist_);
    if (lyric_) windowStates_.capture(*lyric_);
}

}  // namespace tts
