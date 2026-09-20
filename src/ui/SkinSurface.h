#pragma once
#include "core/Geometry.h"
#include "platform/WindowLayeredSurface.h"
#include "ui/Control.h"
#include "render/FontManager.h"
#include "render/TextureStore.h"
#include "skin/SkinTypes.h"
#include <SDL3/SDL.h>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>

namespace tts {

class WindowManager;

enum class WindowKind { Player, Equalizer, Playlist, Lyric };

namespace ResizeEdges {
inline constexpr int Left = 1;
inline constexpr int Top = 2;
inline constexpr int Right = 4;
inline constexpr int Bottom = 8;
}  // namespace ResizeEdges

// Builds a resized alpha image using the same nine-slice rules as
// drawNineGrid(). Used to keep a native input shape aligned after resize.
ImagePtr makeNineSliceImage(const ImagePtr& src, int dstW, int dstH,
                            const Rect& resizeRect, bool tile);

// Flushes window-geometry requests queued by SkinSurface::setPositionBatched().
// On backends without a batching path this is a no-op, because each request was
// already submitted through SDL.
void flushWindowGeometryRequests();

class SkinSurface {
public:
    SkinSurface(WindowKind kind, WindowManager* owner);
    virtual ~SkinSurface();

    SkinSurface(const SkinSurface&) = delete;
    SkinSurface& operator=(const SkinSurface&) = delete;

    // `utility` marks auxiliary windows: SDL keeps them out of the task bar and
    // the window list, so the four windows share the main window's single entry
    // (X11 _NET_WM_WINDOW_TYPE_UTILITY, Win32 WS_EX_TOOLWINDOW, macOS panel).
    bool create(const std::string& title, int w, int h, bool resizable, bool utility = false);
    void destroy();

    WindowKind kind() const { return kind_; }
    SDL_WindowID windowId() const { return windowId_; }
    SDL_Window* window() const { return window_; }
    SDL_Renderer* renderer() const { return renderer_; }
    TextureStore& textures() { return textures_; }
    RenderContext renderContext();
    FontManager* fontManager() const;

    bool visible() const { return visible_; }
    void setVisible(bool v);
#ifdef _WIN32
    // Initial Windows startup may prepare and present the complete first frame
    // while the HWND remains hidden.  Releasing the deferral applies the most
    // recent logical visibility exactly once.
    void setNativeShowDeferred(bool deferred);
    void handleWindowExposed();
#endif
    void setAlwaysOnTop(bool v);
    void raise();

    Rect geometry() const { return logicalGeometry_; }
    Rect systemGeometry() const;

    void setPosition(int x, int y);
    // Same as setPosition(), but a group move may queue several windows and
    // flush them together, so every window lands in the same compositor frame.
    // Callers must finish with flushWindowGeometryRequests().
    void setPositionBatched(int x, int y);
    void setSize(int w, int h);
    void handleWindowResized(int w, int h);
    // Position confirmation from the window system.  Without this the cached
    // x/y stay stale through a left/top resize or a drag, which made every
    // consumer of geometry() (notably the magnetic dead zone) alternate
    // between a fresh and a stale rect on consecutive frames.
    void handleWindowMoved(int x, int y);
    void syncToWindow();
    void invalidateUsableBounds() { hasCachedUsable_ = false; }
    // Window-local rectangle of the visible (non-fully-transparent) content.
    // Transparent-padded skins (e.g. "韩国小熊": playlist 504x352 shows only
    // 313x206; lyric 454x104 shows 421x77) have a window top-left that is not
    // the top-left of what the user sees.  Public so the drag debug can report
    // the content top-left.
    Rect contentRectLocal() const;
    void setGeometry(const Rect& r);
    int logicalWidth() const { return logicalW_; }
    int logicalHeight() const { return logicalH_; }

    virtual void applySkin(const SkinData& skin) = 0;
    virtual void onTick(uint32_t nowMs) {}
    virtual void render() = 0;
    virtual bool handleEvent(const SDL_Event& e) = 0;
    virtual int resizeEdgesAt(int x, int y) const { (void)x; (void)y; return 0; }
    virtual bool wantsResizeCursor(int x, int y) const { return resizeEdgesAt(x, y) != 0; }
    virtual bool wantsPointingHandAt(int x, int y) const { (void)x; (void)y; return false; }
    virtual bool wantsHorizontalResizeAt(int x, int y) const { (void)x; (void)y; return false; }
    virtual bool isResizing() const { return false; }
    virtual void updateUserResize(float globalX, float globalY) {
        (void)globalX;
        (void)globalY;
    }
    virtual void finishUserResize() {}
    virtual void beginUserDrag() {}
    virtual void finishUserDrag() {}

    void markDirty() { dirty_ = true; }
    bool needsRender() const { return dirty_; }
    bool saveScreenshot(const std::string& path);
    int countOpaquePixels();
    void present();

protected:
    void drawImage(const ImagePtr& img, const Rect& dst);
    void drawImageSrc(const ImagePtr& img, const Rect& src, const Rect& dst);
    void drawNineGrid(const ImagePtr& img, const Rect& dst, const Rect& resizeRect, bool tile);
    void drawRect(Rect r, Color c);
    void drawText(const std::string& utf8, const FontDesc& font, Color fg, Rect area,
                  int alignH = 0, int alignV = 1);
    void drawTextClipped(const std::string& utf8, const FontDesc& font, Color fg, Rect area,
                         int alignH = 0, int alignV = 1);

    Rect usableBoundsForWindow() const;
    // Window-local rectangle of the visible (non-fully-transparent) content.
    // Skins like "韩国小熊" pad the window with a large transparent border
    // (playlist 504x352 shows only 313x206; lyric 454x104 shows 421x77), so the
    // window's top-left is NOT the top-left of what the user can see.  This is
    // what the drag debug reports so the mouse-to-content offset is visible.
    // Interactive geometry session (drag/resize).  submitGeometry() only
    // *submits* the request and never blocks: confirmation arrives through
    // SDL_EVENT_WINDOW_RESIZED / SDL_EVENT_WINDOW_MOVED, or explicitly via
    // syncToWindow() when a caller really needs the confirmed geometry.
    void beginGeometrySession();
    void endGeometrySession();
    void submitGeometry(const Rect& r);
    void applyShapeFromImage(const ImagePtr& img);
    void clearShape();
    // False when native input shaping has been explicitly disabled for an A/B
    // comparison with TTPLAYER_NO_SHAPE.
    bool shapeSupported() const;
    bool resizable() const { return resizable_; }
    const SkinWindow* currentSkinWindow() const { return skinWindow_; }
    const SkinData* skinData() const { return skin_; }

    WindowManager* owner_ = nullptr;
    WindowKind kind_;
    SDL_Window* window_ = nullptr;
    SDL_Renderer* renderer_ = nullptr;
    TextureStore textures_;
    SDL_WindowID windowId_ = 0;
    bool visible_ = true;
#ifdef _WIN32
    bool nativeShowDeferred_ = false;
#endif
    bool resizable_ = false;
    bool softwareRenderer_ = false;
#ifdef _WIN32
    // CPU mode on Windows owns its renderer through this presenter instead of
    // letting SDL create one on the window; see WindowLayeredSurface.h.
    LayeredPresenter layered_;
    bool layeredActive_ = false;
#endif
    enum class ShapeBackend { Inactive, NativeInput, SdlFallback };
    ShapeBackend shapeBackend_ = ShapeBackend::Inactive;
    ImagePtr shapeSource_;
    bool mouseInside_ = false;
    bool dirty_ = true;
    int logicalW_ = 0;
    int logicalH_ = 0;
    // Size currently installed on the renderer via
    // SDL_SetRenderLogicalPresentation.  Kept separate from logicalW_/H_ so
    // repeated resize confirmations do not reconfigure the renderer (and do
    // not dirty the surface) when nothing actually changed.
    int rendererW_ = 0;
    int rendererH_ = 0;
    Rect logicalGeometry_{};
    // Last geometry handed to the window system.  Used to skip redundant
    // requests and, in syncToWindow(), as the target an explicit wait has to
    // observe.  Cleared once the backend confirms it.
    Rect lastSubmitted_{};
    bool inGeometrySession_ = false;
    // Work area of the display owning this window.  Refreshed at session
    // start and on display changes instead of once per mouse motion.
    mutable Rect cachedUsable_{};
    mutable bool hasCachedUsable_ = false;

    const SkinData* skin_ = nullptr;
    const SkinWindow* skinWindow_ = nullptr;

    // Cache for contentRectLocal(): recomputed only when the skin window changes.
    mutable Rect contentRectLocal_{};
    mutable bool hasContentRectLocal_ = false;
    mutable const SkinWindow* contentRectFor_ = nullptr;

private:
    // Rendered-text cache.  Without it every frame re-rasterized every string
    // with TTF and created/destroyed a texture for it, which dominated the
    // per-frame cost of the playlist and of the playing main window.  The key
    // covers everything that changes the pixels; the measured size is cached
    // too so the destination rectangle stays bit-identical to the uncached
    // path.
    struct TextCacheKey {
        std::string text;
        std::string family;
        int px = 0;
        uint32_t color = 0;
    };
    // Allocation-free lookup key: a cache hit must not copy the strings.
    struct TextCacheView {
        std::string_view text;
        std::string_view family;
        int px = 0;
        uint32_t color = 0;
    };
    struct TextCacheHash {
        using is_transparent = void;
        static size_t hash(std::string_view text, std::string_view family, int px,
                           uint32_t color) noexcept {
            size_t h = std::hash<std::string_view>()(text);
            h = (size_t)hashMix(h, std::hash<std::string_view>()(family));
            h = (size_t)hashMix(h, (uint64_t)(uint32_t)px);
            return (size_t)hashMix(h, color);
        }
        size_t operator()(const TextCacheKey& k) const noexcept {
            return hash(k.text, k.family, k.px, k.color);
        }
        size_t operator()(const TextCacheView& k) const noexcept {
            return hash(k.text, k.family, k.px, k.color);
        }
    };
    struct TextCacheEq {
        using is_transparent = void;
        static bool eq(std::string_view at, std::string_view af, int apx, uint32_t ac,
                       std::string_view bt, std::string_view bf, int bpx, uint32_t bc) {
            return apx == bpx && ac == bc && at == bt && af == bf;
        }
        bool operator()(const TextCacheKey& a, const TextCacheKey& b) const {
            return eq(a.text, a.family, a.px, a.color, b.text, b.family, b.px, b.color);
        }
        bool operator()(const TextCacheKey& a, const TextCacheView& b) const {
            return eq(a.text, a.family, a.px, a.color, b.text, b.family, b.px, b.color);
        }
        bool operator()(const TextCacheView& a, const TextCacheKey& b) const {
            return eq(a.text, a.family, a.px, a.color, b.text, b.family, b.px, b.color);
        }
    };
    struct TextCacheEntry {
        SDL_Texture* texture = nullptr;
        int w = 0;
        int h = 0;
        uint64_t used = 0;
    };
    static constexpr size_t kTextCacheCap = 192;

    SDL_Texture* cachedText(const std::string& utf8, const FontDesc& font, Color fg,
                            int& w, int& h);
    SDL_Texture* renderTextTexture(const std::string& utf8, const std::string& family,
                                   int px, Color fg, int& w, int& h);
    void clearTextCache();
    ImagePtr shapeImageForCurrentSize() const;
    void refreshWindowInputShape();

    std::unordered_map<TextCacheKey, TextCacheEntry, TextCacheHash, TextCacheEq> textCache_;
    uint64_t textCacheClock_ = 0;
};

}  // namespace tts
