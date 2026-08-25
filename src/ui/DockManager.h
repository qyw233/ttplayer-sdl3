#pragma once
#include "core/Geometry.h"
#include <cstdint>
#include <utility>
#include <vector>

namespace tts {

class SkinSurface;

// Port of the Qt WindowSnapManager algorithm to SDL3 geometry.
//
// Magnetic model (stateless, per axis):
//  - The window-bound dead zone: on every axis the raw desired position is
//    snapped to the nearest anchor edge inside the snap threshold, and the
//    window holds while the desired position stays within the threshold of
//    the snapped edge. The release boundary is therefore symmetric in both
//    directions and never moves with the mouse or with edge switches.
//  - Anchor edges are finite segments; an edge's infinite extension never
//    attracts (checked inside the candidate search).
//  - X and Y run independently; one axis's snap may add a candidate for the
//    other axis, so the still-free axis gets one refinement pass.
class DockManager {
public:
    static constexpr int kMainAnchor = -1;
    static constexpr int kNoAnchor = -2;

    void setMainWindow(SkinSurface* main);
    void addSubWindow(SkinSurface* sub);

    int snapThreshold() const { return snapThreshold_; }
    void setSnapThreshold(int px) { snapThreshold_ = px; }

    void startDrag(SkinSurface* leader);
    // Move leader and, for a main-window drag, all docked windows.
    void dragLeaderTo(const Rect& targetGeometry);
    void endDrag(SkinSurface* leader);

    void startResize(SkinSurface* leader, int edges);
    Rect resizeLeaderTo(const Rect& rawGeometry, int minWidth, int minHeight);
    void endResize(SkinSurface* leader);

    // Rebuild dock graph from current geometry (called after show/hide/skin).
    void rebuildGraph();
    // Rebuild dock relationships without moving any window.
    void rebuildGraphInPlace();
    void clearAll();
    // Drop the cached per-display work areas (display layout changed).
    void invalidateScreenCache() { usableCache_.clear(); }

private:
    struct SubEntry {
        SkinSurface* surface = nullptr;
        int anchor = kNoAnchor;
        Point offset{};  // anchor top-left -> sub top-left
        std::vector<int> children;
    };

    struct SnapCandidate {
        int pos = 0;
        int dist = 0;
        bool found = false;
    };

    struct DragSession {
        SkinSurface* leader = nullptr;
        int leaderIndex = kNoAnchor;
        Rect leaderStart;
        std::vector<int> moveGroup;
        std::vector<Rect> moveGroupStart;
        // Geometry this session last decided on.  The magnetic dead zone is
        // evaluated against these instead of the live window geometry, so the
        // mapping stays idempotent no matter how late the window system
        // confirms a move.
        Rect committedLeader;
        std::vector<Rect> committedGroup;
        bool active = false;
    };

    struct ResizeSession {
        SkinSurface* leader = nullptr;
        int leaderIndex = kNoAnchor;
        int edges = 0;
        // Same role as DragSession::committedLeader.
        Rect committed;
        bool active = false;
    };

    int findSubIndex(SkinSurface* s) const;
    SkinSurface* anchorSurface(int subIndex) const;
    bool isSnapped(int subIndex) const;
    bool isConnectedToMain(int subIndex) const;
    bool wouldCreateCycle(int movingIndex, int anchorIndex) const;
    bool trySnapSub(int movingIndex, bool moveToSnap);
    bool trySnapXAxis(const Rect& moving, const Rect& anchor, int& newX, int& dist) const;
    bool trySnapYAxis(const Rect& moving, const Rect& anchor, int& newY, int& dist) const;
    bool trySnapXAxisToScreen(const Rect& moving, int& newX, int& dist) const;
    bool trySnapYAxisToScreen(const Rect& moving, int& newY, int& dist) const;
    Rect screenRectFor(const Rect& r) const;

    // Stateless per-axis magnetic mapping: snap the requested position to the
    // nearest anchor edge within the threshold, then refine the still-free
    // axis once with the final geometry.
    Point snapDragPosition(const Rect& rawMoving);
    Point snapGroupPosition(const Rect& rawMain);
    int resizeEdgeX(const Rect& geometry) const;
    int resizeEdgeY(const Rect& geometry) const;
    Rect geometryFromResizeEdges(const Rect& rawGeometry, int mappedX, int mappedY,
                                 int minWidth, int minHeight) const;
    int snapResizeEdge(const Rect& geometry, int edge, bool xAxis,
                       int minWidth, int minHeight) const;
    void rebuildChildren();
    void refreshOffsets();

    SkinSurface* main_ = nullptr;
    std::vector<SubEntry> subs_;
    int snapThreshold_ = 12;
    DragSession session_;
    ResizeSession resizeSession_;
    // displayID -> usable bounds.  SDL_GetDisplayForRect() is pure math over
    // the cached display list, but SDL_GetDisplayUsableBounds() hits the
    // window system, and the snap search asks for it several times per update.
    mutable std::vector<std::pair<uint32_t, Rect>> usableCache_;
};

}  // namespace tts
