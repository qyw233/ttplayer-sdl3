#pragma once
#include "ui/SkinSurface.h"
#include "ui/Control.h"
#include <array>
#include <memory>
#include <vector>

namespace tts {

class EqualizerWindowSurface : public SkinSurface {
public:
    explicit EqualizerWindowSurface(WindowManager* owner);

    void applySkin(const SkinData& skin) override;
    double preampForTest() const { return preamp_ ? preamp_->value() : 0.0; }
    double bandForTest(int i) const { return bands_[i] ? bands_[i]->value() : 0.0; }
    bool eqEnabledForTest() const { return eqEnabled_; }
    // True when the preamp and every band slider currently accept input.
    bool bandsAcceptInputForTest() const {
        if (preamp_ && !preamp_->enabled) return false;
        for (auto* band : bands_) {
            if (band && !band->enabled) return false;
        }
        return true;
    }
    void render() override;
    bool handleEvent(const SDL_Event& e) override;

private:
    void resetControls();
    Control* controlAt(int x, int y);
    void beginDrag(const SDL_MouseButtonEvent& b);
    uint64_t controlsVisualState() const;
    // Pushes eqEnabled_ onto the preamp/band sliders' `enabled` flags.
    void applyEqEnabledState();

    std::vector<std::unique_ptr<Control>> controls_;
    SkinElement titleElement_;
    ButtonControl* enabled_ = nullptr;
    SliderControl* preamp_ = nullptr;
    std::array<SliderControl*, 10> bands_{};
    bool eqEnabled_ = true;
};

}  // namespace tts
