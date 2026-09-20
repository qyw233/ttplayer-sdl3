#pragma once

#include <SDL3/SDL.h>

namespace tts {

// Windows CPU-mode presenter: renders into an ARGB8888 DIB section and puts it
// on screen with UpdateLayeredWindow.
//
// Why this exists.  SDL's software renderer draws into the window framebuffer,
// and the Windows backend creates that framebuffer as XRGB8888
// (SDL_windowsframebuffer.c) -- a format whose fourth byte is a "don't care"
// byte.  SDL treats it accordingly: the per-pixel-alpha blitters fill it with
// 0xFF for every pixel they touch (SDL_blit_A.c, `fill_alpha = !dstfmt->Amask`)
// while the clear/fill paths write 0 into it (XRGB8888_FROM_RGB).  A window
// created with SDL_WINDOW_TRANSPARENT hands exactly that byte to DWM as
// per-pixel alpha, so CPU mode did not lose transparency, it inverted it:
// everything covered by a bitmap became opaque (including transparent window
// corners) and everything filled with a solid colour became see-through
// (playlist and lyric backgrounds).
//
// UpdateLayeredWindow is the documented per-pixel-alpha path on Windows, and
// the one the original TTPlayer used.  Rendering into an ARGB target restores a
// real alpha channel, so the software renderer's blending survives all the way
// to the screen.  Layered windows also hit-test by alpha, which is the same
// rule as the X11 input shape this project already uses, so this path needs
// neither SDL_SetWindowShape nor a window region.
//
// Windows-only: every other platform keeps SDL's own presentation untouched.
class LayeredPresenter {
public:
    LayeredPresenter() = default;
    ~LayeredPresenter();
    LayeredPresenter(const LayeredPresenter&) = delete;
    LayeredPresenter& operator=(const LayeredPresenter&) = delete;

    // Makes `window` layered and creates the backing store plus a software
    // renderer bound to it.  Returns false when the platform hook is not
    // available, in which case the caller keeps SDL_CreateRenderer().
    bool attach(SDL_Window* window, int w, int h);
    void detach();

    bool active() const { return renderer_ != nullptr; }
    SDL_Renderer* renderer() const { return renderer_; }

    // True when resize() would have to rebuild the renderer.  The caller must
    // release every texture it owns first: SDL destroys a renderer's textures
    // together with the renderer, and those handles must not outlive it.
    bool willRebuild(int w, int h) const;

    // Follows a window resize. The backing store grows geometrically, rounded
    // to 64 pixels, and never shrinks, so an interactive nine-slice resize keeps the
    // same renderer -- and with it the caller's texture cache -- for most
    // steps.
    bool resize(int w, int h);

    // Converts the finished frame into the layered window's premultiplied DIB
    // and hands it to UpdateLayeredWindow.  Idempotent: the render target is
    // only read, never rewritten.
    bool present();

private:
    bool build(int w, int h);
    void releaseBackingStore();

    SDL_Window* window_ = nullptr;
    SDL_Renderer* renderer_ = nullptr;
    SDL_Surface* surface_ = nullptr;
    // Win32 handles, kept opaque so this header stays free of <windows.h>.
    void* hwnd_ = nullptr;
    void* dc_ = nullptr;
    void* bitmap_ = nullptr;
    void* previousBitmap_ = nullptr;
    void* pixels_ = nullptr;
    int capacityW_ = 0;
    int capacityH_ = 0;
    int w_ = 0;
    int h_ = 0;
};

}  // namespace tts
