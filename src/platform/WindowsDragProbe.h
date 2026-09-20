#pragma once
#ifdef _WIN32
#include "ui/WindowManager.h"
#include "ui/MainWindowSurface.h"
#include "core/Log.h"
#include <algorithm>
#include <cstdlib>
#include <vector>

namespace tts {
// Opt-in integration probe: timer events enter the actual application loop.
// No rendering or geometry submission is performed by this probe. It measures
// event-to-HWND latency, not DWM scanout or physical mouse-to-photon latency.
class WindowsDragProbe {
public:
    void start(WindowManager& windows) {
        const char* value = std::getenv("TTPLAYER_WIN_LOOP_TEST");
        if (!value) return;
        windows_ = &windows;
        steps_ = std::clamp(std::atoi(value), 30, 600);
        if (const char* scale = std::getenv("TTPLAYER_WIN_DRAG_SCALE")) {
            scale_ = std::clamp(std::atoi(scale), 1, 3);
        }
        eventType_ = SDL_RegisterEvents(1);
        SDL_GetGlobalMouseState(&savedX_, &savedY_);
        origin_ = windows.player()->systemGeometry();
        mouseX_ = origin_.x + 40;
        mouseY_ = origin_.y + 20;
        ok_ = SDL_WarpMouseGlobal(mouseX_, mouseY_);
        windows.beginWindowDrag(windows.player(), mouseX_, mouseY_);
        last_ = origin_;
        started_ = SDL_GetTicksNS();
        timer_ = SDL_AddTimer(8, timerCallback, this);
        ok_ &= timer_ != 0;
    }
    bool handle(const SDL_Event& event) {
        if (!windows_ || event.type != eventType_) return false;
        if (pending_) ++coalesced_;
        // Longer sweeps exercise rapid group translation across the desktop.
        // Scale 3: 6 pixels / 8 ms, spanning 360 x 180 pixels per sweep.
        const int phase = event.user.code % 120;
        const int delta = (phase <= 60 ? phase : 120 - phase) * 2 * scale_;
        expected_ = {origin_.x + delta, origin_.y + delta / 2, origin_.w, origin_.h};
        ok_ &= SDL_WarpMouseGlobal(mouseX_ + delta, mouseY_ + delta / 2);
        inputAt_ = event.user.timestamp;
        pending_ = true;
        received_ = event.user.code;
        return true;
    }
    bool observe() {
        if (!windows_) return false;
        const Uint64 now = SDL_GetTicksNS();
        const Rect actual = windows_->player()->systemGeometry();
        if (actual.x != last_.x || actual.y != last_.y) {
            if (lastUpdate_) gaps_.push_back((now - lastUpdate_) / 1000000.0);
            lastUpdate_ = now;
            last_ = actual;
        }
        if (pending_ && actual.x == expected_.x && actual.y == expected_.y) {
            latency_.push_back((now - inputAt_) / 1000000.0);
            pending_ = false;
        }
        return (received_ == steps_ && !pending_) || now - started_ > 10 * SDL_NS_PER_SECOND;
    }
    int finish() {
        if (!windows_) return 0;
        SDL_RemoveTimer(timer_);
        windows_->endWindowDrag();
        SDL_WarpMouseGlobal(savedX_, savedY_);
        ok_ &= received_ == steps_ && !pending_ && !latency_.empty();
        auto percentile = [](std::vector<double> v, double fraction) {
            if (v.empty()) return 0.0;
            std::sort(v.begin(), v.end());
            return v[static_cast<size_t>((v.size() - 1) * fraction)];
        };
        TTS_LOG("win_loop_test ok=%d scale=%d events=%d updates=%u coalesced=%d latency_p50_ms=%.3f latency_p95_ms=%.3f gap_p50_ms=%.3f gap_p95_ms=%.3f",
            ok_ ? 1 : 0, scale_, received_, static_cast<unsigned>(latency_.size()), coalesced_,
            percentile(latency_, .50), percentile(latency_, .95),
            percentile(gaps_, .50), percentile(gaps_, .95));
        windows_ = nullptr;
        return ok_ ? 0 : 1;
    }
private:
    static Uint32 SDLCALL timerCallback(void* data, SDL_TimerID, Uint32 interval) {
        auto* self = static_cast<WindowsDragProbe*>(data);
        SDL_Event event{};
        event.type = self->eventType_;
        event.user.timestamp = SDL_GetTicksNS();
        event.user.code = ++self->sent_;
        SDL_PushEvent(&event);
        return self->sent_ < self->steps_ ? interval : 0;
    }
    WindowManager* windows_ = nullptr;
    SDL_TimerID timer_ = 0;
    Uint32 eventType_ = 0;
    int steps_ = 0, sent_ = 0, received_ = 0, coalesced_ = 0, scale_ = 1;
    bool pending_ = false, ok_ = true;
    float savedX_ = 0, savedY_ = 0, mouseX_ = 0, mouseY_ = 0;
    Rect origin_{}, expected_{}, last_{};
    Uint64 started_ = 0, inputAt_ = 0, lastUpdate_ = 0;
    std::vector<double> latency_, gaps_;
};
} // namespace tts
#endif
