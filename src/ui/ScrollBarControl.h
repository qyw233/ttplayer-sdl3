#pragma once
#include "ui/Control.h"
#include <array>
#include <functional>

namespace tts {

class ScrollBarControl : public Control {
public:
    void setElement(const SkinElement& e);
    void setRange(int minimum, int maximum);
    void setPageStep(int step);
    void setValue(int value);
    int value() const { return value_; }
    int widthHint() const;

    std::function<void(int)> onValueChanged;

    void render(const RenderContext& ctx) override;
    bool mouseDown(int x, int y, int button) override;
    bool mouseUp(int x, int y, int button) override;
    void mouseMotion(int x, int y) override;
    void mouseLeave() override;
    uint64_t visualState() const override {
        uint64_t h = Control::visualState();
        h = hashMix(h, (hoverTop_ ? 1ull : 0ull) | (hoverBottom_ ? 2ull : 0ull) |
                       (hoverThumb_ ? 4ull : 0ull) | (dragging_ ? 8ull : 0ull));
        h = hashMix(h, (uint64_t)(uint32_t)(pressedButton_ + 2));
        h = hashMix(h, (uint64_t)(uint32_t)value_);
        h = hashMix(h, (uint64_t)(uint32_t)minimum_);
        h = hashMix(h, (uint64_t)(uint32_t)maximum_);
        h = hashMix(h, (uint64_t)(uint32_t)pageStep_);
        // dragY_ is the thumb's continuous pixel position while dragging; fold it
        // in so the surface repaints as the thumb follows the mouse even when the
        // rounded value (and thus the list) has not changed yet.
        return hashMix(h, (uint64_t)(uint32_t)dragY_);
    }

    // True while the thumb is being dragged (keeps the drag alive across a
    // WINDOW_MOUSE_LEAVE and lets the surface avoid re-hitting the divider).
    bool isDragging() const { return dragging_; }

private:
    Rect topButtonRect() const;
    Rect bottomButtonRect() const;
    Rect trackRect() const;
    Rect thumbRect() const;
    const ImagePtr& buttonImage(int row, int state) const;
    const ImagePtr& thumbImage(int state) const;
    void stepBy(int delta);
    void setAndEmit(int v);

    SkinElement element_;
    std::array<std::array<ImagePtr, 3>, 2> buttonImages_;
    int minimum_ = 0, maximum_ = 0, value_ = 0, pageStep_ = 1;
    bool hoverTop_ = false, hoverBottom_ = false, hoverThumb_ = false;
    bool dragging_ = false;
    int pressedButton_ = -1;
    int dragOffset_ = 0;
    // Continuous thumb top-Y while dragging (decoupled from the integer value),
    // so a tiny range like maxScroll==1 still drags smoothly.
    int dragY_ = 0;
};

}  // namespace tts
