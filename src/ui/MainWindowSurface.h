#pragma once
#include "ui/SkinSurface.h"
#include "ui/Control.h"
#include <memory>
#include <string>
#include <vector>

namespace tts {

class MainWindowSurface : public SkinSurface {
public:
    explicit MainWindowSurface(WindowManager* owner);

    void applySkin(const SkinData& skin) override;
    void setAuxWindowToggleStates(bool lyric, bool equalizer, bool playlist);
    void onTick(uint32_t nowMs) override;
    void render() override;
    bool handleEvent(const SDL_Event& e) override;

    // Debug aid: shows the skin name in the window for a short while after a
    // skin switch.  Enabled by TTPLAYER_SKIN_HUD / TTPLAYER_DEBUG.
    static bool skinHudEnabled();
    void showSkinName(const std::string& name);

    bool fakePlayingForTest() const { return playing_; }
    int fakePositionForTest() const { return fakePosMs_; }
    float fakeVolumeForTest() const { return fakeMuted_ ? 0.0f : fakeVolume_; }
    // Measurement hook (TTPLAYER_FORCE_PLAY): starts the animation without a
    // click so playback CPU cost can be profiled deterministically.
    void setPlayingForTest(bool v) { playing_ = v; updatePlayPauseButtons(); markDirty(); }
    // Measurement hook (TTPLAYER_VISUAL_MODE): 0 spectrum, 1 scope, 2 cover,
    // 3 none.  Lets a profile isolate the cost of the visualisation itself.
    void setVisualModeForTest(int mode) {
        visualMode_ = mode & 3;
        scopeHistory_.clear();
        visualSignature_.clear();
        ++scopeRevision_;
        markDirty();
    }

private:
    void resetSkinControls();
    void createButtons(const SkinWindow& w);
    void createSliders(const SkinWindow& w);
    void updatePlayPauseButtons();
    int horizontalAlign(const std::string& align) const;
    void drawLedTime();
    void updateVisualData();
    // True when the quantized visualisation output differs from the frame that
    // is currently on screen.  The decay after stop keeps mutating the float
    // data long after it stops changing any pixel, so comparing the drawn
    // quantities (bar heights, peak rows, scope revision) is what allows the
    // window to go idle without changing a single pixel of the animation.
    bool visualOutputChanged();
    int visualBandCount(int width) const;
    uint64_t controlsVisualState() const;
    void drawSpectrum(const Rect& r);
    void drawBlurScope(const Rect& r);
    void drawVisual();
    void drawSkinNameHud();
    bool hitVisual(const SDL_MouseButtonEvent& b) const;
    Control* controlAt(int x, int y);
    void beginDrag(const SDL_MouseButtonEvent& b);

    std::vector<std::unique_ptr<Control>> controls_;
    ButtonControl* play_ = nullptr;
    ButtonControl* pause_ = nullptr;
    ButtonControl* mute_ = nullptr;
    ButtonControl* lyricBtn_ = nullptr;
    ButtonControl* eqBtn_ = nullptr;
    ButtonControl* playlistBtn_ = nullptr;
    SliderControl* progress_ = nullptr;
    SliderControl* volume_ = nullptr;

    SkinElement elemInfo_, elemLed_, elemStereo_, elemStatus_, elemVisual_, elemIcon_;
    ImagePtr ledDigits_;
    // Embedded TTPlayer logo, drawn at the <icon> element's position when the
    // skin does not provide an icon image (like the original TTPlayer does).
    ImagePtr defaultIcon_;

    bool playing_ = false;
    int fakePosMs_ = 0;
    int fakeDurationMs_ = 245000;
    bool showElapsed_ = true;
    int visualMode_ = 0;
    VisualConfig visualConfig_;
    std::vector<float> spectrumData_;
    std::vector<float> peakData_;
    std::vector<std::vector<float>> scopeHistory_;
    // Bumped whenever scopeHistory_ is modified, so visualOutputChanged() can
    // tell a static scope from a moving one without comparing every sample.
    uint32_t scopeRevision_ = 0;
    std::vector<uint32_t> visualSignature_;
    uint32_t visualAccumMs_ = 0;
    static constexpr int kScopeLength = 256;
    float fakeVolume_ = 60;
    bool fakeMuted_ = false;
    // Skin-name overlay (debug only): text plus its remaining lifetime.
    std::string skinHudText_;
    int skinHudRemainMs_ = 0;
};

}  // namespace tts
