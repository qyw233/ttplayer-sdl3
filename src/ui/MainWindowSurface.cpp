#include "ui/MainWindowSurface.h"
#include "ui/WindowManager.h"
#include "ui/DefaultIcon.h"
#include "skin/SkinLoader.h"
#include <SDL3/SDL_mouse.h>
#include <algorithm>
#include <cmath>
#ifdef _WIN32
#include "platform/WindowsVisualBatch.h"
#endif

namespace tts {

namespace {
Color mixColor(const Color& a, const Color& b, float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    auto mix = [t](uint8_t x, uint8_t y) {
        return (uint8_t)std::lround((float)x + ((float)y - (float)x) * t);
    };
    return Color(mix(a.r, b.r), mix(a.g, b.g), mix(a.b, b.b), 255);
}

Color spectrumColorAt(const VisualConfig& cfg, float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    if (t < 0.5f) return mixColor(cfg.spectrumBtmColor, cfg.spectrumMidColor, t * 2.0f);
    return mixColor(cfg.spectrumMidColor, cfg.spectrumTopColor, (t - 0.5f) * 2.0f);
}

int scopeHistoryLimit(const VisualConfig& cfg) {
    return std::clamp(cfg.blurSpeed + 1, 1, 8);
}

constexpr int kSkinHudDurationMs = 2500;

// Scale `img` to fit inside `dst` by its shorter edge, preserving aspect ratio,
// anchored at the rect's top-left (not centered).  The icon keeps the skin's
// exact position and is never distorted or spilling over text below it.
Rect fitRect(const ImagePtr& img, const Rect& dst) {
    if (!img || !dst.valid()) return dst;
    const double scale = std::min((double)dst.w / (double)img->width,
                                  (double)dst.h / (double)img->height);
    if (scale <= 0) return dst;
    const int w = std::max(1, (int)std::lround(img->width * scale));
    const int h = std::max(1, (int)std::lround(img->height * scale));
    return Rect(dst.x, dst.y, w, h);
}
}  // namespace

MainWindowSurface::MainWindowSurface(WindowManager* owner)
    : SkinSurface(WindowKind::Player, owner) {}

void MainWindowSurface::resetSkinControls() {
    controls_.clear();
    play_ = pause_ = mute_ = nullptr;
    lyricBtn_ = eqBtn_ = playlistBtn_ = nullptr;
    progress_ = volume_ = nullptr;
    elemInfo_ = elemLed_ = elemStereo_ = elemStatus_ = elemVisual_ = elemIcon_ = {};
    ledDigits_ = nullptr;
}

int MainWindowSurface::horizontalAlign(const std::string& align) const {
    std::string a = align;
    std::transform(a.begin(), a.end(), a.begin(), [](unsigned char c){ return (char)std::tolower(c); });
    if (a.find("center") != std::string::npos) return 1;
    if (a.find("right") != std::string::npos) return 2;
    return 0;
}

void MainWindowSurface::createButtons(const SkinWindow& w) {
    auto make = [&](const std::string& type) -> ButtonControl* {
        const SkinElement* e = w.find(type);
        if (!e || !e->position.valid()) return nullptr;
        auto b = std::make_unique<ButtonControl>();
        b->setElement(*e);
        ButtonControl* raw = b.get();
        controls_.push_back(std::move(b));
        return raw;
    };

    play_ = make("play");
    pause_ = make("pause");
    if (ButtonControl* b = make("stop"))
        b->onClicked = [this]{ playing_ = false; fakePosMs_ = 0; updatePlayPauseButtons(); markDirty(); };
    if (ButtonControl* b = make("prev"))
        b->onClicked = [this]{ fakePosMs_ = 0; markDirty(); };
    if (ButtonControl* b = make("next"))
        b->onClicked = [this]{ fakePosMs_ = 0; markDirty(); };
    make("open");
    mute_ = make("mute");
    if (mute_) {
        mute_->setToggleable(true);
        mute_->setUsePressedForToggle(true);
        mute_->setToggled(fakeMuted_);
        mute_->onToggled = [this](bool m){ fakeMuted_ = m; markDirty(); };
    }
    lyricBtn_ = make("lyric");
    eqBtn_ = make("equalizer");
    playlistBtn_ = make("playlist");
    make("minimode");
    if (ButtonControl* b = make("minimize"))
        b->onClicked = [this]{ owner_->minimizeAll(); };
    if (ButtonControl* b = make("exit"))
        b->onClicked = [this]{
            SDL_Event q{}; q.type = SDL_EVENT_QUIT; SDL_PushEvent(&q);
        };

    if (play_) play_->onClicked = [this]{ playing_ = !playing_; updatePlayPauseButtons(); markDirty(); };
    if (pause_) pause_->onClicked = [this]{ playing_ = !playing_; updatePlayPauseButtons(); markDirty(); };

    auto setToggle = [&](ButtonControl* b, WindowKind k) {
        if (!b) return;
        b->setToggleable(true);
        b->setUsePressedForToggle(true);
        b->setToggled(owner_->auxVisible(k));
        b->onToggled = [this,k](bool v){ owner_->setAuxVisible(k, v); };
    };
    setToggle(lyricBtn_, WindowKind::Lyric);
    setToggle(eqBtn_, WindowKind::Equalizer);
    setToggle(playlistBtn_, WindowKind::Playlist);
}

void MainWindowSurface::createSliders(const SkinWindow& w) {
    if (const SkinElement* e = w.find("progress")) {
        if (e->position.valid()) {
            auto s = std::make_unique<SliderControl>();
            s->setElement(*e);
            s->setRange(0, fakeDurationMs_);
            s->setValue(0);
            s->onValueChanged = [this](double v){ fakePosMs_ = (int)v; markDirty(); };
            progress_ = s.get();
            controls_.push_back(std::move(s));
        }
    }
    if (const SkinElement* e = w.find("volume")) {
        if (e->position.valid()) {
            auto s = std::make_unique<SliderControl>();
            s->setElement(*e);
            s->setRange(0, 100);
            s->setValue(fakeVolume_);
            s->onValueChanged = [this](double v){ fakeVolume_ = (float)v; markDirty(); };
            volume_ = s.get();
            controls_.push_back(std::move(s));
        }
    }
}

void MainWindowSurface::applySkin(const SkinData& skin) {
    resetSkinControls();
    textures_.clear();
    skin_ = &skin;
    skinWindow_ = &skin.playerWindow;
    visualConfig_ = skin.visualConfig;
    spectrumData_.clear();
    peakData_.clear();
    scopeHistory_.clear();
    visualSignature_.clear();
    ++scopeRevision_;
    visualAccumMs_ = 0;
    const SkinWindow& w = skin.playerWindow;
    createButtons(w);
    createSliders(w);

    for (const auto& e : w.elements) {
        if (e.type == "info") elemInfo_ = e;
        else if (e.type == "led") { elemLed_ = e; ledDigits_ = e.states[0]; }
        else if (e.type == "stereo") elemStereo_ = e;
        else if (e.type == "status") elemStatus_ = e;
        else if (e.type == "visual") elemVisual_ = e;
        else if (e.type == "icon") elemIcon_ = e;
    }

    if (w.background && w.background->valid()) {
        setSize(w.background->width, w.background->height);
        applyShapeFromImage(w.background);
    } else {
        setSize(275, 116);
        clearShape();
    }
    // Cache the embedded TTPlayer logo for skins whose <icon> element defines a
    // position but no icon image, so it is still drawn there like the original.
    defaultIcon_ = decodeImage(kDefaultIconPng, kDefaultIconPngLen, "icon.png");
    updatePlayPauseButtons();
    markDirty();
}

void MainWindowSurface::setAuxWindowToggleStates(bool lyric, bool equalizer, bool playlist) {
    if (lyricBtn_) lyricBtn_->setToggled(lyric);
    if (eqBtn_) eqBtn_->setToggled(equalizer);
    if (playlistBtn_) playlistBtn_->setToggled(playlist);
}

void MainWindowSurface::updatePlayPauseButtons() {
    if (play_) play_->visible = !playing_;
    if (pause_) pause_->visible = playing_;
}

Control* MainWindowSurface::controlAt(int x, int y) {
    for (auto& c : controls_) if (c->contains(x, y)) return c.get();
    return nullptr;
}

bool MainWindowSurface::hitVisual(const SDL_MouseButtonEvent& b) const {
    return elemVisual_.position.valid() && elemVisual_.position.contains((int)b.x, (int)b.y);
}

void MainWindowSurface::beginDrag(const SDL_MouseButtonEvent& b) {
    float gx = (float)b.x, gy = (float)b.y;
    SDL_GetGlobalMouseState(&gx, &gy);
    owner_->beginWindowDrag(this, gx, gy);
}

bool MainWindowSurface::handleEvent(const SDL_Event& e) {
    if (e.type == SDL_EVENT_MOUSE_MOTION) {
        // Nothing inside the window can change while the whole window is being
        // dragged, so neither hover state nor a repaint is warranted: that
        // repaint used to compete with the drag's own position updates.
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
        owner_->menus().open(MenuContext::MainWindow, (int)e.button.x, (int)e.button.y, window_);
        return true;
    }
    if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN && e.button.button == SDL_BUTTON_LEFT) {
        int x = (int)e.button.x, y = (int)e.button.y;
        markDirty();
        if (hitVisual(e.button)) {
            visualMode_ = (visualMode_ + 1) % 4;
            scopeHistory_.clear();
            visualSignature_.clear();
            ++scopeRevision_;
            markDirty();
            return true;
        }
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
    if (e.type == SDL_EVENT_MOUSE_WHEEL) {
        const float delta = (float)std::lround(e.wheel.y);
        if (delta != 0) {
            // Mouse wheel over the main window adjusts the volume.
            fakeMuted_ = false;
            fakeVolume_ = clamp(fakeVolume_ + delta * 3.0f, 0.0f, 100.0f);
            if (volume_) volume_->setValue(fakeVolume_);
            markDirty();
        }
        return true;
    }
    return true;
}

void MainWindowSurface::onTick(uint32_t nowMs) {
    if (skinHudRemainMs_ > 0) {
        skinHudRemainMs_ -= (int)nowMs;
        // Repaint while it is fading, and once more when it disappears.
        markDirty();
        if (skinHudRemainMs_ <= 0) {
            skinHudRemainMs_ = 0;
            skinHudText_.clear();
        }
    }
    if (playing_) {
        fakePosMs_ += (int)nowMs;
        if (fakePosMs_ >= fakeDurationMs_) { fakePosMs_ = 0; playing_ = false; updatePlayPauseButtons(); }
        if (progress_) progress_->setValue(fakePosMs_);
        markDirty();
    }
    if (volume_) volume_->setValue(fakeMuted_ ? 0 : fakeVolume_);

    if (elemVisual_.position.valid() && (visualMode_ == 0 || visualMode_ == 1)) {
        visualAccumMs_ += nowMs;
        const int fps = std::clamp(visualConfig_.framesPerSec > 0 ? visualConfig_.framesPerSec : 30,
                                   10, 120);
        const uint32_t interval = std::max(1u, 1000u / (uint32_t)fps);
        if (visualAccumMs_ >= interval) {
            visualAccumMs_ -= interval;
            updateVisualData();
            // Repaint only when the pixels would differ.  After stop the data
            // keeps decaying towards zero; once every bar height and peak row
            // has settled, the window stops repainting instead of redrawing an
            // identical empty visualisation forever.
            // TTPLAYER_LEGACY_VISUAL_DIRTY=1 restores the old unconditional
            // repaint for A/B profiling.
            static const bool legacyDirty = getenv("TTPLAYER_LEGACY_VISUAL_DIRTY") != nullptr;
            if (legacyDirty || visualOutputChanged()) markDirty();
        }
    }
}

bool MainWindowSurface::visualOutputChanged() {
    const Rect r = elemVisual_.position;
    std::vector<uint32_t> signature;
    if (visualMode_ == 0 && r.valid()) {
        const int bands = visualBandCount(r.w);
        signature.reserve((size_t)bands);
        for (int i = 0; i < bands && i < (int)spectrumData_.size(); ++i) {
            // Exactly the quantities drawSpectrum() derives from the data.
            const float value = std::clamp(spectrumData_[(size_t)i], 0.0f, 1.0f);
            const uint32_t barH = (uint32_t)(int)(value * (float)r.h);
            uint32_t peakCode = 0;
            if (i < (int)peakData_.size() && peakData_[(size_t)i] > 0.005f) {
                peakCode = 1u + (uint32_t)std::clamp(
                    r.h - (int)(peakData_[(size_t)i] * (float)r.h), 0, r.h - 1);
            }
            signature.push_back((barH << 16) | (peakCode & 0xFFFFu));
        }
    } else if (visualMode_ == 1) {
        signature.push_back(scopeRevision_);
        signature.push_back((uint32_t)scopeHistory_.size());
    }
    if (signature == visualSignature_) return false;
    visualSignature_.swap(signature);
    return true;
}

uint64_t MainWindowSurface::controlsVisualState() const {
    uint64_t h = 0xcbf29ce484222325ull;
    for (const auto& c : controls_) h = hashMix(h, c->visualState());
    return h;
}

void MainWindowSurface::drawLedTime() {
    if (!elemLed_.position.valid() || !ledDigits_ || ledDigits_->width < 12) return;
    int digitW = ledDigits_->width / 12;
    int digitH = ledDigits_->height;
    int secs = std::abs(fakePosMs_) / 1000;
    int mins = secs / 60;
    secs %= 60;
    char buf[16];
    snprintf(buf, sizeof(buf), "%02d:%02d", mins, secs);
    std::string text = buf;
    int totalW = (int)text.size() * digitW;
    int x = elemLed_.position.x;
    int ha = horizontalAlign(elemLed_.align);
    if (ha == 1) x += std::max(0, (elemLed_.position.w - totalW) / 2);
    else if (ha == 2) x += std::max(0, elemLed_.position.w - totalW);
    int y = elemLed_.position.y;
    if (elemLed_.position.h >= digitH) y += (elemLed_.position.h - digitH) / 2;
    for (char c : text) {
        int idx = c >= '0' && c <= '9' ? c - '0' : c == ':' ? 10 : 11;
        drawImageSrc(ledDigits_, Rect(idx * digitW, 0, digitW, digitH), Rect(x, y, digitW, digitH));
        x += digitW;
    }
}

int MainWindowSurface::visualBandCount(int width) const {
    const int gap = visualConfig_.spectrumWide ? 2 : 1;
    const int preferredBarWidth = visualConfig_.spectrumWide ? 4 : 3;
    const int count = (width + gap) / (preferredBarWidth + gap);
    return std::clamp(count, 8, 48);
}

void MainWindowSurface::updateVisualData() {
    if (!elemVisual_.position.valid()) return;

    const int bands = visualBandCount(elemVisual_.position.w);
    if ((int)spectrumData_.size() != bands) {
        spectrumData_.assign((size_t)bands, 0.0f);
        peakData_.assign((size_t)bands, 0.0f);
    }

    constexpr float kPi = 3.14159265358979323846f;
    const float t = (float)fakePosMs_ * 0.001f;

    for (int i = 0; i < bands; ++i) {
        if (playing_) {
            const float bass = 0.5f + 0.5f * std::sin(t * 1.7f + (float)i * 0.83f);
            const float shimmer = 0.55f + 0.45f * std::sin(t * 3.1f - (float)i * 0.37f);
            const float target = std::clamp(0.08f + bass * shimmer * 0.92f, 0.0f, 1.0f);
            if (target > spectrumData_[i]) {
                spectrumData_[i] = target;
            } else {
                spectrumData_[i] = spectrumData_[i] * 0.85f + target * 0.15f;
            }

            if (spectrumData_[i] > peakData_[i]) {
                peakData_[i] = spectrumData_[i];
            } else {
                peakData_[i] = std::max(0.0f, peakData_[i] - 0.01f);
            }
        } else {
            spectrumData_[i] *= 0.80f;
            peakData_[i] *= 0.92f;
        }
    }

    if (visualMode_ == 1 && playing_) {
        std::vector<float> wave(kScopeLength, 0.0f);
        const float phase = t * 2.0f;
        for (int i = 0; i < kScopeLength; ++i) {
            const float x = (float)i / (float)(kScopeLength - 1) * 2.0f * kPi;
            float v = 0.52f * std::sin(x * 2.0f + phase * 2.2f)
                    + 0.27f * std::sin(x * 5.0f - phase * 3.3f)
                    + 0.15f * std::sin(x * 11.0f + phase * 1.9f);
            v *= 0.55f + 0.45f * std::sin(phase * 0.7f + (float)i * 0.013f);
            wave[(size_t)i] = std::clamp(v, -1.0f, 1.0f);
        }
        scopeHistory_.push_back(std::move(wave));
        const int limit = scopeHistoryLimit(visualConfig_);
        while ((int)scopeHistory_.size() > limit) scopeHistory_.erase(scopeHistory_.begin());
        ++scopeRevision_;
    }
}

void MainWindowSurface::drawSpectrum(const Rect& r) {
    if (!r.valid()) return;
    const int bands = visualBandCount(r.w);
    if ((int)spectrumData_.size() != bands) {
        spectrumData_.assign((size_t)bands, 0.0f);
        peakData_.assign((size_t)bands, 0.0f);
    }

    const int gap = visualConfig_.spectrumWide ? 2 : 1;
    const int barWidth = std::max(2, (r.w - (bands - 1) * gap) / bands);
#ifdef _WIN32
    if (windowsVisualBatchEnabled(renderer_)) {
        drawWindowsSpectrum(renderer_, r, bands, barWidth, gap, spectrumData_, peakData_,
            visualConfig_.spectrumPeakColor,
            [&](float grad) { return spectrumColorAt(visualConfig_, grad); });
        return;
    }
#endif
    for (int i = 0; i < bands; ++i) {
        const int x = r.x + i * (barWidth + gap);
        const int bw = std::min(barWidth, r.x + r.w - x);
        if (bw <= 0) break;

        const float value = std::clamp(spectrumData_[i], 0.0f, 1.0f);
        const int barH = (int)(value * (float)r.h);
        for (int yy = 0; yy < barH; ++yy) {
            const float grad = r.h > 1 ? (float)yy / (float)(r.h - 1) : 0.0f;
            const int py = r.y + r.h - 1 - yy;
            drawRect(Rect(x, py, bw, 1), spectrumColorAt(visualConfig_, grad));
        }

        if (peakData_[i] > 0.005f) {
            const int peakOff = std::clamp(r.h - (int)(peakData_[i] * (float)r.h), 0, r.h - 1);
            drawRect(Rect(x, r.y + peakOff, bw, 1), visualConfig_.spectrumPeakColor);
        }
    }
}

void MainWindowSurface::drawBlurScope(const Rect& r) {
    if (!r.valid()) return;
    const int midY = r.y + r.h / 2;
    const int maxAmp = std::max(1, r.h / 2);

    for (int layer = 0; layer < (int)scopeHistory_.size(); ++layer) {
        const auto& wave = scopeHistory_[(size_t)layer];
        const float alphaF = (float)(layer + 1) / (float)std::max(1, (int)scopeHistory_.size());
        const int alpha = (int)(alphaF * (visualConfig_.blur ? 200.0f : 255.0f));
        Color c = visualConfig_.blurScopeColor;
        c.a = (uint8_t)std::clamp(alpha, 0, 255);

#ifdef _WIN32
        if (windowsVisualBatchEnabled(renderer_)) {
            drawWindowsScopeLayer(renderer_, r, wave, c);
            continue;
        }
#endif

        const int count = std::min<int>((int)wave.size(), r.w);
        for (int i = 0; i < count; ++i) {
            int y = midY - (int)(wave[(size_t)i] * (float)maxAmp);
            y = std::clamp(y, r.y, r.y + r.h - 1);
            drawRect(Rect(r.x + i, y, 1, 1), c);
        }
    }
}

void MainWindowSurface::drawVisual() {
    if (!elemVisual_.position.valid()) return;
    Rect r = elemVisual_.position;
    if (visualMode_ == 0) {
        // The skin background remains visible between/behind the bars,
        // matching the Qt implementation's parent-background behaviour.
        drawSpectrum(r);
    } else if (visualMode_ == 1) {
        drawBlurScope(r);
    } else if (visualMode_ == 2) {
        drawRect(r, Color(20, 20, 20, 255));
        FontDesc font = visualConfig_.font.hasValue ? visualConfig_.font
                                                    : FontDesc{"Tahoma", 11, 400, true};
        drawText("No Cover", font,
                 visualConfig_.textColor.a ? visualConfig_.textColor : Color(160, 200, 160, 255),
                 r, 1, 1);
    }
    // Mode 3 is "no visualisation": leave the skin background untouched.
}

bool MainWindowSurface::skinHudEnabled() {
    static const bool on = getenv("TTPLAYER_SKIN_HUD") != nullptr ||
                           getenv("TTPLAYER_DEBUG") != nullptr;
    return on;
}

void MainWindowSurface::showSkinName(const std::string& name) {
    if (!skinHudEnabled() || name.empty()) return;
    skinHudText_ = name;
    skinHudRemainMs_ = kSkinHudDurationMs;
    markDirty();
}

// Small overlay in the top-left corner of the player window.  Drawn last so it
// sits above every skin element; the text goes through the cached-text path, so
// showing it costs one rasterization, not one per frame.
void MainWindowSurface::drawSkinNameHud() {
    if (skinHudRemainMs_ <= 0 || skinHudText_.empty()) return;
    const FontDesc font{"SimSun", 12, 400, true};
    const int pad = 3;
    int textW = 0, textH = 0;
    if (fontManager()) {
        if (TTF_Font* f = fontManager()->font(font.family, font.pixelSize)) {
            fontManager()->measureUtf8(f, skinHudText_, textW, textH);
        }
    }
    if (textW <= 0 || textH <= 0) return;
    Rect box(2, 2, std::min(logicalW_ - 4, textW + pad * 2), textH + pad * 2);
    if (!box.valid()) return;
    // Fade out over the last 500 ms.
    const int alpha = skinHudRemainMs_ >= 500
        ? 200
        : std::clamp(skinHudRemainMs_ * 200 / 500, 0, 200);
    drawRect(box, Color(0, 0, 0, (uint8_t)alpha));
    drawTextClipped(skinHudText_, font,
                    Color(255, 255, 255, (uint8_t)std::clamp(alpha + 55, 0, 255)),
                    Rect(box.x + pad, box.y + pad, box.w - pad * 2, box.h - pad * 2), 0, 1);
}

void MainWindowSurface::render() {
    if (!renderer_) return;
    SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 0);
    SDL_RenderClear(renderer_);

    const SkinWindow& w = skin_ ? skin_->playerWindow : SkinWindow{};
    if (w.background) drawImage(w.background, Rect(0, 0, w.background->width, w.background->height));
    else drawRect(Rect(0, 0, logicalW_, logicalH_), Color(0, 0, 0, 255));

    if (elemIcon_.position.valid()) {
        // Use the skin's icon image when present; otherwise the embedded
        // TTPlayer logo (many skins define only a position, like Winamp Modern).
        const ImagePtr& iconImg = elemIcon_.states[0] ? elemIcon_.states[0] : defaultIcon_;
        if (iconImg) {
            // Scale to the <icon> rect by its shorter edge (contain), preserving
            // aspect ratio, so the icon is neither distorted nor spilling over the
            // text beneath it, even when the skin's intended icon is missing and
            // we fall back to the embedded/app icon.
            const Rect fr = fitRect(iconImg, elemIcon_.position);
            // A skin whose <icon> rect ends up entirely outside the window (e.g.
            // x/h beyond the skin, as in BRF New-DAY-POP / CHE.R.RY) would let the
            // icon "float" off the player; just give up and draw nothing.
            const bool offscreen = fr.x + fr.w <= 0 || fr.y + fr.h <= 0 ||
                                   fr.x >= logicalW_ || fr.y >= logicalH_;
            if (!offscreen) drawImage(iconImg, fr);
        }
    }
    if (elemInfo_.position.valid()) {
        if (elemInfo_.bkgndColor.a != 0) drawRect(elemInfo_.position, elemInfo_.bkgndColor);
        std::string title = playing_ ? "TTPlayer SDL3 - 皮肤系统演示" : "千千静听 SDL3 复刻";
        FontDesc f{elemInfo_.fontFamily.empty() ? "SimSun" : elemInfo_.fontFamily,
                   elemInfo_.fontSize > 0 ? elemInfo_.fontSize : 12, 400, true};
        drawTextClipped(title, f, elemInfo_.color.a ? elemInfo_.color : Color(255,255,255,255),
                        elemInfo_.position, horizontalAlign(elemInfo_.align), 1);
    }
    drawLedTime();
    if (elemStereo_.position.valid()) {
        if (elemStereo_.bkgndColor.a != 0) drawRect(elemStereo_.position, elemStereo_.bkgndColor);
        FontDesc f{elemStereo_.fontFamily.empty() ? "SimSun" : elemStereo_.fontFamily,
                   elemStereo_.fontSize > 0 ? elemStereo_.fontSize : 12, 400, true};
        drawText("Stereo", f, elemStereo_.color.a ? elemStereo_.color : Color(255,255,255,255),
                 elemStereo_.position, horizontalAlign(elemStereo_.align), 1);
    }
    if (elemStatus_.position.valid()) {
        if (elemStatus_.bkgndColor.a != 0) drawRect(elemStatus_.position, elemStatus_.bkgndColor);
        FontDesc f{elemStatus_.fontFamily.empty() ? "SimSun" : elemStatus_.fontFamily,
                   elemStatus_.fontSize > 0 ? elemStatus_.fontSize : 12, 400, true};
        drawText("44.1kHz", f, elemStatus_.color.a ? elemStatus_.color : Color(255,255,255,255),
                 elemStatus_.position, horizontalAlign(elemStatus_.align), 1);
    }
    drawVisual();

    RenderContext ctx = renderContext();
    for (auto& c : controls_) c->render(ctx);
    drawSkinNameHud();
}

}  // namespace tts
