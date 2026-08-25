#include "core/Log.h"
#include "ui/LyricWindowSurface.h"
#include "ui/WindowManager.h"
#include <SDL3/SDL_mouse.h>
#include <algorithm>
#include <cmath>

namespace tts {

namespace {
// Read once: this is consulted from the per-motion resize path.
bool resizeDebug() {
    static const bool on = getenv("TTPLAYER_RESIZE_DEBUG") != nullptr;
    return on;
}
}  // namespace

LyricWindowSurface::LyricWindowSurface(WindowManager* owner)
    : SkinSurface(WindowKind::Lyric, owner) {}

uint64_t LyricWindowSurface::controlsVisualState() const {
    uint64_t h = 0xcbf29ce484222325ull;
    if (closeButton_) h = hashMix(h, closeButton_->visualState());
    if (ontopButton_) h = hashMix(h, ontopButton_->visualState());
    return h;
}

Rect LyricWindowSurface::alignedRect(const Rect& base, const Rect& baseSize, const Rect& current,
                                     const std::string& align, const Rect& contentSize) const {
    Rect r = base;
    if (contentSize.valid()) r = Rect(base.x, base.y, contentSize.w, contentSize.h);
    std::string a = align;
    std::transform(a.begin(), a.end(), a.begin(), [](unsigned char c){ return (char)std::tolower(c); });
    if (a.find("center") != std::string::npos) r.x = (current.w - r.w) / 2;
    else if (a.find("right") != std::string::npos) {
        int rightMargin = baseSize.w - (base.x + base.w);
        r.x = current.w - rightMargin - r.w;
    }
    if (a.find("bottom") != std::string::npos) {
        int bottomMargin = baseSize.h - (base.y + base.h);
        r.y = current.h - bottomMargin - r.h;
    }
    return r;
}

void LyricWindowSurface::applySkin(const SkinData& skin) {
    skin_ = &skin;
    textures_.clear();
    skinWindow_ = &skin.lyricWindow;
    const SkinWindow& w = skin.lyricWindow;

    backgroundBase_ = w.background;
    baseSize_ = backgroundBase_ && backgroundBase_->valid()
        ? Rect(0, 0, backgroundBase_->width, backgroundBase_->height)
        : Rect(0, 0, 200, 100);
    resizeRect_ = w.resizeRect;
    resizeTile_ = w.resizeTile;
    close_ = ontop_ = lyric_ = title_ = {};
    closeButton_.reset();
    ontopButton_.reset();

    for (const auto& e : w.elements) {
        if (e.type == "lyric") lyric_ = e;
        else if (e.type == "title") title_ = e;
        else if (e.type == "close") close_ = e;
        else if (e.type == "ontop") ontop_ = e;
    }
    if (close_.position.valid()) {
        closeButton_ = std::make_unique<ButtonControl>();
        closeButton_->setElement(close_);
        closeButton_->onClicked = [this]{ owner_->setAuxVisible(WindowKind::Lyric, false); };
    }
    if (ontop_.position.valid()) {
        ontopButton_ = std::make_unique<ButtonControl>();
        ontopButton_->setElement(ontop_);
        ontopButton_->setToggleable(true);
        ontopButton_->setUsePressedForToggle(true);
        ontopButton_->setToggled(alwaysOnTop_);
        ontopButton_->onToggled = [this](bool on){
            alwaysOnTop_ = on;
            setAlwaysOnTop(on);
        };
    }

    setSize(std::max(baseSize_.w, logicalW_ > 0 ? logicalW_ : baseSize_.w),
            std::max(baseSize_.h, logicalH_ > 0 ? logicalH_ : baseSize_.h));
    // Keep pointer input out of the fully transparent padding in shaped skins.
    if (backgroundBase_ && backgroundBase_->valid()) applyShapeFromImage(backgroundBase_);
    setAlwaysOnTop(alwaysOnTop_);
    
    markDirty();
}

Rect LyricWindowSurface::lyricArea() const {
    Rect current(0, 0, logicalW_, logicalH_);
    if (!lyric_.position.valid()) return Rect(8, 28, current.w - 16, current.h - 36);
    int rightMargin = baseSize_.w - (lyric_.position.x + lyric_.position.w);
    int bottomMargin = baseSize_.h - (lyric_.position.y + lyric_.position.h);
    int w = std::max(1, current.w - lyric_.position.x - rightMargin);
    int h = std::max(1, current.h - lyric_.position.y - bottomMargin);
    return Rect(lyric_.position.x, lyric_.position.y, w, h);
}

Rect LyricWindowSurface::titleDrawRect() const {
    Rect content = title_.states[0] ? Rect(0, 0, title_.states[0]->width, title_.states[0]->height)
                                    : title_.position;
    return alignedRect(title_.position, baseSize_, Rect(0, 0, logicalW_, logicalH_),
                       title_.align, content);
}

void LyricWindowSurface::onTick(uint32_t nowMs) {
    tickAccum_ += nowMs;
    if (tickAccum_ > 500) tickAccum_ = 0;
}

void LyricWindowSurface::render() {
    if (!renderer_ || !skin_) return;
    SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 0);
    SDL_RenderClear(renderer_);

    if (backgroundBase_) {
        if (resizeRect_.valid() && (logicalW_ != baseSize_.w || logicalH_ != baseSize_.h)) {
            drawNineGrid(backgroundBase_, Rect(0, 0, logicalW_, logicalH_), resizeRect_, resizeTile_);
        } else {
            drawImage(backgroundBase_, Rect(0, 0, baseSize_.w, baseSize_.h));
        }
    } else {
        drawRect(Rect(0, 0, logicalW_, logicalH_), skin_->lyricConfig.bkgndColor);
    }

    if (title_.states[0]) drawImage(title_.states[0], titleDrawRect());

    Rect area = lyricArea();
    drawRect(area, skin_->lyricConfig.bkgndColor);
    FontDesc font = skin_->lyricConfig.font.hasValue ? skin_->lyricConfig.font
                                                      : FontDesc{"SimSun", 12, 400, true};
    static const std::vector<std::string> lines = {
        "千千静听 SDL3 皮肤系统", "没有音频播放，只验证界面", "多窗口吸附与九宫格缩放",
        "歌词窗口使用皮肤配色", "下一行是静态演示歌词", "感谢使用 TTPlayer SDL3"
    };
    int lineH = 20;
    if (fontManager()) {
        if (TTF_Font* f = fontManager()->font(font.family, font.pixelSize)) {
            lineH = TTF_GetFontLineSkip(f);
        }
    }
    int visible = std::max(1, area.h / lineH);
    int currentLine = 2;
    int start = currentLine - visible / 2;
    for (int i = start; i < start + visible; ++i) {
        int y = area.y + (i - start) * lineH;
        if (i < 0 || i >= (int)lines.size()) continue;
        bool cur = i == currentLine;
        drawTextClipped(lines[i], font,
                        cur ? skin_->lyricConfig.hilightColor : skin_->lyricConfig.textColor,
                        Rect(area.x, y, area.w, lineH), 1, 1);
    }

    RenderContext ctx = renderContext();
    if (closeButton_) {
        closeButton_->bounds = alignedRect(close_.position, baseSize_, Rect(0, 0, logicalW_, logicalH_),
            close_.align, close_.states[0] ? Rect(0, 0, close_.states[0]->width, close_.states[0]->height)
                                           : close_.position);
        closeButton_->render(ctx);
    }
    if (ontopButton_) {
        ontopButton_->bounds = alignedRect(ontop_.position, baseSize_, Rect(0, 0, logicalW_, logicalH_),
            ontop_.align, ontop_.states[0] ? Rect(0, 0, ontop_.states[0]->width, ontop_.states[0]->height)
                                           : ontop_.position);
        ontopButton_->render(ctx);
    }
}

int LyricWindowSurface::resizeEdgesAt(int x, int y) const {
    if (resizing_) return resizeEdges_;
    if (!resizeRect_.valid()) return 0;
    int edges = 0;
    if (x < 8) edges |= ResizeEdges::Left;
    if (x >= logicalW_ - 8 && x < logicalW_) edges |= ResizeEdges::Right;
    if (y < 8) edges |= ResizeEdges::Top;
    if (y >= logicalH_ - 8 && y < logicalH_) edges |= ResizeEdges::Bottom;
    return edges;
}

void LyricWindowSurface::beginDrag(const SDL_MouseButtonEvent& b) {
    float gx = (float)b.x, gy = (float)b.y;
    SDL_GetGlobalMouseState(&gx, &gy);
    owner_->beginWindowDrag(this, gx, gy);
}

void LyricWindowSurface::beginResize(const SDL_MouseButtonEvent& b) {
    resizeEdges_ = resizeEdgesAt((int)b.x, (int)b.y);
    if (resizeEdges_ == 0) return;
    resizing_ = true;
    resizeStart_ = {(float)b.x, (float)b.y};
    SDL_GetGlobalMouseState(&resizeStart_.x, &resizeStart_.y);
    resizeStartGeom_ = geometry();
    beginGeometrySession();
    owner_->beginResizeSession(this, resizeEdges_);
    if (resizeDebug()) {
        TTS_LOG("resize begin win=%s edges=%d local=%d,%d global=%.0f,%.0f geom=%d,%d %dx%d",
                SDL_GetWindowTitle(window_), resizeEdges_, (int)b.x, (int)b.y,
                resizeStart_.x, resizeStart_.y, resizeStartGeom_.x, resizeStartGeom_.y,
                resizeStartGeom_.w, resizeStartGeom_.h);
    }
}

void LyricWindowSurface::updateResize(float globalX, float globalY) {
    if (!resizing_) return;
    int dx = (int)std::lround(globalX - resizeStart_.x);
    int dy = (int)std::lround(globalY - resizeStart_.y);
    int x = resizeStartGeom_.x;
    int y = resizeStartGeom_.y;
    int w = resizeStartGeom_.w;
    int h = resizeStartGeom_.h;

    if (resizeEdges_ & ResizeEdges::Right) {
        w = std::max(baseSize_.w, resizeStartGeom_.w + dx);
    }
    if (resizeEdges_ & ResizeEdges::Left) {
        w = std::max(baseSize_.w, resizeStartGeom_.w - dx);
        x = resizeStartGeom_.x + resizeStartGeom_.w - w;
    }
    if (resizeEdges_ & ResizeEdges::Bottom) {
        h = std::max(baseSize_.h, resizeStartGeom_.h + dy);
    }
    if (resizeEdges_ & ResizeEdges::Top) {
        h = std::max(baseSize_.h, resizeStartGeom_.h - dy);
        y = resizeStartGeom_.y + resizeStartGeom_.h - h;
    }
    // Keep every edge inside the current display's usable work area.
    // Without this clamp X11/Wayland-X11 may move the whole window up when
    // the bottom edge is dragged past the screen/work-area bottom.
    Rect usable = usableBoundsForWindow();
    if (resizeEdges_ & ResizeEdges::Right) w = std::min(w, usable.x + usable.w - x);
    if (resizeEdges_ & ResizeEdges::Bottom) h = std::min(h, usable.y + usable.h - y);
    if (resizeEdges_ & ResizeEdges::Left && x < usable.x) {
        x = usable.x;
        w = resizeStartGeom_.x + resizeStartGeom_.w - x;
    }
    if (resizeEdges_ & ResizeEdges::Top && y < usable.y) {
        y = usable.y;
        h = resizeStartGeom_.y + resizeStartGeom_.h - y;
    }
    w = std::max(baseSize_.w, w);
    h = std::max(baseSize_.h, h);
    if (resizeDebug()) {
        TTS_LOG("resize move win=%s edges=%d global=%.0f,%.0f delta=%d,%d -> geom=%d,%d %dx%d (base=%dx%d usable=%d,%d %dx%d)",
                SDL_GetWindowTitle(window_), resizeEdges_, globalX, globalY, dx, dy, x, y, w, h,
                baseSize_.w, baseSize_.h, usable.x, usable.y, usable.w, usable.h);
    }
    Rect snapped = owner_->snapResizeGeometry(this, Rect(x, y, w, h),
                                               baseSize_.w, baseSize_.h);
    // Dirty is set by handleWindowResized() once the backend confirms a real
    // size change. Marking dirty on every motion request made the surface
    // render with an unconfirmed logical size.
    submitGeometry(snapped);
}

void LyricWindowSurface::endResize() {
    if (!resizing_) return;
    if (resizeDebug()) {
        TTS_LOG("resize end win=%s geom=%d,%d %dx%d", SDL_GetWindowTitle(window_),
                geometry().x, geometry().y, geometry().w, geometry().h);
    }
    resizing_ = false;
    endGeometrySession();
    owner_->endResizeSession(this);
    owner_->syncWindowGeometriesAfterResize();
    // Present the final geometry exactly once while the renderer and the
    // window system are already in sync.  Let the regular frame loop handle
    // any subsequent dirty surfaces instead of presenting the same frame two
    // or three times in a row on release.
    render();
    present();
}

bool LyricWindowSurface::handleEvent(const SDL_Event& e) {
    if (resizing_ && e.type == SDL_EVENT_MOUSE_MOTION) {
        float gx = 0, gy = 0;
        SDL_GetGlobalMouseState(&gx, &gy);
        updateResize(gx, gy);
        return true;
    }
    if (resizing_ && e.type == SDL_EVENT_MOUSE_BUTTON_UP && e.button.button == SDL_BUTTON_LEFT) {
        endResize();
        return true;
    }
    if (e.type == SDL_EVENT_MOUSE_MOTION) {
        if (owner_->isDragging()) return true;
        int x = (int)e.motion.x, y = (int)e.motion.y;
        const uint64_t before = controlsVisualState();
        if (closeButton_) closeButton_->mouseMotion(x, y);
        if (ontopButton_) ontopButton_->mouseMotion(x, y);
        if (controlsVisualState() != before) markDirty();
        return true;
    }
    if (e.type == SDL_EVENT_WINDOW_MOUSE_LEAVE) {
        const uint64_t before = controlsVisualState();
        if (closeButton_) closeButton_->mouseLeave();
        if (ontopButton_) ontopButton_->mouseLeave();
        if (controlsVisualState() != before) markDirty();
        return true;
    }
    if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN && e.button.button == SDL_BUTTON_RIGHT) {
        owner_->menus().open(MenuContext::LyricWindow, (int)e.button.x, (int)e.button.y, window_);
        return true;
    }
    if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN && e.button.button == SDL_BUTTON_LEFT) {
        int x = (int)e.button.x, y = (int)e.button.y;
        markDirty();
        if (wantsResizeCursor(x, y)) { beginResize(e.button); return true; }
        if (closeButton_ && closeButton_->contains(x, y)) { closeButton_->mouseDown(x, y, 1); return true; }
        if (ontopButton_ && ontopButton_->contains(x, y)) { ontopButton_->mouseDown(x, y, 1); return true; }
        beginDrag(e.button);
        return true;
    }
    if (e.type == SDL_EVENT_MOUSE_BUTTON_UP && e.button.button == SDL_BUTTON_LEFT) {
        int x = (int)e.button.x, y = (int)e.button.y;
        if (closeButton_) closeButton_->mouseUp(x, y, 1);
        if (ontopButton_) ontopButton_->mouseUp(x, y, 1);
        markDirty();
        return true;
    }
    return true;
}

}  // namespace tts
