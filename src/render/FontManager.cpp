#include "render/FontManager.h"
#include "core/Log.h"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>

namespace tts {

namespace fs = std::filesystem;

namespace {
std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    return s;
}
std::string trim(std::string s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return {};
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}
}  // namespace

size_t FontManager::KeyHash::operator()(const Key& k) const noexcept {
    size_t h = std::hash<std::string>()(lower(k.family));
    return h ^ (std::hash<int>()(k.px) << 1);
}

FontManager::FontManager() {
    // Ordered candidate roots, searched recursively with a depth cap.
#ifdef _WIN32
    fontDirs_ = {"C:\\Windows\\Fonts"};
#elif defined(__APPLE__)
    fontDirs_ = {"/System/Library/Fonts", "/Library/Fonts", "~/Library/Fonts"};
#else
    fontDirs_ = {"/usr/share/fonts", "/usr/local/share/fonts", "~/.fonts", "~/.local/share/fonts"};
#endif
}

FontManager::~FontManager() {
    for (auto& [k, e] : cache_) {
        for (TTF_Font* f : e.owned) TTF_CloseFont(f);
    }
    cache_.clear();
}

bool FontManager::init() {
    if (initialized_) return true;
    if (!TTF_Init()) {
        TTS_WARN("TTF_Init failed: %s", SDL_GetError());
        return false;
    }
    initialized_ = true;
    return true;
}

#ifdef _WIN32
std::string FontManager::locateFontFile(const std::string& family) const {
    const std::string key = lower(trim(family));
    if (auto it = fontPaths_.find(key); it != fontPaths_.end()) return it->second;
    std::string path = locateFontFileUncached(family);
    // Cache misses too: an absent Noto font must not rescan Windows/Fonts for
    // every new point size when attaching the same Chinese fallback.
    fontPaths_.emplace(key, path);
    return path;
}

std::string FontManager::locateFontFileUncached(const std::string& family) const {
#else
std::string FontManager::locateFontFile(const std::string& family) const {
#endif
    std::string fam = trim(family);
    if (fam.empty()) fam = "SimSun";

#ifndef _WIN32
#ifndef __APPLE__
    {
        std::string cmd = "fc-match --format=%{file} -- \"" + fam + "\"";
        FILE* p = popen(cmd.c_str(), "r");
        if (p) {
            char buf[1024] = {};
            size_t n = fread(buf, 1, sizeof(buf) - 1, p);
            pclose(p);
            if (n > 0) {
                std::string path = trim(std::string(buf, n));
                if (!path.empty() && fs::exists(path)) return path;
            }
        }
    }
#endif
#endif

    std::string lf = lower(fam);
    std::vector<std::string> baseNames;
    if (lf.find("simsun") != std::string::npos || lf.find("宋体") != std::string::npos) {
        baseNames = {"simsun.ttc", "simsun.ttf", "NotoSansCJK-Regular.ttc", "DroidSansFallbackFull.ttf"};
    } else if (lf.find("microsoft yahei") != std::string::npos || lf.find("微软雅黑") != std::string::npos) {
        baseNames = {"msyh.ttc", "msyh.ttf", "NotoSansCJK-Regular.ttc"};
    } else if (lf.find("tahoma") != std::string::npos) {
        baseNames = {"tahoma.ttf", "DejaVuSans.ttf"};
    } else if (lf.find("noto") != std::string::npos) {
        baseNames = {"NotoSansCJK-Regular.ttc", "NotoSansSC-VF.ttf", "NotoSans-Regular.ttf"};
    } else if (lf.find("segoe") != std::string::npos) {
        baseNames = {"segoeui.ttf", "DejaVuSans.ttf"};
    } else if (lf.find("pingfang") != std::string::npos || lf.find("苹方") != std::string::npos) {
        baseNames = {"PingFang.ttc", "NotoSansCJK-Regular.ttc"};
    } else {
        baseNames = {"DejaVuSans.ttf", "NotoSansCJK-Regular.ttc"};
    }

    std::vector<std::string> dirs = fontDirs_;
    for (const std::string& dir : dirs) {
        std::string expanded = dir;
        if (!expanded.empty() && expanded[0] == '~') {
            const char* home = getenv("HOME");
            if (home) expanded = std::string(home) + expanded.substr(1);
        }
        std::error_code ec;
        if (!fs::exists(expanded, ec)) continue;
        for (const std::string& base : baseNames) {
            fs::path p = fs::path(expanded) / base;
            if (fs::exists(p, ec)) return p.string();
        }
        // Shallow recursive search for the first matching filename.
        fs::recursive_directory_iterator it(expanded, fs::directory_options::skip_permission_denied, ec);
        fs::recursive_directory_iterator end;
        for (; !ec && it != end; it.increment(ec)) {
            if (it.depth() > 3) { it.disable_recursion_pending(); continue; }
            if (!it->is_regular_file()) continue;
            std::string name = lower(it->path().filename().string());
            for (const std::string& base : baseNames) {
                if (name == lower(base)) return it->path().string();
            }
        }
    }
    return {};
}

std::string FontManager::locateFallbackCjk() const {
    return locateFontFile("Noto Sans CJK SC").empty()
        ? locateFontFile("SimSun")
        : locateFontFile("Noto Sans CJK SC");
}

TTF_Font* FontManager::openFontFile(const std::string& path, int px) {
    if (path.empty()) return nullptr;
    TTF_Font* f = TTF_OpenFont(path.c_str(), (float)px);
    if (!f) return nullptr;
    TTF_SetFontSizeDPI(f, (float)px, 72, 72);
    TTF_SetFontHinting(f, TTF_HINTING_NORMAL);
    return f;
}

TTF_Font* FontManager::font(const std::string& family, int pixelSize) {
    if (!initialized_ && !init()) return nullptr;
    int px = std::max(1, pixelSize);
    Key key{lower(family), px};
    auto it = cache_.find(key);
    if (it != cache_.end()) return it->second.font;

    Entry entry;
    std::string path = locateFontFile(family);
    if (path.empty()) path = locateFontFile("DejaVu Sans");
    entry.font = openFontFile(path, px);
    if (!entry.font) {
        entry.font = openFontFile(locateFontFile("SimSun"), px);
    }
    if (!entry.font) {
        TTS_WARN("FontManager: cannot open font family '%s'", family.c_str());
        return nullptr;
    }
    entry.owned.push_back(entry.font);

    // Attach a CJK fallback when the primary face is unlikely to cover CJK.
    // Note: only fonts that are genuinely CJK-capable skip the fallback.  The
    // family may be "Noto Sans" (a Latin face on many systems — it is NOT
    // "Noto Sans CJK"), so we must not exclude every "noto" family here, or
    // Chinese text turns into tofu boxes.  CJK markers: cjk / sc (Noto Sans SC,
    // Source Han Sans SC), simsun, msyh, pingfang, droid, 宋体.
    std::string lf = lower(family);
    bool needsCjkFallback =
        lf.find("cjk") == std::string::npos &&
        lf.find(" sc") == std::string::npos &&          // "Sans SC"
        lf.find("simsun") == std::string::npos &&
        lf.find("msyh") == std::string::npos &&
        lf.find("yahei") == std::string::npos &&
        lf.find("pingfang") == std::string::npos &&
        lf.find("droid") == std::string::npos &&
        lf.find("宋体") == std::string::npos;
    if (needsCjkFallback) {
        std::string cjk = locateFallbackCjk();
        if (!cjk.empty() && lower(cjk) != lower(path)) {
            if (TTF_Font* fb = openFontFile(cjk, px)) {
                TTF_AddFallbackFont(entry.font, fb);
                entry.owned.push_back(fb);
            }
        }
    }

    auto [ins, ok] = cache_.emplace(key, std::move(entry));
    return ins->second.font;
}

SDL_Surface* FontManager::renderUtf8(TTF_Font* font, const std::string& text, Color fg) {
    if (!font || text.empty()) return nullptr;
    SDL_Color c{fg.r, fg.g, fg.b, fg.a};
    return TTF_RenderText_Blended(font, text.c_str(), text.size(), c);
}

bool FontManager::measureUtf8(TTF_Font* font, const std::string& text, int& w, int& h) {
    if (!font) return false;
    int tw = 0, th = 0;
    if (!TTF_GetStringSize(font, text.c_str(), text.size(), &tw, &th)) return false;
    w = tw; h = th;
    return true;
}

int FontManager::lineHeight(TTF_Font* font) {
    return font ? TTF_GetFontLineSkip(font) : 0;
}

}  // namespace tts
