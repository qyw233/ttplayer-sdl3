#include "ui/WindowStateStore.h"

namespace tts {

void WindowStateStore::capture(const SkinSurface& surface) {
    WindowState& state = states_[indexOf(surface.kind())];
    const Rect geometry = surface.geometry();
    // Only record a usable rectangle: a window that has never been mapped can
    // report a zero size, and restoring that would collapse it.
    if (geometry.valid()) {
        state.geometry = geometry;
        state.recorded = true;
    }
    state.visible = surface.visible();
}

bool WindowStateStore::restore(SkinSurface& surface) const {
    const WindowState& state = states_[indexOf(surface.kind())];
    if (!state.recorded || !state.geometry.valid()) return false;
    surface.setGeometry(state.geometry);
    // Re-mapping is asynchronous on X11/Wayland, so make the request land
    // before anything reads the geometry back (the dock graph rebuild does).
    surface.syncToWindow();
    return true;
}

}  // namespace tts
