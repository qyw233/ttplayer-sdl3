#include "ui/Control.h"
#include "render/TextureStore.h"
#include <algorithm>
#include <cstring>

namespace tts {

namespace {
void drawImage(const RenderContext& ctx, const ImagePtr& img, const Rect& dst) {
    if (!ctx.renderer || !ctx.textures || !img || !dst.valid()) return;
    SDL_Texture* tex = ctx.textures->get(img);
    if (!tex) return;
    SDL_FRect d{(float)dst.x, (float)dst.y, (float)dst.w, (float)dst.h};
    SDL_RenderTexture(ctx.renderer, tex, nullptr, &d);
}
bool hasAlign(const std::string& a, const char* what) {
    std::string s = a;
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    return s.find(what) != std::string::npos;
}
}  // namespace

void ButtonControl::setElement(const SkinElement& e, const Rect& overrideBounds) {
    hovered_ = pressed_ = false;
    toggled_ = false;
    align_ = e.align;
    states_ = e.states;
    stateCount_ = e.stateCount;
    if (overrideBounds.valid()) {
        bounds = overrideBounds;
    } else {
        bounds = e.position;
        if (e.useFrameSizeForBounds && states_[0]) {
            bounds.w = std::max(bounds.w, states_[0]->width);
            bounds.h = std::max(bounds.h, states_[0]->height);
        }
        for (int i = 0; i < stateCount_; ++i) {
            if (states_[i]) {
                bounds.w = std::max(bounds.w, states_[i]->width);
                bounds.h = std::max(bounds.h, states_[i]->height);
            }
        }
    }
    if (bounds.w <= 0 || bounds.h <= 0) bounds = Rect();
}

int ButtonControl::currentState() const {
    if (!enabled) return 3;
    if (toggleable_ && toggled_ && usePressedForToggle_ && lockVisualWhenToggled_) return 2;
    if (pressed_) return 2;
    if (hovered_) return 1;
    if (toggleable_ && toggled_ && usePressedForToggle_) return 2;
    return 0;
}

void ButtonControl::render(const RenderContext& ctx) {
    if (!visible || !bounds.valid()) return;
    int state = currentState();
    if (state >= stateCount_) state = 0;
    ImagePtr img = (state >= 0 && state < 4) ? states_[state] : nullptr;
    if (!img) return;
    int dx = bounds.x, dy = bounds.y;
    if (hasAlign(align_, "center")) dx += (bounds.w - img->width) / 2;
    else if (hasAlign(align_, "right")) dx += bounds.w - img->width;
    if (hasAlign(align_, "bottom")) dy += bounds.h - img->height;
    drawImage(ctx, img, Rect(dx, dy, img->width, img->height));
}

bool ButtonControl::mouseDown(int x, int y, int button) {
    if (!contains(x, y) || button != 1) return false;
    pressed_ = true;
    hovered_ = true;
    return true;
}

bool ButtonControl::mouseUp(int x, int y, int button) {
    if (button != 1 || !pressed_) return false;
    pressed_ = false;
    bool inside = bounds.contains(x, y);
    if (inside) {
        if (toggleable_) {
            toggled_ = !toggled_;
            if (onToggled) onToggled(toggled_);
        }
        if (onClicked) onClicked();
    }
    return true;
}

void ButtonControl::mouseMotion(int x, int y) { hovered_ = bounds.contains(x, y); }
void ButtonControl::mouseLeave() { hovered_ = false; pressed_ = false; }

void SliderControl::setElement(const SkinElement& e) {
    dragging_ = hovered_ = false;
    bar_ = e.barImage;
    thumbs_ = e.thumbStates;
    fill_ = e.fillImage;
    vertical_ = e.vertical;
    bounds = e.position;
    if (bounds.w <= 0 || bounds.h <= 0) bounds = Rect();
}

void SliderControl::setValue(double v) {
    value_ = clampd(v, min_, max_);
}

void SliderControl::render(const RenderContext& ctx) {
    if (!visible || !bounds.valid()) return;
    double ratio = (max_ > min_) ? (value_ - min_) / (max_ - min_) : 0;
    ratio = clampd(ratio, 0.0, 1.0);

    if (bar_) {
        if (vertical_) {
            int xOff = (bounds.w - bar_->width) / 2;
            for (int y = 0; y < bounds.h; y += std::max(1, bar_->height)) {
                drawImage(ctx, bar_, Rect(bounds.x + xOff, bounds.y + y, bar_->width,
                                          std::min(bar_->height, bounds.h - y)));
            }
        } else {
            int yOff = (bounds.h - bar_->height) / 2;
            for (int x = 0; x < bounds.w; x += std::max(1, bar_->width)) {
                drawImage(ctx, bar_, Rect(bounds.x + x, bounds.y + yOff,
                                          std::min(bar_->width, bounds.w - x), bar_->height));
            }
        }
    }

    if (fill_) {
        if (vertical_) {
            int fillH = (int)(bounds.h * ratio);
            int srcY = std::max(0, fill_->height - fillH);
            int drawH = std::min(fillH, fill_->height);
            int yOff = (bounds.w - fill_->width) / 2;
            if (drawH > 0) {
                SDL_Texture* tex = ctx.textures->get(fill_);
                SDL_FRect src{(float)0, (float)srcY, (float)fill_->width, (float)drawH};
                SDL_FRect dst{(float)(bounds.x + yOff), (float)(bounds.y + bounds.h - fillH),
                              (float)fill_->width, (float)drawH};
                if (tex) SDL_RenderTexture(ctx.renderer, tex, &src, &dst);
            }
        } else {
            int fillW = (int)(bounds.w * ratio);
            int drawW = std::min(fillW, fill_->width);
            int yOff = (bounds.h - fill_->height) / 2;
            if (drawW > 0) {
                SDL_Texture* tex = ctx.textures->get(fill_);
                SDL_FRect src{(float)0, (float)0, (float)drawW, (float)fill_->height};
                SDL_FRect dst{(float)bounds.x, (float)(bounds.y + yOff),
                              (float)drawW, (float)fill_->height};
                if (tex) SDL_RenderTexture(ctx.renderer, tex, &src, &dst);
            }
        }
    }

    int state = 0;
    if (!enabled) state = 3;
    else if (dragging_) state = 2;
    else if (hovered_) state = 1;
    if (state > 0 && !thumbs_[state]) state = 0;
    ImagePtr thumb = thumbs_[state];
    if (thumb) {
        if (vertical_) {
            int pos = bounds.h - (int)(ratio * bounds.h) - thumb->height / 2;
            pos = clamp(pos, 0, bounds.h - thumb->height);
            drawImage(ctx, thumb, Rect(bounds.x + (bounds.w - thumb->width) / 2,
                                       bounds.y + pos, thumb->width, thumb->height));
        } else {
            int pos = (int)(ratio * bounds.w - thumb->width / 2.0);
            pos = clamp(pos, 0, bounds.w - thumb->width);
            drawImage(ctx, thumb, Rect(bounds.x + pos, bounds.y + (bounds.h - thumb->height) / 2,
                                       thumb->width, thumb->height));
        }
    }
}

double SliderControl::positionToValue(int pos) const {
    double ratio;
    if (vertical_) ratio = 1.0 - (double)pos / bounds.h;
    else ratio = (double)pos / bounds.w;
    ratio = clampd(ratio, 0.0, 1.0);
    return min_ + ratio * (max_ - min_);
}

int SliderControl::valueToPosition(double v) const {
    double ratio = (max_ > min_) ? (v - min_) / (max_ - min_) : 0;
    if (vertical_) return (int)((1.0 - ratio) * bounds.h);
    return (int)(ratio * bounds.w);
}

bool SliderControl::mouseDown(int x, int y, int button) {
    if (!contains(x, y) || button != 1) return false;
    dragging_ = true;
    setValue(positionToValue(vertical_ ? y - bounds.y : x - bounds.x));
    if (onPressed) onPressed();
    if (onValueChanged) onValueChanged(value_);
    return true;
}

bool SliderControl::mouseUp(int x, int y, int button) {
    if (button != 1 || !dragging_) return false;
    dragging_ = false;
    if (onReleased) onReleased();
    return true;
}

void SliderControl::mouseMotion(int x, int y) {
    hovered_ = bounds.contains(x, y);
    if (dragging_) {
        setValue(positionToValue(vertical_ ? y - bounds.y : x - bounds.x));
        if (onValueChanged) onValueChanged(value_);
    }
}

void SliderControl::mouseLeave() { hovered_ = false; dragging_ = false; }

uint64_t SliderControl::visualState() const {
    uint64_t h = Control::visualState();
    h = hashMix(h, (dragging_ ? 1ull : 0ull) | (hovered_ ? 2ull : 0ull) | (vertical_ ? 4ull : 0ull));
    // render() maps value_ through min_/max_, so all three participate.
    uint64_t bits = 0;
    std::memcpy(&bits, &value_, sizeof(bits));
    h = hashMix(h, bits);
    std::memcpy(&bits, &min_, sizeof(bits));
    h = hashMix(h, bits);
    std::memcpy(&bits, &max_, sizeof(bits));
    return hashMix(h, bits);
}

}  // namespace tts
