#include "app/Application.h"
#include "skin/SkinLoader.h"
#include "ui/MainWindowSurface.h"
#include "ui/EqualizerWindowSurface.h"
#include "ui/PlaylistWindowSurface.h"
#include "ui/LyricWindowSurface.h"
#include "ui/DockManager.h"
#include "core/Log.h"
#include "core/RenderConfig.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <cstring>
#ifdef _WIN32
#include "platform/WindowsDragProbe.h"
#endif

namespace tts {

namespace fs = std::filesystem;

namespace {
bool isTruthy(const char* v) {
    if (!v) return false;
    return strcmp(v, "1") == 0 || strcmp(v, "true") == 0 || strcmp(v, "yes") == 0 || strcmp(v, "on") == 0;
}
bool shouldForceX11() {
    if (isTruthy(getenv("TTPLAYER_FORCE_WAYLAND"))) return false;
    const char* hint = getenv("SDL_VIDEO_DRIVER");
    if (hint && strcmp(hint, "wayland") == 0) return false;
    const char* session = getenv("XDG_SESSION_TYPE");
    if (session && strcmp(session, "wayland") == 0) return true;
    return getenv("WAYLAND_DISPLAY") || getenv("WAYLAND_SOCKET");
}
}  // namespace

bool Application::parseArgs(int argc, char** argv) {
    // Environment first, command line wins over it.
    if (const char* env = getenv("TTPLAYER_RENDERER")) setRenderBackendFromName(env);
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--skin") == 0 && i + 1 < argc) {
            skinPath_ = argv[++i];
        } else if (strcmp(argv[i], "--renderer") == 0 && i + 1 < argc) {
            setRenderBackendFromName(argv[++i]);
        } else if (strcmp(argv[i], "--cpu") == 0 || strcmp(argv[i], "--software") == 0) {
            setRenderBackendFromName("software");
        } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            printf("TTPlayerSDL3 [--skin <path.skn>] [--renderer auto|software|<sdl driver>] [--cpu]\n"
                   "  --cpu / --renderer software : force CPU-only rendering\n"
                   "  --renderer auto (default)   : let SDL pick, GPU first\n"
                   "  env: TTPLAYER_RENDERER=<same values>\n");
            return false;
        }
    }
    return true;
}

std::string Application::findSkinFile(const std::string& path) const {
    std::error_code ec;
    if (fs::exists(path, ec)) return path;
    std::string withExt = path;
    if (fs::path(withExt).extension() != ".skn") withExt += ".skn";
    if (fs::exists(withExt, ec)) return withExt;
    return {};
}

void Application::scanSkinsInDirectory(const std::string& skinPath) {
    skinFiles_.clear();
    skinIndex_ = -1;
    if (skinPath.empty()) return;
    fs::path dir = fs::path(skinPath).parent_path();
    std::error_code ec;
    if (dir.empty() || !fs::exists(dir, ec)) return;
    std::vector<fs::path> all;
    for (auto& e : fs::directory_iterator(dir, ec)) {
        if (ec) break;
        std::string ext = e.path().extension().string();
        std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c){ return (char)std::tolower(c); });
        if (e.is_regular_file() && ext == ".skn") all.push_back(e.path());
    }
    std::sort(all.begin(), all.end());
    for (auto& p : all) {
        skinFiles_.push_back(p.string());
        if (fs::equivalent(p, skinPath, ec)) skinIndex_ = (int)skinFiles_.size() - 1;
    }
}

std::string Application::resolveDefaultSkin() const {
    const char* env = getenv("TTPLAYER_SKIN");
    if (env) return findSkinFile(env);
    std::vector<std::string> candidates = {
        "Skin/Classic.skn",
        "../Skin/Classic.skn",
        "../TTPlayerv5.7.9/Skin/Classic.skn",
        "../../TTPlayerv5.7.9/Skin/Classic.skn",
        "../build/Skin/Classic.skn",
        "../../build/Skin/Classic.skn",
    };
    if (const char* base = SDL_GetBasePath()) {
        std::string d = base;
        candidates.push_back(d + "Skin/Classic.skn");
        candidates.push_back(d + "../Skin/Classic.skn");
        candidates.push_back(d + "../TTPlayerv5.7.9/Skin/Classic.skn");
        candidates.push_back(d + "../../TTPlayerv5.7.9/Skin/Classic.skn");
    }
    for (auto& c : candidates) {
        std::string p = findSkinFile(c);
        if (!p.empty()) return p;
    }
    return {};
}

void Application::cycleSkin(int direction) {
#ifdef _WIN32
    // Skin enumeration is only needed for cycling, not for the first frame.
    if (skinFiles_.empty()) scanSkinsInDirectory(skinPath_);
#endif
    if (skinFiles_.size() < 2) return;
    skinIndex_ = (skinIndex_ + direction + (int)skinFiles_.size()) % (int)skinFiles_.size();
    skinPath_ = skinFiles_[skinIndex_];
    applyLoadedSkin(true);
}

bool Application::applyLoadedSkin(bool keepPlayerPosition) {
    std::string error;
    if (!windows_.loadSkin(skinPath_, error)) {
        TTS_WARN("load skin failed: %s -> %s", skinPath_.c_str(), error.c_str());
        return false;
    }
    Rect playerPos = windows_.player() ? windows_.player()->geometry() : Rect(120, 120, 275, 116);
    windows_.applySkin();
    int px = keepPlayerPosition ? playerPos.x : 120;
    int py = keepPlayerPosition ? playerPos.y : 120;
    windows_.layoutFromSkin(px, py);
    windows_.syncWindowGeometries();
    TTS_LOG("skin loaded: %s", windows_.skin().name.c_str());
    // Debug aid: also show it on screen, which is what makes cycling through a
    // skin directory with N/P actually readable.
    if (windows_.player()) windows_.player()->showSkinName(windows_.skin().name);
    return true;
}

int Application::run(int argc, char** argv) {
    if (!parseArgs(argc, argv)) return 0;

#ifdef __linux__
    if (shouldForceX11()) {
        SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "x11");
    }
#endif
#ifdef _WIN32
    // Windows treats the click that activates an unfocused window as a
    // focus-only click and SDL swallows it by default
    // (focus_click_pending in SDL's windows backend).  A drag that begins on
    // the very click that activates the window therefore never starts, and the
    // user has to press again.  Deliver the activation click to the app so a
    // drag works on the first press, like native Windows applications.
    SDL_SetHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, "1");
#endif
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
        TTS_WARN("SDL_Init failed: %s", SDL_GetError());
        return 1;
    }
    TTS_LOG("SDL video driver: %s", SDL_GetCurrentVideoDriver());

    if (!windows_.initialize()) {
        TTS_WARN("WindowManager init failed");
        SDL_Quit();
        return 2;
    }

#ifdef _WIN32
    // The detailed startup probe intentionally observes the old ordering.
    // Normal Windows startup keeps every HWND hidden until its final geometry
    // and complete first frame are ready.
    const bool deferInitialShow = getenv("TTPLAYER_WIN_STARTUP_TEST") == nullptr &&
                                  getenv("TTPLAYER_DISABLE_STARTUP_FIX") == nullptr;
    if (deferInitialShow) windows_.setNativeShowDeferred(true);
#endif

    if (skinPath_.empty()) skinPath_ = resolveDefaultSkin();
    std::string resolved = findSkinFile(skinPath_);
    if (resolved.empty() && !skinPath_.empty()) {
        TTS_WARN("skin path not found: %s", skinPath_.c_str());
        resolved = resolveDefaultSkin();
    }
    skinPath_ = resolved;
    if (skinPath_.empty()) {
        TTS_WARN("no skin found. Use --skin <path.skn>");
        SDL_Quit();
        return 3;
    }
#ifndef _WIN32
    scanSkinsInDirectory(skinPath_);
#endif

#ifdef _WIN32
    // Startup sequencing probe.  It deliberately expands the normal compact
    // startup sequence into observable stages, but only in a finite test
    // process selected by TTPLAYER_WIN_STARTUP_TEST.
    if (const char* startupTest = getenv("TTPLAYER_WIN_STARTUP_TEST")) {
        std::string error;
        if (!windows_.loadSkin(skinPath_, error)) {
            TTS_WARN("startup_test load skin failed: %s", error.c_str());
            windows_.shutdown();
            SDL_Quit();
            return 4;
        }

        if (strcmp(startupTest, "timing") == 0) {
            const Uint64 startNs = SDL_GetTicksNS();
            windows_.applySkin();
            const Uint64 shownNs = SDL_GetTicksNS();
            int presentationAfterShowW = 0, presentationAfterShowH = 0;
            SDL_RendererLogicalPresentation presentationMode = SDL_LOGICAL_PRESENTATION_DISABLED;
            SDL_GetRenderLogicalPresentation(windows_.player()->renderer(),
                                             &presentationAfterShowW,
                                             &presentationAfterShowH,
                                             &presentationMode);
            windows_.layoutFromSkin(120, 120);
            const Uint64 layoutNs = SDL_GetTicksNS();
            windows_.syncWindowGeometries();
            const Uint64 syncNs = SDL_GetTicksNS();
            int presentationAfterSyncW = 0, presentationAfterSyncH = 0;
            SDL_GetRenderLogicalPresentation(windows_.player()->renderer(),
                                             &presentationAfterSyncW,
                                             &presentationAfterSyncH,
                                             &presentationMode);
            const bool singlePresent = isTruthy(getenv("TTPLAYER_WIN_STARTUP_SINGLE"));
            if (singlePresent) {
                windows_.setAuxVisible(WindowKind::Equalizer, false);
                windows_.setAuxVisible(WindowKind::Playlist, false);
                windows_.setAuxVisible(WindowKind::Lyric, false);
            }
            SDL_Event event{};
            int handled = 0;
            while (SDL_PollEvent(&event)) {
                windows_.handleEvent(event);
                ++handled;
            }
            const Uint64 eventsNs = SDL_GetTicksNS();
            const bool renderDetail = isTruthy(getenv("TTPLAYER_WIN_STARTUP_RENDER_DETAIL"));
            if (renderDetail) {
                SkinSurface* timedSurfaces[] = {
                    windows_.player(), windows_.equalizer(),
                    windows_.playlist(), windows_.lyric()
                };
                Uint64 renderTimes[4]{};
                Uint64 presentTimes[4]{};
                for (int i = 0; i < 4; ++i) {
                    SkinSurface* surface = timedSurfaces[i];
                    if (!surface || !surface->visible() || !surface->needsRender()) continue;
                    const Uint64 before = SDL_GetTicksNS();
                    surface->render();
                    renderTimes[i] = SDL_GetTicksNS() - before;
                }
                for (int i = 0; i < 4; ++i) {
                    SkinSurface* surface = timedSurfaces[i];
                    if (!surface || !surface->visible() || !surface->needsRender()) continue;
                    const Uint64 before = SDL_GetTicksNS();
                    surface->present();
                    presentTimes[i] = SDL_GetTicksNS() - before;
                }
                for (int i = 0; i < 4; ++i) {
                    TTS_LOG("startup_render_detail index=%d render_ms=%.3f present_ms=%.3f",
                            i, renderTimes[i] / 1000000.0,
                            presentTimes[i] / 1000000.0);
                }
            } else {
                windows_.renderAll();
            }
            const Uint64 presentNs = SDL_GetTicksNS();
            const double nsToMs = 1.0 / 1000000.0;
            TTS_LOG("startup_timing apply_ms=%.3f layout_ms=%.3f sync_ms=%.3f events_ms=%.3f present_ms=%.3f visible_to_sync_ms=%.3f visible_to_present_ms=%.3f events=%d single_present=%d presentation_after_show=%dx%d presentation_after_sync=%dx%d",
                    (shownNs - startNs) * nsToMs,
                    (layoutNs - shownNs) * nsToMs,
                    (syncNs - layoutNs) * nsToMs,
                    (eventsNs - syncNs) * nsToMs,
                    (presentNs - eventsNs) * nsToMs,
                    (syncNs - shownNs) * nsToMs,
                    (presentNs - shownNs) * nsToMs,
                    handled, singlePresent ? 1 : 0,
                    presentationAfterShowW, presentationAfterShowH,
                    presentationAfterSyncW, presentationAfterSyncH);
            windows_.shutdown();
            SDL_Quit();
            return 0;
        }

        SkinSurface* startupSurfaces[] = {
            windows_.player(), windows_.equalizer(), windows_.playlist(), windows_.lyric()
        };
        auto traceStartupStage = [&](const char* stage) {
            SDL_Event pending[128]{};
            int pendingCount = SDL_PeepEvents(pending, 128, SDL_PEEKEVENT,
                                              SDL_EVENT_FIRST, SDL_EVENT_LAST);
            if (pendingCount < 0) pendingCount = 0;
            int exposed = 0, moved = 0, resized = 0, pixelSize = 0;
            for (int i = 0; i < pendingCount; ++i) {
                switch (pending[i].type) {
                    case SDL_EVENT_WINDOW_EXPOSED: ++exposed; break;
                    case SDL_EVENT_WINDOW_MOVED: ++moved; break;
                    case SDL_EVENT_WINDOW_RESIZED: ++resized; break;
                    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED: ++pixelSize; break;
                    default: break;
                }
            }
            TTS_LOG("startup_test stage=%s pending=%d exposed=%d moved=%d resized=%d pixel_size=%d",
                    stage, pendingCount, exposed, moved, resized, pixelSize);
            for (int i = 0; i < 4; ++i) {
                SkinSurface* surface = startupSurfaces[i];
                if (!surface) continue;
                int windowW = 0, windowH = 0;
                int pixelW = 0, pixelH = 0;
                int outputW = 0, outputH = 0;
                int currentW = 0, currentH = 0;
                int presentationW = 0, presentationH = 0;
                SDL_RendererLogicalPresentation presentation = SDL_LOGICAL_PRESENTATION_DISABLED;
                SDL_GetWindowSize(surface->window(), &windowW, &windowH);
                SDL_GetWindowSizeInPixels(surface->window(), &pixelW, &pixelH);
                SDL_GetRenderOutputSize(surface->renderer(), &outputW, &outputH);
                SDL_GetCurrentRenderOutputSize(surface->renderer(), &currentW, &currentH);
                SDL_GetRenderLogicalPresentation(surface->renderer(),
                                                 &presentationW, &presentationH,
                                                 &presentation);
                TTS_LOG("startup_test surface stage=%s index=%d visible=%d dirty=%d app=%dx%d window=%dx%d pixels=%dx%d output=%dx%d current=%dx%d presentation=%dx%d mode=%d",
                        stage, i, surface->visible() ? 1 : 0,
                        surface->needsRender() ? 1 : 0,
                        surface->logicalWidth(), surface->logicalHeight(),
                        windowW, windowH, pixelW, pixelH, outputW, outputH,
                        currentW, currentH, presentationW, presentationH,
                        (int)presentation);
            }
        };

        traceStartupStage("created_hidden");
        windows_.applySkin();
        traceStartupStage("skin_applied_pre_pump");
        SDL_PumpEvents();
        traceStartupStage("skin_applied_post_pump");
        windows_.layoutFromSkin(120, 120);
        traceStartupStage("layout_pre_sync");
        windows_.syncWindowGeometries();
        traceStartupStage("geometry_synced");

        SDL_Event event{};
        int handled = 0;
        while (SDL_PollEvent(&event)) {
            windows_.handleEvent(event);
            ++handled;
        }
        TTS_LOG("startup_test handled_events=%d", handled);
        traceStartupStage("events_handled");
        windows_.renderAll();
        traceStartupStage("first_present");

        SDL_Delay(100);
        SDL_PumpEvents();
        while (SDL_PollEvent(&event)) windows_.handleEvent(event);
        windows_.renderAll();
        traceStartupStage("settled");
        windows_.shutdown();
        SDL_Quit();
        return 0;
    }
#endif

    if (!applyLoadedSkin(false)) {
        SDL_Quit();
        return 4;
    }
    windows_.syncWindowGeometries();

#ifdef _WIN32
    if (deferInitialShow) {
        // Pre-warm all four independent renderers at their final logical size.
        // Presenting while hidden avoids exposing the 275x116 construction
        // buffers; releasing the deferral then shows the completed frames.
        windows_.renderAll();
        windows_.setNativeShowDeferred(false);
        // D3D11 uses a discard swap effect for transparent windows, so a frame
        // presented while hidden is only a cache warm-up, not retained window
        // content.  Repaint synchronously after ShowWindow, before yielding to
        // the event loop/DWM; the warmed textures and text make this pass fast.
        windows_.setAllDirty();
        windows_.renderAll();
    }
#endif

#ifdef _WIN32
    // Opt-in Windows drag benchmark.  This lives outside the normal event loop
    // and is compiled only on Windows, so it cannot change Linux/X11 behavior.
    // Run separate processes when changing TTPLAYER_NO_SHAPE or
    // SDL_WINDOW_RETAIN_CONTENT: shapeSupported() intentionally caches its
    // environment switch for the lifetime of one process.
    if (const char* value = getenv("TTPLAYER_WIN_PERF_TEST")) {
        int frames = std::atoi(value);
        if (frames <= 0) frames = 180;
        frames = std::clamp(frames, 30, 1200);
        int dragScale = 1;
        if (const char* scale = getenv("TTPLAYER_WIN_DRAG_SCALE")) {
            dragScale = std::clamp(std::atoi(scale), 1, 3);
        }

        const bool singleWindow = isTruthy(getenv("TTPLAYER_WIN_PERF_SINGLE"));
        if (singleWindow) {
            windows_.setAuxVisible(WindowKind::Equalizer, false);
            windows_.setAuxVisible(WindowKind::Playlist, false);
            windows_.setAuxVisible(WindowKind::Lyric, false);
        }

        SkinSurface* surfaces[] = {
            windows_.player(), windows_.equalizer(), windows_.playlist(), windows_.lyric()
        };
        int visibleWindows = 0;
        for (SkinSurface* surface : surfaces) {
            if (surface && surface->visible()) ++visibleWindows;
        }

        // Clear startup notifications and present the fully laid-out skin once
        // before timing.  The timed dirty count therefore comes from moving the
        // native windows rather than initial skin loading.
        SDL_Event event{};
        Uint64 startupExposed = 0;
        Uint64 startupMoved = 0;
        Uint64 startupResized = 0;
        Uint64 startupPixelSize = 0;
        int windowW = 0, windowH = 0;
        int pixelW = 0, pixelH = 0;
        int outputW = 0, outputH = 0;
        SDL_GetWindowSize(windows_.player()->window(), &windowW, &windowH);
        SDL_GetWindowSizeInPixels(windows_.player()->window(), &pixelW, &pixelH);
        SDL_GetRenderOutputSize(windows_.player()->renderer(), &outputW, &outputH);
        SDL_PumpEvents();
        while (SDL_PollEvent(&event)) {
            switch (event.type) {
                case SDL_EVENT_WINDOW_EXPOSED: ++startupExposed; break;
                case SDL_EVENT_WINDOW_MOVED: ++startupMoved; break;
                case SDL_EVENT_WINDOW_RESIZED: ++startupResized; break;
                case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED: ++startupPixelSize; break;
                default: break;
            }
            windows_.handleEvent(event);
        }
        windows_.setAllDirty();
        windows_.renderAll();
        SDL_Delay(50);
        SDL_PumpEvents();
        while (SDL_PollEvent(&event)) windows_.handleEvent(event);
        windows_.renderAll();

        float startMouseX = 0.0f;
        float startMouseY = 0.0f;
        SDL_GetGlobalMouseState(&startMouseX, &startMouseY);
        windows_.beginWindowDrag(windows_.player(), startMouseX, startMouseY);

        Uint64 warpNs = 0;
        Uint64 eventNs = 0;
        Uint64 moveNs = 0;
        Uint64 renderNs = 0;
        Uint64 dirtyWindows = 0;
        Uint64 exposedEvents = 0;
        Uint64 movedEvents = 0;
        Uint64 resizedEvents = 0;
        Uint64 pixelSizeEvents = 0;
        Uint64 otherEvents = 0;
        bool warpOk = true;
        const Uint64 totalStart = SDL_GetTicksNS();

        for (int frame = 0; frame < frames; ++frame) {
            // A triangular path avoids magnetic screen-edge behavior and
            // returns close to the starting point every 80 frames.
            const int phase = frame % 80;
            const int dx = (phase <= 40 ? phase : 80 - phase) * 3 * dragScale;
            const int dy = (phase <= 40 ? phase : 80 - phase) * dragScale;

            Uint64 t0 = SDL_GetTicksNS();
            if (!SDL_WarpMouseGlobal(startMouseX + (float)dx,
                                     startMouseY + (float)dy)) {
                warpOk = false;
            }
            SDL_PumpEvents();
            warpNs += SDL_GetTicksNS() - t0;

            t0 = SDL_GetTicksNS();
            while (SDL_PollEvent(&event)) {
                switch (event.type) {
                    case SDL_EVENT_WINDOW_EXPOSED: ++exposedEvents; break;
                    case SDL_EVENT_WINDOW_MOVED: ++movedEvents; break;
                    case SDL_EVENT_WINDOW_RESIZED: ++resizedEvents; break;
                    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED: ++pixelSizeEvents; break;
                    default: ++otherEvents; break;
                }
                windows_.handleEvent(event);
            }
            eventNs += SDL_GetTicksNS() - t0;

            t0 = SDL_GetTicksNS();
            windows_.updateDrag();
            moveNs += SDL_GetTicksNS() - t0;

            for (SkinSurface* surface : surfaces) {
                if (surface && surface->visible() && surface->needsRender()) {
                    ++dirtyWindows;
                }
            }
            t0 = SDL_GetTicksNS();
            windows_.renderAll();
            renderNs += SDL_GetTicksNS() - t0;

            // Give Win32/DWM time to issue the exposure and position messages
            // caused by this frame.  This fixed wait is included only in
            // total_ms, not in the component timings above.
            SDL_Delay(8);
        }

        windows_.endWindowDrag();
        SDL_WarpMouseGlobal(startMouseX, startMouseY);
        const Uint64 totalNs = SDL_GetTicksNS() - totalStart;
        const bool shapeInstalled = SDL_GetPointerProperty(
            SDL_GetWindowProperties(windows_.player()->window()),
            SDL_PROP_WINDOW_SHAPE_POINTER, nullptr) != nullptr;
        const char* renderer = windows_.player()->renderer()
            ? SDL_GetRendererName(windows_.player()->renderer()) : "(none)";
        const bool retainContent = isTruthy(getenv("SDL_WINDOW_RETAIN_CONTENT"));
        const bool noShape = getenv("TTPLAYER_NO_SHAPE") != nullptr;
        const double nsToMs = 1.0 / 1000000.0;
        TTS_LOG("win_perf_test drag_scale=%d", dragScale);
        TTS_LOG("win_perf_test config frames=%d visible=%d single=%d renderer=%s shape=%d no_shape=%d retain=%d warp_ok=%d",
                frames, visibleWindows, singleWindow ? 1 : 0,
                renderer ? renderer : "(none)",
                shapeInstalled ? 1 : 0, noShape ? 1 : 0,
                retainContent ? 1 : 0, warpOk ? 1 : 0);
        TTS_LOG("win_perf_test startup logical=%dx%d window=%dx%d pixels=%dx%d output=%dx%d exposed=%llu moved=%llu resized=%llu pixel_size=%llu",
                windows_.player()->logicalWidth(), windows_.player()->logicalHeight(),
                windowW, windowH, pixelW, pixelH, outputW, outputH,
                (unsigned long long)startupExposed, (unsigned long long)startupMoved,
                (unsigned long long)startupResized, (unsigned long long)startupPixelSize);
        TTS_LOG("win_perf_test time total_ms=%.3f warp_ms=%.3f events_ms=%.3f move_ms=%.3f render_ms=%.3f active_ms=%.3f",
                totalNs * nsToMs, warpNs * nsToMs, eventNs * nsToMs,
                moveNs * nsToMs, renderNs * nsToMs,
                (warpNs + eventNs + moveNs + renderNs) * nsToMs);
        TTS_LOG("win_perf_test work dirty_windows=%llu exposed=%llu moved=%llu resized=%llu pixel_size=%llu other=%llu",
                (unsigned long long)dirtyWindows,
                (unsigned long long)exposedEvents, (unsigned long long)movedEvents,
                (unsigned long long)resizedEvents, (unsigned long long)pixelSizeEvents,
                (unsigned long long)otherEvents);
        windows_.shutdown();
        SDL_Quit();
        return 0;
    }
#endif

    if (getenv("TTPLAYER_UI_TEST")) {
        bool pass = true;
        auto clickAt = [&](SkinSurface* surf, int x, int y) {
            SDL_Event down{}; down.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
            down.button.windowID = surf->windowId(); down.button.x = x; down.button.y = y;
            down.button.button = SDL_BUTTON_LEFT;
            windows_.handleEvent(down);
            SDL_Event up{}; up.type = SDL_EVENT_MOUSE_BUTTON_UP;
            up.button.windowID = surf->windowId(); up.button.x = x; up.button.y = y;
            up.button.button = SDL_BUTTON_LEFT;
            windows_.handleEvent(up);
        };
        if (const SkinElement* e = windows_.skin().playerWindow.find("lyric")) {
            Rect r = e->position;
            bool before = windows_.auxVisible(WindowKind::Lyric);
            clickAt(windows_.player(), r.x + r.w / 2, r.y + r.h / 2);
            bool after = windows_.auxVisible(WindowKind::Lyric);
            clickAt(windows_.player(), r.x + r.w / 2, r.y + r.h / 2);
            bool restored = windows_.auxVisible(WindowKind::Lyric);
            TTS_LOG("ui_test lyric toggle before=%d after=%d restored=%d", before?1:0, after?1:0, restored?1:0);
            pass = pass && (before == restored) && (before != after);
        } else {
            pass = false;
        }
        if (const SkinElement* e = windows_.skin().playerWindow.find("play")) {
            Rect r = e->position;
            bool before = windows_.player()->fakePlayingForTest();
            clickAt(windows_.player(), r.x + r.w / 2, r.y + r.h / 2);
            bool playing = windows_.player()->fakePlayingForTest();
            windows_.tickAll(100);
            bool advanced = windows_.player()->fakePositionForTest() > 0;
            clickAt(windows_.player(), r.x + r.w / 2, r.y + r.h / 2);
            bool stopped = !windows_.player()->fakePlayingForTest();
            TTS_LOG("ui_test play toggle before=%d playing=%d advanced=%d stopped=%d",
                    before?1:0, playing?1:0, advanced?1:0, stopped?1:0);
            pass = pass && (!before && playing && advanced && stopped);
        } else {
            pass = false;
        }
        if (const SkinElement* e = windows_.skin().playerWindow.find("volume")) {
            Rect r = e->position;
            float before = windows_.player()->fakeVolumeForTest();
            clickAt(windows_.player(), r.x + r.w / 2, r.y + r.h / 2);
            float after = windows_.player()->fakeVolumeForTest();
            TTS_LOG("ui_test volume before=%.0f after=%.0f", before, after);
            pass = pass && std::abs(after - before) > 0.5f;
        }
        if (const SkinElement* e = windows_.skin().equalizerWindow.find("preamp")) {
            Rect r = e->position;
            clickAt(windows_.equalizer(), r.x + r.w / 2, r.y + r.h - 3);
            double preampBottom = windows_.equalizer()->preampForTest();
            bool verticalOk = preampBottom < -10.0;
            TTS_LOG("ui_test preamp bottom value=%.1f verticalOk=%d", preampBottom, verticalOk?1:0);
            pass = pass && verticalOk;
        }
        if (const SkinElement* e = windows_.skin().equalizerWindow.find("balance")) {
            Rect r = e->position;
            clickAt(windows_.equalizer(), r.x + r.w - 3, r.y + r.h / 2);
            double bal = windows_.equalizer()->preampForTest();  // balance has no getter; use first band only for vertical check
            (void)bal;
        }
        if (const SkinElement* e = windows_.skin().equalizerWindow.find("eqfactor")) {
            Rect r = e->position;
            clickAt(windows_.equalizer(), r.x + r.w / 2, r.y + r.h - 3);
            double band0 = windows_.equalizer()->bandForTest(0);
            bool bandVerticalOk = band0 < -10.0;
            TTS_LOG("ui_test eqfactor bottom value=%.1f verticalOk=%d", band0, bandVerticalOk?1:0);
            pass = pass && bandVerticalOk;
        }
        if (const SkinElement* e = windows_.skin().equalizerWindow.find("close")) {
            if (windows_.auxVisible(WindowKind::Equalizer)) {
                Rect r = e->position;
                clickAt(windows_.equalizer(), r.x + r.w / 2, r.y + r.h / 2);
                bool hidden = !windows_.auxVisible(WindowKind::Equalizer);
                TTS_LOG("ui_test eq close hidden=%d", hidden?1:0);
                pass = pass && hidden;
                windows_.setAuxVisible(WindowKind::Equalizer, true);
            }
        }
        // The equalizer switch must be a two-way state: turning it off and back
        // on has to leave the preamp and band sliders clickable again.  It used
        // to be applied inside render(), which only ever disabled them.
        if (const SkinElement* e = windows_.skin().equalizerWindow.find("enabled")) {
            auto* eq = windows_.equalizer();
            if (eq && eq->visible()) {
                const Rect r = e->position;
                const bool startEnabled = eq->eqEnabledForTest();
                const bool startAccepts = eq->bandsAcceptInputForTest();
                clickAt(eq, r.x + r.w / 2, r.y + r.h / 2);
                windows_.renderAll();
                const bool offState = eq->eqEnabledForTest();
                const bool offAccepts = eq->bandsAcceptInputForTest();
                clickAt(eq, r.x + r.w / 2, r.y + r.h / 2);
                windows_.renderAll();
                const bool backOn = eq->eqEnabledForTest();
                const bool acceptsAgain = eq->bandsAcceptInputForTest();
                // A band slider must actually respond again after re-enabling.
                double moved = 0.0;
                if (const SkinElement* f = windows_.skin().equalizerWindow.find("eqfactor")) {
                    const Rect fr = f->position;
                    clickAt(eq, fr.x + fr.w / 2, fr.y + 2);
                    moved = eq->bandForTest(0);
                }
                const bool ok = startEnabled && startAccepts && !offState && !offAccepts &&
                                backOn && acceptsAgain && moved > 10.0;
                TTS_LOG("ui_test eq switch start=%d/%d off=%d/%d backOn=%d/%d bandAfter=%.1f ok=%d",
                        startEnabled ? 1 : 0, startAccepts ? 1 : 0, offState ? 1 : 0,
                        offAccepts ? 1 : 0, backOn ? 1 : 0, acceptsAgain ? 1 : 0, moved,
                        ok ? 1 : 0);
                pass = pass && ok;
            }
        }
        // X11 input shaping is installed directly and therefore never appears
        // in SDL's renderer-composited shape property.  In particular, CPU
        // rendering must not install that SDL property: its unsupported custom
        // blend mode paints the background over every dynamic control.
        {
            const bool shapeInstalled = SDL_GetPointerProperty(
                SDL_GetWindowProperties(windows_.player()->window()),
                SDL_PROP_WINDOW_SHAPE_POINTER, nullptr) != nullptr;
            const bool software = renderBackend() == RenderBackend::Software;
            const bool shapeOk = software ? !shapeInstalled : true;
            TTS_LOG("ui_test shape software=%d installed=%d ok=%d", software ? 1 : 0,
                    shapeInstalled ? 1 : 0, shapeOk ? 1 : 0);
            pass = pass && shapeOk;
        }
        TTS_LOG("ui_test result pass=%d", pass?1:0);
        return pass ? 0 : 1;
    }

    if (getenv("TTPLAYER_RESIZE_TEST")) {
        auto* pl = windows_.playlist();
        bool pass = true;
        const void* playlistShape = SDL_GetPointerProperty(
            SDL_GetWindowProperties(pl->window()), SDL_PROP_WINDOW_SHAPE_POINTER, nullptr);
        bool noStaleShape = playlistShape == nullptr;
        TTS_LOG("resize_test SDL compositor shape absent=%d", noStaleShape ? 1 : 0);
        pass = pass && noStaleShape;
        // Keep the basic geometry tests away from every other finite edge;
        // magnetic behavior is exercised explicitly below.
        windows_.equalizer()->setVisible(false);
        windows_.lyric()->setVisible(false);
        pl->setGeometry(Rect(600, 400, pl->logicalWidth(), pl->logicalHeight()));
        windows_.syncWindowGeometries();
        auto warp = [&](int gx, int gy) { SDL_WarpMouseGlobal(gx, gy); SDL_PumpEvents(); SDL_Delay(20); };
        auto downAtLocal = [&](int lx, int ly) {
            Rect sys = pl->systemGeometry();
            warp(sys.x + lx, sys.y + ly);
            SDL_Event down{}; down.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
            down.button.windowID = pl->windowId(); down.button.x = lx; down.button.y = ly;
            down.button.button = SDL_BUTTON_LEFT;
            windows_.handleEvent(down);
        };
        auto moveToLocal = [&](int lx, int ly) {
            Rect sys = pl->systemGeometry();
            warp(sys.x + lx, sys.y + ly);
            SDL_Event motion{}; motion.type = SDL_EVENT_MOUSE_MOTION;
            motion.motion.windowID = pl->windowId(); motion.motion.x = lx; motion.motion.y = ly;
            windows_.handleEvent(motion);
            windows_.updateInteractive();
        };
        auto upAtLocal = [&](int lx, int ly) {
            SDL_Event up{}; up.type = SDL_EVENT_MOUSE_BUTTON_UP;
            up.button.windowID = pl->windowId(); up.button.x = lx; up.button.y = ly;
            up.button.button = SDL_BUTTON_LEFT;
            windows_.handleEvent(up);
        };

        // Snapped bottom-right multi-step drag: every motion must accumulate.
        Rect before = pl->geometry();
        downAtLocal(before.w - 4, before.h - 4);
        for (int step = 1; step <= 6; ++step) {
            moveToLocal(before.w - 4 + step * 10, before.h - 4 + step * 5);
            SDL_Delay(5);
        }
        // Mid-gesture read: the interactive path no longer syncs implicitly,
        // so ask for the confirmed geometry explicitly here.
        pl->syncToWindow();
        Rect sysMid = pl->systemGeometry();
        bool followedLive = sysMid.w >= before.w + 50 && sysMid.h >= before.h + 20;
        TTS_LOG("resize_test live-follow mid logical=%dx%d system=%dx%d ok=%d",
                pl->geometry().w, pl->geometry().h, sysMid.w, sysMid.h, followedLive ? 1 : 0);
        pass = pass && followedLive;
        upAtLocal(before.w + 60, before.h + 30);
        windows_.syncWindowGeometriesAfterResize();
        Rect afterRight = pl->geometry();
        bool rightOk = afterRight.w >= before.w + 55 && afterRight.h >= before.h + 25 &&
                       afterRight.x == before.x;
        TTS_LOG("resize_test snapped-multistep %d,%d %dx%d -> %d,%d %dx%d ok=%d",
                before.x, before.y, before.w, before.h,
                afterRight.x, afterRight.y, afterRight.w, afterRight.h, rightOk ? 1 : 0);
        pass = pass && rightOk;

        // Captured pointer events are not guaranteed to retain the source
        // window ID on every backend. Motion and release must still complete
        // the active resize when they arrive with windowID=0.
        before = pl->geometry();
        {
            Rect sys = pl->systemGeometry();
            const int startGX = sys.x + before.w - 4;
            const int startGY = sys.y + before.h / 2;
            warp(startGX, startGY);
            SDL_Event down{}; down.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
            down.button.windowID = pl->windowId(); down.button.x = before.w - 4;
            down.button.y = before.h / 2; down.button.button = SDL_BUTTON_LEFT;
            windows_.handleEvent(down);
            warp(startGX + 24, startGY);
            SDL_Event motion{}; motion.type = SDL_EVENT_MOUSE_MOTION;
            motion.motion.windowID = 0;
            windows_.handleEvent(motion);
            windows_.updateInteractive();
            SDL_Event up{}; up.type = SDL_EVENT_MOUSE_BUTTON_UP;
            up.button.windowID = 0; up.button.button = SDL_BUTTON_LEFT;
            windows_.handleEvent(up);
        }
        windows_.syncWindowGeometriesAfterResize();
        Rect afterLostRelease = pl->geometry();
        bool lostReleaseEnded = !pl->isResizing() && !windows_.isResizing() &&
                                afterLostRelease.w >= before.w + 20;
        SDL_Event strayMotion{}; strayMotion.type = SDL_EVENT_MOUSE_MOTION;
        strayMotion.motion.windowID = 0;
        windows_.handleEvent(strayMotion);
        windows_.updateInteractive();
        bool stableAfterLostRelease = pl->geometry() == afterLostRelease;
        TTS_LOG("resize_test lost-release width=%d->%d ended=%d stable=%d",
                before.w, afterLostRelease.w, lostReleaseEnded ? 1 : 0,
                stableAfterLostRelease ? 1 : 0);
        pass = pass && lostReleaseEnded && stableAfterLostRelease;

        // Left edge drag: width grows to the left, right edge stays fixed.
        before = pl->geometry();
        bool leftLiveAnchored = true;
        {
            Rect sys = pl->systemGeometry();
            int startGX = sys.x + 3, startGY = sys.y + before.h / 2;
            const int fixedRight = before.x + before.w;
            warp(startGX, startGY);
            SDL_Event down{}; down.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
            down.button.windowID = pl->windowId(); down.button.x = 3; down.button.y = before.h / 2;
            down.button.button = SDL_BUTTON_LEFT; windows_.handleEvent(down);
            for (int step = 1; step <= 6; ++step) {
                warp(startGX - step * 10, startGY);
                SDL_Event motion{}; motion.type = SDL_EVENT_MOUSE_MOTION;
                motion.motion.windowID = pl->windowId(); motion.motion.x = 0; motion.motion.y = 0;
                windows_.handleEvent(motion);
                windows_.updateInteractive();
                SDL_PumpEvents();
                SDL_Delay(5);
                Rect live = pl->systemGeometry();
                leftLiveAnchored = leftLiveAnchored &&
                                   std::abs(live.x + live.w - fixedRight) <= 1;
            }
            SDL_Event up{}; up.type = SDL_EVENT_MOUSE_BUTTON_UP;
            up.button.windowID = pl->windowId(); up.button.x = 0; up.button.y = 0;
            up.button.button = SDL_BUTTON_LEFT; windows_.handleEvent(up);
        }
        windows_.syncWindowGeometriesAfterResize();
        Rect afterLeft = pl->geometry();
        bool leftOk = afterLeft.w == before.w + 60 && afterLeft.x == before.x - 60 &&
                      afterLeft.x + afterLeft.w == before.x + before.w;
        TTS_LOG("resize_test left %d,%d %dx%d -> %d,%d %dx%d anchoredLive=%d ok=%d",
                before.x, before.y, before.w, before.h,
                afterLeft.x, afterLeft.y, afterLeft.w, afterLeft.h,
                leftLiveAnchored ? 1 : 0, leftOk ? 1 : 0);
        pass = pass && leftOk && leftLiveAnchored;

        // Top edge drag: height grows upward, bottom edge stays fixed.
        before = pl->geometry();
        {
            Rect sys = pl->systemGeometry();
            int startGX = sys.x + before.w / 2, startGY = sys.y + 3;
            warp(startGX, startGY);
            SDL_Event down{}; down.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
            down.button.windowID = pl->windowId(); down.button.x = before.w / 2; down.button.y = 3;
            down.button.button = SDL_BUTTON_LEFT; windows_.handleEvent(down);
            for (int step = 1; step <= 5; ++step) {
                warp(startGX, startGY - step * 10);
                SDL_Event motion{}; motion.type = SDL_EVENT_MOUSE_MOTION;
                motion.motion.windowID = pl->windowId(); motion.motion.x = 0; motion.motion.y = 0;
                windows_.handleEvent(motion);
                windows_.updateInteractive();
            }
            SDL_Event up{}; up.type = SDL_EVENT_MOUSE_BUTTON_UP;
            up.button.windowID = pl->windowId(); up.button.x = 0; up.button.y = 0;
            up.button.button = SDL_BUTTON_LEFT; windows_.handleEvent(up);
        }
        windows_.syncWindowGeometriesAfterResize();
        Rect afterTop = pl->geometry();
        bool topOk = afterTop.h == before.h + 50 && afterTop.y == before.y - 50 &&
                     afterTop.y + afterTop.h == before.y + before.h;
        TTS_LOG("resize_test top %d,%d %dx%d -> %d,%d %dx%d ok=%d",
                before.x, before.y, before.w, before.h,
                afterTop.x, afterTop.y, afterTop.w, afterTop.h, topOk ? 1 : 0);
        pass = pass && topOk;

        // Right edge: enter the 12 px magnetic buffer while the finite
        // vertical segments overlap. The dead zone is bound to the window and
        // symmetric: the edge holds while the desired edge stays within the
        // threshold in both directions, then releases with the window
        // catching up to the pointer. Start the playlist at its full skin
        // base size so the drag deltas are never clamped by the minimum
        // size, and place its right edge exactly one threshold left of the
        // player so the first pixel of travel enters the magnetic region.
        const SkinWindow& plw = windows_.skin().playlistWindow;
        const int plBaseW = plw.background && plw.background->valid() ? plw.background->width : 268;
        const int plBaseH = plw.background && plw.background->valid() ? plw.background->height : 120;
        windows_.player()->setGeometry(Rect(700, 200, 268, 165));
        pl->setGeometry(Rect(700 - plBaseW - 12, 220, plBaseW, plBaseH));
        windows_.player()->syncToWindow();
        pl->syncToWindow();
        Rect magneticStart = pl->geometry();
        Rect magneticEntry, magneticHeld, magneticForward, magneticExit;
        Rect magneticBackward, magneticReentered;
        {
            Rect sys = pl->systemGeometry();
            const int startGX = sys.x + magneticStart.w - 4;
            const int startGY = sys.y + magneticStart.h / 2;
            warp(startGX, startGY);
            SDL_Event down{}; down.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
            down.button.windowID = pl->windowId(); down.button.x = magneticStart.w - 4;
            down.button.y = magneticStart.h / 2; down.button.button = SDL_BUTTON_LEFT;
            windows_.handleEvent(down);
            auto moveRight = [&](int delta) {
                warp(startGX + delta, startGY);
                SDL_Event motion{}; motion.type = SDL_EVENT_MOUSE_MOTION;
                motion.motion.windowID = 0;
                windows_.handleEvent(motion);
                windows_.updateInteractive();
                pl->syncToWindow();
                return pl->geometry();
            };
            magneticEntry = moveRight(1);
            magneticHeld = moveRight(13);
            magneticForward = moveRight(24);
            magneticExit = moveRight(25);
            magneticBackward = moveRight(13);
            magneticReentered = moveRight(1);
            SDL_Event up{}; up.type = SDL_EVENT_MOUSE_BUTTON_UP;
            up.button.windowID = 0; up.button.button = SDL_BUTTON_LEFT;
            windows_.handleEvent(up);
        }
        const int targetX = windows_.player()->geometry().left();
        bool resizeSnapEntry = magneticEntry.right() + 1 == targetX;
        bool resizeSnapHeld = magneticHeld.right() + 1 == targetX;
        bool resizeSnapForward = magneticForward.right() + 1 == targetX;
        bool resizeSnapExit = magneticExit.right() + 1 ==
                              targetX + windows_.snapThreshold() + 1;
        bool resizeSnapBackward = magneticBackward.right() + 1 == targetX;
        bool resizeSnapReentered = magneticReentered.right() + 1 == targetX;
        TTS_LOG("resize_test magnetic-right entry=%d held=%d forward=%d exit=%d backward=%d reentered=%d",
                resizeSnapEntry ? 1 : 0, resizeSnapHeld ? 1 : 0,
                resizeSnapForward ? 1 : 0, resizeSnapExit ? 1 : 0,
                resizeSnapBackward ? 1 : 0, resizeSnapReentered ? 1 : 0);
        pass = pass && resizeSnapEntry && resizeSnapHeld && resizeSnapForward &&
               resizeSnapExit && resizeSnapBackward && resizeSnapReentered;

        // The same finite-edge rule as movement snapping: a nearby coordinate
        // on an anchor's extension is not eligible. Drag by 60 px so the
        // growth always exceeds the playlist's skin base size; the vertical
        // segments never overlap, so nothing attracts along the way.
        pl->setGeometry(Rect(400, 500, plBaseW, plBaseH));
        pl->syncToWindow();
        Rect extensionStart = pl->geometry();
        TTS_LOG("resize_test extension-debug start=%d,%d %dx%d base=%dx%d", extensionStart.x,
                extensionStart.y, extensionStart.w, extensionStart.h, plBaseW, plBaseH);
        Rect extensionResult;
        {
            Rect sys = pl->systemGeometry();
            const int startGX = sys.x + extensionStart.w - 4;
            const int startGY = sys.y + extensionStart.h / 2;
            warp(startGX, startGY);
            SDL_Event down{}; down.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
            down.button.windowID = pl->windowId(); down.button.x = extensionStart.w - 4;
            down.button.y = extensionStart.h / 2; down.button.button = SDL_BUTTON_LEFT;
            windows_.handleEvent(down);
            warp(startGX + 60, startGY);
            SDL_Event motion{}; motion.type = SDL_EVENT_MOUSE_MOTION;
            motion.motion.windowID = 0; windows_.handleEvent(motion);
            windows_.updateInteractive();
            pl->syncToWindow();
            extensionResult = pl->geometry();
            SDL_Event up{}; up.type = SDL_EVENT_MOUSE_BUTTON_UP;
            up.button.windowID = 0; up.button.button = SDL_BUTTON_LEFT;
            windows_.handleEvent(up);
        }
        bool resizeExtensionFree = extensionResult.right() + 1 ==
                                   extensionStart.right() + 1 + 60;
        TTS_LOG("resize_test magnetic-extension edge=%d expected=%d free=%d",
                extensionResult.right() + 1, extensionStart.right() + 1 + 60,
                resizeExtensionFree ? 1 : 0);
        pass = pass && resizeExtensionFree;

        // Left and top edges use the same mapping while preserving their
        // opposite edge: entry snaps, the window-bound dead zone holds on
        // either side, release happens past the threshold.
        pl->setGeometry(Rect(1000, 220, 300, 120));
        pl->syncToWindow();
        Rect leftStart = pl->geometry();
        Rect leftEntry, leftHeld, leftCrossed, leftExit;
        {
            Rect sys = pl->systemGeometry();
            const int startGX = sys.x + 3;
            const int startGY = sys.y + leftStart.h / 2;
            warp(startGX, startGY);
            SDL_Event down{}; down.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
            down.button.windowID = pl->windowId(); down.button.x = 3;
            down.button.y = leftStart.h / 2; down.button.button = SDL_BUTTON_LEFT;
            windows_.handleEvent(down);
            auto moveLeft = [&](int delta) {
                warp(startGX + delta, startGY);
                SDL_Event motion{}; motion.type = SDL_EVENT_MOUSE_MOTION;
                motion.motion.windowID = 0; windows_.handleEvent(motion);
                windows_.updateInteractive();
                pl->syncToWindow();
                return pl->geometry();
            };
            leftEntry = moveLeft(-21);
            leftHeld = moveLeft(-32);
            leftCrossed = moveLeft(-33);
            leftExit = moveLeft(-45);
            SDL_Event up{}; up.type = SDL_EVENT_MOUSE_BUTTON_UP;
            up.button.windowID = 0; up.button.button = SDL_BUTTON_LEFT;
            windows_.handleEvent(up);
        }
        const int playerRightBoundary = windows_.player()->geometry().right() + 1;
        bool resizeLeftMagnetic = leftEntry.left() == playerRightBoundary &&
                                  leftHeld.left() == playerRightBoundary &&
                                  leftCrossed.left() == playerRightBoundary &&
                                  leftEntry.right() == leftStart.right();
        bool resizeLeftReleased = leftExit.left() ==
                                  playerRightBoundary - windows_.snapThreshold() - 1;

        pl->setGeometry(Rect(720, 397, 300, 120));
        pl->syncToWindow();
        Rect topStart = pl->geometry();
        Rect topEntry, topHeld, topCrossed, topExit;
        {
            Rect sys = pl->systemGeometry();
            const int startGX = sys.x + topStart.w / 2;
            const int startGY = sys.y + 3;
            warp(startGX, startGY);
            SDL_Event down{}; down.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
            down.button.windowID = pl->windowId(); down.button.x = topStart.w / 2;
            down.button.y = 3; down.button.button = SDL_BUTTON_LEFT;
            windows_.handleEvent(down);
            auto moveTop = [&](int delta) {
                warp(startGX, startGY + delta);
                SDL_Event motion{}; motion.type = SDL_EVENT_MOUSE_MOTION;
                motion.motion.windowID = 0; windows_.handleEvent(motion);
                windows_.updateInteractive();
                pl->syncToWindow();
                return pl->geometry();
            };
            topEntry = moveTop(-21);
            topHeld = moveTop(-32);
            topCrossed = moveTop(-33);
            topExit = moveTop(-45);
            SDL_Event up{}; up.type = SDL_EVENT_MOUSE_BUTTON_UP;
            up.button.windowID = 0; up.button.button = SDL_BUTTON_LEFT;
            windows_.handleEvent(up);
        }
        const int playerBottomBoundary = windows_.player()->geometry().bottom() + 1;
        bool resizeTopMagnetic = topEntry.top() == playerBottomBoundary &&
                                 topHeld.top() == playerBottomBoundary &&
                                 topCrossed.top() == playerBottomBoundary &&
                                 topEntry.bottom() == topStart.bottom();
        bool resizeTopReleased = topExit.top() ==
                                 playerBottomBoundary - windows_.snapThreshold() - 1;
        TTS_LOG("resize_test magnetic-opposite left=%d leftReleased=%d top=%d topReleased=%d",
                resizeLeftMagnetic ? 1 : 0, resizeLeftReleased ? 1 : 0,
                resizeTopMagnetic ? 1 : 0, resizeTopReleased ? 1 : 0);
        pass = pass && resizeLeftMagnetic && resizeLeftReleased &&
               resizeTopMagnetic && resizeTopReleased;

        windows_.player()->setGeometry(Rect(700, 400, 268, 165));
        windows_.player()->syncToWindow();
        pl->setGeometry(Rect(720, 250, 300, 118));
        pl->syncToWindow();
        Rect bottomStart = pl->geometry();
        Rect bottomEntry, bottomHeld, bottomCrossed, bottomExit;
        {
            Rect sys = pl->systemGeometry();
            const int startGX = sys.x + bottomStart.w / 2;
            const int startGY = sys.y + bottomStart.h - 4;
            warp(startGX, startGY);
            SDL_Event down{}; down.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
            down.button.windowID = pl->windowId(); down.button.x = bottomStart.w / 2;
            down.button.y = bottomStart.h - 4; down.button.button = SDL_BUTTON_LEFT;
            windows_.handleEvent(down);
            auto moveBottom = [&](int delta) {
                warp(startGX, startGY + delta);
                SDL_Event motion{}; motion.type = SDL_EVENT_MOUSE_MOTION;
                motion.motion.windowID = 0; windows_.handleEvent(motion);
                windows_.updateInteractive();
                pl->syncToWindow();
                return pl->geometry();
            };
            bottomEntry = moveBottom(21);
            bottomHeld = moveBottom(32);
            bottomCrossed = moveBottom(33);
            bottomExit = moveBottom(45);
            SDL_Event up{}; up.type = SDL_EVENT_MOUSE_BUTTON_UP;
            up.button.windowID = 0; up.button.button = SDL_BUTTON_LEFT;
            windows_.handleEvent(up);
        }
        const int playerTopBoundary = windows_.player()->geometry().top();
        bool resizeBottomMagnetic = bottomEntry.bottom() + 1 == playerTopBoundary &&
                                    bottomHeld.bottom() + 1 == playerTopBoundary &&
                                    bottomCrossed.bottom() + 1 == playerTopBoundary &&
                                    bottomEntry.top() == bottomStart.top();
        bool resizeBottomReleased = bottomExit.bottom() + 1 ==
                                    playerTopBoundary + windows_.snapThreshold() + 1;
        TTS_LOG("resize_test magnetic-bottom ok=%d released=%d",
                resizeBottomMagnetic ? 1 : 0, resizeBottomReleased ? 1 : 0);
        pass = pass && resizeBottomMagnetic && resizeBottomReleased;

        // Bottom edge at work-area bottom: top must not move.
        {
            SDL_Rect usable{};
            SDL_DisplayID disp = SDL_GetDisplayForWindow(pl->window());
            if (!SDL_GetDisplayUsableBounds(disp, &usable)) usable = {0, 0, 1920, 1080};
            Rect atBottom = pl->geometry();
            atBottom.y = usable.y + usable.h - atBottom.h;
            pl->setGeometry(atBottom);
            pl->syncToWindow();
            before = pl->geometry();
            downAtLocal(before.w / 2, before.h - 4);
            for (int step = 1; step <= 8; ++step) moveToLocal(before.w / 2, before.h - 4 + step * 10);
            upAtLocal(before.w / 2, before.h + 80);
            windows_.syncWindowGeometriesAfterResize();
            Rect afterBottom = pl->geometry();
            bool bottomOk = afterBottom.y == before.y && afterBottom.h >= before.h;
            TTS_LOG("resize_test screen-bottom %d,%d %dx%d -> %d,%d %dx%d ok=%d",
                    before.x, before.y, before.w, before.h,
                    afterBottom.x, afterBottom.y, afterBottom.w, afterBottom.h, bottomOk ? 1 : 0);
            pass = pass && bottomOk;
        }

        bool cursorRight = pl->resizeEdgesAt(pl->logicalWidth() - 4, pl->logicalHeight() / 2) == ResizeEdges::Right;
        bool cursorCorner = (pl->resizeEdgesAt(pl->logicalWidth() - 4, pl->logicalHeight() - 4) &
                            (ResizeEdges::Right | ResizeEdges::Bottom)) == (ResizeEdges::Right | ResizeEdges::Bottom);
        TTS_LOG("resize_test cursors right=%d corner=%d", cursorRight ? 1 : 0, cursorCorner ? 1 : 0);
        pass = pass && cursorRight && cursorCorner;

        // Read the pixels straight after render(), before any present: the
        // contents of a swapped-out back buffer are undefined, so sampling
        // after renderAll() only happened to work while every pointer event
        // still forced a repaint.
        windows_.renderAll(); SDL_PumpEvents(); SDL_Delay(16);
        pl->render();
        int opaque = pl->countOpaquePixels();
        pass = pass && pl->visible() && opaque > 100;
        TTS_LOG("resize_test result pass=%d opaque=%d", pass ? 1 : 0, opaque);
        return pass ? 0 : 1;
    }

    if (const char* cycleMode = getenv("TTPLAYER_SKIN_CYCLE_TEST")) {


        // Reproduces pressing N: switching skins must not put the auxiliary
        // windows back into the task bar, and must not lose the user's current
        // show/hide choices.
        struct Aux { WindowKind kind; SkinSurface* surface; const char* name; };
        const Aux aux[] = {
            {WindowKind::Equalizer, windows_.equalizer(), "eq"},
            {WindowKind::Playlist, windows_.playlist(), "playlist"},
            {WindowKind::Lyric, windows_.lyric(), "lyric"},
        };
        auto isUtility = [](SkinSurface* s) {
            return s && s->window() &&
                   (SDL_GetWindowFlags(s->window()) & SDL_WINDOW_UTILITY) != 0;
        };
        auto isBoundToMain = [&](SkinSurface* s) {
            return s && s->window() && windows_.player() &&
                   SDL_GetWindowParent(s->window()) == windows_.player()->window();
        };
        bool pass = true;
        // Optional: reproduce the state where the lyric window is pinned, since
        // switching skins re-asserts always-on-top on every load.
        if (getenv("TTPLAYER_CYCLE_ONTOP") && windows_.lyric()) {
            windows_.lyric()->setAlwaysOnTop(true);
            SDL_PumpEvents(); SDL_Delay(100);
        }
        const int rounds = std::max(1, atoi(cycleMode[0] >= '0' && cycleMode[0] <= '9' ? cycleMode : "3"));
        for (int round = 0; round < rounds; ++round) {
            cycleSkin(1);
            SDL_PumpEvents(); SDL_Delay(150);
            windows_.renderAll();
            int n = 0;
            bool roundOk = true;
            for (const Aux& a : aux) {
                const bool ok = isUtility(a.surface) && isBoundToMain(a.surface);
                roundOk = roundOk && ok;
                ++n;
            }
            TTS_LOG("skin_cycle_test round=%d skin=%s utility+transient eq/pl/lyric=%d/%d/%d visible=%d/%d/%d ok=%d",
                    round + 1, windows_.skin().name.c_str(),
                    (isUtility(aux[0].surface) && isBoundToMain(aux[0].surface)) ? 1 : 0,
                    (isUtility(aux[1].surface) && isBoundToMain(aux[1].surface)) ? 1 : 0,
                    (isUtility(aux[2].surface) && isBoundToMain(aux[2].surface)) ? 1 : 0,
                    aux[0].surface->visible() ? 1 : 0, aux[1].surface->visible() ? 1 : 0,
                    aux[2].surface->visible() ? 1 : 0, roundOk ? 1 : 0);
            pass = pass && roundOk;
        }
        TTS_LOG("skin_cycle_test result pass=%d", pass ? 1 : 0);
        if (strcmp(cycleMode, "hold") == 0) {
            for (int i = 0; i < 80; ++i) { SDL_PumpEvents(); windows_.renderAll(); SDL_Delay(100); }
        }
        return pass ? 0 : 1;
    }

    if (const char* taskbarMode = getenv("TTPLAYER_TASKBAR_TEST")) {

        // Auxiliary windows must stay out of the task bar across a hide/show
        // cycle: switching skins changes their visibility, which unmaps and
        // remaps them, and a lost window type puts them back in the task bar.
        struct Aux { WindowKind kind; SkinSurface* surface; const char* name; };
        const Aux aux[] = {
            {WindowKind::Equalizer, windows_.equalizer(), "eq"},
            {WindowKind::Playlist, windows_.playlist(), "playlist"},
            {WindowKind::Lyric, windows_.lyric(), "lyric"},
        };
        auto isUtility = [](SkinSurface* s) {
            return s && s->window() &&
                   (SDL_GetWindowFlags(s->window()) & SDL_WINDOW_UTILITY) != 0;
        };
        // The owner/transient relationship is what keeps the auxiliaries above
        // the main window and manages the group; it must survive hide/show too.
        auto isBoundToMain = [&](SkinSurface* s) {
            return s && s->window() && windows_.player() &&
                   SDL_GetWindowParent(s->window()) == windows_.player()->window();
        };
        bool pass = true;
        for (const Aux& a : aux) windows_.setAuxVisible(a.kind, true);
        SDL_PumpEvents(); SDL_Delay(120);
        bool before[3] = {}, after[3] = {};
        int n = 0;
        for (const Aux& a : aux) before[n++] = isUtility(a.surface) && isBoundToMain(a.surface);
        // Repeat the cycle: the reported symptom shows up after closing a
        // sub-window from the main window and opening it again.
        for (int cycle = 0; cycle < 5; ++cycle) {
            for (const Aux& a : aux) windows_.setAuxVisible(a.kind, false);
            SDL_PumpEvents(); SDL_Delay(120);
            for (const Aux& a : aux) windows_.setAuxVisible(a.kind, true);
            SDL_PumpEvents(); SDL_Delay(120);
            windows_.renderAll();
        }
        n = 0;
        for (const Aux& a : aux) {
            after[n] = isUtility(a.surface) && isBoundToMain(a.surface);
            TTS_LOG("taskbar_test %s utility+transient before=%d after=%d", a.name,
                    before[n] ? 1 : 0, after[n] ? 1 : 0);
            pass = pass && before[n] && after[n];
            ++n;
        }
        TTS_LOG("taskbar_test result pass=%d", pass ? 1 : 0);
        if (strcmp(taskbarMode, "hold") == 0) {
            // Stay alive so an external tool can inspect the window manager's view.
            for (int i = 0; i < 80; ++i) { SDL_PumpEvents(); windows_.renderAll(); SDL_Delay(100); }
        }
        return pass ? 0 : 1;
    }

    if (getenv("TTPLAYER_STATE_TEST")) {
        // Hiding and re-showing an auxiliary window must put it back exactly
        // where it was, and must not move any other window.
        struct Aux { WindowKind kind; SkinSurface* surface; const char* name; };
        const Aux aux[] = {
            {WindowKind::Equalizer, windows_.equalizer(), "eq"},
            {WindowKind::Playlist, windows_.playlist(), "playlist"},
            {WindowKind::Lyric, windows_.lyric(), "lyric"},
        };
        bool pass = true;
        // Start from a deterministic, clearly non-snapped layout so a stray
        // magnetic snap during show/hide would be visible as a mismatch.
        windows_.player()->setPosition(120, 120);
        int spread = 0;
        for (const Aux& a : aux) {
            if (!a.surface) { pass = false; continue; }
            windows_.setAuxVisible(a.kind, true);
            a.surface->setPosition(500 + spread * 40, 300 + spread * 90);
            spread++;
        }
        SDL_PumpEvents(); SDL_Delay(60);
        windows_.syncWindowGeometries();

        for (const Aux& a : aux) {
            if (!a.surface || !a.surface->visible()) {
                TTS_LOG("state_test %s skipped (not available in skin)", a.name);
                continue;
            }
            const Rect before = a.surface->geometry();
            Rect othersBefore[3];
            int n = 0;
            for (const Aux& o : aux) {
                if (o.surface != a.surface) othersBefore[n++] = o.surface->geometry();
            }
            const Rect playerBefore = windows_.player()->geometry();

            windows_.setAuxVisible(a.kind, false);
            SDL_PumpEvents(); SDL_Delay(60);
            windows_.setAuxVisible(a.kind, true);
            SDL_PumpEvents(); SDL_Delay(60);

            const Rect after = a.surface->geometry();
            const bool restored = after == before;
            bool othersStable = windows_.player()->geometry() == playerBefore;
            n = 0;
            for (const Aux& o : aux) {
                if (o.surface != a.surface) othersStable = othersStable && o.surface->geometry() == othersBefore[n++];
            }
            TTS_LOG("state_test %s %d,%d %dx%d -> %d,%d %dx%d restored=%d othersStable=%d",
                    a.name, before.x, before.y, before.w, before.h,
                    after.x, after.y, after.w, after.h, restored ? 1 : 0,
                    othersStable ? 1 : 0);
            pass = pass && restored && othersStable;
        }
        // Second phase: the cases that actually used to scramble the layout.
        // (a) a window docked exactly on the player's bottom edge, and
        // (b) a window sitting just inside the magnetic threshold but not
        //     snapped.  A visibility change must preserve both exactly instead
        //     of re-snapping them.
        if (windows_.playlist() && windows_.lyric()) {
            const Rect p = windows_.player()->geometry();
            windows_.setAuxVisible(WindowKind::Playlist, true);
            windows_.setAuxVisible(WindowKind::Lyric, true);
            windows_.playlist()->setPosition(p.x, p.bottom() + 1);          // docked
            windows_.lyric()->setPosition(p.x + 5, p.bottom() + 1 +
                                          windows_.playlist()->geometry().h + 5);  // near, not snapped
            SDL_PumpEvents(); SDL_Delay(60);
            windows_.syncWindowGeometries();
            const Rect dockedBefore = windows_.playlist()->geometry();
            const Rect nearBefore = windows_.lyric()->geometry();

            windows_.setAuxVisible(WindowKind::Playlist, false);
            SDL_PumpEvents(); SDL_Delay(60);
            windows_.setAuxVisible(WindowKind::Playlist, true);
            SDL_PumpEvents(); SDL_Delay(60);
            const bool dockedKept = windows_.playlist()->geometry() == dockedBefore;
            const bool nearKept = windows_.lyric()->geometry() == nearBefore;
            TTS_LOG("state_test docked %d,%d -> %d,%d kept=%d ; near-threshold %d,%d -> %d,%d kept=%d",
                    dockedBefore.x, dockedBefore.y, windows_.playlist()->geometry().x,
                    windows_.playlist()->geometry().y, dockedKept ? 1 : 0,
                    nearBefore.x, nearBefore.y, windows_.lyric()->geometry().x,
                    windows_.lyric()->geometry().y, nearKept ? 1 : 0);
            pass = pass && dockedKept && nearKept;
        }

        TTS_LOG("state_test result pass=%d", pass ? 1 : 0);
        return pass ? 0 : 1;
    }

    if (getenv("TTPLAYER_SNAP_TEST")) {
        const auto& lay = windows_.skin().layoutConfig;
        TTS_LOG("layout player=%d,%d,%d,%d eq=%d,%d,%d,%d pl=%d,%d,%d,%d lyric=%d,%d,%d,%d",
            lay.playerWindow.geometry.x, lay.playerWindow.geometry.y, lay.playerWindow.geometry.w, lay.playerWindow.geometry.h,
            lay.equalizerWindow.geometry.x, lay.equalizerWindow.geometry.y, lay.equalizerWindow.geometry.w, lay.equalizerWindow.geometry.h,
            lay.playlistWindow.geometry.x, lay.playlistWindow.geometry.y, lay.playlistWindow.geometry.w, lay.playlistWindow.geometry.h,
            lay.lyricWindow.geometry.x, lay.lyricWindow.geometry.y, lay.lyricWindow.geometry.w, lay.lyricWindow.geometry.h);
        auto syncAll = [&] {
            if (windows_.player()) windows_.player()->syncToWindow();
            if (windows_.equalizer()) windows_.equalizer()->syncToWindow();
            if (windows_.playlist()) windows_.playlist()->syncToWindow();
            if (windows_.lyric()) windows_.lyric()->syncToWindow();
        };
        auto pos = [](SkinSurface* s) { return s ? s->geometry() : Rect(); };

        // Establish a deterministic stacked layout first: player on top,
        // playlist, equalizer and lyric stacked below it, all left-aligned.
        // This decouples every later expectation from the skin's own window
        // arrangement (sidecar layouts, default positions and window widths
        // all differ between skins). The lyric ends up at the very bottom so
        // the finite-edge test's drop-off region below the equalizer is free
        // of other windows' edges.
        {
            const Rect p = pos(windows_.player());
            const Rect pl = pos(windows_.playlist());
            const Rect e = pos(windows_.equalizer());
            const int stackX = 160, stackY = 145;
            windows_.player()->setPosition(stackX, stackY);
            windows_.playlist()->setPosition(stackX, stackY + p.h);
            windows_.equalizer()->setPosition(stackX, stackY + p.h + pl.h);
            windows_.lyric()->setPosition(stackX, stackY + p.h + pl.h + e.h);
            SDL_PumpEvents(); SDL_Delay(20);
            windows_.syncWindowGeometries();
        }
        Rect p0 = pos(windows_.player());
        Rect e0 = pos(windows_.equalizer());
        Rect pl0 = pos(windows_.playlist());
        Rect l0 = pos(windows_.lyric());
        SDL_WarpMouseGlobal(500, 500); SDL_PumpEvents(); SDL_Delay(20);
        float gx = 0, gy = 0;
        SDL_GetGlobalMouseState(&gx, &gy);
        windows_.beginWindowDrag(windows_.player(), gx, gy);
        SDL_WarpMouseGlobal(gx + 40, gy + 25);
        SDL_PumpEvents(); SDL_Delay(20);
        float gx2=0, gy2=0; SDL_GetGlobalMouseState(&gx2,&gy2);
        TTS_LOG("snap_test mouse start=%.0f,%.0f after=%.0f,%.0f", gx, gy, gx2, gy2);
        windows_.updateDrag();
        syncAll();
        Rect pLive1 = pos(windows_.player());
        Rect eLive1 = pos(windows_.equalizer());
        Rect plLive1 = pos(windows_.playlist());
        Rect lLive1 = pos(windows_.lyric());
        windows_.endWindowDrag();
        syncAll();
        Rect p1 = pos(windows_.player());
        Rect e1 = pos(windows_.equalizer());
        Rect pl1 = pos(windows_.playlist());
        Rect l1 = pos(windows_.lyric());
        bool mainMoved = std::abs(p1.x - p0.x - 40) <= 2 && std::abs(p1.y - p0.y - 25) <= 2;
        bool groupMoved = std::abs(e1.x - e0.x - 40) <= 2 && std::abs(pl1.x - pl0.x - 40) <= 2 &&
                          std::abs(l1.x - l0.x - 40) <= 2;
        bool mainReleaseStable = pLive1 == p1 && eLive1 == e1 && plLive1 == pl1 && lLive1 == l1;
        TTS_LOG("snap_test main: player %d,%d -> %d,%d eq %d,%d -> %d,%d pl %d,%d -> %d,%d lyric %d,%d -> %d,%d",
                p0.x, p0.y, p1.x, p1.y, e0.x, e0.y, e1.x, e1.y,
                pl0.x, pl0.y, pl1.x, pl1.y, l0.x, l0.y, l1.x, l1.y);

        // Drag lyric well clear of the other windows, then verify that moving
        // the main group does not pull the detached window along.
        SDL_GetGlobalMouseState(&gx, &gy);
        windows_.beginWindowDrag(windows_.lyric(), gx, gy);
        SDL_WarpMouseGlobal(gx + 420, gy + 220);
        SDL_PumpEvents(); SDL_Delay(20);
        windows_.updateDrag();
        syncAll();
        windows_.endWindowDrag();
        syncAll();
        Rect l2 = pos(windows_.lyric());
        bool detached = std::abs(l2.x - l1.x) > 200 || std::abs(l2.y - l1.y) > 80;
        TTS_LOG("snap_test sub: lyric %d,%d -> %d,%d detached=%d", l1.x, l1.y, l2.x, l2.y, detached ? 1 : 0);

        SDL_GetGlobalMouseState(&gx, &gy);
        windows_.beginWindowDrag(windows_.player(), gx, gy);
        SDL_WarpMouseGlobal(gx + 35, gy + 20);
        SDL_PumpEvents(); SDL_Delay(20);
        windows_.updateDrag();
        syncAll();
        Rect pDetachedMove = pos(windows_.player());
        Rect eDetachedMove = pos(windows_.equalizer());
        Rect plDetachedMove = pos(windows_.playlist());
        Rect lDetachedMove = pos(windows_.lyric());
        windows_.endWindowDrag();
        syncAll();
        bool detachedStayed = pos(windows_.lyric()) == l2 && lDetachedMove == l2;
        bool remainingGroupMoved = std::abs(pDetachedMove.x - p1.x - 35) <= 2 &&
                                   std::abs(pDetachedMove.y - p1.y - 20) <= 2 &&
                                   std::abs(eDetachedMove.x - e1.x - 35) <= 2 &&
                                   std::abs(plDetachedMove.x - pl1.x - 35) <= 2;
        TTS_LOG("snap_test detached-follow: stayed=%d remainingGroupMoved=%d",
                detachedStayed ? 1 : 0, remainingGroupMoved ? 1 : 0);

        // Restore the connected group before approaching it with the lyric window.
        SDL_GetGlobalMouseState(&gx, &gy);
        windows_.beginWindowDrag(windows_.player(), gx, gy);
        SDL_WarpMouseGlobal(gx - 35, gy - 20);
        SDL_PumpEvents(); SDL_Delay(20);
        windows_.updateDrag();
        syncAll();
        windows_.endWindowDrag();
        syncAll();

        // Enter the magnetic buffer at exactly one threshold from the old
        // attachment. The dead zone is bound to the window and symmetric:
        // the window sticks within the threshold, then holds while the
        // desired position roams ±threshold in both directions; crossing
        // the boundary releases with the window catching up to the mouse.
        float startX = 0, startY = 0;
        SDL_GetGlobalMouseState(&startX, &startY);
        windows_.beginWindowDrag(windows_.lyric(), startX, startY);
        auto moveLyricRawTo = [&](int rawX, int rawY) {
            SDL_WarpMouseGlobal(startX + (rawX - l2.x), startY + (rawY - l2.y));
            SDL_PumpEvents(); SDL_Delay(20);
            windows_.updateDrag();
            syncAll();
            return pos(windows_.lyric());
        };
        const int buffer = windows_.snapThreshold();
        Rect atBufferEntry = moveLyricRawTo(l1.x + buffer, l1.y + buffer);
        Rect insideDeadZone = moveLyricRawTo(l1.x + buffer - 5, l1.y + buffer);
        Rect reacquired = moveLyricRawTo(l1.x + buffer, l1.y + buffer);
        // Reverse travel keeps the window stuck until the desired position
        // has moved a full threshold past the snapped edge.
        Rect heldBackward = reacquired;
        bool reverseDeadZoneHeld = reacquired.x == l1.x && reacquired.y == l1.y;
        for (int step = 1; step < buffer; ++step) {
            heldBackward = moveLyricRawTo(l1.x - buffer + step, l1.y + buffer);
            reverseDeadZoneHeld = reverseDeadZoneHeld && heldBackward.x == l1.x &&
                                  heldBackward.y == l1.y;
        }
        Rect reverseExit = moveLyricRawTo(l1.x - buffer - 1, l1.y + buffer);
        Rect reverseFollow = moveLyricRawTo(l1.x - buffer - 2, l1.y + buffer);
        bool reverseExitSymmetric = reverseExit.x == l1.x - buffer - 1 &&
                                    reverseExit.y == l1.y;
        bool reverseFollowsAfterExit = reverseFollow.x == l1.x - buffer - 2 &&
                                       reverseFollow.y == l1.y;
        // Re-acquire and hold forward through the whole dead zone to the
        // exit boundary, with Y locked independently.
        Rect forwardReacquired = moveLyricRawTo(l1.x - buffer, l1.y + buffer);
        Rect heldBeforeExit = forwardReacquired;
        bool heldUntilExit = forwardReacquired.x == l1.x && forwardReacquired.y == l1.y;
        bool axesIndependent = true;
        for (int step = 0; step < buffer; ++step) {
            heldBeforeExit = moveLyricRawTo(l1.x + buffer - step, l1.y + buffer);
            heldUntilExit = heldUntilExit && heldBeforeExit.x == l1.x;
            axesIndependent = axesIndependent && heldBeforeExit.y == l1.y;
        }
        Rect exitJump = moveLyricRawTo(l1.x + buffer + 1, l1.y + buffer);
        Rect afterExit = moveLyricRawTo(l1.x + buffer + 2, l1.y + buffer);
        bool symmetricExitJump = exitJump.x == l1.x + buffer + 1 &&
                                 exitJump.y == l1.y;
        bool followsAfterJump = afterExit.x == l1.x + buffer + 2 &&
                                afterExit.y == l1.y;
        // Leave, return once more, and hold again: the window re-snaps
        // whenever the desired position comes back within the threshold,
        // with no alternating snap/free on consecutive frames.
        Rect secondReacquired = moveLyricRawTo(l1.x + buffer, l1.y + buffer);
        bool snappedAgain = secondReacquired.x == l1.x && secondReacquired.y == l1.y;
        bool secondLeaveNoBounce = snappedAgain;
        for (int rawStep = buffer - 1; rawStep >= 1; --rawStep) {
            Rect held = moveLyricRawTo(l1.x + rawStep, l1.y + buffer);
            secondLeaveNoBounce = secondLeaveNoBounce && held.x == l1.x && held.y == l1.y;
        }
        Rect secondLeave = moveLyricRawTo(l1.x + buffer + 1, l1.y + buffer);
        Rect afterSecondLeave = moveLyricRawTo(l1.x + buffer + 2, l1.y + buffer);
        secondLeaveNoBounce = secondLeaveNoBounce &&
                              secondLeave.x == l1.x + buffer + 1 &&
                              afterSecondLeave.x == l1.x + buffer + 2 &&
                              secondLeave.y == l1.y && afterSecondLeave.y == l1.y;
        Rect thirdReacquired = moveLyricRawTo(l1.x + buffer, l1.y + buffer);
        Rect l3 = pos(windows_.lyric());
        bool bufferEntered = atBufferEntry.x == l1.x && atBufferEntry.y == l1.y;
        bool deadZoneHeld = insideDeadZone.x == l1.x && insideDeadZone.y == l1.y;
        bool reacquiredAtEdge = reacquired.x == l1.x && reacquired.y == l1.y;
        bool persistentReturnSnap = thirdReacquired.x == l1.x && thirdReacquired.y == l1.y &&
                                    l3 == thirdReacquired;
        TTS_LOG("snap_test magnetic-buffer: entry=%d,%d held=%d,%d reacquired=%d,%d held-backward=%d,%d reverse-exit=%d,%d reverse-follow=%d,%d forward-held=%d,%d exit-jump=%d,%d after=%d,%d second-snap=%d,%d second-leave=%d,%d second-after=%d,%d third-snap=%d,%d ok=%d/%d/%d/%d/%d/%d/%d/%d/%d/%d/%d/%d/%d",
                atBufferEntry.x, atBufferEntry.y, insideDeadZone.x, insideDeadZone.y,
                reacquired.x, reacquired.y, heldBackward.x, heldBackward.y,
                reverseExit.x, reverseExit.y, reverseFollow.x, reverseFollow.y,
                heldBeforeExit.x, heldBeforeExit.y, exitJump.x, exitJump.y,
                afterExit.x, afterExit.y, secondReacquired.x, secondReacquired.y,
                secondLeave.x, secondLeave.y, afterSecondLeave.x, afterSecondLeave.y,
                thirdReacquired.x, thirdReacquired.y,
                bufferEntered?1:0, deadZoneHeld?1:0,
                reacquiredAtEdge?1:0, heldUntilExit?1:0,
                symmetricExitJump?1:0, followsAfterJump?1:0, axesIndependent?1:0,
                snappedAgain?1:0, secondLeaveNoBounce?1:0, reverseDeadZoneHeld?1:0,
                reverseExitSymmetric?1:0, reverseFollowsAfterExit?1:0,
                persistentReturnSnap?1:0);
        Rect pBeforeRelease = pos(windows_.player());
        Rect eBeforeRelease = pos(windows_.equalizer());
        Rect plBeforeRelease = pos(windows_.playlist());
        windows_.endWindowDrag();
        syncAll();
        bool subReleaseStable = pos(windows_.player()) == pBeforeRelease &&
                                pos(windows_.equalizer()) == eBeforeRelease &&
                                pos(windows_.playlist()) == plBeforeRelease &&
                                pos(windows_.lyric()) == l3;

        // Start with the lyric window overlapping the player by more than the
        // threshold, then separate it through the player's right edge. Entering
        // that edge from inside the overlap must mirror an outside approach;
        // the window-bound dead zone then holds it on either side.
        Rect overlapAnchor = pos(windows_.player());
        const int overlapSnapX = overlapAnchor.right() + 1;
        const int overlapStartX = overlapSnapX - buffer - 20;
        windows_.lyric()->setPosition(overlapStartX, overlapAnchor.y);
        SDL_PumpEvents(); SDL_Delay(20);
        windows_.syncWindowGeometries();
        SDL_GetGlobalMouseState(&startX, &startY);
        windows_.beginWindowDrag(windows_.lyric(), startX, startY);
        auto moveOverlapRawTo = [&](int rawX) {
            SDL_WarpMouseGlobal(startX + rawX - overlapStartX, startY);
            SDL_PumpEvents(); SDL_Delay(20);
            windows_.updateDrag();
            syncAll();
            return pos(windows_.lyric());
        };
        Rect overlapEntry = moveOverlapRawTo(overlapSnapX - buffer);
        Rect overlapHeld = moveOverlapRawTo(overlapSnapX - 5);
        Rect overlapBeyond = moveOverlapRawTo(overlapSnapX + buffer);
        Rect overlapExit = moveOverlapRawTo(overlapSnapX + buffer + 1);
        Rect overlapAfterExit = moveOverlapRawTo(overlapSnapX + buffer + 2);
        windows_.endWindowDrag();
        syncAll();
        bool overlapInsideSnapped = overlapEntry.x == overlapSnapX &&
                                    overlapEntry.y == overlapAnchor.y;
        bool overlapDeadZoneHeld = overlapHeld.x == overlapSnapX &&
                                   overlapBeyond.x == overlapSnapX &&
                                   overlapHeld.y == overlapAnchor.y &&
                                   overlapBeyond.y == overlapAnchor.y;
        bool overlapExitSymmetric = overlapExit.x == overlapSnapX + buffer + 1 &&
                                    overlapExit.y == overlapAnchor.y;
        bool overlapFollowsAfterExit = overlapAfterExit.x == overlapSnapX + buffer + 2 &&
                                       overlapAfterExit.y == overlapAnchor.y;
        windows_.lyric()->setPosition(l3.x, l3.y);
        SDL_PumpEvents(); SDL_Delay(20);
        windows_.syncWindowGeometries();
        bool overlapRestored = pos(windows_.lyric()) == l3;
        TTS_LOG("snap_test overlap-exit: start=%d entry=%d held=%d beyond=%d exit=%d after=%d target=%d ok=%d/%d/%d/%d restored=%d",
                overlapStartX, overlapEntry.x, overlapHeld.x, overlapBeyond.x,
                overlapExit.x, overlapAfterExit.x, overlapSnapX, overlapInsideSnapped?1:0,
                overlapDeadZoneHeld?1:0, overlapExitSymmetric?1:0,
                overlapFollowsAfterExit?1:0, overlapRestored?1:0);

        // Lock a real vertical edge, then move beyond the finite edge segment
        // while X is still inside its dead zone. Its infinite extension must
        // never attract; the endpoint's zero-distance touch still snaps, and
        // once the desired extent passes the endpoint the axis frees. The
        // equalizer is the bottommost member, so its extension region is
        // free of other windows' edges.
        Rect extensionMain = pos(windows_.player());
        const int extensionSnapX = extensionMain.right() + 1;
        const int extensionStartX = extensionSnapX + buffer + 1;
        Rect zeroDistanceAnchor = pos(windows_.equalizer());
        const int zeroDistanceSnapX = zeroDistanceAnchor.right() + 1;
        const int zeroDistanceY = zeroDistanceAnchor.bottom() + 1;
        windows_.lyric()->setPosition(extensionStartX, extensionMain.y);
        SDL_PumpEvents(); SDL_Delay(20);
        windows_.syncWindowGeometries();
        SDL_GetGlobalMouseState(&startX, &startY);
        windows_.beginWindowDrag(windows_.lyric(), startX, startY);
        auto moveExtensionRawTo = [&](int rawX, int rawY) {
            SDL_WarpMouseGlobal(startX + rawX - extensionStartX,
                                startY + rawY - extensionMain.y);
            SDL_PumpEvents(); SDL_Delay(20);
            windows_.updateDrag();
            syncAll();
            return pos(windows_.lyric());
        };
        Rect finiteEdgeLocked = moveExtensionRawTo(extensionSnapX + buffer,
                                                   extensionMain.y);
        Rect zeroDistanceLocked = moveExtensionRawTo(zeroDistanceSnapX + buffer - 1,
                                                     zeroDistanceY - 1);
        Rect otherAxisLocked = moveExtensionRawTo(zeroDistanceSnapX + buffer - 1,
                                                  zeroDistanceY);
        Rect parallelHeld = moveExtensionRawTo(zeroDistanceSnapX + buffer - 1,
                                               zeroDistanceY + buffer - 2);
        Rect cornerHeld = moveExtensionRawTo(zeroDistanceSnapX + buffer - 1,
                                             zeroDistanceY + buffer - 1);
        Rect cornerAtBoundary = moveExtensionRawTo(zeroDistanceSnapX + buffer - 1,
                                                   zeroDistanceY + buffer);
        Rect extensionReleased = moveExtensionRawTo(zeroDistanceSnapX + buffer - 1,
                                                    zeroDistanceY + buffer + 1);
        Rect extensionContinued = moveExtensionRawTo(zeroDistanceSnapX + buffer - 2,
                                                     zeroDistanceY + buffer + 1);
        windows_.endWindowDrag();
        syncAll();
        bool finiteEdgeSnapped = finiteEdgeLocked.x == extensionSnapX;
        bool zeroDistanceSnapped = otherAxisLocked.x == zeroDistanceSnapX &&
                                   otherAxisLocked.y == zeroDistanceY;
        bool parallelZeroDistanceHeld = zeroDistanceLocked.x == zeroDistanceSnapX &&
                                        otherAxisLocked.x == zeroDistanceSnapX &&
                                        parallelHeld.x == zeroDistanceSnapX &&
                                        otherAxisLocked.y == zeroDistanceY &&
                                        parallelHeld.y == zeroDistanceY;
        // Within the dead zone below the endpoint the window holds at the
        // corner; past the threshold the Y edge releases first and the X
        // hold ends with it (the window no longer faces the segment).
        bool cornerDeadZoneHeld = cornerHeld.x == zeroDistanceSnapX &&
                                  cornerHeld.y == zeroDistanceY &&
                                  cornerAtBoundary.x == zeroDistanceSnapX &&
                                  cornerAtBoundary.y == zeroDistanceY;
        bool extensionReleasedImmediately = extensionReleased.x == zeroDistanceSnapX &&
                                            extensionReleased.y == zeroDistanceY + buffer + 1;
        bool extensionNeverSnapped = extensionContinued.x == zeroDistanceSnapX + buffer - 2 &&
                                     extensionContinued.y == zeroDistanceY + buffer + 1;
        windows_.lyric()->setPosition(l3.x, l3.y);
        SDL_PumpEvents(); SDL_Delay(20);
        windows_.syncWindowGeometries();
        bool extensionRestored = pos(windows_.lyric()) == l3;

        TTS_LOG("snap_test finite-edge: locked=%d zero=%d other-axis=%d,%d parallel=%d,%d corner=%d,%d boundary=%d,%d released=%d,%d continued=%d,%d target=%d ok=%d/%d/%d/%d/%d/%d restored=%d",
                finiteEdgeLocked.x, zeroDistanceLocked.x,
                otherAxisLocked.x, otherAxisLocked.y, parallelHeld.x, parallelHeld.y,
                cornerHeld.x, cornerHeld.y, cornerAtBoundary.x, cornerAtBoundary.y,
                extensionReleased.x, extensionReleased.y,
                extensionContinued.x, extensionContinued.y,
                zeroDistanceSnapX, finiteEdgeSnapped?1:0, zeroDistanceSnapped?1:0,
                parallelZeroDistanceHeld?1:0, cornerDeadZoneHeld?1:0,
                extensionReleasedImmediately?1:0, extensionNeverSnapped?1:0,
                extensionRestored?1:0);

        // A connected group's bounding box can contain large empty regions.
        // Only real window edges may attract another window there: position
        // the playlist inside the vertical threshold below the group but
        // horizontally disjoint from every member edge - nothing must snap.
        // Park the pointer away from the screen edges first so the drag
        // deltas below are not clamped by the desktop.
        Rect playlistAttached = pos(windows_.playlist());
        SDL_WarpMouseGlobal(500, 500);
        SDL_PumpEvents(); SDL_Delay(20);
        SDL_GetGlobalMouseState(&gx, &gy);
        windows_.beginWindowDrag(windows_.playlist(), gx, gy);
        SDL_WarpMouseGlobal(gx + 600, gy + 300);
        SDL_PumpEvents(); SDL_Delay(20);
        windows_.updateDrag();
        syncAll();
        windows_.endWindowDrag();
        syncAll();
        Rect playlistFar = pos(windows_.playlist());

        Rect ghostMain = pos(windows_.player());
        Rect ghostEq = pos(windows_.equalizer());
        Rect ghostLyric = pos(windows_.lyric());
        const int connectedBottom = std::max({ghostMain.bottom(), ghostEq.bottom(), ghostLyric.bottom()});
        const int ghostRight = std::max({ghostMain.right(), ghostEq.right(), ghostLyric.right()});
        const int ghostRawX = ghostRight + 100;
        const int ghostRawY = connectedBottom + 1 + buffer - 7;
        SDL_GetGlobalMouseState(&startX, &startY);
        windows_.beginWindowDrag(windows_.playlist(), startX, startY);
        SDL_WarpMouseGlobal(startX + ghostRawX - playlistFar.x,
                            startY + ghostRawY - playlistFar.y);
        SDL_PumpEvents(); SDL_Delay(20);
        windows_.updateDrag();
        syncAll();
        Rect ghostResult = pos(windows_.playlist());
        bool noBlankAreaSnap = ghostResult.x == ghostRawX && ghostResult.y == ghostRawY;
        windows_.endWindowDrag();
        syncAll();

        SDL_GetGlobalMouseState(&startX, &startY);
        Rect playlistGhostStart = pos(windows_.playlist());
        windows_.beginWindowDrag(windows_.playlist(), startX, startY);
        SDL_WarpMouseGlobal(startX + playlistAttached.x - playlistGhostStart.x,
                            startY + playlistAttached.y - playlistGhostStart.y);
        SDL_PumpEvents(); SDL_Delay(20);
        windows_.updateDrag();
        syncAll();
        windows_.endWindowDrag();
        syncAll();
        bool playlistReattached = pos(windows_.playlist()) == playlistAttached;
        TTS_LOG("snap_test blank-area: raw=%d,%d result=%d,%d noSnap=%d restored=%d",
                ghostRawX, ghostRawY, ghostResult.x, ghostResult.y,
                noBlankAreaSnap ? 1 : 0, playlistReattached ? 1 : 0);

        // The whole connected group must snap to a screen edge as one unit.
        Rect screenP0 = pos(windows_.player());
        Rect screenE0 = pos(windows_.equalizer());
        Rect screenPl0 = pos(windows_.playlist());
        Rect screenL0 = pos(windows_.lyric());
        const int groupLeft = std::min({screenP0.left(), screenE0.left(), screenPl0.left(), screenL0.left()});
        SDL_Rect usable{};
        SDL_DisplayID display = SDL_GetDisplayForWindow(windows_.player()->window());
        if (!SDL_GetDisplayUsableBounds(display, &usable)) usable = {0, 0, 1920, 1080};
        const int approachLeft = usable.x + 7;
        SDL_GetGlobalMouseState(&gx, &gy);
        windows_.beginWindowDrag(windows_.player(), gx, gy);
        SDL_WarpMouseGlobal(gx + approachLeft - groupLeft, gy);
        SDL_PumpEvents(); SDL_Delay(20);
        windows_.updateDrag();
        syncAll();
        Rect screenPLive = pos(windows_.player());
        Rect screenELive = pos(windows_.equalizer());
        Rect screenPlLive = pos(windows_.playlist());
        Rect screenLLive = pos(windows_.lyric());
        windows_.endWindowDrag();
        syncAll();
        const int snappedGroupLeft = std::min({screenPLive.left(), screenELive.left(),
                                               screenPlLive.left(), screenLLive.left()});
        const int screenDx = usable.x - groupLeft;
        bool groupScreenSnapped = snappedGroupLeft == usable.x &&
                                  screenPLive.x - screenP0.x == screenDx &&
                                  screenELive.x - screenE0.x == screenDx &&
                                  screenPlLive.x - screenPl0.x == screenDx &&
                                  screenLLive.x - screenL0.x == screenDx;
        bool screenReleaseStable = pos(windows_.player()) == screenPLive &&
                                   pos(windows_.equalizer()) == screenELive &&
                                   pos(windows_.playlist()) == screenPlLive &&
                                   pos(windows_.lyric()) == screenLLive;
        TTS_LOG("snap_test screen-group: left=%d target=%d snapped=%d releaseStable=%d",
                snappedGroupLeft, usable.x, groupScreenSnapped ? 1 : 0,
                screenReleaseStable ? 1 : 0);

        TTS_LOG("snap_test result mainMoved=%d groupMoved=%d mainReleaseStable=%d detached=%d detachedStayed=%d remainingGroupMoved=%d bufferEntered=%d deadZoneHeld=%d reacquiredAtEdge=%d heldUntilExit=%d symmetricExitJump=%d followsAfterJump=%d axesIndependent=%d snappedAgain=%d secondLeaveNoBounce=%d reverseDeadZoneHeld=%d reverseExitSymmetric=%d reverseFollowsAfterExit=%d persistentReturnSnap=%d subReleaseStable=%d overlapInsideSnapped=%d overlapDeadZoneHeld=%d overlapExitSymmetric=%d overlapFollowsAfterExit=%d overlapRestored=%d finiteEdgeSnapped=%d zeroDistanceSnapped=%d parallelZeroDistanceHeld=%d cornerDeadZoneHeld=%d extensionReleasedImmediately=%d extensionNeverSnapped=%d extensionRestored=%d noBlankAreaSnap=%d playlistReattached=%d groupScreenSnapped=%d screenReleaseStable=%d",
                mainMoved?1:0, groupMoved?1:0, mainReleaseStable?1:0, detached?1:0,
                detachedStayed?1:0, remainingGroupMoved?1:0, bufferEntered?1:0,
                deadZoneHeld?1:0, reacquiredAtEdge?1:0,
                heldUntilExit?1:0, symmetricExitJump?1:0, followsAfterJump?1:0,
                axesIndependent?1:0, snappedAgain?1:0, secondLeaveNoBounce?1:0,
                reverseDeadZoneHeld?1:0, reverseExitSymmetric?1:0,
                reverseFollowsAfterExit?1:0, persistentReturnSnap?1:0,
                subReleaseStable?1:0, overlapInsideSnapped?1:0,
                overlapDeadZoneHeld?1:0, overlapExitSymmetric?1:0,
                overlapFollowsAfterExit?1:0, overlapRestored?1:0,
                finiteEdgeSnapped?1:0, zeroDistanceSnapped?1:0,
                parallelZeroDistanceHeld?1:0, cornerDeadZoneHeld?1:0,
                extensionReleasedImmediately?1:0, extensionNeverSnapped?1:0,
                extensionRestored?1:0,
                noBlankAreaSnap?1:0, playlistReattached?1:0,
                groupScreenSnapped?1:0, screenReleaseStable?1:0);
        return (mainMoved && groupMoved && mainReleaseStable && detached && detachedStayed &&
                remainingGroupMoved && bufferEntered && deadZoneHeld &&
                reacquiredAtEdge && heldUntilExit && symmetricExitJump && followsAfterJump &&
                axesIndependent && snappedAgain && secondLeaveNoBounce &&
                reverseDeadZoneHeld && reverseExitSymmetric && reverseFollowsAfterExit &&
                persistentReturnSnap &&
                subReleaseStable && overlapInsideSnapped && overlapDeadZoneHeld &&
                overlapExitSymmetric && overlapFollowsAfterExit && overlapRestored &&
                finiteEdgeSnapped && zeroDistanceSnapped && parallelZeroDistanceHeld &&
                cornerDeadZoneHeld && extensionReleasedImmediately &&
                extensionNeverSnapped && extensionRestored &&
                noBlankAreaSnap && playlistReattached && groupScreenSnapped &&
                screenReleaseStable) ? 0 : 1;
    }

    if (const char* smokeDir = getenv("TTPLAYER_SMOKE_DIR")) {
        std::vector<std::string> files;
        std::error_code ec;
        if (fs::is_directory(smokeDir, ec)) {
            for (auto& e : fs::directory_iterator(smokeDir, ec)) {
                if (ec) break;
                std::string ext = e.path().extension().string();
                std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c){ return (char)std::tolower(c); });
                if (e.is_regular_file() && ext == ".skn") files.push_back(e.path().string());
            }
        }
        std::sort(files.begin(), files.end());
        bool resizeSmoke = getenv("TTPLAYER_RESIZE_SMOKE") != nullptr;
        int ok = 0, fail = 0, resizeFail = 0;
        auto exerciseResize = [&](SkinSurface* surf) {
            if (!surf || !surf->visible()) return true;
            if (!surf->wantsResizeCursor(surf->logicalWidth() - 4, surf->logicalHeight() - 4)) {
                return true;  // fixed-size window: nothing to resize
            }
            Rect before = surf->geometry();
            Rect sys = surf->systemGeometry();
            SDL_WarpMouseGlobal(sys.x + surf->logicalWidth() - 4,
                                sys.y + surf->logicalHeight() - 4);
            SDL_PumpEvents(); SDL_Delay(10);
            SDL_Event down{}; down.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
            down.button.windowID = surf->windowId();
            down.button.x = surf->logicalWidth() - 4;
            down.button.y = surf->logicalHeight() - 4;
            down.button.button = SDL_BUTTON_LEFT;
            windows_.handleEvent(down);

            SDL_WarpMouseGlobal(sys.x + surf->logicalWidth() + 60,
                                sys.y + surf->logicalHeight() + 40);
            SDL_PumpEvents(); SDL_Delay(10);
            SDL_Event motion{}; motion.type = SDL_EVENT_MOUSE_MOTION;
            motion.motion.windowID = surf->windowId();
            motion.motion.x = surf->logicalWidth() + 60;
            motion.motion.y = surf->logicalHeight() + 40;
            windows_.handleEvent(motion);
            windows_.updateInteractive();

            SDL_Event up{}; up.type = SDL_EVENT_MOUSE_BUTTON_UP;
            up.button.windowID = surf->windowId();
            up.button.x = surf->logicalWidth() + 60;
            up.button.y = surf->logicalHeight() + 40;
            up.button.button = SDL_BUTTON_LEFT;
            windows_.handleEvent(up);
            surf->syncToWindow();
            windows_.renderAll();
            SDL_PumpEvents(); SDL_Delay(16);
            Rect after = surf->geometry();
            // Same as the resize test: render, then read, without relying on
            // the contents of an already-presented back buffer.
            surf->render();
            int opaque = surf->countOpaquePixels();
            bool okResize = after.w > before.w && after.h > before.h &&
                            surf->visible() && opaque > 100;
            if (!okResize) {
                TTS_WARN("resize smoke fail skin=%s window=%s before=%dx%d after=%dx%d visible=%d opaque=%d",
                         fs::path(windows_.skinPath()).filename().string().c_str(),
                         SDL_GetWindowTitle(surf->window()), before.w, before.h,
                         after.w, after.h, surf->visible() ? 1 : 0, opaque);
            }
            return okResize;
        };
        for (size_t i = 0; i < files.size(); ++i) {
            std::string err;
            if (!windows_.loadSkin(files[i], err)) { ++fail; continue; }
            windows_.applySkin();
            windows_.layoutFromSkin(40, 40);
            windows_.syncWindowGeometries();
            windows_.renderAll();
            if (resizeSmoke) {
                if (!exerciseResize(windows_.playlist())) ++resizeFail;
                if (!exerciseResize(windows_.lyric())) ++resizeFail;
            }
            ++ok;
            if ((i % 50) == 0 || i + 1 == files.size()) {
                TTS_LOG("smoke [%d/%d] ok=%d fail=%d resize_fail=%d %s",
                        (int)(i+1), (int)files.size(), ok, fail, resizeFail,
                        fs::path(files[i]).filename().string().c_str());
            }
        }
        TTS_LOG("smoke summary total=%d ok=%d fail=%d resize_fail=%d",
                (int)files.size(), ok, fail, resizeFail);
        return (fail || resizeFail) ? 1 : 0;
    }

    if (const char* shotDir = getenv("TTPLAYER_SCREENSHOT_DIR")) {
        if (const char* rw = getenv("TTPLAYER_RESIZE_W")) {
            int w = std::atoi(rw), h = std::atoi(getenv("TTPLAYER_RESIZE_H") ? getenv("TTPLAYER_RESIZE_H") : "0");
            if (w > 0) windows_.playlist()->setSize(w, h > 0 ? h : windows_.playlist()->logicalHeight());
            if (h > 0) windows_.lyric()->setSize(w, h);
            windows_.syncWindowGeometries();
        }
        windows_.renderAll();
        std::string dir = shotDir;
        if (!dir.empty() && dir.back() != '/') dir += '/';
        auto saveOne = [&](const char* name, auto* surf) {
            if (surf && surf->visible()) {
                SDL_SyncWindow(surf->window());
#ifdef _WIN32
                // D3D11's discard swap chain does not retain a readable back
                // buffer after present. Capture a freshly rendered frame.
                surf->render();
#endif
                surf->saveScreenshot(dir + name);
            }
        };
        saveOne("player.bmp", windows_.player());
        saveOne("equalizer.bmp", windows_.equalizer());
        saveOne("playlist.bmp", windows_.playlist());
        saveOne("lyric.bmp", windows_.lyric());
        TTS_LOG("screenshots saved to %s", dir.c_str());
        return 0;
    }

    // Measurement hook: start the visualisation without a click so playback
    // CPU cost can be profiled deterministically.
    if (getenv("TTPLAYER_FORCE_PLAY") && windows_.player()) {
        windows_.player()->setPlayingForTest(true);
    }
    if (const char* vm = getenv("TTPLAYER_VISUAL_MODE")) {
        if (windows_.player()) windows_.player()->setVisualModeForTest(std::atoi(vm));
    }

    constexpr uint32_t kFrameIntervalMs = 16;
    // Measurement hook: repaint every window every frame, so a profile can
    // measure the cost of one full repaint instead of waiting for hover/scroll
    // to dirty a surface.
    const bool stressRepaint = getenv("TTPLAYER_STRESS_REPAINT") != nullptr;
    uint32_t lastTick = SDL_GetTicks();
    uint32_t lastFrame = 0;
#ifdef _WIN32
    // Pointer movement has its own deadline. Rendering and resize retain the
    // frame cadence, while a pure drag can follow the latest input sooner.
    // Bound high-polling-rate mice to 250 geometry submissions per second.
    Uint64 lastDragUpdate = 0;
    constexpr Uint64 dragIntervalNs = 4 * SDL_NS_PER_MS;
    const bool legacyDragPacing = getenv("TTPLAYER_LEGACY_DRAG_PACING") != nullptr;
    WindowsDragProbe dragProbe;
    dragProbe.start(windows_);
#endif
    while (running_) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
#ifdef _WIN32
            if (dragProbe.handle(e)) continue;
#endif
            if (e.type == SDL_EVENT_QUIT) { running_ = false; break; }
            if (e.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) { running_ = false; break; }
            if (e.type == SDL_EVENT_KEY_DOWN) {
                if (e.key.key == SDLK_ESCAPE && windows_.menus().isOpen()) {
                    windows_.handleEvent(e);
                    continue;
                }
                if (!windows_.menus().isOpen()) {
                    if (e.key.key == SDLK_N || e.key.key == SDLK_F5) cycleSkin(1);
                    if (e.key.key == SDLK_P || e.key.key == SDLK_F6) cycleSkin(-1);
                    if (e.key.key == SDLK_ESCAPE) running_ = false;
                }
            }
            windows_.handleEvent(e);
        }
        if (!running_) break;

#ifdef _WIN32
        if (!legacyDragPacing && windows_.isDragging() && !windows_.isResizing()) {
            const Uint64 dragNow = SDL_GetTicksNS();
            if (dragNow - lastDragUpdate >= dragIntervalNs) {
                windows_.updateDrag();
                lastDragUpdate = dragNow;
            }
        } else {
            lastDragUpdate = 0;
        }
        if (dragProbe.observe()) break;
#endif

        // Resize and rendering stay frame paced. Windows pure dragging above
        // has an independent deadline; other platforms retain frame pacing.
        const uint32_t now = SDL_GetTicks();
        const int32_t remaining = (int32_t)(lastFrame + kFrameIntervalMs) - (int32_t)now;
        if (remaining > 0) {
            // Sleep until the next frame deadline or the next input event,
            // whichever comes first.  A 1 ms polling loop kept the process
            // awake ~900 times a second even with nothing to do; an idle app
            // now wakes up only at the frame rate.  NULL leaves the event in
            // the queue for the drain above.
#ifdef _WIN32
            int waitMs = remaining;
            if (!legacyDragPacing && windows_.isDragging() && !windows_.isResizing()) {
                const Uint64 elapsed = SDL_GetTicksNS() - lastDragUpdate;
                const int dragWait = elapsed >= dragIntervalNs ? 0 :
                    static_cast<int>((dragIntervalNs - elapsed + SDL_NS_PER_MS - 1) / SDL_NS_PER_MS);
                waitMs = std::min(waitMs, dragWait);
            }
            SDL_WaitEventTimeout(nullptr, waitMs);
#else
            SDL_WaitEventTimeout(nullptr, remaining);
#endif
            continue;
        }
        lastFrame = now;

#ifdef _WIN32
        // Pure drag was already submitted before the render deadline check.
        if (legacyDragPacing || !windows_.isDragging() || windows_.isResizing()) windows_.updateInteractive();
        if (dragProbe.observe()) break;
#else
        windows_.updateInteractive();
#endif

        const uint32_t tickDelta = now - lastTick;
        lastTick = now;
        windows_.tickAll(tickDelta);
        if (stressRepaint) windows_.setAllDirty();
        windows_.renderAll();
    }

#ifdef _WIN32
    const int probeResult = dragProbe.finish();
#endif
    windows_.shutdown();
    SDL_Quit();
#ifdef _WIN32
    return probeResult;
#else
    return 0;
#endif
}

}  // namespace tts
