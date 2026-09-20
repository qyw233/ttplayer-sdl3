#pragma once
#include "core/Geometry.h"
#include "render/FontManager.h"
#include "skin/SkinTypes.h"
#include "ui/Menu.h"
#include "ui/SkinSurface.h"
#include "ui/WindowStateStore.h"
#include <SDL3/SDL.h>
#include <array>
#ifdef TTPLAYER_HAS_X11_CURSORS
#include <X11/Xlib.h>
#endif
#include <memory>

namespace tts {

class DockManager;
class MainWindowSurface;
class EqualizerWindowSurface;
class PlaylistWindowSurface;
class LyricWindowSurface;
class SkinSurface;

class WindowManager : public MenuActionHandler {
public:
    WindowManager();
    ~WindowManager();

    WindowManager(const WindowManager&) = delete;
    WindowManager& operator=(const WindowManager&) = delete;

    bool initialize();
    void shutdown();

    bool loadSkin(const std::string& path, std::string& error);
    void applySkin();
    void layoutFromSkin(int playerX, int playerY);
    // MenuActionHandler: routes playlist right-click menu commands (e.g. the
    // test 增加/删除假项目 actions) to the playlist surface.
    void onMenuAction(MenuContext context, MenuId id) override;
    // Sets the software/taskbar icon (same on every window) from the skin's
    // <icon> element, falling back to an embedded TTPlayer logo when the skin
    // has none.  Safe to call on every skin apply.
    void applyWindowIcon();

    bool handleEvent(const SDL_Event& e);
    // Applies at most one interactive geometry update (drag + resize) per
    // call. Resize remains frame paced; Windows also calls updateDrag() on a
    // separate input deadline. Mouse motion only marks
    // the session dirty so a backlog of motion events cannot turn into a
    // backlog of window-system requests.
    void updateInteractive();
    void updateDrag();
    void tickAll(uint32_t deltaMs);
    void renderAll();
    void setAllDirty();

    FontManager* fontManager() { return &fonts_; }
    MenuManager& menus() { return menus_; }

    // Apply the themed default cursor to a non-SkinSurface window (used by
    // menu popup windows; X11 otherwise exposes its black core cursor).
    void applyDefaultCursorToWindow(SDL_Window* window, const char* reason,
                                    bool force = false);
    // Re-evaluates the cursor for a surface at the current mouse position, so a
    // control that just appeared (e.g. a scrollbar) updates the cursor without
    // waiting for the mouse to move.
    void refreshCursorForSurface(SkinSurface* surface);
    const MenuManager& menus() const { return menus_; }
    SkinData& skin() { return skin_; }
    const SkinData& skin() const { return skin_; }
    std::string skinPath() const { return skinPath_; }

    MainWindowSurface* player() { return player_.get(); }
    EqualizerWindowSurface* equalizer() { return eq_.get(); }
    PlaylistWindowSurface* playlist() { return playlist_.get(); }
    LyricWindowSurface* lyric() { return lyric_.get(); }

    void setAuxVisible(WindowKind kind, bool visible);
    bool auxVisible(WindowKind kind) const;

    // Window drag session (called by surfaces for background dragging).
    void beginWindowDrag(SkinSurface* surface, float globalX, float globalY);
    void endWindowDrag();
    bool isDragging() const { return dragging_; }
    void beginResizeSession(SkinSurface* surface, int edges);
    Rect snapResizeGeometry(SkinSurface* surface, const Rect& rawGeometry,
                            int minWidth, int minHeight);
    void endResizeSession(SkinSurface* surface);
    void finishActiveResize();
    bool isResizing() const { return resizingSurface_ != nullptr; }
    int snapThreshold() const;

    void setCursorForResize(int x, int y);
    void syncWindowGeometries();
    void syncWindowGeometriesAfterResize();
#ifdef _WIN32
    // Keeps the native HWNDs hidden while their final sizes and first rendered
    // frames are prepared.  Logical visibility continues to update normally.
    void setNativeShowDeferred(bool deferred);
#endif
    // Owner/transient relationship between the auxiliary windows and the main
    // window (the original TTPlayer binds every auxiliary window to the main
    // one; the window manager then keeps the group stacked with the auxiliaries
    // above the main window and manages them as one unit).
    void bindAuxWindowsToMain();
    void unbindAuxWindowsFromMain();
    // Records every window's geometry/visibility into the state store.
    void captureWindowStates();
    const WindowStateStore& windowStates() const { return windowStates_; }
    void minimizeAll();
    void syncAuxToggleStates();

private:
    SkinSurface* surfaceForWindow(SDL_WindowID id);
    // Drops cached display work areas (dock snap search + resize clamp).
    void invalidateDisplayCaches();

    FontManager fonts_;
    MenuManager menus_;
    std::unique_ptr<DockManager> dock_;
    SkinData skin_;
    std::string skinPath_;
    // Where each window was the last time we looked, so hiding and re-showing
    // an auxiliary window does not lose its position.
    WindowStateStore windowStates_;

    std::unique_ptr<MainWindowSurface> player_;
    std::unique_ptr<EqualizerWindowSurface> eq_;
    std::unique_ptr<PlaylistWindowSurface> playlist_;
    std::unique_ptr<LyricWindowSurface> lyric_;

    enum CursorSlot {
        CurDefault = 0, CurEW, CurNS, CurNWSE, CurNESW,
        CurNW, CurNE, CurSW, CurSE, CurPointingHand, CurCount
    };
    void applyCursorForSurface(SkinSurface* surface, CursorSlot slot, const char* reason);
    void updateCursorForSurfaceAt(SkinSurface* surface, int x, int y, const char* reason);

    SDL_Cursor* cursors_[CurCount] = {};
#ifdef TTPLAYER_HAS_X11_CURSORS
    Display* x11Display_ = nullptr;
    Cursor x11Cursors_[CurCount] = {};
#endif
    SDL_WindowID cursorWindowId_ = 0;
    CursorSlot cursorSlot_ = CurCount;
    // Lives as long as the windows (SDL_SetWindowIcon may keep a reference);
    // replaced on each applyWindowIcon(), freed in shutdown().
    SDL_Surface* windowIcon_ = nullptr;
    SkinSurface* draggingSurface_ = nullptr;
    SkinSurface* resizingSurface_ = nullptr;
    bool pendingResizeMotion_ = false;
    FPoint dragStartMouse_{};
    Rect dragStartGeom_{};
    Point lastDragDelta_{};
    bool hasLastDragDelta_ = false;
    bool dragging_ = false;
};

}  // namespace tts
