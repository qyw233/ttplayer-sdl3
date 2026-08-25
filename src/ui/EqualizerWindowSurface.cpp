#include "ui/EqualizerWindowSurface.h"
#include "ui/WindowManager.h"
#include <SDL3/SDL_mouse.h>
#include <algorithm>
#include <cctype>
#include <cmath>

namespace tts {

EqualizerWindowSurface::EqualizerWindowSurface(WindowManager* owner)
    : SkinSurface(WindowKind::Equalizer, owner) {}

uint64_t EqualizerWindowSurface::controlsVisualState() const {
    uint64_t h = 0xcbf29ce484222325ull;
    for (const auto& c : controls_) h = hashMix(h, c->visualState());
    return h;
}

void EqualizerWindowSurface::resetControls() {
    controls_.clear();
    enabled_ = nullptr;
    preamp_ = nullptr;
    bands_.fill(nullptr);
    titleElement_ = {};
}

void EqualizerWindowSurface::applySkin(const SkinData& skin) {
    resetControls();
    textures_.clear();
    skin_ = &skin;
    skinWindow_ = &skin.equalizerWindow;
    const SkinWindow& w = skin.equalizerWindow;

    for (const auto& e : w.elements) {
        if (e.type == "title") titleElement_ = e;
        if (!e.position.valid()) continue;
        if (e.type == "close") {
            auto b = std::make_unique<ButtonControl>();
            b->setElement(e);
            b->onClicked = [this]{ if (owner_) owner_->setAuxVisible(WindowKind::Equalizer, false); };
            controls_.push_back(std::move(b));
        } else if (e.type == "enabled") {
            auto b = std::make_unique<ButtonControl>();
            b->setElement(e);
            b->setToggleable(true);
            b->setUsePressedForToggle(true);
            b->setLockVisualWhenToggled(true);
            b->setToggled(eqEnabled_);
            b->onToggled = [this](bool on){
                eqEnabled_ = on;
                applyEqEnabledState();
                markDirty();
            };

            enabled_ = b.get();
            controls_.push_back(std::move(b));
        } else if (e.type == "profile" || e.type == "reset") {
            auto b = std::make_unique<ButtonControl>();
            b->setElement(e);
            if (e.type == "reset") b->onClicked = [this]{
                for (auto* s : bands_) if (s) s->setValue(0);
                if (preamp_) preamp_->setValue(0);
                markDirty();
            };
            controls_.push_back(std::move(b));
        } else if (e.type == "preamp" || e.type == "balance" ||
                   e.type == "surround" || e.type == "eqfactor") {
            int count = (e.type == "eqfactor") ? 10 : 1;
            int interval = std::max(0, w.eqInterval);
            for (int i = 0; i < count; ++i) {
                auto s = std::make_unique<SliderControl>();
                s->setElement(e);
                if (e.type == "preamp" || e.type == "eqfactor") s->setVertical(true);
                if (e.type == "preamp") s->setRange(-12, 12);
                else if (e.type == "balance") s->setRange(-100, 100);
                else if (e.type == "surround") s->setRange(0, 100);
                else s->setRange(-12, 12);
                if (count > 1) {
                    Rect r = s->bounds;
                    r.x += i * (r.w + interval);
                    s->bounds = r;
                }
                SliderControl* raw = s.get();
                controls_.push_back(std::move(s));
                if (e.type == "preamp") preamp_ = raw;
                else if (e.type == "eqfactor") bands_[i] = raw;
            }
        }
    }

    if (w.background && w.background->valid()) {
        setSize(w.background->width, w.background->height);
        applyShapeFromImage(w.background);
    } else {
        setSize(275, 116);
        clearShape();
    }
    // Controls exist now: make their enabled state match the equalizer switch.
    applyEqEnabledState();
    markDirty();
}

Control* EqualizerWindowSurface::controlAt(int x, int y) {
    for (auto& c : controls_) if (c->contains(x, y)) return c.get();
    return nullptr;
}

void EqualizerWindowSurface::beginDrag(const SDL_MouseButtonEvent& b) {
    float gx = (float)b.x, gy = (float)b.y;
    SDL_GetGlobalMouseState(&gx, &gy);
    owner_->beginWindowDrag(this, gx, gy);
}

bool EqualizerWindowSurface::handleEvent(const SDL_Event& e) {
    if (e.type == SDL_EVENT_MOUSE_MOTION) {
        // See MainWindowSurface: no hover work and no repaint while the window
        // itself is being dragged, and no repaint when nothing visually moved.
        if (owner_->isDragging()) return true;
        int x = (int)e.motion.x, y = (int)e.motion.y;
        const uint64_t before = controlsVisualState();
        for (auto& c : controls_) c->mouseMotion(x, y);
        if (controlsVisualState() != before) markDirty();
        return true;
    }
    if (e.type == SDL_EVENT_WINDOW_MOUSE_LEAVE) {
        const uint64_t before = controlsVisualState();
        for (auto& c : controls_) c->mouseLeave();
        if (controlsVisualState() != before) markDirty();
        return true;
    }
    if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN && e.button.button == SDL_BUTTON_RIGHT) {
        owner_->menus().open(MenuContext::EqualizerPreset, (int)e.button.x, (int)e.button.y, window_);
        return true;
    }
    if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN && e.button.button == SDL_BUTTON_LEFT) {
        int x = (int)e.button.x, y = (int)e.button.y;
        markDirty();
        if (Control* c = controlAt(x, y)) { c->mouseDown(x, y, 1); return true; }
        beginDrag(e.button);
        return true;
    }
    if (e.type == SDL_EVENT_MOUSE_BUTTON_UP && e.button.button == SDL_BUTTON_LEFT) {
        int x = (int)e.button.x, y = (int)e.button.y;
        for (auto& c : controls_) c->mouseUp(x, y, 1);
        markDirty();
        return true;
    }
    return true;
}

void EqualizerWindowSurface::render() {
    if (!renderer_) return;
    SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 0);
    SDL_RenderClear(renderer_);
    if (skin_ && skin_->equalizerWindow.background) {
        const auto& bg = skin_->equalizerWindow.background;
        drawImage(bg, Rect(0, 0, bg->width, bg->height));
    } else {
        drawRect(Rect(0, 0, logicalW_, logicalH_), Color(0, 0, 0, 255));
    }
    if (titleElement_.position.valid() && titleElement_.states[0]) {
        const auto& title = titleElement_.states[0];
        Rect dst(titleElement_.position.x, titleElement_.position.y,
                 title->width, title->height);
        std::string align = titleElement_.align;
        std::transform(align.begin(), align.end(), align.begin(),
                       [](unsigned char c) { return (char)std::tolower(c); });
        if (align.find("center") != std::string::npos) {
            dst.x = (logicalW_ - dst.w) / 2;
        } else if (align.find("right") != std::string::npos) {
            const int baseWidth = skin_->equalizerWindow.background
                ? skin_->equalizerWindow.background->width : logicalW_;
            const int rightMargin = baseWidth
                - (titleElement_.position.x + titleElement_.position.w);
            dst.x = logicalW_ - rightMargin - dst.w;
        }
        if (align.find("bottom") != std::string::npos) {
            const int baseHeight = skin_->equalizerWindow.background
                ? skin_->equalizerWindow.background->height : logicalH_;
            const int bottomMargin = baseHeight
                - (titleElement_.position.y + titleElement_.position.h);
            dst.y = logicalH_ - bottomMargin - dst.h;
        }
        drawImage(title, dst);
    }
    RenderContext ctx = renderContext();
    for (auto& c : controls_) c->render(ctx);
}

// The equalizer on/off state drives whether the preamp and the ten band
// sliders accept input.  It must be applied whenever the state changes -- doing
// it inside render() only ever disabled them (there was no path back to
// enabled), so after switching the equalizer off once the sliders stayed dead
// until the controls were recreated by a skin change or a restart.
void EqualizerWindowSurface::applyEqEnabledState() {
    if (preamp_) preamp_->enabled = eqEnabled_;
    for (auto* band : bands_) {
        if (band) band->enabled = eqEnabled_;
    }
}

}  // namespace tts
