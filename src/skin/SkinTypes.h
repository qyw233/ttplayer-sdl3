#pragma once
#include "core/Geometry.h"
#include <array>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace tts {

// Decoded 32-bit RGBA image, independent of any SDL renderer.
struct RgbaImage {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> pixels;  // size == width*height*4, RGBA byte order

    bool valid() const { return width > 0 && height > 0 && !pixels.empty(); }
};
using ImagePtr = std::shared_ptr<RgbaImage>;

struct FontDesc {
    std::string family = "SimSun";
    int pixelSize = 12;
    int weight = 400;
    bool hasValue = false;
};

struct SkinElement {
    std::string type;
    Rect position;
    std::string imageName;
    std::string hotImageName;
    std::string selectedImageName;
    std::string buttonsImageName;
    std::string iconName;

    std::array<ImagePtr, 4> states{};  // normal/hover/pressed/disabled
    int stateCount = 1;
    bool useFrameSizeForBounds = false;

    ImagePtr hotImage;
    ImagePtr selectedImage;
    ImagePtr buttonsImage;

    std::string splitterBarImageName;
    std::string splitterArrowImageName;
    ImagePtr splitterBarImage;
    ImagePtr splitterArrowImage;

    std::string barImageName;
    std::string thumbImageName;
    std::string fillImageName;
    ImagePtr barImage;
    std::array<ImagePtr, 4> thumbStates{};
    ImagePtr fillImage;
    bool vertical = false;
    int thumbResizeCenter = 0;
    bool thumbResizeTile = false;

    Color color{0, 0, 0, 0};
    Color bkgndColor{0, 0, 0, 0};
    std::string fontFamily;
    int fontSize = 12;
    std::string align;

    Color leftTopColor{0, 0, 0, 0};
    Color rightBottomColor{0, 0, 0, 0};
};

struct SkinWindow {
    std::string type;
    ImagePtr background;
    std::string backgroundImageName;
    Rect defaultPosition;  // relative to main window
    Rect resizeRect;
    bool resizeTile = false;
    int eqInterval = 2;
    Color hilightColor{0, 0, 0, 0};
    std::vector<SkinElement> elements;

    const SkinElement* find(const std::string& t) const {
        for (const auto& e : elements) if (e.type == t) return &e;
        return nullptr;
    }
    SkinElement* find(const std::string& t) {
        for (auto& e : elements) if (e.type == t) return &e;
        return nullptr;
    }
};

struct LyricConfig {
    FontDesc font;
    Color textColor{0x00, 0x80, 0xC0, 0xFF};
    Color hilightColor{0x00, 0xFF, 0x00, 0xFF};
    Color bkgndColor{0x00, 0x00, 0x00, 0xFF};
};

struct PlaylistConfig {
    FontDesc font;
    Color colorText{0x00, 0x80, 0xFF, 0xFF};
    Color colorHilight{0x00, 0xFF, 0x00, 0xFF};
    Color colorBkgnd{0x00, 0x00, 0x00, 0xFF};
    Color colorNumber{0x00, 0x80, 0x00, 0xFF};
    Color colorDuration{0xC0, 0x80, 0x20, 0xFF};
    Color colorSelect{0x32, 0x69, 0xC8, 0xFF};
    Color colorBkgnd2{0x20, 0x20, 0x20, 0xFF};
    bool hasFont = false;
    bool hasColorText = false;
    bool hasColorHilight = false;
    bool hasColorBkgnd = false;
    bool hasColorNumber = false;
    bool hasColorDuration = false;
    bool hasColorSelect = false;
    bool hasColorBkgnd2 = false;
};

struct VisualConfig {
    // Original TTPlayer defaults (Classic skin).
    Color spectrumTopColor{0xFF, 0x00, 0x80, 0xFF};
    Color spectrumBtmColor{0x00, 0x80, 0xFF, 0xFF};
    Color spectrumMidColor{0xFF, 0xFF, 0x00, 0xFF};
    Color spectrumPeakColor{0xFF, 0xFF, 0xFF, 0xFF};
    Color blurScopeColor{0x00, 0xFF, 0xFF, 0xFF};
    Color textColor{0xFF, 0xFF, 0xFF, 0xFF};
    FontDesc font{"Tahoma", 11, 400, true};
    int spectrumWide = 0;
    int blurSpeed = 3;
    bool blur = true;
    int type = 0;
    int framesPerSec = 30;
};

struct WindowLayout {
    Rect geometry;
    bool hasGeometry = false;
    bool visible = true;
    bool hasVisible = false;
};

struct SkinLayoutConfig {
    WindowLayout playerWindow;
    WindowLayout miniWindow;
    WindowLayout lyricWindow;
    WindowLayout equalizerWindow;
    WindowLayout playlistWindow;
};

struct SkinData {
    std::string name;
    std::string author;
    std::string url;
    std::string email;
    Color transparentColor{0xFF, 0x00, 0xFF, 0xFF};
    int version = 2;

    SkinWindow playerWindow;
    SkinWindow miniWindow;
    SkinWindow lyricWindow;
    SkinWindow equalizerWindow;
    SkinWindow playlistWindow;

    SkinLayoutConfig layoutConfig;
    LyricConfig lyricConfig;
    PlaylistConfig playlistConfig;
    VisualConfig visualConfig;

    SkinWindow* windowByType(const std::string& type) {
        if (type == "player_window") return &playerWindow;
        if (type == "mini_window") return &miniWindow;
        if (type == "lyric_window") return &lyricWindow;
        if (type == "equalizer_window") return &equalizerWindow;
        if (type == "playlist_window") return &playlistWindow;
        return nullptr;
    }
};

struct SkinMeta {
    std::string path;
    SkinData data;
};

}  // namespace tts
