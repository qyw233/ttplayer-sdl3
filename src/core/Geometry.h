#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace tts {

struct Color {
    uint8_t r = 0, g = 0, b = 0, a = 255;
    constexpr Color() = default;
    constexpr Color(uint8_t r_, uint8_t g_, uint8_t b_, uint8_t a_ = 255)
        : r(r_), g(g_), b(b_), a(a_) {}
    bool valid() const { return a != 0; }
    bool operator==(const Color& o) const { return r == o.r && g == o.g && b == o.b && a == o.a; }
};

// QRect-like inclusive geometry. width()/height() are x2-x1 and y2-y1
// (coordinates are endpoints inclusive, matching TTPlayer XML semantics).
struct Rect {
    int x = 0, y = 0, w = 0, h = 0;

    constexpr Rect() = default;
    constexpr Rect(int x_, int y_, int w_, int h_) : x(x_), y(y_), w(w_), h(h_) {}

    static Rect fromLTRB(int l, int t, int r, int b) { return Rect(l, t, r - l, b - t); }

    int left() const { return x; }
    int top() const { return y; }
    int right() const { return x + w - 1; }
    int bottom() const { return y + h - 1; }
    int width() const { return w; }
    int height() const { return h; }
    bool empty() const { return w <= 0 || h <= 0; }
    bool valid() const { return w > 0 && h > 0; }

    void setLeft(int v) { w = right() - v; x = v; }
    void setTop(int v) { h = bottom() - v; y = v; }
    void setRight(int v) { w = v - x + 1; }
    void setBottom(int v) { h = v - y + 1; }
    void moveLeft(int v) { x = v; }
    void moveTop(int v) { y = v; }
    void moveTo(int nx, int ny) { x = nx; y = ny; }
    void translate(int dx, int dy) { x += dx; y += dy; }

    bool contains(int px, int py) const {
        return px >= x && px < x + w && py >= y && py < y + h;
    }
    bool contains(const Rect& o) const {
        return o.x >= x && o.y >= y && o.right() <= right() && o.bottom() <= bottom();
    }
    bool intersects(const Rect& o) const {
        return x < o.x + o.w && o.x < x + w && y < o.y + o.h && o.y < y + h;
    }
    Rect intersected(const Rect& o) const {
        int l = std::max(x, o.x);
        int t = std::max(y, o.y);
        int r = std::min(x + w, o.x + o.w);
        int b = std::min(y + h, o.y + o.h);
        if (r <= l || b <= t) return {};
        return Rect(l, t, r - l, b - t);
    }
    Rect united(const Rect& o) const {
        if (empty()) return o;
        if (o.empty()) return *this;
        int l = std::min(x, o.x);
        int t = std::min(y, o.y);
        int r = std::max(right(), o.right());
        int b = std::max(bottom(), o.bottom());
        return Rect(l, t, r - l + 1, b - t + 1);
    }
    Rect expandedTo(const Rect& o) const { return united(o); }
    bool operator==(const Rect& o) const { return x == o.x && y == o.y && w == o.w && h == o.h; }
    bool operator!=(const Rect& o) const { return !(*this == o); }
};

struct FPoint {
    float x = 0, y = 0;
};

struct Point {
    int x = 0, y = 0;
};

inline int clamp(int v, int lo, int hi) { return std::max(lo, std::min(v, hi)); }
inline double clampd(double v, double lo, double hi) { return std::max(lo, std::min(v, hi)); }

// Parse "x1, y1, x2, y2" (endpoint coordinates inclusive).
bool parsePosition(const std::string& text, Rect& out);
bool parseColor(const std::string& text, Color& out);
std::vector<std::string> splitCsv(const std::string& text);

}  // namespace tts
