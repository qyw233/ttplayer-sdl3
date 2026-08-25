#pragma once
#include "ui/Menu.h"
#include "ui/SkinSurface.h"
#include "ui/ScrollBarControl.h"
#include <memory>
#include <string>
#include <vector>

namespace tts {

class PlaylistWindowSurface : public SkinSurface {
public:
    explicit PlaylistWindowSurface(WindowManager* owner);

    void applySkin(const SkinData& skin) override;
    void render() override;
    bool handleEvent(const SDL_Event& e) override;
    int resizeEdgesAt(int x, int y) const override;
    bool wantsPointingHandAt(int x, int y) const override {
        return toolbarGroupAt(x, y) >= 0 || dividerHandleRect().contains(x, y);
    }
    bool wantsHorizontalResizeAt(int x, int y) const override {
        if (toolbarGroupAt(x, y) >= 0) return false;
        // The visible scrollbars are drawn on top of the divider hot zone and the
        // click handler already picks them first, so the cursor must yield to them
        // (otherwise the double arrow overlaps the scrollbar thumb and misleads).
        if (scrollbarControl_ && scrollbarControl_->visible && scrollbarControl_->bounds.contains(x, y)) return false;
        if (tabsScrollBar_ && tabsScrollBar_->visible && tabsScrollBar_->bounds.contains(x, y)) return false;
        const Rect hot = dividerHotZoneRect();
        return hot.valid() && hot.contains(x, y) && !dividerHandleRect().contains(x, y);
    }
    bool isResizing() const override { return resizing_; }
    void updateUserResize(float gx, float gy) override { updateResize(gx, gy); }
    void finishUserResize() override { endResize(); }

    // Test helpers (wired to the right-click menu): add/remove a fake playlist
    // (left panel) or a fake song (right panel), then refresh the scrollbars so
    // the overflow-conditional visibility can be exercised.
    void addFakeTab();
    void removeFakeTab();
    void addFakeSong();
    void removeFakeSong();

private:
    static constexpr int kToolbarGroups = 7;
    static constexpr int kDividerWidth = 5;
    static constexpr int kDividerMinExpandedPos = 20;
    static constexpr int kDividerCollapseThreshold = 6;
    static constexpr int kDividerHandleHalfHeight = 7;

    Rect alignedRect(const Rect& base, const Rect& baseSize, const Rect& current,
                     const std::string& align, const Rect& contentSize = {}) const;
    uint64_t controlsVisualState() const;
    Rect playlistArea() const;
    Rect contentArea() const;
    Rect titleDrawRect() const;
    Rect toolbarArea() const;
    Rect toolbarGroupRect(int group) const;
    Rect toolbarGroupDrawRect(int group, const ImagePtr& sheet) const;
    int toolbarGroupAt(int x, int y) const;
    MenuContext toolbarMenuContext(int group) const;
    int rowHeight() const;
    int maxScrollValue() const;
    void setScrollValue(int value);
    void updateScrollbar();
    // Songs of the currently selected playlist (left panel selection).
    const std::vector<std::string>& currentSongs() const;
    void renderToolbar();
    void renderRows();

    int dividerWidth() const;
    Rect dividerVisualRect() const;
    Rect dividerHotZoneRect() const;
    Rect dividerHandleRect() const;
    Rect tabsArea() const;
    Rect songListArea() const;
    int maxDividerPos() const;
    bool isDividerCollapsed() const { return dividerPos_ <= 0; }
    void updateDividerGeometry();
    void toggleDividerCollapsed();
    void updateTabsScrollbar();
    int tabsRowHeight() const;
    void renderTabsPanel();
    void renderDivider();
    void drawSplitterBarFallback(const Rect& r, Color front, Color back);
    void drawSplitterArrowFallback(const Rect& r, Color color, bool collapsed);
    void drawSplitterBarImage(const Rect& r);
    void drawSplitterArrowImage(const Rect& r, bool collapsed);
    void beginDrag(const SDL_MouseButtonEvent& b);
    void beginResize(const SDL_MouseButtonEvent& b);
    void updateResize(float gx, float gy);
    void endResize();

    SkinElement toolbar_, scrollbar_, title_, close_, playlist_;
    std::unique_ptr<ButtonControl> closeButton_;
    std::unique_ptr<ScrollBarControl> scrollbarControl_;   // right: song list
    std::unique_ptr<ScrollBarControl> tabsScrollBar_;      // left: playlists
    ImagePtr backgroundBase_;
    Rect resizeRect_;
    bool resizeTile_ = false;
    Rect baseSize_{0, 0, 268, 165};

    int hoverGroup_ = -1;
    int pressedGroup_ = -1;
    int selectedRow_ = 0;
    int scrollValue_ = 0;
    int tabsScrollValue_ = 0;
    int selectedTab_ = 0;
    // Each playlist (tab) owns its own song list, so selecting a different tab
    // shows that playlist's songs.
    std::vector<std::string> tabItems_;
    std::vector<std::vector<std::string>> playlistSongs_;

    int dividerPos_ = 55;
    int dividerSavedPos_ = 55;
    bool dividerDragging_ = false;
    int dividerDragStartX_ = 0;
    bool dividerHandlePressed_ = false;
    Color splitterFrontColor_{0x00, 0x80, 0xFF, 0xFF};
    Color splitterBackColor_{0x00, 0x00, 0x00, 0xFF};

    bool resizing_ = false;
    int resizeEdges_ = 0;
    FPoint resizeStart_{};
    Rect resizeStartGeom_{};
};

}  // namespace tts
