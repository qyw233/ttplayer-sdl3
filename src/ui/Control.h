#pragma once
#include "core/Geometry.h"
#include "skin/SkinTypes.h"
#include <SDL3/SDL_render.h>
#include <array>
#include <functional>

namespace tts {

class TextureStore;
class FontManager;

// Cheap 64-bit mixer used to fold control state into one comparable value.
inline uint64_t hashMix(uint64_t h, uint64_t v) {
    h ^= v + 0x9E3779B97F4A7C15ull + (h << 6) + (h >> 2);
    return h;
}

struct RenderContext {
    SDL_Renderer* renderer = nullptr;
    TextureStore* textures = nullptr;
    FontManager* fonts = nullptr;
};

class Control {
public:
    virtual ~Control() = default;

    Rect bounds;
    bool visible = true;
    bool enabled = true;

    bool contains(int x, int y) const { return visible && enabled && bounds.contains(x, y); }
    virtual void render(const RenderContext&) {}
    virtual bool mouseDown(int x, int y, int button) { (void)x; (void)y; (void)button; return false; }
    virtual bool mouseUp(int x, int y, int button) { (void)x; (void)y; (void)button; return false; }
    virtual void mouseMotion(int x, int y) { (void)x; (void)y; }
    virtual void mouseLeave() {}

    // Folds everything render() reads into one value.  Surfaces compare it
    // around a pointer event and repaint only when the picture would actually
    // differ, which keeps hover handling free of unconditional repaints.
    virtual uint64_t visualState() const {
        uint64_t h = (visible ? 1ull : 0ull) | (enabled ? 2ull : 0ull);
        h = hashMix(h, (uint64_t)(uint32_t)bounds.x);
        h = hashMix(h, (uint64_t)(uint32_t)bounds.y);
        h = hashMix(h, (uint64_t)(uint32_t)bounds.w);
        h = hashMix(h, (uint64_t)(uint32_t)bounds.h);
        return h;
    }
};

class ButtonControl : public Control {
public:
    void setElement(const SkinElement& e, const Rect& overrideBounds = {});
    void setToggleable(bool v) { toggleable_ = v; }
    void setToggled(bool v) { toggled_ = v; }
    void setUsePressedForToggle(bool v) { usePressedForToggle_ = v; }
    void setLockVisualWhenToggled(bool v) { lockVisualWhenToggled_ = v; }
    bool toggled() const { return toggled_; }

    std::function<void()> onClicked;
    std::function<void(bool)> onToggled;

    void render(const RenderContext& ctx) override;
    bool mouseDown(int x, int y, int button) override;
    bool mouseUp(int x, int y, int button) override;
    void mouseMotion(int x, int y) override;
    void mouseLeave() override;
    uint64_t visualState() const override {
        // currentState() already folds enabled/pressed/hovered/toggled.
        return hashMix(Control::visualState(), (uint64_t)(currentState() + 1));
    }

private:
    int currentState() const;

    std::array<ImagePtr, 4> states_;
    int stateCount_ = 1;
    std::string align_;
    bool hovered_ = false;
    bool pressed_ = false;
    bool toggleable_ = false;
    bool toggled_ = false;
    bool usePressedForToggle_ = false;
    bool lockVisualWhenToggled_ = false;
};

class SliderControl : public Control {
public:
    void setElement(const SkinElement& e);
    void setVertical(bool v) { vertical_ = v; }
    void setRange(double min, double max) { min_ = min; max_ = max; }
    void setValue(double v);
    double value() const { return value_; }

    std::function<void(double)> onValueChanged;
    std::function<void()> onPressed;
    std::function<void()> onReleased;

    void render(const RenderContext& ctx) override;
    bool mouseDown(int x, int y, int button) override;
    bool mouseUp(int x, int y, int button) override;
    void mouseMotion(int x, int y) override;
    void mouseLeave() override;
    uint64_t visualState() const override;

private:
    double positionToValue(int pos) const;
    int valueToPosition(double v) const;

    ImagePtr bar_;
    std::array<ImagePtr, 4> thumbs_;
    ImagePtr fill_;
    bool vertical_ = false;
    double min_ = 0, max_ = 1, value_ = 0;
    bool dragging_ = false;
    bool hovered_ = false;
};

}  // namespace tts
