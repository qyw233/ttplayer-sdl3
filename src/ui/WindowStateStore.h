#pragma once
#include "core/Geometry.h"
#include "ui/SkinSurface.h"

#include <array>
#include <cstddef>

namespace tts {

// Per-window UI state that has to survive hiding and re-showing a window.
//
// Hiding an auxiliary window used to lose its position: the window manager is
// free to place a window again when it is re-mapped, and the dock graph rebuild
// that ran on every visibility change would additionally snap it somewhere
// else.  This is the single place that records where a window was, so showing
// it again puts it back exactly where the user left it.
//
// Persisting the state across process restarts is deliberately out of scope for
// now; the structure is the one that a future settings file would serialise.
struct WindowState {
    Rect geometry{};           // last known geometry, in screen coordinates
    bool visible = false;      // whether the window was on screen
    bool alwaysOnTop = false;  // "stay on top" toggle (lyric window)
    bool recorded = false;     // false until captured at least once
};

class WindowStateStore {
public:
    static constexpr size_t kWindowKindCount = 4;

    WindowState& operator[](WindowKind kind) { return states_[indexOf(kind)]; }
    const WindowState& operator[](WindowKind kind) const { return states_[indexOf(kind)]; }

    // Records the surface's current geometry and visibility.
    void capture(const SkinSurface& surface);
    // Re-applies the recorded geometry to the surface.  Returns false when
    // nothing usable has been recorded yet, so the caller can leave the
    // window wherever the skin layout put it.
    bool restore(SkinSurface& surface) const;

    bool has(WindowKind kind) const { return states_[indexOf(kind)].recorded; }
    void reset() { states_ = {}; }

private:
    static size_t indexOf(WindowKind kind) {
        const size_t index = (size_t)kind;
        return index < kWindowKindCount ? index : 0;
    }

    std::array<WindowState, kWindowKindCount> states_{};
};

}  // namespace tts
