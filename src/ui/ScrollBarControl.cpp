#include "ui/ScrollBarControl.h"
#include "skin/SpriteSheet.h"
#include "render/TextureStore.h"
#include <algorithm>

namespace tts {

namespace {
// Draws the whole text/blob image scaled into `dst` (source rect = nullptr).
void drawTex(const RenderContext& ctx, const ImagePtr& img, const Rect& dst) {
    if (!ctx.renderer || !ctx.textures || !img || !dst.valid()) return;
    SDL_Texture* tex = ctx.textures->get(img);
    if (!tex) return;
    SDL_FRect d{(float)dst.x, (float)dst.y, (float)dst.w, (float)dst.h};
    SDL_RenderTexture(ctx.renderer, tex, nullptr, &d);
}

// Like drawTex but only draws the sub-rectangle `src` of the texture.  Qt's
// three-slice / tiled paths copy each band out of the source first; SDL must
// pass the source rect here or SDL_RenderTexture scales the ENTIRE texture into
// `dst`.  The old drawThreeSlice() did exactly that for the top band: it squashed
// the full 12x24 thumb into the 11px cap, smearing the middle/bottom into the top
// and leaving a visible seam (see the NOTE in drawThreeSlice below).
void drawTexRegion(const RenderContext& ctx, const ImagePtr& img, const Rect& src, const Rect& dst) {
    if (!ctx.renderer || !ctx.textures || !img || !src.valid() || !dst.valid()) return;
    SDL_Texture* tex = ctx.textures->get(img);
    if (!tex) return;
    SDL_FRect s{(float)src.x, (float)src.y, (float)src.w, (float)src.h};
    SDL_FRect d{(float)dst.x, (float)dst.y, (float)dst.w, (float)dst.h};
    SDL_RenderTexture(ctx.renderer, tex, &s, &d);
}

// Tiles `img` (a single repeated band) top-to-bottom inside `r`.  The last tile is
// usually partial; only its leading `h` rows should be drawn, so crop the source
// rather than squeezing the whole band into the remaining height (Qt crops too).
void drawVTiled(const RenderContext& ctx, const ImagePtr& img, const Rect& r) {
    if (!img || !r.valid() || img->height <= 0) return;
    for (int y = r.y; y < r.y + r.h; y += img->height) {
        int h = std::min(img->height, r.y + r.h - y);
        if (h <= 0) break;
        if (h < img->height) {
            drawTexRegion(ctx, img, Rect(0, 0, img->width, h), Rect(r.x, y, r.w, h));
        } else {
            drawTex(ctx, img, Rect(r.x, y, r.w, h));
        }
    }
}

// NOTE (probable-source-of-seam): This three-slice stretch/tile branch is only
// reached when the thumb is TALLER than its source image (r.h > img->height),
// i.e. the height computed by thumbRect() exceeded the image.  Each band must use
// a source rect, otherwise SDL scales the whole texture into each band.  The top
// band is the one that used to be wrong: it drew the full image into the cap and
// smeared the middle/bottom in, producing a seam/pattern repeat.  With the source
// rects below the three bands are cropped exactly like Qt's drawVerticalThreeSlice
// (reference/qt-src/ui/PlaylistWindow.cpp:741).
void drawThreeSlice(const RenderContext& ctx, const ImagePtr& img, const Rect& r,
                    int center, bool tileCenter) {
    if (!img || !r.valid() || center <= 0 || img->height <= center || r.h <= img->height) {
        drawTex(ctx, img, r);
        return;
    }
    const int fixedTop = (img->height - center) / 2;
    const int fixedBottom = img->height - fixedTop - center;
    const Rect topSrc(0, 0, img->width, fixedTop);
    const Rect centerSrc(0, fixedTop, img->width, center);
    const Rect bottomSrc(0, img->height - fixedBottom, img->width, fixedBottom);
    const Rect top(r.x, r.y, r.w, fixedTop);
    const Rect mid(r.x, r.y + fixedTop, r.w, std::max(0, r.h - fixedTop - fixedBottom));
    const Rect bottom(r.x, r.y + r.h - fixedBottom, r.w, fixedBottom);
    drawTexRegion(ctx, img, topSrc, top);
    if (tileCenter) {
        drawVTiled(ctx, img ? subImage(*img, 0, fixedTop, img->width, center) : nullptr, mid);
    } else if (mid.valid()) {
        drawTexRegion(ctx, img, centerSrc, mid);
    }
    drawTexRegion(ctx, img, bottomSrc, bottom);
}
}  // namespace

void ScrollBarControl::setElement(const SkinElement& e) {
    element_ = e;
    hoverTop_ = hoverBottom_ = hoverThumb_ = dragging_ = false;
    pressedButton_ = -1;
    for (auto& row : buttonImages_) row.fill(nullptr);
    if (element_.buttonsImage) {
        splitScrollbarButtons(*element_.buttonsImage, buttonImages_);
    }
}

void ScrollBarControl::setRange(int minimum, int maximum) {
    minimum_ = minimum;
    maximum_ = std::max(minimum, maximum);
    value_ = clamp(value_, minimum_, maximum_);
}

void ScrollBarControl::setPageStep(int step) { pageStep_ = std::max(1, step); }

void ScrollBarControl::setValue(int v) {
    int bounded = clamp(v, minimum_, maximum_);
    if (bounded != value_) value_ = bounded;
}

void ScrollBarControl::setAndEmit(int v) {
    int bounded = clamp(v, minimum_, maximum_);
    if (bounded == value_) return;
    value_ = bounded;
    if (onValueChanged) onValueChanged(value_);
}

int ScrollBarControl::widthHint() const {
    int w = 8;
    for (int row = 0; row < 2; ++row)
        for (int s = 0; s < 3; ++s)
            if (buttonImages_[row][s]) w = std::max(w, buttonImages_[row][s]->width);
    if (element_.barImage) w = std::max(w, element_.barImage->width);
    if (element_.thumbStates[0]) w = std::max(w, element_.thumbStates[0]->width);
    return w;
}

Rect ScrollBarControl::topButtonRect() const {
    int h = buttonImage(0, 0) ? buttonImage(0, 0)->height : 12;
    return Rect(bounds.x, bounds.y, bounds.w, h);
}
Rect ScrollBarControl::bottomButtonRect() const {
    int h = buttonImage(1, 0) ? buttonImage(1, 0)->height : 12;
    return Rect(bounds.x, bounds.y + bounds.h - h, bounds.w, h);
}
Rect ScrollBarControl::trackRect() const {
    Rect top = topButtonRect(), bottom = bottomButtonRect();
    int y1 = top.y + top.h;
    int y2 = bottom.y;
    if (y2 < y1) y2 = y1;
    return Rect(bounds.x, y1, bounds.w, std::max(0, y2 - y1));
}
Rect ScrollBarControl::thumbRect() const {
    const Rect track = trackRect();
    if (!track.valid()) return Rect(bounds.x, bounds.y, 0, 0);
    // Thumb height is fixed at the source image height (baseHeight), never scaled
    // by content.  The earlier "content proportional" formula (track.h * pageStep_ /
    // (maximum_ + pageStep_ + 1)) grew the thumb with how many rows were visible,
    // which is not what the skin help describes: thumb_resize_center only scales the
    // thumb's middle when the playlist WINDOW HEIGHT changes, not with the song count
    // (ttplayer_skinhelp...:497).  That over-growth pushed the thumb past its image
    // height, sending drawThreeSlice() into its three-slice/tile branch and, on skins
    // whose middle is a non-seamless gradient, produced a horizontal line at each tile
    // boundary.  A fixed baseHeight keeps the thumb at the whole image (no slicing)
    // unless the track is shorter than the image.  The old "height - resizeCenter + 8"
    // inflation is also gone: it forced a stretch seam on solid thumbs.
    const int baseHeight = element_.thumbStates[0] ? element_.thumbStates[0]->height : 12;
    int height = std::min(track.h, baseHeight);
    height = std::max(1, height);
    const int available = std::max(0, track.h - height);
    int y = track.y;
    if (dragging_ && available > 0) {
        // While dragging the thumb follows the mouse pixel-by-pixel, so even a
        // tiny logical range (maxScroll==1) feels smooth; the integer value is
        // only rounded from this position to drive the list.
        y = dragY_;
    } else if (maximum_ > minimum_ && available > 0) {
        const double ratio = (double)(value_ - minimum_) / (double)(maximum_ - minimum_);
        y += (int)(ratio * available);
    }
    // Thumb uses its natural image width, centered in the strip (as the bar is),
    // instead of being stretched to the full strip width.
    const int thumbWidth = element_.thumbStates[0] ? element_.thumbStates[0]->width : bounds.w;
    const int x = bounds.x + (bounds.w - thumbWidth) / 2;
    return Rect(x, y, thumbWidth, height);
}

const ImagePtr& ScrollBarControl::buttonImage(int row, int state) const {
    static ImagePtr null;
    if (row < 0 || row > 1 || state < 0 || state > 2) return null;
    return buttonImages_[row][state];
}
const ImagePtr& ScrollBarControl::thumbImage(int state) const {
    static ImagePtr null;
    if (state < 0 || state > 3) return null;
    return element_.thumbStates[state];
}

void ScrollBarControl::render(const RenderContext& ctx) {
    if (!visible || !bounds.valid()) return;
    int topState = hoverTop_ && pressedButton_ == 0 ? 2 : (hoverTop_ ? 1 : 0);
    drawTex(ctx, buttonImage(0, topState), topButtonRect());
    int bottomState = hoverBottom_ && pressedButton_ == 1 ? 2 : (hoverBottom_ ? 1 : 0);
    drawTex(ctx, buttonImage(1, bottomState), bottomButtonRect());
    if (element_.barImage) {
        Rect track = trackRect();
        Rect bar(bounds.x + (bounds.w - element_.barImage->width) / 2, track.y,
                 element_.barImage->width, track.h);
        drawVTiled(ctx, element_.barImage, bar);
    }
    int thumbState = dragging_ ? 2 : (hoverThumb_ ? 1 : 0);
    const ImagePtr& thumb = thumbImage(thumbState);
    if (thumb) drawThreeSlice(ctx, thumb, thumbRect(), element_.thumbResizeCenter, element_.thumbResizeTile);
}

void ScrollBarControl::stepBy(int delta) { setAndEmit(value_ + delta); }

bool ScrollBarControl::mouseDown(int x, int y, int button) {
    if (!contains(x, y) || button != 1) return false;
    Rect top = topButtonRect(), bottom = bottomButtonRect(), thumb = thumbRect();
    if (top.contains(x, y)) { pressedButton_ = 0; hoverTop_ = true; stepBy(-1); return true; }
    if (bottom.contains(x, y)) { pressedButton_ = 1; hoverBottom_ = true; stepBy(1); return true; }
    if (thumb.contains(x, y)) {
        dragging_ = true;
        hoverThumb_ = true;
        dragOffset_ = y - thumb.y;
        dragY_ = thumb.y;
        return true;
    }
    int pageDelta = y < thumb.y ? -pageStep_ : pageStep_;
    setAndEmit(value_ + pageDelta);
    return true;
}

bool ScrollBarControl::mouseUp(int x, int y, int button) {
    if (button != 1) return false;
    dragging_ = false;
    pressedButton_ = -1;
    hoverTop_ = topButtonRect().contains(x, y);
    hoverBottom_ = bottomButtonRect().contains(x, y);
    hoverThumb_ = thumbRect().contains(x, y);
    return true;
}

void ScrollBarControl::mouseMotion(int x, int y) {
    hoverTop_ = topButtonRect().contains(x, y);
    hoverBottom_ = bottomButtonRect().contains(x, y);
    hoverThumb_ = thumbRect().contains(x, y);
    if (!dragging_) return;
    Rect track = trackRect();
    Rect thumb = thumbRect();
    int avail = std::max(1, track.h - thumb.h);
    int ny = clamp(y - dragOffset_, track.y, track.y + avail);
    dragY_ = ny;  // thumb follows the mouse continuously
    double ratio = (ny - track.y) / (double)avail;
    // Round the row instead of truncating: with a range of 1 the truncating
    // (int) cast only moved the list at the very bottom of the track and made
    // the thumb feel stuck / jumpy when the scrollbar first appeared.
    int mapped = minimum_ + (int)(ratio * (maximum_ - minimum_) + 0.5);
    setAndEmit(mapped);
}

void ScrollBarControl::mouseLeave() {
    hoverTop_ = hoverBottom_ = hoverThumb_ = false;
    dragging_ = false;
    pressedButton_ = -1;
}

}  // namespace tts
