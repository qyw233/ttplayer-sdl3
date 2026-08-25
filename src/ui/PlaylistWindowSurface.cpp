#include "ui/PlaylistWindowSurface.h"
#include "ui/WindowManager.h"
#include "skin/SpriteSheet.h"
#include "core/Log.h"
#include <SDL3/SDL_mouse.h>
#include <algorithm>
#include <cmath>

namespace tts {

namespace {
// Read once: this is consulted from the per-motion resize path.
bool resizeDebug() {
    static const bool on = getenv("TTPLAYER_RESIZE_DEBUG") != nullptr;
    return on;
}
}  // namespace

PlaylistWindowSurface::PlaylistWindowSurface(WindowManager* owner)
    : SkinSurface(WindowKind::Playlist, owner) {
    // Fake playlists (left panel) + a distinct fake song list per playlist
    // (right panel), so switching tabs shows different songs.  Counts vary so
    // some playlists overflow a page (scrollbar shows) and some fit (hidden).
    static const char* tabNames[] = {"[默认]", "第一个列表", "新列表3", "新列表1", "第三个列表"};
    static const int songCounts[] = {18, 5, 12, 8, 25};
    for (int t = 0; t < 5; ++t) {
        tabItems_.push_back(tabNames[t]);
        std::vector<std::string> songs;
        for (int i = 0; i < songCounts[t]; ++i) {
            songs.push_back(std::string(tabNames[t]) + " - 歌曲 " + std::to_string(i + 1) +
                            " - Artist " + std::to_string(i + 1));
        }
        playlistSongs_.push_back(std::move(songs));
    }
}

uint64_t PlaylistWindowSurface::controlsVisualState() const {
    uint64_t h = 0xcbf29ce484222325ull;
    if (closeButton_) h = hashMix(h, closeButton_->visualState());
    if (scrollbarControl_) h = hashMix(h, scrollbarControl_->visualState());
    if (tabsScrollBar_) h = hashMix(h, tabsScrollBar_->visualState());
    h = hashMix(h, (uint64_t)(uint32_t)(hoverGroup_ + 2));
    return hashMix(h, (uint64_t)(uint32_t)(tabsScrollValue_ + 2));
}

Rect PlaylistWindowSurface::alignedRect(const Rect& base, const Rect& baseSize,
                                        const Rect& current, const std::string& align,
                                        const Rect& contentSize) const {
    Rect r = base;
    if (contentSize.valid()) r = Rect(base.x, base.y, contentSize.w, contentSize.h);
    std::string a = align;
    std::transform(a.begin(), a.end(), a.begin(), [](unsigned char c){ return (char)std::tolower(c); });
    if (a.find("center") != std::string::npos) r.x = (current.w - r.w) / 2;
    else if (a.find("right") != std::string::npos) {
        int rightMargin = baseSize.w - (base.x + base.w);
        r.x = current.w - rightMargin - r.w;
    }
    if (a.find("bottom") != std::string::npos) {
        int bottomMargin = baseSize.h - (base.y + base.h);
        r.y = current.h - bottomMargin - r.h;
    }
    return r;
}

void PlaylistWindowSurface::applySkin(const SkinData& skin) {
    skin_ = &skin;
    textures_.clear();
    skinWindow_ = &skin.playlistWindow;
    const SkinWindow& w = skin.playlistWindow;

    backgroundBase_ = w.background;
    baseSize_ = backgroundBase_ && backgroundBase_->valid()
        ? Rect(0, 0, backgroundBase_->width, backgroundBase_->height)
        : Rect(0, 0, 268, 165);
    resizeRect_ = w.resizeRect;
    resizeTile_ = w.resizeTile;
    toolbar_ = scrollbar_ = title_ = close_ = playlist_ = {};
    closeButton_.reset();
    scrollbarControl_.reset();
    tabsScrollBar_.reset();
    hoverGroup_ = pressedGroup_ = -1;

    for (const auto& e : w.elements) {
        if (e.type == "playlist") playlist_ = e;
        else if (e.type == "toolbar") toolbar_ = e;
        else if (e.type == "scrollbar") scrollbar_ = e;
        else if (e.type == "title") title_ = e;
        else if (e.type == "close") close_ = e;
    }

    if (close_.position.valid()) {
        closeButton_ = std::make_unique<ButtonControl>();
        closeButton_->setElement(close_);
        closeButton_->onClicked = [this]{ owner_->setAuxVisible(WindowKind::Playlist, false); };
    }
    if (scrollbar_.buttonsImage) {
        scrollbarControl_ = std::make_unique<ScrollBarControl>();
        scrollbarControl_->setElement(scrollbar_);
        scrollbarControl_->onValueChanged = [this](int v){ scrollValue_ = v; markDirty(); };

        tabsScrollBar_ = std::make_unique<ScrollBarControl>();
        tabsScrollBar_->setElement(scrollbar_);
        tabsScrollBar_->onValueChanged = [this](int v){ tabsScrollValue_ = v; markDirty(); };
    }

    splitterFrontColor_ = skin_->playlistConfig.colorText;
    splitterBackColor_ = skin_->playlistConfig.colorBkgnd;

    setSize(std::max(baseSize_.w, logicalW_ > 0 ? logicalW_ : baseSize_.w),
            std::max(baseSize_.h, logicalH_ > 0 ? logicalH_ : baseSize_.h));
    // Keep pointer input out of the fully transparent padding in shaped skins.
    if (backgroundBase_ && backgroundBase_->valid()) applyShapeFromImage(backgroundBase_);
    updateDividerGeometry();
    updateScrollbar();
    
    markDirty();
}

Rect PlaylistWindowSurface::playlistArea() const {
    Rect current(0, 0, logicalW_, logicalH_);
    if (!playlist_.position.valid()) return Rect(8, 28, current.w - 16, current.h - 36);
    int rightMargin = baseSize_.w - (playlist_.position.x + playlist_.position.w);
    int bottomMargin = baseSize_.h - (playlist_.position.y + playlist_.position.h);
    int w = std::max(1, current.w - playlist_.position.x - rightMargin);
    int h = std::max(1, current.h - playlist_.position.y - bottomMargin);
    return Rect(playlist_.position.x, playlist_.position.y, w, h);
}

Rect PlaylistWindowSurface::contentArea() const {
    Rect area = playlistArea();
    int barW = scrollbarControl_ ? scrollbarControl_->widthHint() : 0;
    if (barW > 0) area.w -= barW;
    return area.w > 0 ? area : Rect();
}

int PlaylistWindowSurface::dividerWidth() const {
    if (playlist_.splitterBarImage && playlist_.splitterBarImage->valid()) {
        return playlist_.splitterBarImage->width;
    }
    return kDividerWidth;
}

Rect PlaylistWindowSurface::dividerVisualRect() const {
    Rect content = contentArea();
    if (!content.valid()) return {};
    const int x = content.x + (isDividerCollapsed() ? 0 : dividerPos_);
    return Rect(x, content.y, dividerWidth(), content.h);
}

Rect PlaylistWindowSurface::dividerHotZoneRect() const {
    Rect r = dividerVisualRect();
    if (!r.valid()) return {};
    r.x -= 6;
    r.w += 12;
    return r;
}

Rect PlaylistWindowSurface::dividerHandleRect() const {
    Rect r = dividerVisualRect();
    if (!r.valid()) return {};
    const int cy = r.y + r.h / 2;
    return Rect(r.x, cy - kDividerHandleHalfHeight, r.w,
                2 * kDividerHandleHalfHeight + 1);
}

Rect PlaylistWindowSurface::tabsArea() const {
    Rect content = contentArea();
    if (!content.valid() || isDividerCollapsed()) return {};
    const int width = std::clamp(dividerPos_, 0,
                                 std::max(0, content.w - dividerWidth() - 1));
    if (width <= 0) return {};
    return Rect(content.x, content.y, width, content.h);
}

Rect PlaylistWindowSurface::songListArea() const {
    Rect content = contentArea();
    if (!content.valid()) return {};
    const int dw = dividerWidth();
    const int x = content.x + (isDividerCollapsed() ? dw : dividerPos_ + dw);
    const int width = content.x + content.w - x;
    if (width <= 0) return {};
    return Rect(x, content.y, width, content.h);
}

int PlaylistWindowSurface::maxDividerPos() const {
    Rect content = contentArea();
    if (!content.valid()) return 0;
    return std::max(0, content.w - dividerWidth() - 24);
}

void PlaylistWindowSurface::updateDividerGeometry() {
    const int maxPos = maxDividerPos();
    dividerPos_ = std::clamp(dividerPos_, 0, maxPos);
    if (dividerSavedPos_ <= 0 && dividerPos_ > 0) dividerSavedPos_ = dividerPos_;
}

void PlaylistWindowSurface::toggleDividerCollapsed() {
    if (isDividerCollapsed()) {
        dividerPos_ = std::max(kDividerMinExpandedPos, dividerSavedPos_);
    } else {
        dividerSavedPos_ = dividerPos_;
        dividerPos_ = 0;
    }
    updateDividerGeometry();
    markDirty();
}

Rect PlaylistWindowSurface::titleDrawRect() const {
    Rect content = title_.states[0] ? Rect(0, 0, title_.states[0]->width, title_.states[0]->height)
                                    : title_.position;
    return alignedRect(title_.position, baseSize_, Rect(0, 0, logicalW_, logicalH_),
                       title_.align, content);
}

Rect PlaylistWindowSurface::toolbarArea() const {
    if (!toolbar_.position.valid()) return {};
    return alignedRect(toolbar_.position, baseSize_, Rect(0, 0, logicalW_, logicalH_),
                       toolbar_.align, toolbar_.position);
}

Rect PlaylistWindowSurface::toolbarGroupRect(int group) const {
    Rect r = toolbarArea();
    if (!r.valid() || group < 0 || group >= kToolbarGroups) return {};
    int left = r.x + (r.w * group) / kToolbarGroups;
    int right = r.x + (r.w * (group + 1)) / kToolbarGroups;
    return Rect(left, r.y, std::max(1, right - left), r.h);
}

Rect PlaylistWindowSurface::toolbarGroupDrawRect(int groupIndex, const ImagePtr& sheet) const {
    Rect group = toolbarGroupRect(groupIndex);
    if (!group.valid() || !sheet) return group;
    int srcLeft = (sheet->width * groupIndex) / kToolbarGroups;
    int srcRight = (sheet->width * (groupIndex + 1)) / kToolbarGroups;
    Rect draw(group.x + (group.w - std::max(1, srcRight - srcLeft)) / 2,
              group.y + (group.h - sheet->height) / 2,
              std::max(1, srcRight - srcLeft), sheet->height);
    return draw;
}

int PlaylistWindowSurface::toolbarGroupAt(int x, int y) const {
    Rect r = toolbarArea();
    if (!r.valid() || !r.contains(x, y)) return -1;
    int rel = x - r.x;
    return (rel * kToolbarGroups) / std::max(1, r.w);
}

MenuContext PlaylistWindowSurface::toolbarMenuContext(int group) const {
    switch (group) {
        case 0: return MenuContext::PlaylistToolbarAdd;
        case 1: return MenuContext::PlaylistToolbarDelete;
        case 2: return MenuContext::PlaylistToolbarList;
        case 3: return MenuContext::PlaylistToolbarSort;
        case 4: return MenuContext::PlaylistToolbarFind;
        case 5: return MenuContext::PlaylistToolbarEdit;
        case 6: return MenuContext::PlaylistToolbarMode;
        default: return MenuContext::Invalid;
    }
}

int PlaylistWindowSurface::rowHeight() const {
    FontDesc font = skin_ && skin_->playlistConfig.hasFont ? skin_->playlistConfig.font
                                                           : FontDesc{"SimSun", 12, 400, true};
    TTF_Font* f = fontManager() ? fontManager()->font(font.family, font.pixelSize) : nullptr;
    int rowH = f ? TTF_GetFontLineSkip(f) : 18;
    return std::max(rowH, 14);
}

const std::vector<std::string>& PlaylistWindowSurface::currentSongs() const {
    static const std::vector<std::string> empty;
    if (selectedTab_ < 0 || selectedTab_ >= (int)playlistSongs_.size()) return empty;
    return playlistSongs_[selectedTab_];
}

int PlaylistWindowSurface::maxScrollValue() const {
    Rect area = playlistArea();
    int visible = std::max(1, area.h / rowHeight());
    return std::max(0, (int)currentSongs().size() - visible);
}

void PlaylistWindowSurface::setScrollValue(int value) {
    scrollValue_ = clamp(value, 0, maxScrollValue());
    if (scrollbarControl_) scrollbarControl_->setValue(scrollValue_);
    markDirty();
}

void PlaylistWindowSurface::updateScrollbar() {
    if (!scrollbarControl_) return;
    Rect area = playlistArea();
    int w = scrollbarControl_->widthHint();
    Rect sb(area.x + area.w - w, area.y, w, area.h);
    scrollbarControl_->bounds = sb;
    int visible = std::max(1, area.h / rowHeight());
    int maxScroll = maxScrollValue();
    scrollValue_ = clamp(scrollValue_, 0, maxScroll);
    scrollbarControl_->setRange(0, maxScroll);
    scrollbarControl_->setPageStep(std::max(1, visible));
    scrollbarControl_->setValue(scrollValue_);
    // Show the song scrollbar only when the list overflows one page.
    const bool showBar = maxScroll > 0;
    if (showBar != scrollbarControl_->visible) {
        scrollbarControl_->visible = showBar;
        owner_->refreshCursorForSurface(this);
    }
}

void PlaylistWindowSurface::addFakeTab() {
    tabItems_.push_back("假列表 " + std::to_string(tabItems_.size() + 1));
    updateTabsScrollbar();
    markDirty();
}

void PlaylistWindowSurface::removeFakeTab() {
    if (tabItems_.empty()) return;
    tabItems_.pop_back();
    if (selectedTab_ >= (int)tabItems_.size()) selectedTab_ = (int)tabItems_.size() - 1;
    tabsScrollValue_ = clamp(tabsScrollValue_, 0, std::max(0, (int)tabItems_.size() - 1));
    updateTabsScrollbar();
    markDirty();
}

void PlaylistWindowSurface::addFakeSong() {
    if (selectedTab_ < 0 || selectedTab_ >= (int)playlistSongs_.size()) return;
    auto& songs = playlistSongs_[selectedTab_];
    songs.push_back(tabItems_[selectedTab_] + " - 新增歌曲 " + std::to_string(songs.size() + 1));
    updateScrollbar();
    markDirty();
}

void PlaylistWindowSurface::removeFakeSong() {
    if (selectedTab_ < 0 || selectedTab_ >= (int)playlistSongs_.size()) return;
    auto& songs = playlistSongs_[selectedTab_];
    if (songs.empty()) return;
    songs.pop_back();
    if (selectedRow_ >= (int)songs.size()) selectedRow_ = (int)songs.size() - 1;
    scrollValue_ = clamp(scrollValue_, 0, maxScrollValue());
    updateScrollbar();
    markDirty();
}

void PlaylistWindowSurface::renderToolbar() {
    Rect area = toolbarArea();
    if (!area.valid()) return;
    const ImagePtr& normal = toolbar_.states[0];

    auto withGroupClip = [this](const Rect& group, auto&& drawFn) {
        if (!renderer_ || !group.valid()) return;
        const bool hadClip = SDL_RenderClipEnabled(renderer_);
        SDL_Rect oldClip{};
        if (hadClip) SDL_GetRenderClipRect(renderer_, &oldClip);
        SDL_Rect clip{group.x, group.y, group.w, group.h};
        SDL_SetRenderClipRect(renderer_, &clip);
        drawFn();
        if (hadClip) SDL_SetRenderClipRect(renderer_, &oldClip);
        else SDL_SetRenderClipRect(renderer_, nullptr);
    };

    if (normal) {
        for (int g = 0; g < kToolbarGroups; ++g) {
            Rect group = toolbarGroupRect(g);
            if (!group.valid()) continue;

            withGroupClip(group, [&] {
                const bool hovered = hoverGroup_ == g;
                const bool pressed = pressedGroup_ == g;
                if (toolbar_.hotImage) {
                    ImagePtr sheet = (hovered || pressed) ? toolbar_.hotImage : normal;
                    Rect draw = toolbarGroupDrawRect(g, sheet);
                    if (pressed) { draw.x += 1; draw.y += 1; }
                    int sLeft = (sheet->width * g) / kToolbarGroups;
                    int sRight = (sheet->width * (g + 1)) / kToolbarGroups;
                    drawImageSrc(sheet, Rect(sLeft, 0, std::max(1, sRight - sLeft), sheet->height), draw);
                } else {
                    // Match Qt: skins without a hot_image show hover as a
                    // 1px shift up/left, and pressed as 1px down/right.
                    Rect draw = toolbarGroupDrawRect(g, normal);
                    if (hovered && !pressed) { draw.x -= 1; draw.y -= 1; }
                    else if (pressed) { draw.x += 1; draw.y += 1; }
                    int sLeft = (normal->width * g) / kToolbarGroups;
                    int sRight = (normal->width * (g + 1)) / kToolbarGroups;
                    drawImageSrc(normal, Rect(sLeft, 0, std::max(1, sRight - sLeft), normal->height), draw);
                }
            });
        }
    } else {
        static const char* labels[] = {"添加","删除","列表","排序","查找","编辑","模式"};
        for (int g = 0; g < kToolbarGroups; ++g) {
            Rect group = toolbarGroupRect(g);
            Rect textRect = group;
            if (hoverGroup_ == g && pressedGroup_ != g) { textRect.x -= 1; textRect.y -= 1; }
            else if (pressedGroup_ == g) { textRect.x += 1; textRect.y += 1; }
            drawText(labels[g], FontDesc{"SimSun", 12, 400, true},
                     hoverGroup_ == g ? Color(255,255,0,255) : Color(230,230,230,255),
                     textRect, 1, 1);
        }
    }
}

int PlaylistWindowSurface::tabsRowHeight() const {
    FontDesc font = skin_ && skin_->playlistConfig.hasFont ? skin_->playlistConfig.font
                                                           : FontDesc{"SimSun", 12, 400, true};
    TTF_Font* f = fontManager() ? fontManager()->font(font.family, font.pixelSize) : nullptr;
    int rowH = f ? TTF_GetFontLineSkip(f) : 18;
    return std::max(20, rowH + 6);
}

void PlaylistWindowSurface::updateTabsScrollbar() {
    Rect tabs = tabsArea();
    if (!tabsScrollBar_) return;
    if (!tabs.valid()) { tabsScrollBar_->visible = false; return; }

    const int barW = tabsScrollBar_->widthHint();
    Rect sb(tabs.x + tabs.w - barW, tabs.y, barW, tabs.h);
    tabsScrollBar_->bounds = sb;

    const int visible = std::max(1, tabs.h / tabsRowHeight());
    const int maxScroll = std::max(0, (int)tabItems_.size() - visible);
    tabsScrollValue_ = clamp(tabsScrollValue_, 0, maxScroll);
    tabsScrollBar_->setRange(0, maxScroll);
    tabsScrollBar_->setPageStep(std::max(1, visible));
    tabsScrollBar_->setValue(tabsScrollValue_);
    // Show only when the playlist list overflows one page, like the right bar.
    const bool showBar = maxScroll > 0;
    if (showBar != tabsScrollBar_->visible) {
        tabsScrollBar_->visible = showBar;
        owner_->refreshCursorForSurface(this);
    }
}

void PlaylistWindowSurface::renderTabsPanel() {
    // Always refresh the tabs scrollbar's visibility/bounds first, so that
    // collapsing the divider (tabs area becomes invalid) hides it too.
    updateTabsScrollbar();
    Rect tabs = tabsArea();
    if (!tabs.valid()) return;

    drawRect(tabs, skin_->playlistConfig.colorBkgnd);
    FontDesc font = skin_->playlistConfig.hasFont ? skin_->playlistConfig.font
                                                   : FontDesc{"SimSun", 12, 400, true};
    updateTabsScrollbar();
    const int barW = tabsScrollBar_ ? tabsScrollBar_->widthHint() : 0;
    const int contentW = std::max(1, tabs.w - barW);
    const int rowH = tabsRowHeight();
    const int first = tabsScrollValue_;
    for (int i = first; i < (int)tabItems_.size(); ++i) {
        const int y = tabs.y + (i - first) * rowH;
        if (y + rowH > tabs.y + tabs.h) break;
        Rect row(tabs.x, y, contentW, rowH);
        const bool selected = (i == selectedTab_);
        drawRect(row, selected ? skin_->playlistConfig.colorSelect : skin_->playlistConfig.colorBkgnd);
        drawTextClipped(tabItems_[i], font,
                        selected ? skin_->playlistConfig.colorHilight : skin_->playlistConfig.colorText,
                        row, 1, 1);
    }
}

void PlaylistWindowSurface::drawSplitterBarFallback(const Rect& r, Color front, Color back) {
    if (!r.valid()) return;
    drawRect(Rect(r.x, r.y, r.w, 1), front);
    if (r.h > 1) drawRect(Rect(r.x, r.y + r.h - 1, r.w, 1), front);
    if (r.h <= 2) return;

    drawRect(Rect(r.x, r.y + 1, 1, r.h - 2), front);
    if (r.w > 1) drawRect(Rect(r.x + r.w - 1, r.y + 1, 1, r.h - 2), front);

    for (int x = 1; x < r.w - 1; ++x) {
        const int frontWeight = r.w - x;
        const int backWeight = std::max(0, r.w - frontWeight);
        const int total = std::max(1, frontWeight + backWeight);
        auto mix = [&](uint8_t a, uint8_t b) {
            return (uint8_t)std::clamp((a * frontWeight + b * backWeight) / total, 0, 255);
        };
        Color c((uint8_t)mix(front.r, back.r), (uint8_t)mix(front.g, back.g),
                (uint8_t)mix(front.b, back.b), 255);
        drawRect(Rect(r.x + x, r.y + 1, 1, r.h - 2), c);
    }
}

void PlaylistWindowSurface::drawSplitterArrowFallback(const Rect& r, Color color, bool collapsed) {
    if (r.w < 5 || r.h < 5) return;

    static const int expandedPts[][2] = {
        {3,-2},{4,-2},
        {2,-1},{3,-1},{4,-1},
        {1,0},{2,0},{3,0},{4,0},
        {2,1},{3,1},{4,1},
        {3,2},{4,2},
    };
    static const int collapsedPts[][2] = {
        {0,-2},{1,-2},
        {0,-1},{1,-1},{2,-1},
        {0,0},{1,0},{2,0},{3,0},
        {0,1},{1,1},{2,1},
        {0,2},{1,2},
    };
    const int count = collapsed ? (int)(sizeof(collapsedPts) / sizeof(collapsedPts[0]))
                                : (int)(sizeof(expandedPts) / sizeof(expandedPts[0]));
    const auto* pts = collapsed ? collapsedPts : expandedPts;
    const int cy = r.y + r.h / 2;
    for (int i = 0; i < count; ++i) {
        drawRect(Rect(r.x + pts[i][0], cy + pts[i][1], 1, 1), color);
    }
}

void PlaylistWindowSurface::drawSplitterBarImage(const Rect& r) {
    ImagePtr img = playlist_.splitterBarImage;
    if (!img || !img->valid() || !r.valid()) return;
    const int tileH = std::max(1, img->height);
    for (int y = r.y; y < r.y + r.h; y += tileH) {
        const int h = std::min(tileH, r.y + r.h - y);
        drawImageSrc(img, Rect(0, 0, img->width, h), Rect(r.x, y, img->width, h));
    }
}

void PlaylistWindowSurface::drawSplitterArrowImage(const Rect& r, bool collapsed) {
    ImagePtr img = playlist_.splitterArrowImage;
    if (!img || !img->valid() || !r.valid() || img->width < 2) return;

    const int half = img->width / 2;
    const int srcX = collapsed ? half : 0;
    const int srcW = collapsed ? img->width - half : half;
    if (srcW <= 0) return;
    const int dx = r.x + (r.w - srcW) / 2;
    const int dy = r.y + (r.h - img->height) / 2;
    drawImageSrc(img, Rect(srcX, 0, srcW, img->height),
                 Rect(dx, dy, srcW, img->height));
}

void PlaylistWindowSurface::renderDivider() {
    if (isDividerCollapsed() && dividerSavedPos_ <= 0) return;
    Rect r = dividerVisualRect();
    if (!r.valid()) return;

    if (playlist_.splitterBarImage) drawSplitterBarImage(r);
    else drawSplitterBarFallback(r, splitterFrontColor_, splitterBackColor_);

    if (playlist_.splitterArrowImage) drawSplitterArrowImage(r, isDividerCollapsed());
    else drawSplitterArrowFallback(r, splitterFrontColor_, isDividerCollapsed());
}

void PlaylistWindowSurface::renderRows() {
    Rect listArea = songListArea();
    if (!listArea.valid()) return;

    drawRect(listArea, skin_->playlistConfig.colorBkgnd);
    FontDesc font = skin_->playlistConfig.hasFont ? skin_->playlistConfig.font
                                                   : FontDesc{"SimSun", 12, 400, true};
    int rowH = rowHeight();

    scrollValue_ = clamp(scrollValue_, 0, maxScrollValue());
    const std::vector<std::string>& songs = currentSongs();
    int first = scrollValue_;
    for (int row = first; row < (int)songs.size(); ++row) {
        int y = listArea.y + (row - first) * rowH;
        if (y + rowH > listArea.y + listArea.h) break;
        Rect rr(listArea.x, y, listArea.w, rowH);
        bool selected = row == selectedRow_;
        drawRect(rr, selected ? skin_->playlistConfig.colorSelect : skin_->playlistConfig.colorBkgnd);
        std::string num = std::to_string(row + 1);
        Color c = selected ? skin_->playlistConfig.colorHilight : skin_->playlistConfig.colorNumber;
        drawTextClipped(num, font, c, Rect(rr.x + 3, rr.y, 26, rowH), 2, 1);
        drawTextClipped(songs[row], font,
                        selected ? skin_->playlistConfig.colorHilight : skin_->playlistConfig.colorText,
                        Rect(rr.x + 32, rr.y, rr.w - 80, rowH), 0, 1);
        int secs = 120 + row * 17;
        char dur[16];
        snprintf(dur, sizeof(dur), "%d:%02d", secs / 60, secs % 60);
        drawTextClipped(dur, font, skin_->playlistConfig.colorDuration,
                        Rect(rr.x + rr.w - 46, rr.y, 42, rowH), 2, 1);
    }
    updateScrollbar();
}

void PlaylistWindowSurface::render() {
    if (!renderer_ || !skin_) return;

    SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 0);
    SDL_RenderClear(renderer_);

    if (backgroundBase_) {
        if (resizeRect_.valid() && (logicalW_ != baseSize_.w || logicalH_ != baseSize_.h)) {
            drawNineGrid(backgroundBase_, Rect(0, 0, logicalW_, logicalH_), resizeRect_, resizeTile_);
        } else {
            drawImage(backgroundBase_, Rect(0, 0, baseSize_.w, baseSize_.h));
        }
    } else {
        drawRect(Rect(0, 0, logicalW_, logicalH_), skin_->playlistConfig.colorBkgnd);
    }
    if (title_.states[0]) drawImage(title_.states[0], titleDrawRect());
    updateDividerGeometry();
    renderToolbar();
    renderTabsPanel();
    renderRows();
    renderDivider();

    RenderContext ctx = renderContext();
    if (closeButton_) {
        Rect r = alignedRect(close_.position, baseSize_, Rect(0, 0, logicalW_, logicalH_),
                             close_.align, close_.states[0] ? Rect(0, 0, close_.states[0]->width,
                             close_.states[0]->height) : close_.position);
        closeButton_->bounds = r;
        closeButton_->render(ctx);
    }
    if (scrollbarControl_) scrollbarControl_->render(ctx);
    if (tabsScrollBar_) tabsScrollBar_->render(ctx);
}

int PlaylistWindowSurface::resizeEdgesAt(int x, int y) const {
    if (resizing_) return resizeEdges_;
    if (!resizeRect_.valid()) return 0;
    int edges = 0;
    if (x < 8) edges |= ResizeEdges::Left;
    if (x >= logicalW_ - 8 && x < logicalW_) edges |= ResizeEdges::Right;
    if (y < 8) edges |= ResizeEdges::Top;
    if (y >= logicalH_ - 8 && y < logicalH_) edges |= ResizeEdges::Bottom;
    return edges;
}

void PlaylistWindowSurface::beginDrag(const SDL_MouseButtonEvent& b) {
    float gx = (float)b.x, gy = (float)b.y;
    SDL_GetGlobalMouseState(&gx, &gy);
    owner_->beginWindowDrag(this, gx, gy);
}

void PlaylistWindowSurface::beginResize(const SDL_MouseButtonEvent& b) {
    resizeEdges_ = resizeEdgesAt((int)b.x, (int)b.y);
    if (resizeEdges_ == 0) return;
    resizing_ = true;
    resizeStart_ = {(float)b.x, (float)b.y};
    SDL_GetGlobalMouseState(&resizeStart_.x, &resizeStart_.y);
    resizeStartGeom_ = geometry();
    beginGeometrySession();
    owner_->beginResizeSession(this, resizeEdges_);
    if (resizeDebug()) {
        TTS_LOG("resize begin win=%s edges=%d local=%d,%d global=%.0f,%.0f geom=%d,%d %dx%d",
                SDL_GetWindowTitle(window_), resizeEdges_, (int)b.x, (int)b.y,
                resizeStart_.x, resizeStart_.y, resizeStartGeom_.x, resizeStartGeom_.y,
                resizeStartGeom_.w, resizeStartGeom_.h);
    }
}

void PlaylistWindowSurface::updateResize(float globalX, float globalY) {
    if (!resizing_) return;
    int dx = (int)std::lround(globalX - resizeStart_.x);
    int dy = (int)std::lround(globalY - resizeStart_.y);
    int x = resizeStartGeom_.x;
    int y = resizeStartGeom_.y;
    int w = resizeStartGeom_.w;
    int h = resizeStartGeom_.h;

    if (resizeEdges_ & ResizeEdges::Right) {
        w = std::max(baseSize_.w, resizeStartGeom_.w + dx);
    }
    if (resizeEdges_ & ResizeEdges::Left) {
        w = std::max(baseSize_.w, resizeStartGeom_.w - dx);
        x = resizeStartGeom_.x + resizeStartGeom_.w - w;
    }
    if (resizeEdges_ & ResizeEdges::Bottom) {
        h = std::max(baseSize_.h, resizeStartGeom_.h + dy);
    }
    if (resizeEdges_ & ResizeEdges::Top) {
        h = std::max(baseSize_.h, resizeStartGeom_.h - dy);
        y = resizeStartGeom_.y + resizeStartGeom_.h - h;
    }
    // Keep every edge inside the current display's usable work area.
    // Without this clamp X11/Wayland-X11 may move the whole window up when
    // the bottom edge is dragged past the screen/work-area bottom.
    Rect usable = usableBoundsForWindow();
    if (resizeEdges_ & ResizeEdges::Right) w = std::min(w, usable.x + usable.w - x);
    if (resizeEdges_ & ResizeEdges::Bottom) h = std::min(h, usable.y + usable.h - y);
    if (resizeEdges_ & ResizeEdges::Left && x < usable.x) {
        x = usable.x;
        w = resizeStartGeom_.x + resizeStartGeom_.w - x;
    }
    if (resizeEdges_ & ResizeEdges::Top && y < usable.y) {
        y = usable.y;
        h = resizeStartGeom_.y + resizeStartGeom_.h - y;
    }
    w = std::max(baseSize_.w, w);
    h = std::max(baseSize_.h, h);
    if (resizeDebug()) {
        TTS_LOG("resize move win=%s edges=%d global=%.0f,%.0f delta=%d,%d -> geom=%d,%d %dx%d (base=%dx%d usable=%d,%d %dx%d)",
                SDL_GetWindowTitle(window_), resizeEdges_, globalX, globalY, dx, dy, x, y, w, h,
                baseSize_.w, baseSize_.h, usable.x, usable.y, usable.w, usable.h);
    }
    Rect snapped = owner_->snapResizeGeometry(this, Rect(x, y, w, h),
                                               baseSize_.w, baseSize_.h);
    // Dirty is set by handleWindowResized() once the backend confirms a real
    // size change. Marking dirty on every motion request made the surface
    // render with an unconfirmed logical size.
    submitGeometry(snapped);
}

void PlaylistWindowSurface::endResize() {
    if (!resizing_) return;
    if (resizeDebug()) {
        TTS_LOG("resize end win=%s geom=%d,%d %dx%d", SDL_GetWindowTitle(window_),
                geometry().x, geometry().y, geometry().w, geometry().h);
    }
    resizing_ = false;
    endGeometrySession();
    owner_->endResizeSession(this);
    owner_->syncWindowGeometriesAfterResize();
    // Present the final geometry exactly once while the renderer and the
    // window system are already in sync.  Let the regular frame loop handle
    // any subsequent dirty surfaces instead of presenting the same frame two
    // or three times in a row on release.
    render();
    present();
}

bool PlaylistWindowSurface::handleEvent(const SDL_Event& e) {
    if (resizing_ && e.type == SDL_EVENT_MOUSE_MOTION) {
        float gx = 0, gy = 0;
        SDL_GetGlobalMouseState(&gx, &gy);
        updateResize(gx, gy);
        return true;
    }
    if (resizing_ && e.type == SDL_EVENT_MOUSE_BUTTON_UP && e.button.button == SDL_BUTTON_LEFT) {
        endResize();
        return true;
    }
    if (e.type == SDL_EVENT_MOUSE_MOTION) {
        // No hover work and no repaint while the window itself is being
        // dragged; otherwise repaint only when something visually changed.
        if (owner_->isDragging()) return true;
        int x = (int)e.motion.x, y = (int)e.motion.y;
        if (dividerDragging_) {
            Rect area = playlistArea();
            const int pos = std::clamp(x - area.x, 0, maxDividerPos());
            if (pos != dividerPos_) {
                dividerPos_ = pos;
                markDirty();
            }
            return true;
        }
        const uint64_t before = controlsVisualState();
        bool changed = false;
        const int group = toolbarGroupAt(x, y);
        if (group != hoverGroup_) {
            hoverGroup_ = group;
            changed = true;
        }
        if (closeButton_) closeButton_->mouseMotion(x, y);
        if (scrollbarControl_) scrollbarControl_->mouseMotion(x, y);
        if (tabsScrollBar_) tabsScrollBar_->mouseMotion(x, y);
        if (changed || controlsVisualState() != before) markDirty();
        return true;
    }
    if (e.type == SDL_EVENT_WINDOW_MOUSE_LEAVE) {
        const uint64_t before = controlsVisualState();
        const bool hadHover = hoverGroup_ != -1;
        hoverGroup_ = -1;
        if (closeButton_) closeButton_->mouseLeave();
        // A scrollbar thumb in progress must keep dragging even if the cursor
        // leaves the window / crosses a transparent region.  Only clear hover for
        // scrollbars that are not being dragged; the drag is ended and capture
        // released on the matching mouse-up (or focus loss).
        if (scrollbarControl_ && !scrollbarControl_->isDragging()) scrollbarControl_->mouseLeave();
        if (tabsScrollBar_ && !tabsScrollBar_->isDragging()) tabsScrollBar_->mouseLeave();
        if (hadHover || controlsVisualState() != before) markDirty();
        return true;
    }
    if (e.type == SDL_EVENT_WINDOW_FOCUS_LOST) {
        // End any in-progress scrollbar drag and release its mouse capture so a
        // lost focus cannot leave the thumb "stuck" dragging.
        const bool dragging = (scrollbarControl_ && scrollbarControl_->isDragging()) ||
                              (tabsScrollBar_ && tabsScrollBar_->isDragging());
        if (scrollbarControl_) scrollbarControl_->mouseUp(0, 0, 1);
        if (tabsScrollBar_) tabsScrollBar_->mouseUp(0, 0, 1);
        if (dragging) SDL_CaptureMouse(false);
        markDirty();
        return true;
    }
    if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN && e.button.button == SDL_BUTTON_LEFT) {
        int x = (int)e.button.x, y = (int)e.button.y;
        markDirty();
        // Resize edges have priority over controls that overlap the 8 px
        // border.  The smoke test drags the bottom-right corner; on skins
        // with a full-height scrollbar that corner is otherwise swallowed by
        // the scrollbar and the window cannot be resized.
        if (wantsResizeCursor(x, y)) { beginResize(e.button); return true; }
        if (closeButton_ && closeButton_->contains(x, y)) { closeButton_->mouseDown(x, y, 1); return true; }
        if (scrollbarControl_ && scrollbarControl_->contains(x, y)) {
            scrollbarControl_->mouseDown(x, y, 1);
            // Capture the mouse so the thumb keeps following even if the cursor
            // leaves the window shape during the drag.
            if (scrollbarControl_->isDragging()) SDL_CaptureMouse(true);
            return true;
        }
        if (tabsScrollBar_ && tabsScrollBar_->contains(x, y)) {
            tabsScrollBar_->mouseDown(x, y, 1);
            if (tabsScrollBar_->isDragging()) SDL_CaptureMouse(true);
            return true;
        }
        int group = toolbarGroupAt(x, y);
        if (group >= 0) {
            // The popup is modal; do not leave pressedGroup_ set, because
            // mouse-up will be consumed by the menu manager.
            pressedGroup_ = -1;
            hoverGroup_ = -1;
            owner_->menus().open(toolbarMenuContext(group), x, y, window_);
            markDirty();
            return true;
        }
        if (dividerSavedPos_ > 0 && dividerHotZoneRect().contains(x, y)) {
            // Double-click anywhere in the divider hot zone (where the double
            // arrow cursor shows) toggles collapse/expand.  The tiny handle
            // arrow is hard to hit, so this gives the same effect with a much
            // larger target while still allowing single-click drag.
            if (e.button.clicks >= 2) {
                dividerDragging_ = false;
                dividerHandlePressed_ = false;
                toggleDividerCollapsed();
                return true;
            }
            dividerDragging_ = true;
            dividerHandlePressed_ = dividerHandleRect().contains(x, y);
            dividerDragStartX_ = x;
            markDirty();
            return true;
        }
        Rect tabs = tabsArea();
        if (tabs.contains(x, y)) {
            int newTab = tabsScrollValue_ + (y - tabs.y) / tabsRowHeight();
            if (newTab >= (int)tabItems_.size()) newTab = (int)tabItems_.size() - 1;
            if (newTab != selectedTab_) {
                selectedTab_ = newTab;
                // Switching playlists resets the song scroll to the top.
                scrollValue_ = 0;
                selectedRow_ = 0;
            }
            markDirty();
            return true;
        }
        Rect listArea = songListArea();
        if (listArea.contains(x, y)) {
            selectedRow_ = scrollValue_ + (y - listArea.y) / rowHeight();
            if (selectedRow_ >= (int)currentSongs().size()) selectedRow_ = (int)currentSongs().size() - 1;
            markDirty();
            return true;
        }
        beginDrag(e.button);
        return true;
    }
    if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN && e.button.button == SDL_BUTTON_RIGHT) {
        int x = (int)e.button.x, y = (int)e.button.y;
        MenuContext ctx = MenuContext::PlaylistTitleBar;
        if (songListArea().contains(x, y)) ctx = MenuContext::PlaylistList;
        else if (tabsArea().contains(x, y)) ctx = MenuContext::PlaylistTabs;
        owner_->menus().open(ctx, x, y, window_);
        return true;
    }
    if (e.type == SDL_EVENT_MOUSE_WHEEL) {
        int x = (int)e.wheel.mouse_x;
        int y = (int)e.wheel.mouse_y;
        const int ticks = (int)std::lround(e.wheel.y);
        if (ticks == 0) return true;
        if (songListArea().contains(x, y)) {
            setScrollValue(scrollValue_ - ticks * 3);
        } else if (tabsArea().contains(x, y)) {
            const int visible = std::max(1, tabsArea().h / tabsRowHeight());
            const int maxTabs = std::max(0, (int)tabItems_.size() - visible);
            tabsScrollValue_ = clamp(tabsScrollValue_ - ticks * 3, 0, maxTabs);
            if (tabsScrollBar_) tabsScrollBar_->setValue(tabsScrollValue_);
            updateTabsScrollbar();
            markDirty();
        }
        return true;
    }
    if (e.type == SDL_EVENT_MOUSE_BUTTON_UP && e.button.button == SDL_BUTTON_LEFT) {
        int x = (int)e.button.x, y = (int)e.button.y;
        markDirty();
        if (dividerDragging_) {
            const bool wasDrag = std::abs(x - dividerDragStartX_) > 3;
            dividerDragging_ = false;
            if (wasDrag) {
                if (dividerPos_ <= kDividerCollapseThreshold) dividerPos_ = 0;
                else dividerSavedPos_ = dividerPos_;
            } else if (dividerHandlePressed_ && dividerHandleRect().contains(x, y)) {
                toggleDividerCollapsed();
            }
            dividerHandlePressed_ = false;
            updateDividerGeometry();
            markDirty();
            return true;
        }
        const bool wasScrollbarDrag = (scrollbarControl_ && scrollbarControl_->isDragging()) ||
                                      (tabsScrollBar_ && tabsScrollBar_->isDragging());
        if (closeButton_) closeButton_->mouseUp(x, y, 1);
        if (scrollbarControl_) scrollbarControl_->mouseUp(x, y, 1);
        if (tabsScrollBar_) tabsScrollBar_->mouseUp(x, y, 1);
        if (wasScrollbarDrag) SDL_CaptureMouse(false);
        if (pressedGroup_ >= 0) { pressedGroup_ = -1; markDirty(); }
        return true;
    }
    return true;
}

}  // namespace tts
