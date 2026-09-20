#pragma once
#include "skin/SkinTypes.h"
#include <SDL3/SDL_render.h>
#include <SDL3_ttf/SDL_ttf.h>
#include <string>
#include <unordered_map>
#include <vector>

namespace tts {

// Cross-platform TTF font locator + SDL3_ttf cache with CJK fallback.
class FontManager {
public:
    FontManager();
    ~FontManager();
    FontManager(const FontManager&) = delete;
    FontManager& operator=(const FontManager&) = delete;

    bool init();

    // Opens a font family at pixel size; fallback fonts are attached
    // automatically for CJK/Latin coverage.
    TTF_Font* font(const std::string& family, int pixelSize);

    // Renders UTF-8 text to a surface (caller converts/caches).
    SDL_Surface* renderUtf8(TTF_Font* font, const std::string& text, Color fg);
    bool measureUtf8(TTF_Font* font, const std::string& text, int& w, int& h);
    int lineHeight(TTF_Font* font);

private:
    struct Key { std::string family; int px; bool operator==(const Key& o) const { return px == o.px && family == o.family; } };
    struct KeyHash { size_t operator()(const Key& k) const noexcept; };
    struct Entry { TTF_Font* font = nullptr; std::vector<TTF_Font*> owned; };

    std::string locateFontFile(const std::string& family) const;
#ifdef _WIN32
    std::string locateFontFileUncached(const std::string& family) const;
    mutable std::unordered_map<std::string, std::string> fontPaths_;
#endif
    std::string locateFallbackCjk() const;
    TTF_Font* openFontFile(const std::string& path, int px);

    bool initialized_ = false;
    std::unordered_map<Key, Entry, KeyHash> cache_;
    std::vector<std::string> fontDirs_;
};

}  // namespace tts
