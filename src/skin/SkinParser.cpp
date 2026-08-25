#include "skin/SkinParser.h"
#include "skin/SkinLoader.h"
#include "skin/SpriteSheet.h"
#include "core/Log.h"

#include <pugixml.hpp>
#include <algorithm>
#include <cctype>
#include <cmath>

namespace tts {

namespace {

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    return s;
}
bool ieq(const std::string& a, const std::string& b) { return lower(a) == lower(b); }

std::string attr(const pugi::xml_node& n, const char* name) {
    for (pugi::xml_attribute a : n.attributes()) {
        if (ieq(a.name(), name)) return a.value();
    }
    return {};
}

bool hasAttr(const pugi::xml_node& n, const char* name) {
    for (pugi::xml_attribute a : n.attributes()) if (ieq(a.name(), name)) return true;
    return false;
}

bool parseBool(const std::string& v) {
    std::string s = lower(v);
    return s == "1" || s == "true" || s == "yes";
}

ImagePtr processed(const ImagePtr& raw, Color key) {
    if (!raw) return nullptr;
    applyTransparentColor(*raw, key);
    return raw;
}

Rect loadPosition(const pugi::xml_node& n, const char* name = "position") {
    Rect r;
    parsePosition(attr(n, name), r);
    return r;
}

bool rectLooksLikeSheetBounds(const Rect& r, int w, int h) {
    return r.valid() && w > 0 && h > 0 && std::abs(r.w - w) <= 2 && std::abs(r.h - h) <= 2;
}

std::string attrAny(const pugi::xml_node& n, std::initializer_list<const char*> names) {
    for (const char* name : names) if (hasAttr(n, name)) return attr(n, name);
    return {};
}
void parseTextAttrs(SkinElement& e, const pugi::xml_node& n) {
    if (hasAttr(n, "color") || hasAttr(n, "clolor")) parseColor(attrAny(n, {"color", "clolor"}), e.color);
    if (hasAttr(n, "bkgnd")) parseColor(attr(n, "bkgnd"), e.bkgndColor);
    if (hasAttr(n, "font")) e.fontFamily = attr(n, "font");
    if (hasAttr(n, "font_size")) e.fontSize = std::atoi(attr(n, "font_size").c_str());
    if (hasAttr(n, "align") || hasAttr(n, "algin")) e.align = attrAny(n, {"align", "algin"});
    if (hasAttr(n, "left_top_color")) parseColor(attr(n, "left_top_color"), e.leftTopColor);
    if (hasAttr(n, "right_bottom_color")) parseColor(attr(n, "right_bottom_color"), e.rightBottomColor);
}

Color blend(const Color& a, const Color& b, double ratioToB) {
    ratioToB = clampd(ratioToB, 0.0, 1.0);
    double inv = 1.0 - ratioToB;
    return Color((uint8_t)std::lround(a.r * inv + b.r * ratioToB),
                 (uint8_t)std::lround(a.g * inv + b.g * ratioToB),
                 (uint8_t)std::lround(a.b * inv + b.b * ratioToB), 255);
}
Color adjustBrightness(const Color& c, double f) {
    auto scale = [f](uint8_t v) { return (uint8_t)clamp((int)std::lround(v * f), 0, 255); };
    return Color(scale(c.r), scale(c.g), scale(c.b), c.a);
}
int luma(const Color& c) { return (int)std::lround(c.r * 0.299 + c.g * 0.587 + c.b * 0.114); }
Color contrastText(const Color& bg) {
    return luma(bg) >= 140 ? Color(0x20, 0x20, 0x20, 255) : Color(0xF2, 0xF2, 0xF2, 255);
}
Color averageOpaque(const RgbaImage& img, Rect sample = {}) {
    if (!img.valid()) return {};
    Rect r = sample.valid() ? sample.intersected(Rect(0, 0, img.width, img.height))
                            : Rect(0, 0, img.width, img.height);
    if (r.w > 4 && r.h > 4) { r.x += 2; r.y += 2; r.w -= 4; r.h -= 4; }
    if (!r.valid()) r = Rect(0, 0, img.width, img.height);
    long long sr = 0, sg = 0, sb = 0, n = 0;
    for (int y = r.y; y < r.y + r.h; ++y) {
        for (int x = r.x; x < r.x + r.w; ++x) {
            const uint8_t* p = &img.pixels[((size_t)y * img.width + x) * 4];
            if (p[3] == 0) continue;
            sr += p[0]; sg += p[1]; sb += p[2]; ++n;
        }
    }
    if (n == 0) return {};
    return Color((uint8_t)(sr / n), (uint8_t)(sg / n), (uint8_t)(sb / n), 255);
}

}  // namespace


template <typename F>
void walkNodes(pugi::xml_node node, F&& fn) {
    for (pugi::xml_node n : node.children()) {
        if (n.type() != pugi::node_element) continue;
        fn(n);
        walkNodes(n, fn);
    }
}

FontDesc SkinParser::parseLogFont(const std::string& text) {
    FontDesc f;
    auto parts = splitCsv(text);
    if (parts.size() >= 14) {
        int lfHeight = std::atoi(parts[0].c_str());
        int px = std::abs(lfHeight);
        if (px > 0) f.pixelSize = px;
        if (parts.size() > 4) f.weight = std::atoi(parts[4].c_str());
        std::string face = parts[13];
        size_t a = face.find_first_not_of(" \t\r\n");
        if (a != std::string::npos) face.erase(0, a);
        while (!face.empty() && (face.back() == ' ' || face.back() == '\t')) face.pop_back();
        if (!face.empty()) f.family = face;
        f.hasValue = true;
    }
    return f;
}

void SkinParser::parseLyricXml(const std::string& xml, SkinData& out) {
    pugi::xml_document doc;
    if (!doc.load_string(xml.c_str())) return;
    walkNodes(doc, [&](pugi::xml_node n) {
        if (!ieq(n.name(), "Lyric")) return;
        if (hasAttr(n, "Font")) out.lyricConfig.font = parseLogFont(attr(n, "Font"));
        if (hasAttr(n, "TextColor")) parseColor(attr(n, "TextColor"), out.lyricConfig.textColor);
        if (hasAttr(n, "HilightColor")) parseColor(attr(n, "HilightColor"), out.lyricConfig.hilightColor);
        if (hasAttr(n, "BkgndColor")) parseColor(attr(n, "BkgndColor"), out.lyricConfig.bkgndColor);
    });
}

void SkinParser::parsePlaylistXml(const std::string& xml, SkinData& out) {
    pugi::xml_document doc;
    if (!doc.load_string(xml.c_str())) return;
    walkNodes(doc, [&](pugi::xml_node n) {
        if (!ieq(n.name(), "PlayList")) return;
        auto& c = out.playlistConfig;
        if (hasAttr(n, "Font")) { c.font = parseLogFont(attr(n, "Font")); c.hasFont = true; }
        auto setColor = [&](const char* key, Color& dst, bool& has) {
            if (hasAttr(n, key)) { parseColor(attr(n, key), dst); has = true; }
        };
        setColor("Color_Text", c.colorText, c.hasColorText);
        setColor("Color_Hilight", c.colorHilight, c.hasColorHilight);
        setColor("Color_Bkgnd", c.colorBkgnd, c.hasColorBkgnd);
        setColor("Color_Number", c.colorNumber, c.hasColorNumber);
        setColor("Color_Duration", c.colorDuration, c.hasColorDuration);
        setColor("Color_Select", c.colorSelect, c.hasColorSelect);
        setColor("Color_Bkgnd2", c.colorBkgnd2, c.hasColorBkgnd2);
    });
}

void SkinParser::parseVisualXml(const std::string& xml, SkinData& out) {
    pugi::xml_document doc;
    if (!doc.load_string(xml.c_str())) return;
    walkNodes(doc, [&](pugi::xml_node n) {
        if (!ieq(n.name(), "Visual")) return;
        auto& c = out.visualConfig;
        if (hasAttr(n, "SpectrumTopColor")) parseColor(attr(n, "SpectrumTopColor"), c.spectrumTopColor);
        if (hasAttr(n, "SpectrumBtmColor")) parseColor(attr(n, "SpectrumBtmColor"), c.spectrumBtmColor);
        if (hasAttr(n, "SpectrumMidColor")) parseColor(attr(n, "SpectrumMidColor"), c.spectrumMidColor);
        if (hasAttr(n, "SpectrumPeakColor")) parseColor(attr(n, "SpectrumPeakColor"), c.spectrumPeakColor);
        if (hasAttr(n, "BlurScopeColor")) parseColor(attr(n, "BlurScopeColor"), c.blurScopeColor);
        if (hasAttr(n, "TextColor")) parseColor(attr(n, "TextColor"), c.textColor);
        if (hasAttr(n, "Font")) c.font = parseLogFont(attr(n, "Font"));
        if (hasAttr(n, "SpectrumWide")) c.spectrumWide = std::atoi(attr(n, "SpectrumWide").c_str());
        if (hasAttr(n, "BlurSpeed")) c.blurSpeed = std::atoi(attr(n, "BlurSpeed").c_str());
        if (hasAttr(n, "Blur")) c.blur = parseBool(attr(n, "Blur"));
        if (hasAttr(n, "Type")) c.type = std::atoi(attr(n, "Type").c_str());
        if (hasAttr(n, "FramesPerSec")) c.framesPerSec = std::atoi(attr(n, "FramesPerSec").c_str());
    });
}

void SkinParser::parseSidecarXml(const std::string& xml, SkinData& out) {
    pugi::xml_document doc;
    if (!doc.load_string(xml.c_str())) return;
    parseLyricXml(xml, out);
    parsePlaylistXml(xml, out);
    parseVisualXml(xml, out);

    walkNodes(doc, [&](pugi::xml_node n) {
        if (!ieq(n.name(), "Player")) return;
        auto parseLayout = [&](const char* key, WindowLayout& layout) {
            if (!hasAttr(n, key)) return;
            layout.geometry = {};
            layout.hasGeometry = parsePosition(attr(n, key), layout.geometry);
        };
        parseLayout("PlayerWnd", out.layoutConfig.playerWindow);
        parseLayout("PlayerWnd2", out.layoutConfig.miniWindow);
        parseLayout("LyricWnd", out.layoutConfig.lyricWindow);
        parseLayout("EqualizerWnd", out.layoutConfig.equalizerWindow);
        parseLayout("PlayListWnd", out.layoutConfig.playlistWindow);
        if (hasAttr(n, "LyricVisible")) { out.layoutConfig.lyricWindow.visible = parseBool(attr(n, "LyricVisible")); out.layoutConfig.lyricWindow.hasVisible = true; }
        if (hasAttr(n, "EqualizerVisible")) { out.layoutConfig.equalizerWindow.visible = parseBool(attr(n, "EqualizerVisible")); out.layoutConfig.equalizerWindow.hasVisible = true; }
        if (hasAttr(n, "PlayListVisible")) { out.layoutConfig.playlistWindow.visible = parseBool(attr(n, "PlayListVisible")); out.layoutConfig.playlistWindow.hasVisible = true; }
    });
}

bool SkinParser::parseSkinXml(const std::string& xml, const ImageLoader& loadImage,
                              const Color& fallbackTransparent, SkinData& out) {
    out = SkinData{};
    pugi::xml_document doc;
    pugi::xml_parse_result res = doc.load_string(xml.c_str());
    if (!res) {
        // Retry after dropping trailing content following </skin>.
        std::string lowered = lower(xml);
        size_t close = lowered.rfind("</skin>");
        if (close != std::string::npos) {
            std::string truncated = xml.substr(0, close + 7);
            res = doc.load_string(truncated.c_str());
            if (!res) return false;
        } else {
            return false;
        }
    }

    pugi::xml_node root = doc.document_element();
    Color trans = fallbackTransparent;
    for (pugi::xml_node n = doc.first_child(); n; n = n.next_sibling()) {
        if (n.type() == pugi::node_element && ieq(n.name(), "skin")) {
            root = n;
            out.version = std::atoi(attr(n, "version").c_str());
            out.name = attr(n, "name");
            out.author = attr(n, "author");
            out.url = attr(n, "url");
            out.email = attr(n, "email");
            if (hasAttr(n, "transparent_color")) parseColor(attr(n, "transparent_color"), trans);
            break;
        }
    }
    out.transparentColor = trans;

    auto parseWindow = [&](pugi::xml_node wnode, SkinWindow& window) {
        window.type = wnode.name();
        window.backgroundImageName = attr(wnode, "image");
        window.background = processed(loadImage(window.backgroundImageName), trans);
        if (hasAttr(wnode, "position")) window.defaultPosition = loadPosition(wnode, "position");
        if (hasAttr(wnode, "resize_rect")) window.resizeRect = loadPosition(wnode, "resize_rect");
        if (hasAttr(wnode, "resize_tile")) window.resizeTile = parseBool(attr(wnode, "resize_tile"));
        if (hasAttr(wnode, "eq_interval") || hasAttr(wnode, "eeq_interval"))
            window.eqInterval = std::atoi(attrAny(wnode, {"eq_interval", "eeq_interval"}).c_str());
        if (hasAttr(wnode, "hilight")) parseColor(attr(wnode, "hilight"), window.hilightColor);

        for (pugi::xml_node en : wnode.children()) {
            if (en.type() != pugi::node_element) continue;
            SkinElement e;
            e.type = en.name();
            e.position = loadPosition(en);

            if (hasAttr(en, "image")) {
                e.imageName = attr(en, "image");
                if (!e.imageName.empty()) {
                    ImagePtr full = processed(loadImage(e.imageName), trans);
                    if (full && isButtonType(e.type) && e.position.valid()) {
                        int count = 0;
                        auto result = splitHorizontal(*full, fixedButtonStateCount(e.type), e.states, count);
                        (void)result;
                        e.stateCount = count;
                        if (e.states[0] && rectLooksLikeSheetBounds(e.position, full->width, full->height)) {
                            e.useFrameSizeForBounds = true;
                        }
                    } else {
                        assignSingleState(full, e.states, e.stateCount);
                    }
                }
            }
            if (hasAttr(en, "hot_image")) {
                e.hotImageName = attr(en, "hot_image");
                e.hotImage = processed(loadImage(e.hotImageName), trans);
            }
            if (hasAttr(en, "selected_image")) {
                e.selectedImageName = attr(en, "selected_image");
                e.selectedImage = processed(loadImage(e.selectedImageName), trans);
            }
            if (hasAttr(en, "buttons_image")) {
                e.buttonsImageName = attr(en, "buttons_image");
                e.buttonsImage = processed(loadImage(e.buttonsImageName), trans);
            }
            if (hasAttr(en, "icon")) {
                e.iconName = attr(en, "icon");
                ImagePtr icon = processed(loadImage(e.iconName), trans);
                assignSingleState(icon, e.states, e.stateCount);
            }
            if (hasAttr(en, "splitter_bar_image")) {
                e.splitterBarImageName = attr(en, "splitter_bar_image");
                e.splitterBarImage = processed(loadImage(e.splitterBarImageName), trans);
            }
            if (hasAttr(en, "splitter_arrow_image")) {
                e.splitterArrowImageName = attr(en, "splitter_arrow_image");
                e.splitterArrowImage = processed(loadImage(e.splitterArrowImageName), trans);
            }

            if (hasAttr(en, "thumb_image")) {
                e.thumbImageName = attr(en, "thumb_image");
                ImagePtr full = processed(loadImage(e.thumbImageName), trans);
                if (full) {
                    int fixed = fixedThumbStateCount(e.type);
                    assignSingleState(full, e.thumbStates, e.stateCount);
                    if (fixed >= 2) {
                        int count = 0;
                        auto result = splitHorizontal(*full, fixed, e.thumbStates, count);
                        (void)result;
                    }
                }
            }
            if (hasAttr(en, "bar_image")) {
                e.barImageName = attr(en, "bar_image");
                e.barImage = processed(loadImage(e.barImageName), trans);
            }
            if (hasAttr(en, "fill_image") || hasAttr(en, "fil_image") || hasAttr(en, "fill_image2")) {
                e.fillImageName = attrAny(en, {"fill_image", "fil_image", "fill_image2"});
                e.fillImage = processed(loadImage(e.fillImageName), trans);
            }
            if (hasAttr(en, "vertical")) e.vertical = parseBool(attr(en, "vertical"));
            if (hasAttr(en, "thumb_resize_center")) e.thumbResizeCenter = std::atoi(attr(en, "thumb_resize_center").c_str());
            else if (hasAttr(en, "thumb_resize")) e.thumbResizeCenter = std::atoi(attr(en, "thumb_resize").c_str());
            if (hasAttr(en, "thumb_resize_tile")) e.thumbResizeTile = parseBool(attr(en, "thumb_resize_tile"));
            parseTextAttrs(e, en);
            window.elements.push_back(std::move(e));
        }
    };

    for (pugi::xml_node n = root.first_child(); n; n = n.next_sibling()) {
        if (n.type() != pugi::node_element) continue;
        if (ieq(n.name(), "player_window")) parseWindow(n, out.playerWindow);
        else if (ieq(n.name(), "mini_window")) parseWindow(n, out.miniWindow);
        else if (ieq(n.name(), "lyric_window")) parseWindow(n, out.lyricWindow);
        else if (ieq(n.name(), "equalizer_window")) parseWindow(n, out.equalizerWindow);
        else if (ieq(n.name(), "playlist_window")) parseWindow(n, out.playlistWindow);
    }
    resolvePlaylistTheme(out);
    return true;
}

void resolvePlaylistTheme(SkinData& skin) {
    PlaylistConfig& c = skin.playlistConfig;
    const SkinWindow& w = skin.playlistWindow;

    Rect sample;
    if (const SkinElement* pe = w.find("playlist")) sample = pe->position;
    Color inferredBg = w.background ? averageOpaque(*w.background, sample) : Color{};

    Color bg = c.hasColorBkgnd ? c.colorBkgnd : inferredBg;
    if (!bg.valid()) bg = c.colorBkgnd;
    if (!bg.valid()) bg = Color(0, 0, 0, 255);

    Color accent;
    if (c.hasColorHilight) accent = c.colorHilight;
    else {
        if (w.hilightColor.valid()) accent = w.hilightColor;
        else if (const SkinElement* t = w.find("title")) {
            if (t->color.valid()) accent = t->color;
            else if (t->states[0]) accent = averageOpaque(*t->states[0]);
        }
        if (!accent.valid()) accent = blend(contrastText(bg), bg, 0.2);
    }

    Color text = c.hasColorText ? c.colorText : contrastText(bg);
    Color bg2 = c.hasColorBkgnd2 ? c.colorBkgnd2 : adjustBrightness(bg, luma(bg) >= 128 ? 0.92 : 1.08);
    Color select = c.hasColorSelect ? c.colorSelect : blend(bg, accent, 0.42);
    Color number = c.hasColorNumber ? c.colorNumber : blend(text, accent, 0.30);
    Color duration = c.hasColorDuration ? c.colorDuration : blend(text, accent, 0.55);

    c.colorBkgnd = bg;
    c.colorBkgnd2 = bg2;
    c.colorHilight = accent;
    c.colorText = text;
    c.colorSelect = select;
    c.colorNumber = number;
    c.colorDuration = duration;
}

}  // namespace tts
