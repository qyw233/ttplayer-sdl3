#pragma once
#include <string>

namespace tts {

// Renderer selection, shared by every window (skin surfaces and menu popups).
//
// The default is automatic: SDL picks the first working backend, which is
// GPU-accelerated wherever a driver is available.  A CPU-only mode is provided
// for machines without a usable GPU driver, for remote sessions, and for
// comparing GPU and software rendering costs.
//
// Cross-platform by construction: everything goes through SDL's renderer
// selection, so no platform-specific code is involved.
enum class RenderBackend {
    Auto,      // let SDL choose (GPU first)
    Software,  // force SDL's CPU renderer
    Named,     // an explicit SDL render driver name ("opengl", "vulkan", ...)
};

// Applies a request coming from --renderer / TTPLAYER_RENDERER.
// Accepts "auto" (or empty), "cpu"/"software", or any SDL render driver name.
// Returns false when the name is not a driver SDL knows about, in which case
// the previous selection is kept.
bool setRenderBackendFromName(const std::string& name);

RenderBackend renderBackend();

// Value to hand to SDL_CreateRenderer(): nullptr means automatic selection.
const char* renderDriverName();

// Human-readable description of the current selection, for logs.
std::string renderBackendDescription();

}  // namespace tts
