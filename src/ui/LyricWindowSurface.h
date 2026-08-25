#pragma once
#include "ui/SkinSurface.h"
#include "ui/Control.h"
#include <memory>
#include <string>
#include <vector>

namespace tts {

class LyricWindowSurface : public SkinSurface {
public:
    explicit LyricWindowSurface(WindowManager* owner);

    void applySkin(const SkinData& skin) override;
    void onTick(uint32_t nowMs) override;
    void render() override;
    bool handleEvent(const SDL_Event& e) override;
    int resizeEdgesAt(int x, int y) const override;
    bool isResizing() const override { return resizing_; }
    void updateUserResize(float gx, float gy) override { updateResize(gx, gy); }
    void finishUserResize() override { endResize(); }

private:
    Rect alignedRect(const Rect& base, const Rect& baseSize, const Rect& current,
                     const std::string& align, const Rect& contentSize = {}) const;
    Rect lyricArea() const;
    Rect titleDrawRect() const;
    uint64_t controlsVisualState() const;
    void beginDrag(const SDL_MouseButtonEvent& b);
    void beginResize(const SDL_MouseButtonEvent& b);
    void updateResize(float gx, float gy);
    void endResize();

    SkinElement close_, ontop_, lyric_, title_;
    std::unique_ptr<ButtonControl> closeButton_;
    std::unique_ptr<ButtonControl> ontopButton_;
    ImagePtr backgroundBase_;
    Rect resizeRect_;
    bool resizeTile_ = false;
    Rect baseSize_{0, 0, 200, 100};
    bool alwaysOnTop_ = false;
    uint32_t tickAccum_ = 0;

    bool resizing_ = false;
    int resizeEdges_ = 0;
    FPoint resizeStart_{};
    Rect resizeStartGeom_{};
};

}  // namespace tts
