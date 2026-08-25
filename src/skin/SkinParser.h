#pragma once
#include "skin/SkinTypes.h"
#include <functional>
#include <string>

namespace tts {

// Parses sanitized legacy skin XML. Image loading is injected so the parser
// remains testable without SDL image decoders.
class SkinParser {
public:
    using ImageLoader = std::function<ImagePtr(const std::string& name)>;

    bool parseSkinXml(const std::string& xml, const ImageLoader& loadImage,
                      const Color& fallbackTransparent, SkinData& out);
    void parseSidecarXml(const std::string& xml, SkinData& out);
    void parseLyricXml(const std::string& xml, SkinData& out);
    void parsePlaylistXml(const std::string& xml, SkinData& out);
    void parseVisualXml(const std::string& xml, SkinData& out);

    static FontDesc parseLogFont(const std::string& text);
};

// Applies playlist color inference, matching the Qt reference behavior.
void resolvePlaylistTheme(SkinData& skin);

}  // namespace tts
