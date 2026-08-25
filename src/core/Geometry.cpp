#include "core/Geometry.h"
#include <cstdlib>

namespace tts {

std::vector<std::string> splitCsv(const std::string& text) {
    std::vector<std::string> out;
    std::string cur;
    for (char c : text) {
        if (c == ',') {
            out.push_back(cur);
            cur.clear();
        } else {
            cur.push_back(c);
        }
    }
    out.push_back(cur);
    return out;
}

static std::string trim(std::string s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return {};
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

bool parsePosition(const std::string& text, Rect& out) {
    auto parts = splitCsv(text);
    if (parts.size() < 4) return false;
    int v[4] = {};
    for (int i = 0; i < 4; ++i) v[i] = std::atoi(trim(parts[i]).c_str());
    out = Rect::fromLTRB(v[0], v[1], v[2], v[3]);
    return out.valid();
}

bool parseColor(const std::string& text, Color& out) {
    std::string s = trim(text);
    if (s.empty()) return false;
    if (s[0] == '#') s.erase(s.begin());
    auto hex = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };

    // TTPlayer skins use either "#RGB" or the much more common "#RRGGBB".
    // A few skins append extra digits (e.g. "#0493df1"); parse the leading
    // 6 hex digits as RRGGBB and ignore the remainder.
    if (s.size() >= 6) {
        int r = hex(s[0]) * 16 + hex(s[1]);
        int g = hex(s[2]) * 16 + hex(s[3]);
        int b = hex(s[4]) * 16 + hex(s[5]);
        if (r < 0 || g < 0 || b < 0) return false;
        out = Color((uint8_t)r, (uint8_t)g, (uint8_t)b, 255);
        return true;
    }
    if (s.size() >= 3) {
        int r = hex(s[0]), g = hex(s[1]), b = hex(s[2]);
        if (r < 0 || g < 0 || b < 0) return false;
        out = Color((uint8_t)(r * 17), (uint8_t)(g * 17), (uint8_t)(b * 17), 255);
        return true;
    }
    return false;
}

}  // namespace tts
