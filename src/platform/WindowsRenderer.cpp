#include "platform/WindowsRenderer.h"
#ifdef _WIN32
#include "core/Log.h"
#include <windows.h>
#include <dcomp.h>
#include <dwmapi.h>
#include <string>
#include <unordered_set>

namespace tts {
namespace {
constexpr const char* stateProperty = "ttplayer.windows.composition_state";
constexpr const char* attachProperty = "ttplayer.windows.composition_attach";
constexpr const char* detachProperty = "ttplayer.windows.composition_detach";
// Newer SDKs hide this Windows 8 style behind the compilation target version.
constexpr LONG_PTR noRedirectionBitmap = 0x00200000L;

struct CompositionState {
    SDL_Window* window = nullptr;
    HMODULE library = nullptr;
    IDCompositionDevice* device = nullptr;
    IDCompositionTarget* target = nullptr;
    IDCompositionVisual* visual = nullptr;
    LONG_PTR originalStyle = 0;
    bool styleChanged = false;

    HWND hwnd() const {
        return static_cast<HWND>(SDL_GetPointerProperty(SDL_GetWindowProperties(window),
            SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
    }
    void detach() {
        if (visual) visual->SetContent(nullptr);
        if (device) device->Commit();
        if (styleChanged) {
            if (HWND handle = hwnd()) {
                SetWindowLongPtrW(handle, GWL_EXSTYLE, originalStyle);
                DWM_BLURBEHIND blur{};
                blur.dwFlags = DWM_BB_ENABLE;
                blur.fEnable = TRUE;
                DwmEnableBlurBehindWindow(handle, &blur);
            }
            styleChanged = false;
        }
    }
    ~CompositionState() {
        detach();
        if (target) target->SetRoot(nullptr);
        if (device) device->Commit();
        if (visual) visual->Release();
        if (target) target->Release();
        if (device) device->Release();
        if (library) FreeLibrary(library);
    }
    bool attach(IUnknown* swapchain) {
        HWND handle = hwnd();
        if (!handle) return SDL_SetError("DirectComposition: no HWND");
        HRESULT hr = S_OK;
        const char* stage = "create device";
        if (!device) {
            if (!library) library = LoadLibraryW(L"dcomp.dll");
            using CreateDevice = HRESULT (WINAPI*)(IUnknown*, REFIID, void**);
            auto create = library ? reinterpret_cast<CreateDevice>(
                GetProcAddress(library, "DCompositionCreateDevice2")) : nullptr;
            if (!create) return SDL_SetError("DirectComposition requires Windows 8.1 or newer");
            // Only a swapchain is used as visual content; no extra D3D11 device
            // or CPU readback is needed to allocate composition surfaces.
            hr = create(nullptr, __uuidof(IDCompositionDevice), reinterpret_cast<void**>(&device));
        }
        if (SUCCEEDED(hr) && !target) { stage = "create HWND target"; hr = device->CreateTargetForHwnd(handle, TRUE, &target); }
        if (SUCCEEDED(hr) && !visual) { stage = "create visual"; hr = device->CreateVisual(&visual); }
        if (SUCCEEDED(hr)) { stage = "set swapchain content"; hr = visual->SetContent(swapchain); }
        if (SUCCEEDED(hr)) { stage = "set root"; hr = target->SetRoot(visual); }
        if (SUCCEEDED(hr) && !styleChanged) {
            stage = "set window style";
            originalStyle = GetWindowLongPtrW(handle, GWL_EXSTYLE);
            SetLastError(0);
            const LONG_PTR previous = SetWindowLongPtrW(handle, GWL_EXSTYLE,
                originalStyle | noRedirectionBitmap);
            if (!previous && GetLastError()) hr = HRESULT_FROM_WIN32(GetLastError());
            else {
                styleChanged = true;
                DWM_BLURBEHIND blur{};
                blur.dwFlags = DWM_BB_ENABLE;
                blur.fEnable = FALSE;
                stage = "disable legacy blur";
                hr = DwmEnableBlurBehindWindow(handle, &blur);
            }
        }
        if (SUCCEEDED(hr)) { stage = "commit"; hr = device->Commit(); }
        if (FAILED(hr)) {
            detach();
            SDL_SetError("DirectComposition %s failed (0x%08lx)", stage, static_cast<unsigned long>(hr));
            SDL_SetStringProperty(SDL_GetWindowProperties(window), "ttplayer.windows.composition_error", SDL_GetError());
            return false;
        }
        return true;
    }
};

bool SDLCALL attachComposition(void* userdata, void* swapchain) {
    return static_cast<CompositionState*>(userdata)->attach(static_cast<IUnknown*>(swapchain));
}
void SDLCALL detachComposition(void* userdata) {
    static_cast<CompositionState*>(userdata)->detach();
}
void SDLCALL destroyComposition(void*, void* value) {
    delete static_cast<CompositionState*>(value);
}
} // namespace

bool prepareWindowsRenderer(SDL_Window* window, const char* driver) {
    if (!window || !driver) return true;
    const auto props = SDL_GetWindowProperties(window);
    if (SDL_strcmp(driver, "vulkan") == 0) {
        return SDL_SetBooleanProperty(props, "ttplayer.windows.vulkan_low_latency", true);
    }
    if (SDL_strcmp(driver, "direct3d12") != 0 ||
        !(SDL_GetWindowFlags(window) & SDL_WINDOW_TRANSPARENT)) return true;
    if (!SDL_GetPointerProperty(props, stateProperty, nullptr)) {
        auto* state = new CompositionState;
        state->window = window;
        if (!SDL_SetPointerPropertyWithCleanup(props, stateProperty, state, destroyComposition, nullptr)) {
            return false; // SDL invokes cleanup even if setting the property fails.
        }
    }
    return SDL_SetPointerProperty(props, attachProperty, reinterpret_cast<void*>(attachComposition)) &&
           SDL_SetPointerProperty(props, detachProperty, reinterpret_cast<void*>(detachComposition));
}

SDL_Renderer* createWindowsRenderer(SDL_Window* window, const char* driver) {
    // Avoid repeating a device/transparent-surface failure for all four skin
    // windows and every popup during this process. Explicitly log the fallback.
    static std::unordered_set<std::string> failedModernDrivers;
    const std::string requested = driver ? driver : "";
    const bool modern = requested == "direct3d12" || requested == "vulkan";
    SDL_Renderer* renderer = nullptr;
    if (!modern || !failedModernDrivers.count(requested)) {
        if (prepareWindowsRenderer(window, driver)) renderer = SDL_CreateRenderer(window, driver);
        if (!renderer && modern) {
            TTS_WARN("renderer '%s' unavailable: %s; using DX11 to preserve skin transparency",
                     requested.c_str(), SDL_GetError());
            const char* detail = SDL_GetStringProperty(SDL_GetWindowProperties(window),
                "ttplayer.windows.vulkan_error", "");
            if (*detail) TTS_WARN("Vulkan capability: %s", detail);
            failedModernDrivers.insert(requested);
        }
    }
    if (!renderer && driver) {
        if (auto* state = static_cast<CompositionState*>(SDL_GetPointerProperty(
                SDL_GetWindowProperties(window), stateProperty, nullptr))) state->detach();
        renderer = SDL_CreateRenderer(window, modern ? "direct3d11" : nullptr);
    }
    return renderer;
}
} // namespace tts
#endif
