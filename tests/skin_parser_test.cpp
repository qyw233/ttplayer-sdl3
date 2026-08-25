#include "skin/SkinLoader.h"
#include "skin/SkinParser.h"
#include "xml/XmlSanitizer.h"
#include "core/Geometry.h"
#include <cassert>
#include <cstdio>
#include <string>

int main() {
    using namespace tts;
    // Verify the legacy XML sanitizer handles the common TTPlayer breakages.
    std::string dirty =
        "<skin version=\"2\" name=\"A&B\" author=\"x\"url=\"http://t\" transparent_color=\"#ff00ff\">\n"
        "<player_window image=\"player_skin.bmp\">\n"
        "<play position=\"1,2,3,4\" image=\"play.bmp\" />\n"
        "<volume position=\"5,6,7,8\" vertical=\"false\" fill_image=\"fill.bmp\" />\n"
        "</player_window>\n"
        "</skin>\n"
        "trailing garbage";
    std::string clean = sanitizeLegacyXml(dirty);
    assert(clean.find("&amp;") != std::string::npos);
    assert(clean.find("author=\"x\" url=") != std::string::npos);

    Rect r;
    assert(parsePosition("10,20,30,40", r));
    assert(r.x == 10 && r.y == 20 && r.w == 20 && r.h == 20);

    Color c;
    assert(parseColor("#ff0080", c));
    assert(c.r == 255 && c.g == 0 && c.b == 128 && c.a == 255);
    // Some real skins have a trailing digit: "#0493df1".
    assert(parseColor("#0493df1", c));
    assert(c.r == 4 && c.g == 147 && c.b == 223);
    assert(parseColor("#abc", c));
    assert(c.r == 0xaa && c.g == 0xbb && c.b == 0xcc);

    SkinParser parser;
    SkinData data;
    std::string xml =
        "<skin version=\"2\" name=\"test\" transparent_color=\"#ff00ff\">"
        "<player_window image=\"p.bmp\">"
        "<play position=\"1,2,11,12\" image=\"play.bmp\"/>"
        "</player_window></skin>";
    bool ok = parser.parseSkinXml(sanitizeLegacyXml(xml), [](const std::string&) { return nullptr; },
                                  Color(255,0,255,255), data);
    assert(ok);
    assert(data.name == "test");
    assert(data.playerWindow.elements.size() == 1);
    assert(data.playerWindow.elements[0].type == "play");

    std::printf("skin_parser_test OK\n");
    return 0;
}
