#include "xml/XmlSanitizer.h"
#include <cctype>
#include <map>
#include <cstring>
#include <vector>

namespace tts {

namespace {

bool isNameStart(char c) {
    return c == '_' || c == ':' || std::isalpha((unsigned char)c);
}
bool isNameChar(char c) {
    return isNameStart(c) || std::isdigit((unsigned char)c) || c == '-' || c == '.' || c == '_';
}

bool validXml10Byte(unsigned char c) {
    return c == 0x09 || c == 0x0A || c == 0x0D || c >= 0x20;
}

std::string stripInvalidXml10(const std::string& in) {
    std::string out;
    out.reserve(in.size());
    for (unsigned char c : in) {
        if (validXml10Byte(c)) out.push_back((char)c);
    }
    return out;
}

struct TagInfo {
    bool parsed = false;
    bool isStart = false;
    bool isEnd = false;
    bool selfClosing = false;
    std::string name;
};

TagInfo parseTagInfo(const std::string& rawTag) {
    TagInfo info;
    if (rawTag.size() < 3 || rawTag.front() != '<' || rawTag.back() != '>') return info;
    std::string inner = rawTag.substr(1, rawTag.size() - 2);
    size_t a = inner.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return info;
    size_t b = inner.find_last_not_of(" \t\r\n");
    inner = inner.substr(a, b - a + 1);
    if (inner.empty() || inner[0] == '?' || inner[0] == '!') return info;

    if (inner[0] == '/') {
        info.isEnd = true;
        inner.erase(inner.begin());
        a = inner.find_first_not_of(" \t\r\n");
        if (a != std::string::npos) inner.erase(0, a);
    } else {
        info.isStart = true;
        if (!inner.empty() && inner.back() == '/') {
            info.selfClosing = true;
            inner.pop_back();
            while (!inner.empty() && (inner.back() == ' ' || inner.back() == '\t')) inner.pop_back();
        }
    }

    size_t cursor = 0;
    if (cursor >= inner.size() || !isNameStart(inner[cursor])) return info;
    ++cursor;
    while (cursor < inner.size() && isNameChar(inner[cursor])) ++cursor;
    info.name = inner.substr(0, cursor);
    info.parsed = !info.name.empty();
    return info;
}

std::string trimQuotes(std::string v) {
    size_t a = v.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return {};
    size_t b = v.find_last_not_of(" \t\r\n");
    v = v.substr(a, b - a + 1);
    while (!v.empty() && (v.front() == '"' || v.front() == '\'')) v.erase(v.begin());
    while (!v.empty() && (v.back() == '"' || v.back() == '\'')) v.pop_back();
    return v;
}

std::string escapeXmlAttr(const std::string& v) {
    std::string o;
    o.reserve(v.size() + 8);
    for (char c : v) {
        switch (c) {
            case '&': o += "&amp;"; break;
            case '"': o += "&quot;"; break;
            case '\'': o += "&apos;"; break;
            case '<': o += "&lt;"; break;
            case '>': o += "&gt;"; break;
            default: o.push_back(c);
        }
    }
    return o;
}

struct ParsedAttr { std::string name; std::string value; };

std::string normalizeLegacyStartTag(const std::string& rawTag) {
    TagInfo raw = parseTagInfo(rawTag);
    if (!raw.parsed || !raw.isStart) return rawTag;

    std::string inner = rawTag.substr(1, rawTag.size() - 2);
    size_t a = inner.find_first_not_of(" \t\r\n");
    inner = (a == std::string::npos) ? std::string() : inner.substr(a);
    if (!inner.empty() && inner.back() == '/') {
        inner.pop_back();
        while (!inner.empty() && (inner.back() == ' ' || inner.back() == '\t')) inner.pop_back();
    }

    size_t cursor = 0;
    while (cursor < inner.size() && std::isspace((unsigned char)inner[cursor])) ++cursor;
    while (cursor < inner.size() && isNameChar(inner[cursor])) ++cursor;  // tag name

    std::vector<ParsedAttr> attrs;
    std::map<std::string, size_t> index;
    while (cursor < inner.size()) {
        while (cursor < inner.size() && std::isspace((unsigned char)inner[cursor])) ++cursor;
        if (cursor >= inner.size()) break;
        if (!isNameStart(inner[cursor])) { ++cursor; continue; }

        size_t start = cursor++;
        while (cursor < inner.size() && isNameChar(inner[cursor])) ++cursor;
        std::string attrName = inner.substr(start, cursor - start);
        while (cursor < inner.size() && std::isspace((unsigned char)inner[cursor])) ++cursor;

        std::string value;
        if (cursor < inner.size() && inner[cursor] == '=') {
            ++cursor;
            while (cursor < inner.size() && std::isspace((unsigned char)inner[cursor])) ++cursor;
            if (cursor < inner.size() && (inner[cursor] == '"' || inner[cursor] == '\'')) {
                char q = inner[cursor++];
                size_t valueStart = cursor;
                while (cursor < inner.size() && inner[cursor] != q) ++cursor;
                value = inner.substr(valueStart, cursor - valueStart);
                if (cursor < inner.size()) ++cursor;
            } else {
                size_t valueStart = cursor;
                while (cursor < inner.size() && !std::isspace((unsigned char)inner[cursor]) &&
                       inner[cursor] != '>' && inner[cursor] != '/') {
                    ++cursor;
                }
                value = inner.substr(valueStart, cursor - valueStart);
            }
        }
        value = trimQuotes(value);

        std::string key;
        for (char c : attrName) key.push_back((char)std::tolower((unsigned char)c));
        auto it = index.find(key);
        if (it == index.end()) {
            index[key] = attrs.size();
            attrs.push_back({attrName, value});
        } else if (attrs[it->second].value.empty() && !value.empty()) {
            attrs[it->second].value = value;
        }
    }

    std::string out = "<" + raw.name;
    for (const auto& at : attrs) {
        out += " " + at.name + "=\"" + escapeXmlAttr(at.value) + "\"";
    }
    if (raw.selfClosing) out += " /";
    out += ">";
    return out;
}

std::string lowerAscii(std::string s) {
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

std::string normalizeLegacyXmlTags(const std::string& xml) {
    std::string out;
    out.reserve(xml.size() + 64);
    std::vector<std::string> stack;

    size_t cursor = 0;
    while (cursor < xml.size()) {
        size_t tagStart = xml.find('<', cursor);
        if (tagStart == std::string::npos) {
            out.append(xml, cursor, std::string::npos);
            break;
        }
        out.append(xml, cursor, tagStart - cursor);

        if (xml.compare(tagStart, 4, "<!--") == 0) {
            size_t end = xml.find("-->", tagStart + 4);
            if (end == std::string::npos) { out.append(xml, tagStart, std::string::npos); break; }
            out.append(xml, tagStart, end - tagStart + 3);
            cursor = end + 3;
            continue;
        }
        if (xml.compare(tagStart, 9, "<![CDATA[") == 0) {
            size_t end = xml.find("]]>", tagStart + 9);
            if (end == std::string::npos) { out.append(xml, tagStart, std::string::npos); break; }
            out.append(xml, tagStart, end - tagStart + 3);
            cursor = end + 3;
            continue;
        }
        if (xml.compare(tagStart, 2, "<?") == 0) {
            size_t end = xml.find("?>", tagStart + 2);
            if (end == std::string::npos) { out.append(xml, tagStart, std::string::npos); break; }
            out.append(xml, tagStart, end - tagStart + 2);
            cursor = end + 2;
            continue;
        }

        size_t tagEnd = xml.find('>', tagStart + 1);
        if (tagEnd == std::string::npos) { out.append(xml, tagStart, std::string::npos); break; }
        std::string rawTag = xml.substr(tagStart, tagEnd - tagStart + 1);
        TagInfo raw = parseTagInfo(rawTag);

        if (raw.parsed && raw.isEnd) {
            if (!stack.empty() && lowerAscii(stack.back()) == lowerAscii(raw.name)) {
                std::string expected = stack.back();
                stack.pop_back();
                out += "</" + expected + ">";
            } else {
                out += rawTag;
            }
            cursor = tagEnd + 1;
            continue;
        }

        std::string normalized = normalizeLegacyStartTag(rawTag);
        out += normalized;
        TagInfo ni = parseTagInfo(normalized);
        if (ni.parsed && ni.isStart && !ni.selfClosing) stack.push_back(ni.name);
        cursor = tagEnd + 1;
    }
    return out;
}

std::string escapeBareAmpersandsOutsideTags(const std::string& xml) {
    std::string out;
    out.reserve(xml.size());
    size_t cursor = 0;
    while (cursor < xml.size()) {
        size_t lt = xml.find('<', cursor);
        if (lt == std::string::npos) {
            for (size_t i = cursor; i < xml.size(); ++i) {
                char c = xml[i];
                if (c == '&') {
                    // Preserve valid entity/char refs.
                    static const char* ents[] = {"amp;", "lt;", "gt;", "quot;", "apos;"};
                    bool ok = false;
                    for (const char* e : ents) {
                        if (xml.compare(i + 1, strlen(e), e) == 0) { ok = true; break; }
                    }
                    if (!ok && xml[i + 1] == '#') ok = true;  // numeric refs preserved blindly
                    if (!ok) out += "&amp;";
                    else out.push_back(c);
                } else {
                    out.push_back(c);
                }
            }
            break;
        }
        for (size_t i = cursor; i < lt; ++i) {
            char c = xml[i];
            if (c == '&') out += "&amp;";
            else out.push_back(c);
        }
        size_t gt = xml.find('>', lt + 1);
        if (gt == std::string::npos) { out.append(xml, lt, std::string::npos); break; }
        out.append(xml, lt, gt - lt + 1);
        cursor = gt + 1;
    }
    return out;
}

}  // namespace

std::string sanitizeLegacyXml(const std::string& utf8) {
    std::string s = stripInvalidXml10(utf8);
    s = normalizeLegacyXmlTags(s);
    s = escapeBareAmpersandsOutsideTags(s);
    return s;
}

}  // namespace tts
