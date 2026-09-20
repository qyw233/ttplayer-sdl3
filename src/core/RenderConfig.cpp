#include "core/RenderConfig.h"
#include "core/Log.h"

#include <SDL3/SDL_render.h>

#include <algorithm>
#include <cctype>

namespace tts {

namespace {
RenderBackend g_backend = RenderBackend::Auto;
std::string g_driverName;  // empty => automatic

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return (char)std::tolower(c); });
    return s;
}

bool isKnownDriver(const std::string& name) {
    const int count = SDL_GetNumRenderDrivers();
    for (int i = 0; i < count; ++i) {
        const char* driver = SDL_GetRenderDriver(i);
        if (driver && lower(driver) == name) return true;
    }
    return false;
}

std::string availableDrivers() {
    std::string list;
    const int count = SDL_GetNumRenderDrivers();
    for (int i = 0; i < count; ++i) {
        const char* driver = SDL_GetRenderDriver(i);
        if (!driver) continue;
        if (!list.empty()) list += ", ";
        list += driver;
    }
    return list;
}
}  // namespace

bool setRenderBackendFromName(const std::string& request) {
#ifdef _WIN32
    std::string name = lower(request);
    if (name == "dx12" || name == "d3d12") name = "direct3d12";
    if (name == "dx11" || name == "d3d11") name = "direct3d11";
    if (name == "vk") name = "vulkan";
#else
    const std::string name = lower(request);
#endif
    // Note: do not alias "gpu" to automatic selection -- SDL exposes a real
    // render driver called "gpu" (the SDL_GPU backend), and --renderer gpu has
    // to select that one.
    if (name.empty() || name == "auto" || name == "default") {
        g_backend = RenderBackend::Auto;
        g_driverName.clear();
        return true;
    }
    if (name == "cpu" || name == "sw" || name == SDL_SOFTWARE_RENDERER) {
        g_backend = RenderBackend::Software;
        g_driverName = SDL_SOFTWARE_RENDERER;
        return true;
    }
    if (!isKnownDriver(name)) {
        TTS_WARN("unknown renderer '%s'; keeping %s (available: %s)", request.c_str(),
                 renderBackendDescription().c_str(), availableDrivers().c_str());
        return false;
    }
    g_backend = RenderBackend::Named;
    g_driverName = name;
    return true;
}

RenderBackend renderBackend() { return g_backend; }

const char* renderDriverName() {
    return g_driverName.empty() ? nullptr : g_driverName.c_str();
}

std::string renderBackendDescription() {
    switch (g_backend) {
        case RenderBackend::Software: return "software (CPU only)";
        case RenderBackend::Named: return g_driverName;
        case RenderBackend::Auto: break;
    }
    return "auto";
}

}  // namespace tts
