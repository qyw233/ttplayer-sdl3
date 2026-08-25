#include "ui/DockManager.h"
#include "ui/SkinSurface.h"
#include "core/Log.h"
#include <SDL3/SDL_video.h>
#include <algorithm>
#include <climits>

namespace tts {

void DockManager::setMainWindow(SkinSurface* main) {
    main_ = main;
    rebuildGraph();
}

void DockManager::addSubWindow(SkinSurface* sub) {
    if (!sub) return;
    subs_.push_back({sub, kNoAnchor, {}, {}});
}

int DockManager::findSubIndex(SkinSurface* s) const {
    for (int i = 0; i < (int)subs_.size(); ++i) if (subs_[i].surface == s) return i;
    return kNoAnchor;
}

SkinSurface* DockManager::anchorSurface(int idx) const {
    if (idx < 0 || idx >= (int)subs_.size()) return nullptr;
    int a = subs_[idx].anchor;
    if (a == kMainAnchor) return main_;
    if (a >= 0 && a < (int)subs_.size()) return subs_[a].surface;
    return nullptr;
}

bool DockManager::isSnapped(int idx) const {
    return idx >= 0 && idx < (int)subs_.size() && subs_[idx].anchor != kNoAnchor;
}

bool DockManager::isConnectedToMain(int idx) const {
    if (!main_ || !isSnapped(idx)) return false;
    std::vector<bool> visited(subs_.size(), false);
    int cur = idx;
    for (int guard = 0; guard < (int)subs_.size() + 2; ++guard) {
        if (cur < 0 || cur >= (int)subs_.size()) return false;
        if (visited[cur]) return false;
        visited[cur] = true;
        int a = subs_[cur].anchor;
        if (a == kMainAnchor) return true;
        if (a == kNoAnchor || a < 0 || a >= (int)subs_.size()) return false;
        cur = a;
    }
    return false;
}

bool DockManager::wouldCreateCycle(int moving, int anchor) const {
    if (anchor == kMainAnchor) return false;
    if (anchor < 0 || anchor >= (int)subs_.size()) return true;
    std::vector<bool> visited(subs_.size(), false);
    int cur = anchor;
    for (int guard = 0; guard < (int)subs_.size() + 2; ++guard) {
        if (cur == moving || cur < 0 || cur >= (int)subs_.size()) return cur == moving;
        if (visited[cur]) return true;
        visited[cur] = true;
        int next = subs_[cur].anchor;
        if (next == kMainAnchor || next == kNoAnchor) return false;
        cur = next;
    }
    return false;
}

Rect DockManager::screenRectFor(const Rect& r) const {
    const SDL_Rect movingRect{r.x, r.y, r.w, r.h};
    SDL_DisplayID display = r.valid() ? SDL_GetDisplayForRect(&movingRect) : 0;
    if (!display && main_ && main_->window()) display = SDL_GetDisplayForWindow(main_->window());
    if (!display) display = SDL_GetPrimaryDisplay();
    for (const auto& entry : usableCache_) {
        if (entry.first == (uint32_t)display) return entry.second;
    }
    SDL_Rect usable{};
    const Rect bounds = SDL_GetDisplayUsableBounds(display, &usable)
        ? Rect(usable.x, usable.y, usable.w, usable.h)
        : Rect(0, 0, 1280, 720);
    usableCache_.emplace_back((uint32_t)display, bounds);
    return bounds;
}


bool DockManager::trySnapXAxis(const Rect& moving, const Rect& anchor, int& newX, int& dist) const {
    const int th = snapThreshold_;
    bool found = false;
    // An edge is a finite segment. Its infinite extension is never eligible.
    const bool overlapsVertically = moving.bottom() + 1 >= anchor.top() &&
                                    moving.top() <= anchor.bottom() + 1;
    if (!overlapsVertically) return false;
    auto consider = [&](int x, int d) {
        if (!found || d < dist) {
            dist = d;
            newX = x;
            found = true;
        }
    };

    int d = std::abs(moving.left() - (anchor.right() + 1));
    if (d <= th) consider(anchor.right() + 1, d);
    d = std::abs(moving.right() + 1 - anchor.left());
    if (d <= th) consider(anchor.left() - moving.w, d);
    d = std::abs(moving.left() - anchor.left());
    if (d <= th) consider(anchor.left(), d);
    d = std::abs(moving.right() - anchor.right());
    if (d <= th) consider(anchor.right() - moving.w + 1, d);
    return found;
}

bool DockManager::trySnapYAxis(const Rect& moving, const Rect& anchor, int& newY, int& dist) const {
    const int th = snapThreshold_;
    bool found = false;
    const bool overlapsHorizontally = moving.right() + 1 >= anchor.left() &&
                                      moving.left() <= anchor.right() + 1;
    if (!overlapsHorizontally) return false;
    auto consider = [&](int y, int d) {
        if (!found || d < dist) {
            dist = d;
            newY = y;
            found = true;
        }
    };

    int d = std::abs(moving.top() - (anchor.bottom() + 1));
    if (d <= th) consider(anchor.bottom() + 1, d);
    d = std::abs(moving.bottom() + 1 - anchor.top());
    if (d <= th) consider(anchor.top() - moving.h, d);
    d = std::abs(moving.top() - anchor.top());
    if (d <= th) consider(anchor.top(), d);
    d = std::abs(moving.bottom() - anchor.bottom());
    if (d <= th) consider(anchor.bottom() - moving.h + 1, d);
    return found;
}

bool DockManager::trySnapXAxisToScreen(const Rect& moving, int& newX, int& dist) const {
    const Rect screen = screenRectFor(moving);
    if (!screen.valid()) return false;
    if (moving.bottom() + 1 < screen.top() || moving.top() > screen.bottom() + 1) return false;
    const int th = snapThreshold_;
    bool found = false;
    auto consider = [&](int x, int d) {
        if (!found || d < dist) {
            dist = d;
            newX = x;
            found = true;
        }
    };
    int d = std::abs(moving.left() - screen.left());
    if (d <= th) consider(screen.left(), d);
    d = std::abs(moving.right() - screen.right());
    if (d <= th) consider(screen.right() - moving.w + 1, d);
    return found;
}

bool DockManager::trySnapYAxisToScreen(const Rect& moving, int& newY, int& dist) const {
    const Rect screen = screenRectFor(moving);
    if (!screen.valid()) return false;
    if (moving.right() + 1 < screen.left() || moving.left() > screen.right() + 1) return false;
    const int th = snapThreshold_;
    bool found = false;
    auto consider = [&](int y, int d) {
        if (!found || d < dist) {
            dist = d;
            newY = y;
            found = true;
        }
    };
    int d = std::abs(moving.top() - screen.top());
    if (d <= th) consider(screen.top(), d);
    d = std::abs(moving.bottom() - screen.bottom());
    if (d <= th) consider(screen.bottom() - moving.h + 1, d);
    return found;
}

bool DockManager::trySnapSub(int movingIndex, bool moveToSnap) {
    if (!main_ || movingIndex < 0 || movingIndex >= (int)subs_.size()) return false;
    auto& entry = subs_[movingIndex];
    if (!entry.surface) return false;

    const Rect moving = entry.surface->geometry();
    int bestX = moving.x, bestY = moving.y;
    int bestXDist = INT_MAX, bestYDist = INT_MAX;
    int xAnchor = kNoAnchor, yAnchor = kNoAnchor;
    bool hasX = false, hasY = false;

    auto consider = [&](int anchorIndex, const Rect& anchor) {
        int newX = moving.x, xDist = INT_MAX;
        if (trySnapXAxis(moving, anchor, newX, xDist) && xDist < bestXDist) {
            bestXDist = xDist;
            bestX = newX;
            xAnchor = anchorIndex;
            hasX = true;
        }

        int newY = moving.y, yDist = INT_MAX;
        if (trySnapYAxis(moving, anchor, newY, yDist) && yDist < bestYDist) {
            bestYDist = yDist;
            bestY = newY;
            yAnchor = anchorIndex;
            hasY = true;
        }
    };

    if (main_->visible()) consider(kMainAnchor, main_->geometry());

    for (int i = 0; i < (int)subs_.size(); ++i) {
        if (i == movingIndex || !isConnectedToMain(i) || wouldCreateCycle(movingIndex, i)) continue;
        if (!subs_[i].surface || !subs_[i].surface->visible()) continue;
        consider(i, subs_[i].surface->geometry());
    }

    if (!hasX && !hasY) return false;

    const int snappedX = hasX ? bestX : moving.x;
    const int snappedY = hasY ? bestY : moving.y;
    int bestAnchor = kNoAnchor;
    if (hasX && hasY) bestAnchor = bestXDist <= bestYDist ? xAnchor : yAnchor;
    else bestAnchor = hasX ? xAnchor : yAnchor;

    if (moveToSnap) {
        if (snappedX != moving.x || snappedY != moving.y) {
            entry.surface->setPosition(snappedX, snappedY);
        }
    } else if (std::abs(snappedX - moving.x) + std::abs(snappedY - moving.y) > 2) {
        // A relationship rebuild must never pull a merely nearby window into
        // place; only actually-attached windows (released on a snapped edge)
        // may be docked.
        return false;
    }

    entry.anchor = bestAnchor;
    const Rect snapped = entry.surface->geometry();
    if (bestAnchor == kMainAnchor) {
        const Rect anchor = main_->geometry();
        entry.offset = {snapped.x - anchor.x, snapped.y - anchor.y};
    } else if (bestAnchor >= 0 && bestAnchor < (int)subs_.size() && subs_[bestAnchor].surface) {
        const Rect anchor = subs_[bestAnchor].surface->geometry();
        entry.offset = {snapped.x - anchor.x, snapped.y - anchor.y};
    } else {
        entry.anchor = kNoAnchor;
        return false;
    }
    return true;
}

void DockManager::rebuildChildren() {
    for (auto& e : subs_) e.children.clear();
    for (int i = 0; i < (int)subs_.size(); ++i) {
        int a = subs_[i].anchor;
        if (a >= 0 && a < (int)subs_.size()) subs_[a].children.push_back(i);
    }
}

void DockManager::refreshOffsets() {
    for (int i = 0; i < (int)subs_.size(); ++i) {
        if (!isSnapped(i) || !subs_[i].surface) { subs_[i].anchor = kNoAnchor; continue; }
        SkinSurface* a = anchorSurface(i);
        if (!a) { subs_[i].anchor = kNoAnchor; continue; }
        Rect ar = a->geometry(), mr = subs_[i].surface->geometry();
        subs_[i].offset = {mr.x - ar.x, mr.y - ar.y};
    }
}

void DockManager::rebuildGraph() {
    if (!main_) return;
    for (auto& e : subs_) { e.anchor = kNoAnchor; e.offset = {}; }
    bool changed = true;
    while (changed) {
        changed = false;
        for (int i = 0; i < (int)subs_.size(); ++i) {
            if (!subs_[i].surface || !subs_[i].surface->visible() || isSnapped(i)) continue;
            if (trySnapSub(i, true)) changed = true;
        }
    }
    rebuildChildren();
    refreshOffsets();
}

void DockManager::rebuildGraphInPlace() {
    if (!main_) return;
    for (auto& e : subs_) { e.anchor = kNoAnchor; e.offset = {}; }
    bool changed = true;
    while (changed) {
        changed = false;
        for (int i = 0; i < (int)subs_.size(); ++i) {
            if (!subs_[i].surface || !subs_[i].surface->visible() || isSnapped(i)) continue;
            if (trySnapSub(i, false)) changed = true;
        }
    }
    rebuildChildren();
    refreshOffsets();
}

void DockManager::clearAll() {
    session_ = {};
    resizeSession_ = {};
    for (auto& e : subs_) { e.anchor = kNoAnchor; e.offset = {}; e.children.clear(); }
}

void DockManager::startDrag(SkinSurface* leader) {
    if (!main_ || !leader) return;
    rebuildChildren();
    session_ = {};
    session_.leader = leader;
    session_.leaderStart = leader->geometry();
    session_.committedLeader = session_.leaderStart;
    if (leader == main_) {
        session_.leaderIndex = kMainAnchor;
        for (int i = 0; i < (int)subs_.size(); ++i) {
            if (!subs_[i].surface || !subs_[i].surface->visible() || !isConnectedToMain(i)) continue;
            session_.moveGroup.push_back(i);
            session_.moveGroupStart.push_back(subs_[i].surface->geometry());
        }
        session_.committedGroup = session_.moveGroupStart;
    } else {
        session_.leaderIndex = findSubIndex(leader);
        if (session_.leaderIndex == kNoAnchor) { session_ = {}; return; }
    }
    session_.active = true;
}

// The window-bound dead zone: while the window currently touches an anchor
// edge and the desired position stays within the threshold of that snapped
// edge, it holds. Otherwise the desired position is snapped to the nearest
// anchor edge within the threshold (entry or edge switch). Holding is based
// on the window's current geometry, so corner touches survive diagonal mouse
// travel inside the dead zone; the finite-segment checks inside the search
// keep edge extensions from ever attracting.
Point DockManager::snapDragPosition(const Rect& rawMoving) {
    auto search = [&](const Rect& moving, SnapCandidate& bx, SnapCandidate& by) {
        bx = {};
        by = {};
        auto consider = [&](const Rect& anchor) {
            int newX = moving.x, xDist = INT_MAX;
            if (trySnapXAxis(moving, anchor, newX, xDist) && (!bx.found || xDist < bx.dist)) {
                bx = {newX, xDist, true};
            }
            int newY = moving.y, yDist = INT_MAX;
            if (trySnapYAxis(moving, anchor, newY, yDist) && (!by.found || yDist < by.dist)) {
                by = {newY, yDist, true};
            }
        };
        if (main_->visible()) consider(main_->geometry());
        for (int i = 0; i < (int)subs_.size(); ++i) {
            if (i == session_.leaderIndex || !subs_[i].surface || !subs_[i].surface->visible()) continue;
            consider(subs_[i].surface->geometry());
        }
        int newX = moving.x, xDist = INT_MAX;
        if (trySnapXAxisToScreen(moving, newX, xDist) && (!bx.found || xDist < bx.dist)) {
            bx = {newX, xDist, true};
        }
        int newY = moving.y, yDist = INT_MAX;
        if (trySnapYAxisToScreen(moving, newY, yDist) && (!by.found || yDist < by.dist)) {
            by = {newY, yDist, true};
        }
    };

    // Window-bound dead zone: while the window currently touches an anchor
    // edge and the desired position stays within the threshold of that
    // snapped edge, it holds. Otherwise the desired position is snapped to
    // the nearest anchor edge within the threshold (entry or edge switch).
    // Holding is based on the window's current geometry, so corner touches
    // survive diagonal mouse travel inside the dead zone; the finite-segment
    // checks inside the search keep edge extensions from ever attracting.
    const int th = snapThreshold_;
    const Rect current = session_.committedLeader.valid() ? session_.committedLeader
                                                          : session_.leader->geometry();
    SnapCandidate keepX, keepY, snapX, snapY;
    search(current, keepX, keepY);
    search(rawMoving, snapX, snapY);

    Rect r = rawMoving;
    const bool xLocked = keepX.found && std::abs(rawMoving.x - keepX.pos) <= th;
    const bool yLocked = keepY.found && std::abs(rawMoving.y - keepY.pos) <= th;
    if (xLocked) r.x = keepX.pos;
    else if (snapX.found) r.x = snapX.pos;
    if (yLocked) r.y = keepY.pos;
    else if (snapY.found) r.y = snapY.pos;

    // Snapping one axis moves the perpendicular extent the other axis's
    // finite-segment check runs against (e.g. a corner touch): give the
    // still-free axes one more candidate pass at the final geometry.
    SnapCandidate rx, ry;
    if (!xLocked || !yLocked) {
        search(r, rx, ry);
        if (!xLocked && rx.found) r.x = rx.pos;
        if (!yLocked && ry.found) r.y = ry.pos;
    }
    return {r.x, r.y};
}

Point DockManager::snapGroupPosition(const Rect& rawMain) {
    const int th = snapThreshold_;
    auto search = [&](const Rect& mainRect, const std::vector<Rect>& movers,
                      SnapCandidate& bx, SnapCandidate& by) {
        bx = {};
        by = {};
        auto consider = [&](const Rect& moving, const Rect& anchor) {
            int newX = moving.x, xDist = INT_MAX;
            if (trySnapXAxis(moving, anchor, newX, xDist)) {
                const int mainX = mainRect.x + newX - moving.x;
                if (!bx.found || xDist < bx.dist) bx = {mainX, xDist, true};
            }
            int newY = moving.y, yDist = INT_MAX;
            if (trySnapYAxis(moving, anchor, newY, yDist)) {
                const int mainY = mainRect.y + newY - moving.y;
                if (!by.found || yDist < by.dist) by = {mainY, yDist, true};
            }
        };
        auto considerScreen = [&](const Rect& moving) {
            int newX = moving.x, xDist = INT_MAX;
            if (trySnapXAxisToScreen(moving, newX, xDist)) {
                const int mainX = mainRect.x + newX - moving.x;
                if (!bx.found || xDist < bx.dist) bx = {mainX, xDist, true};
            }
            int newY = moving.y, yDist = INT_MAX;
            if (trySnapYAxisToScreen(moving, newY, yDist)) {
                const int mainY = mainRect.y + newY - moving.y;
                if (!by.found || yDist < by.dist) by = {mainY, yDist, true};
            }
        };
        for (int i = 0; i < (int)subs_.size(); ++i) {
            // Members captured in the drag session move with the main window;
            // only detached windows can act as static anchors.
            if (isSnapped(i) || !subs_[i].surface || !subs_[i].surface->visible()) continue;
            const Rect staticRect = subs_[i].surface->geometry();
            for (const Rect& m : movers) consider(m, staticRect);
        }
        for (const Rect& m : movers) considerScreen(m);
    };

    const int dx = rawMain.x - session_.leaderStart.x;
    const int dy = rawMain.y - session_.leaderStart.y;
    const Rect currentMain = session_.committedLeader.valid() ? session_.committedLeader
                                                              : session_.leader->geometry();
    std::vector<Rect> desiredRects;
    desiredRects.push_back(rawMain);
    std::vector<Rect> currentRects;
    currentRects.push_back(currentMain);
    for (int g = 0; g < (int)session_.moveGroup.size(); ++g) {
        const int idx = session_.moveGroup[g];
        if (idx < 0 || idx >= (int)subs_.size() || !subs_[idx].surface ||
            !subs_[idx].surface->visible()) continue;
        Rect m = session_.moveGroupStart[g];
        m.translate(dx, dy);
        desiredRects.push_back(m);
        currentRects.push_back(g < (int)session_.committedGroup.size()
                                   ? session_.committedGroup[g]
                                   : subs_[idx].surface->geometry());
    }

    // Window-bound dead zone: hold while the group currently touches an
    // anchor edge and the desired group position stays within the threshold.
    SnapCandidate keepX, keepY, snapX, snapY;
    search(currentMain, currentRects, keepX, keepY);
    search(rawMain, desiredRects, snapX, snapY);

    Rect r = rawMain;
    const bool xLocked = keepX.found && std::abs(rawMain.x - keepX.pos) <= th;
    const bool yLocked = keepY.found && std::abs(rawMain.y - keepY.pos) <= th;
    if (xLocked) r.x = keepX.pos;
    else if (snapX.found) r.x = snapX.pos;
    if (yLocked) r.y = keepY.pos;
    else if (snapY.found) r.y = snapY.pos;

    if (!xLocked || !yLocked) {
        const int dx2 = r.x - session_.leaderStart.x;
        const int dy2 = r.y - session_.leaderStart.y;
        std::vector<Rect> refined;
        refined.push_back(r);
        for (int g = 0; g < (int)session_.moveGroup.size(); ++g) {
            const int idx = session_.moveGroup[g];
            if (idx < 0 || idx >= (int)subs_.size() || !subs_[idx].surface ||
                !subs_[idx].surface->visible()) continue;
            Rect m = session_.moveGroupStart[g];
            m.translate(dx2, dy2);
            refined.push_back(m);
        }
        SnapCandidate rx, ry;
        search(r, refined, rx, ry);
        if (!xLocked && rx.found) r.x = rx.pos;
        if (!yLocked && ry.found) r.y = ry.pos;
    }
    return {r.x, r.y};
}

void DockManager::dragLeaderTo(const Rect& target) {
    if (!session_.active || !session_.leader) return;

    const Point finalPos = session_.leader == main_
        ? snapGroupPosition(target)
        : snapDragPosition(target);
    const int dx = finalPos.x - session_.leaderStart.x;
    const int dy = finalPos.y - session_.leaderStart.y;

    // Compute the magnetic mapping first and submit each final position once.
    // This avoids exposing an intermediate raw position to the window system.
    // Comparisons use the session's committed geometry, not the live window
    // geometry: a move the window system has not confirmed yet must not cause
    // a second submission of the same position.
    //
    // Every window in the group is queued and flushed together at the end, so
    // the whole group lands in one compositor frame instead of drifting apart.
    if (session_.committedLeader.x != finalPos.x || session_.committedLeader.y != finalPos.y) {
        session_.leader->setPositionBatched(finalPos.x, finalPos.y);
    }
    session_.committedLeader.x = finalPos.x;
    session_.committedLeader.y = finalPos.y;
    if (session_.leader == main_) {
        for (int i = 0; i < (int)session_.moveGroup.size(); ++i) {
            const int idx = session_.moveGroup[i];
            if (idx < 0 || idx >= (int)subs_.size() || !subs_[idx].surface ||
                !subs_[idx].surface->visible()) continue;
            const Rect start = session_.moveGroupStart[i];
            const int x = start.x + dx;
            const int y = start.y + dy;
            if (i < (int)session_.committedGroup.size()) {
                Rect& committed = session_.committedGroup[i];
                if (committed.x != x || committed.y != y) {
                    subs_[idx].surface->setPositionBatched(x, y);
                    committed.x = x;
                    committed.y = y;
                }
            } else {
                const Rect current = subs_[idx].surface->geometry();
                if (current.x != x || current.y != y) {
                    subs_[idx].surface->setPositionBatched(x, y);
                }
            }
        }
    }
    flushWindowGeometryRequests();
}

void DockManager::endDrag(SkinSurface* leader) {
    if (!session_.active || session_.leader != leader) return;
    session_ = {};
    // Releasing the mouse may establish relationships, but must not move a
    // second window or cause a second visible jump.
    rebuildGraphInPlace();
}

void DockManager::startResize(SkinSurface* leader, int edges) {
    resizeSession_ = {};
    if (!main_ || !leader || edges == 0) return;
    resizeSession_.leader = leader;
    resizeSession_.leaderIndex = leader == main_ ? kMainAnchor : findSubIndex(leader);
    if (resizeSession_.leaderIndex == kNoAnchor) {
        resizeSession_ = {};
        return;
    }
    resizeSession_.edges = edges;
    resizeSession_.committed = leader->geometry();
    resizeSession_.active = true;
}

int DockManager::resizeEdgeX(const Rect& geometry) const {
    if (resizeSession_.edges & ResizeEdges::Left) return geometry.left();
    if (resizeSession_.edges & ResizeEdges::Right) return geometry.right() + 1;
    return geometry.left();
}

int DockManager::resizeEdgeY(const Rect& geometry) const {
    if (resizeSession_.edges & ResizeEdges::Top) return geometry.top();
    if (resizeSession_.edges & ResizeEdges::Bottom) return geometry.bottom() + 1;
    return geometry.top();
}

Rect DockManager::geometryFromResizeEdges(const Rect& raw, int mappedX, int mappedY,
                                          int minWidth, int minHeight) const {
    Rect result = raw;
    minWidth = std::max(1, minWidth);
    minHeight = std::max(1, minHeight);
    if (resizeSession_.edges & ResizeEdges::Left) {
        const int fixedRight = raw.right() + 1;
        result.x = std::min(mappedX, fixedRight - minWidth);
        result.w = fixedRight - result.x;
    } else if (resizeSession_.edges & ResizeEdges::Right) {
        result.w = std::max(minWidth, mappedX - raw.left());
    }
    if (resizeSession_.edges & ResizeEdges::Top) {
        const int fixedBottom = raw.bottom() + 1;
        result.y = std::min(mappedY, fixedBottom - minHeight);
        result.h = fixedBottom - result.y;
    } else if (resizeSession_.edges & ResizeEdges::Bottom) {
        result.h = std::max(minHeight, mappedY - raw.top());
    }
    return result;
}

// Same window-bound dead zone as window movement, applied to the dragged
// resize edge: while the edge currently touches an anchor edge and the
// desired edge stays within the threshold, hold; otherwise snap to the
// nearest anchor edge (windows + screen) within the threshold, never
// violating the minimum size or the fixed opposite edge.
int DockManager::snapResizeEdge(const Rect& geometry, int edge, bool xAxis,
                                int minWidth, int minHeight) const {
    const int th = snapThreshold_;
    auto canUse = [&](const Rect& g, int target) {
        if (xAxis) {
            if (resizeSession_.edges & ResizeEdges::Left)
                return g.right() + 1 - target >= std::max(1, minWidth);
            return target - g.left() >= std::max(1, minWidth);
        }
        if (resizeSession_.edges & ResizeEdges::Top)
            return g.bottom() + 1 - target >= std::max(1, minHeight);
        return target - g.top() >= std::max(1, minHeight);
    };
    auto searchAnchors = [&](const Rect& g, int gEdge, int& outBest, int& outBestDist,
                             bool& outFound, bool checkMin) {
        auto consider = [&](const Rect& anchor) {
            if (!anchor.valid()) return;
            if (xAxis) {
                if (g.top() > anchor.bottom() + 1 ||
                    g.bottom() + 1 < anchor.top()) return;
                for (int target : {anchor.left(), anchor.right() + 1}) {
                    const int distance = std::abs(gEdge - target);
                    if (distance <= th && (!checkMin || canUse(g, target)) &&
                        (!outFound || distance < outBestDist)) {
                        outBest = target;
                        outBestDist = distance;
                        outFound = true;
                    }
                }
            } else {
                if (g.left() > anchor.right() + 1 ||
                    g.right() + 1 < anchor.left()) return;
                for (int target : {anchor.top(), anchor.bottom() + 1}) {
                    const int distance = std::abs(gEdge - target);
                    if (distance <= th && (!checkMin || canUse(g, target)) &&
                        (!outFound || distance < outBestDist)) {
                        outBest = target;
                        outBestDist = distance;
                        outFound = true;
                    }
                }
            }
        };
        if (main_ && main_ != resizeSession_.leader && main_->visible()) consider(main_->geometry());
        for (int i = 0; i < (int)subs_.size(); ++i) {
            if (i == resizeSession_.leaderIndex || !subs_[i].surface ||
                !subs_[i].surface->visible()) continue;
            consider(subs_[i].surface->geometry());
        }
        consider(screenRectFor(g));
    };

    // Hold: the edge currently touches an anchor edge and the desired edge
    // stays within the threshold of the touched position.  "Currently" is the
    // session's committed geometry: the live geometry can still be one frame
    // behind, which used to flip this test on and off on alternate frames.
    int keepBest = edge, keepDist = INT_MAX;
    bool keepFound = false;
    if (resizeSession_.leader) {
        const Rect cur = resizeSession_.committed.valid() ? resizeSession_.committed
                                                         : resizeSession_.leader->geometry();
        searchAnchors(cur, xAxis ? resizeEdgeX(cur) : resizeEdgeY(cur),
                      keepBest, keepDist, keepFound, false);
    }
    if (keepFound && std::abs(edge - keepBest) <= th) return keepBest;

    // Entry / edge switch: snap the desired edge to the nearest anchor edge.
    int best = edge;
    int bestDist = INT_MAX;
    bool found = false;
    searchAnchors(geometry, edge, best, bestDist, found, true);
    return found ? best : edge;
}

Rect DockManager::resizeLeaderTo(const Rect& rawGeometry, int minWidth, int minHeight) {
    if (!resizeSession_.active || !resizeSession_.leader || !rawGeometry.valid()) {
        return rawGeometry;
    }
    const bool resizeX = resizeSession_.edges & (ResizeEdges::Left | ResizeEdges::Right);
    const bool resizeY = resizeSession_.edges & (ResizeEdges::Top | ResizeEdges::Bottom);
    const int rawX = resizeEdgeX(rawGeometry);
    const int rawY = resizeEdgeY(rawGeometry);
    int mappedX = resizeX ? snapResizeEdge(rawGeometry, rawX, true, minWidth, minHeight) : rawX;
    int mappedY = resizeY ? snapResizeEdge(rawGeometry, rawY, false, minWidth, minHeight) : rawY;
    Rect result = geometryFromResizeEdges(rawGeometry, mappedX, mappedY, minWidth, minHeight);
    // Snapping one edge changes the perpendicular extent the still-free edge
    // is checked against: refine it once at the final geometry.
    if (resizeX && mappedX != rawX && !(resizeY && mappedY != rawY)) {
        const int ry = resizeEdgeY(result);
        const int sy = snapResizeEdge(result, ry, false, minWidth, minHeight);
        if (sy != ry) result = geometryFromResizeEdges(rawGeometry, mappedX, sy, minWidth, minHeight);
    } else if (resizeY && mappedY != rawY && !(resizeX && mappedX != rawX)) {
        const int rx = resizeEdgeX(result);
        const int sx = snapResizeEdge(result, rx, true, minWidth, minHeight);
        if (sx != rx) result = geometryFromResizeEdges(rawGeometry, sx, mappedY, minWidth, minHeight);
    }
    resizeSession_.committed = result;
    return result;
}

void DockManager::endResize(SkinSurface* leader) {
    if (!resizeSession_.active || resizeSession_.leader != leader) return;
    resizeSession_ = {};
}

}  // namespace tts
