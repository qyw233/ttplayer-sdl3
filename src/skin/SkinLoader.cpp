#include "skin/SkinLoader.h"
#include "skin/SkinParser.h"
#include "xml/XmlSanitizer.h"
#include "zip/ZipArchive.h"
#include "core/Log.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_iostream.h>
#include <SDL3/SDL_surface.h>
#include <SDL3/SDL_pixels.h>

#include <filesystem>
#include <array>
#include <cstdlib>
#include <fstream>
#include <cstring>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <iconv.h>
#endif

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_ONLY_GIF
#define STBI_NO_STDIO
#include <stb/stb_image.h>

namespace tts {

namespace {

bool looksLikeBmp(const uint8_t* d, size_t n) { return n >= 2 && d[0] == 'B' && d[1] == 'M'; }
bool looksLikePng(const uint8_t* d, size_t n) {
    return n >= 8 && d[0] == 0x89 && d[1] == 'P' && d[2] == 'N' && d[3] == 'G';
}
bool looksLikeIco(const uint8_t* d, size_t n) {
    return n >= 4 && d[0] == 0 && d[1] == 0 && d[2] == 1 && d[3] == 0;
}

bool isValidUtf8(const uint8_t* data, size_t size) {
    size_t i = 0;
    while (i < size) {
        uint8_t c = data[i];
        if (c < 0x80) { ++i; continue; }
        int extra = 0; uint32_t cp = 0;
        if ((c & 0xE0) == 0xC0) { extra = 1; cp = c & 0x1F; }
        else if ((c & 0xF0) == 0xE0) { extra = 2; cp = c & 0x0F; }
        else if ((c & 0xF8) == 0xF0) { extra = 3; cp = c & 0x07; }
        else return false;
        if (i + extra >= size) return false;
        for (int j = 1; j <= extra; ++j) {
            uint8_t x = data[i + j];
            if ((x & 0xC0) != 0x80) return false;
            cp = (cp << 6) | (x & 0x3F);
        }
        // Minimal UTF-8 sanity; overlong/range checks are intentionally simple.
        if ((extra == 1 && cp < 0x80) || (extra == 2 && cp < 0x800) ||
            (extra == 3 && cp < 0x10000)) return false;
        i += extra + 1;
    }
    return true;
}

#ifndef _WIN32
bool convertWithIconv(const char* from, const char* to,
                      const uint8_t* data, size_t size, std::string& out) {
    iconv_t cd = iconv_open(to, from);
    if (cd == (iconv_t)-1) return false;
    std::vector<char> buf(size * 2 + 16);
    char* in = (char*)data;
    size_t inLeft = size;
    char* outPtr = buf.data();
    size_t outLeft = buf.size();
    bool ok = true;
    while (inLeft > 0) {
        if (iconv(cd, &in, &inLeft, &outPtr, &outLeft) == (size_t)-1) {
            if (errno == E2BIG) {
                size_t used = outPtr - buf.data();
                buf.resize(buf.size() * 2);
                outPtr = buf.data() + used;
                outLeft = buf.size() - used;
                continue;
            }
            ok = false;
            break;
        }
    }
    iconv(cd, nullptr, nullptr, &outPtr, &outLeft);
    iconv_close(cd);
    if (ok) out.assign(buf.data(), outPtr - buf.data());
    return ok;
}
#endif

std::string extOf(const std::string& s) {
    auto pos = s.find_last_of('.');
    if (pos == std::string::npos) return {};
    std::string e = s.substr(pos + 1);
    for (char& c : e) c = (char)std::tolower((unsigned char)c);
    return e;
}

ImagePtr surfaceToImage(SDL_Surface* surf) {
    if (!surf) return nullptr;
    auto img = std::make_shared<RgbaImage>();
    img->width = surf->w;
    img->height = surf->h;
    img->pixels.resize((size_t)surf->w * surf->h * 4);
    // TTPlayer skin bitmaps are palette/RGB BMPs that carry no alpha channel;
    // transparency comes from the skin's transparent_color key, applied later.
    // SDL_LoadBMP returns an RGBA surface whose alpha channel is uninitialised
    // (mostly 0), which made a window's background fully transparent — the skin
    // body vanished, leaving only buttons/text (e.g. "宽屏之终结者").  Force
    // A=255 here; the transparent_color key is what removes the intended holes.
    SDL_LockSurface(surf);
    for (int y = 0; y < surf->h; ++y) {
        for (int x = 0; x < surf->w; ++x) {
            uint8_t* p = &img->pixels[((size_t)y * surf->w + x) * 4];
            SDL_ReadSurfacePixel(surf, x, y, &p[0], &p[1], &p[2], &p[3]);
            p[3] = 255;
        }
    }
    SDL_UnlockSurface(surf);
    SDL_DestroySurface(surf);
    return img;
}

ImagePtr loadBmp(const uint8_t* d, size_t n) {
    SDL_IOStream* io = SDL_IOFromConstMem(d, (size_t)n);
    if (!io) return nullptr;
    SDL_Surface* s = SDL_LoadBMP_IO(io, true);
    return surfaceToImage(s);
}

ImagePtr loadStb(const uint8_t* d, size_t n) {
    int w = 0, h = 0, comp = 0;
    stbi_uc* pixels = stbi_load_from_memory(d, (int)n, &w, &h, &comp, 4);
    if (!pixels) return nullptr;
    auto img = std::make_shared<RgbaImage>();
    img->width = w;
    img->height = h;
    img->pixels.assign(pixels, pixels + (size_t)w * h * 4);
    stbi_image_free(pixels);
    return img;
}

ImagePtr decodeIcoDIB(const uint8_t* p, size_t n);

ImagePtr loadIco(const uint8_t* d, size_t n) {
    if (n < 22) return nullptr;
    uint16_t count = (uint16_t)(d[4] | (d[5] << 8));
    if (count == 0) return nullptr;
    int bestIndex = -1, bestPixels = -1;
    for (int i = 0; i < (int)count; ++i) {
        size_t off = 6 + (size_t)i * 16;
        if (off + 16 > n) return nullptr;
        int w = d[off] == 0 ? 256 : d[off];
        int h = d[off + 1] == 0 ? 256 : d[off + 1];
        uint32_t bytes = (uint32_t)d[off + 8] | ((uint32_t)d[off + 9] << 8) |
                         ((uint32_t)d[off + 10] << 16) | ((uint32_t)d[off + 11] << 24);
        uint32_t imageOff = (uint32_t)d[off + 12] | ((uint32_t)d[off + 13] << 8) |
                            ((uint32_t)d[off + 14] << 16) | ((uint32_t)d[off + 15] << 24);
        if (imageOff + bytes > n) continue;
        int px = w * h;
        if (px > bestPixels) { bestPixels = px; bestIndex = i; }
    }
    if (bestIndex < 0) return nullptr;
    size_t off = 6 + (size_t)bestIndex * 16;
    uint32_t bytes = (uint32_t)d[off + 8] | ((uint32_t)d[off + 9] << 8) |
                     ((uint32_t)d[off + 10] << 16) | ((uint32_t)d[off + 11] << 24);
    uint32_t imageOff = (uint32_t)d[off + 12] | ((uint32_t)d[off + 13] << 8) |
                        ((uint32_t)d[off + 14] << 16) | ((uint32_t)d[off + 15] << 24);
    const uint8_t* p = d + imageOff;
    if (looksLikePng(p, bytes)) return loadStb(p, bytes);
    return decodeIcoDIB(p, bytes);
}

// Decodes the image DIB inside an ICO (a BITMAPINFOHEADER without the
// BITMAPFILEHEADER).  ICO DIBs store the height doubled (image + AND mask), so
// imgH = h/2.  We build an RGBA RgbaImage directly rather than synthesising a
// BMP for SDL_LoadBMP: that synthesis writes the doubled height into the BMP but
// only carries the image row bytes, so SDL_LoadBMP expects more pixel data than
// is present and fails.  That failure silently dropped every skin <icon> .ico
// (e.g. Milk2's icon.ico), which is why all icons fell back to the default logo.
ImagePtr decodeIcoDIB(const uint8_t* p, size_t n) {
    if (n < 40 || p[0] != 40) return nullptr;
    auto rd32 = [&](size_t o) -> uint32_t {
        return (uint32_t)p[o] | ((uint32_t)p[o + 1] << 8) |
               ((uint32_t)p[o + 2] << 16) | ((uint32_t)p[o + 3] << 24);
    };
    const int w = (int)rd32(4);
    const int hRaw = (int)rd32(8);
    const int bpp = (int)(p[14] | (p[15] << 8));
    if (w <= 0 || w > 4096) return nullptr;
    const int imgH = std::abs(hRaw) / 2;
    if (imgH <= 0 || imgH > 4096) return nullptr;

    size_t off = 40;
    uint32_t clrUsed = rd32(32);
    int ncol = (bpp == 8) ? (int)(clrUsed ? clrUsed : 256) : 0;
    if (ncol > 256) ncol = 256;
    std::array<uint8_t, 256> palR{}, palG{}, palB{};
    for (int i = 0; i < ncol; ++i) {
        if (off + 4 > n) return nullptr;
        palB[i] = p[off]; palG[i] = p[off + 1]; palR[i] = p[off + 2]; off += 4;
    }

    const int xorStride = ((w * bpp + 31) / 32) * 4;
    const int andStride = ((w + 31) / 32) * 4;
    const size_t xorOff = off;
    const size_t andOff = xorOff + (size_t)xorStride * imgH;
    // The AND mask is optional (32bpp uses the alpha channel); only read it if
    // the DIB actually contains those rows.
    const bool hasMask = andStride > 0 && andOff + (size_t)andStride * imgH <= n;

    auto img = std::make_shared<RgbaImage>();
    img->width = w;
    img->height = imgH;
    img->pixels.assign((size_t)w * imgH * 4, 255);

    for (int y = 0; y < imgH; ++y) {
        const int srcRow = imgH - 1 - y;  // DIB rows are bottom-up
        uint8_t* dst = img->pixels.data() + (size_t)y * w * 4;
        for (int x = 0; x < w; ++x) {
            uint8_t r = 255, g = 255, b = 255, a = 255;
            if (bpp == 32) {
                size_t bo = xorOff + (size_t)srcRow * xorStride + (size_t)x * 4;
                if (bo + 3 >= n) return nullptr;
                b = p[bo]; g = p[bo + 1]; r = p[bo + 2]; a = p[bo + 3];
            } else if (bpp == 24) {
                size_t bo = xorOff + (size_t)srcRow * xorStride + (size_t)x * 3;
                if (bo + 2 >= n) return nullptr;
                b = p[bo]; g = p[bo + 1]; r = p[bo + 2];
            } else if (bpp == 8) {
                size_t bo = xorOff + (size_t)srcRow * xorStride + (size_t)x;
                if (bo >= n) return nullptr;
                int idx = p[bo];
                if (idx < ncol) { r = palR[idx]; g = palG[idx]; b = palB[idx]; }
            } else {
                return nullptr;  // unsupported colour depth
            }
            if (hasMask) {
                size_t mOff = andOff + (size_t)srcRow * andStride + (size_t)x / 8;
                if (mOff < n && ((p[mOff] >> (7 - (x & 7))) & 1)) a = 0;
            }
            dst[x * 4 + 0] = r; dst[x * 4 + 1] = g; dst[x * 4 + 2] = b; dst[x * 4 + 3] = a;
        }
    }
    return img;
}

}  // namespace

ImagePtr decodeImage(const uint8_t* data, size_t size, const std::string& nameHint) {
    if (!data || size == 0) return nullptr;
    if (looksLikeBmp(data, size) || extOf(nameHint) == "bmp") return loadBmp(data, size);
    if (looksLikeIco(data, size) || extOf(nameHint) == "ico") {
        if (auto img = loadIco(data, size)) return img;
        return nullptr;
    }
    if (looksLikePng(data, size) || extOf(nameHint) == "png" ||
        extOf(nameHint) == "jpg" || extOf(nameHint) == "jpeg" ||
        extOf(nameHint) == "gif") {
        return loadStb(data, size);
    }
    // Try BMP then stb as fallbacks.
    if (auto img = loadBmp(data, size)) return img;
    return loadStb(data, size);
}

void applyTransparentColor(RgbaImage& img, Color key) {
    if (!img.valid()) return;
    uint8_t kr = key.r, kg = key.g, kb = key.b;
    for (int i = 0; i < img.width * img.height; ++i) {
        uint8_t* p = &img.pixels[(size_t)i * 4];
        if (p[0] == kr && p[1] == kg && p[2] == kb) p[3] = 0;
    }
}

std::string decodeXmlBytes(const uint8_t* data, size_t size) {
    if (size >= 3 && data[0] == 0xEF && data[1] == 0xBB && data[2] == 0xBF) {
        std::string s((const char*)data + 3, size - 3);
        return sanitizeLegacyXml(s);
    }
    if (isValidUtf8(data, size)) {
        std::string s((const char*)data, size);
        return sanitizeLegacyXml(s);
    }
#ifdef _WIN32
    int wideLen = MultiByteToWideChar(CP_ACP, 0, (const char*)data, (int)size, nullptr, 0);
    if (wideLen > 0) {
        std::wstring wide(wideLen, L'\0');
        MultiByteToWideChar(CP_ACP, 0, (const char*)data, (int)size, wide.data(), wideLen);
        int utfLen = WideCharToMultiByte(CP_UTF8, 0, wide.data(), wideLen, nullptr, 0, nullptr, nullptr);
        std::string out(utfLen, '\0');
        WideCharToMultiByte(CP_UTF8, 0, wide.data(), wideLen, out.data(), utfLen, nullptr, nullptr);
        return sanitizeLegacyXml(out);
    }
    return sanitizeLegacyXml(std::string((const char*)data, size));
#else
    std::string out;
    if (convertWithIconv("GB18030", "UTF-8", data, size, out)) {
        return sanitizeLegacyXml(out);
    }
    return sanitizeLegacyXml(std::string((const char*)data, size));
#endif
}

bool readXmlFile(const std::string& path, std::string& utf8, std::string& error) {
    std::ifstream f(path, std::ios::binary);
    if (!f) { error = "cannot open " + path; return false; }
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)), {});
    utf8 = decodeXmlBytes(bytes.data(), bytes.size());
    return !utf8.empty();
}



namespace {
bool readFileBytes(const std::string& path, std::vector<uint8_t>& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    return !out.empty();
}
std::string lowerAscii(std::string s) {
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}
bool endsWithLower(const std::string& s, const std::string& ext) {
    if (s.size() < ext.size()) return false;
    return lowerAscii(s.substr(s.size() - ext.size())) == ext;
}
}  // namespace

bool loadSkinDirectory(const std::string& dirPath, SkinData& out, std::string& error) {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (!fs::is_directory(dirPath, ec)) { error = "not a directory: " + dirPath; return false; }

    std::map<std::string, fs::path> files;
    for (fs::recursive_directory_iterator it(dirPath, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        if (it->is_regular_file()) files[lowerAscii(it->path().filename().string())] = it->path();
    }
    auto readLogical = [&](const std::string& name, std::vector<uint8_t>& bytes) {
        auto it = files.find(lowerAscii(name));
        if (it == files.end()) return false;
        return readFileBytes(it->second.string(), bytes);
    };

    std::vector<uint8_t> bytes;
    if (!readLogical("Skin.xml", bytes)) { error = "Skin.xml not found in " + dirPath; return false; }
    std::string xml = decodeXmlBytes(bytes.data(), bytes.size());
    if (xml.empty()) { error = "Skin.xml empty in " + dirPath; return false; }

    SkinParser parser;
    auto loadImage = [&](const std::string& name) -> ImagePtr {
        std::vector<uint8_t> b;
        std::string found = name;
        auto it = files.find(lowerAscii(fs::path(name).filename().string()));
        if (it != files.end()) {
            readFileBytes(it->second.string(), b);
        } else if (!readLogical(name, b)) {
            // Same extension/case retry as loadFromZip, for extracted skins.
            const size_t dot = name.find_last_of('.');
            const std::string base = dot == std::string::npos ? name : name.substr(0, dot);
            static const char* exts[] = {".ico", ".bmp", ".png", ".jpg", ".jpeg", ".gif"};
            bool ok = false;
            for (const char* ext : exts) {
                std::string cand = base + ext;
                it = files.find(lowerAscii(fs::path(cand).filename().string()));
                if (it != files.end()) { found = cand; readFileBytes(it->second.string(), b); ok = true; break; }
                if (readLogical(cand, b)) { found = cand; ok = true; break; }
            }
            if (!ok) return nullptr;
        }
        return decodeImage(b.data(), b.size(), found);
    };
    if (!parser.parseSkinXml(xml, loadImage, Color(255,0,255,255), out)) {
        error = "Skin.xml parse failed in " + dirPath;
        return false;
    }
    if (readLogical("Lyric.xml", bytes)) parser.parseLyricXml(decodeXmlBytes(bytes.data(), bytes.size()), out);
    if (readLogical("PlayList.xml", bytes)) parser.parsePlaylistXml(decodeXmlBytes(bytes.data(), bytes.size()), out);
    if (readLogical("Visual.xml", bytes)) parser.parseVisualXml(decodeXmlBytes(bytes.data(), bytes.size()), out);

    std::string sideXml;
    bool sidecarLoaded = false;
    if (readXmlFile(dirPath + ".xml", sideXml, error) && !sideXml.empty()) {
        parser.parseSidecarXml(sideXml, out);
        sidecarLoaded = true;
    }
    if (!sidecarLoaded) {
        std::filesystem::path dir = std::filesystem::path(dirPath).parent_path();
        std::string defXml;
        if (readXmlFile((dir / "Default.xml").string(), defXml, error) && !defXml.empty()) {
            parser.parseSidecarXml(defXml, out);
        }
    }
    resolvePlaylistTheme(out);
    return true;
}

bool loadSkinPackage(const std::string& sknPath, SkinData& out, std::string& error) {
    std::error_code ec;
    if (std::filesystem::is_directory(sknPath, ec)) {
        return loadSkinDirectory(sknPath, out, error);
    }
    ZipArchive zip;
    if (!zip.open(sknPath)) {
#ifndef _WIN32
        std::vector<uint8_t> head;
        if (readFileBytes(sknPath, head) && head.size() >= 7 &&
            std::memcmp(head.data(), "Rar!\x1a\x07", 7) == 0) {
            std::error_code ec;
            auto tmp = std::filesystem::temp_directory_path(ec) / "ttplayer_skin_rar";
            std::filesystem::remove_all(tmp, ec);
            std::filesystem::create_directories(tmp, ec);
            std::string cmd = "unar -quiet -force-overwrite -output-directory \"" + tmp.string() + "\" \"" + sknPath + "\"";
            if (std::system(cmd.c_str()) == 0) {
                bool loaded = loadSkinDirectory(tmp.string(), out, error);
                if (!loaded) {
                    for (std::filesystem::recursive_directory_iterator it(tmp,
                             std::filesystem::directory_options::skip_permission_denied, ec), end;
                         !ec && it != end; it.increment(ec)) {
                        if (!it->is_regular_file()) continue;
                        std::string p = it->path().string();
                        if (!endsWithLower(p, ".skn") && !endsWithLower(p, ".zip")) continue;
                        loaded = loadSkinPackage(p, out, error);
                        if (loaded) break;
                    }
                }
                std::filesystem::remove_all(tmp, ec);
                if (loaded) return true;
            }
        }
#endif
        error = "cannot open skin archive: " + sknPath;
        return false;
    }
    std::vector<uint8_t> bytes;
    if (!zip.readAll("Skin.xml", bytes)) {
        error = "Skin.xml not found in " + sknPath;
        return false;
    }
    std::string xml = decodeXmlBytes(bytes.data(), bytes.size());
    if (xml.empty()) {
        error = "Skin.xml is empty: " + sknPath;
        return false;
    }

    SkinParser parser;
    auto loadFromZip = [&zip](const std::string& name) -> ImagePtr {
        std::vector<uint8_t> b;
        if (zip.readAll(name, b)) return decodeImage(b.data(), b.size(), name);
        // Some skins reference an image with a slightly wrong extension/case
        // (e.g. the <icon> says "TTplayer.bmp" but the package ships
        // "TTPlayer.ico").  Retry other common image extensions of the same base
        // name so the skin's own icon loads instead of falling back to default.
        const size_t dot = name.find_last_of('.');
        const std::string base = dot == std::string::npos ? name : name.substr(0, dot);
        static const char* exts[] = {".ico", ".bmp", ".png", ".jpg", ".jpeg", ".gif"};
        for (const char* ext : exts) {
            std::string cand = base + ext;
            if (zip.readAll(cand, b)) return decodeImage(b.data(), b.size(), cand);
        }
        return nullptr;
    };

    if (!parser.parseSkinXml(xml, loadFromZip, Color(255, 0, 255, 255), out)) {
        error = "Skin.xml parse failed: " + sknPath;
        return false;
    }

    // Optional in-package config files.
    if (zip.readAll("Lyric.xml", bytes)) {
        parser.parseLyricXml(decodeXmlBytes(bytes.data(), bytes.size()), out);
    }
    if (zip.readAll("PlayList.xml", bytes)) {
        parser.parsePlaylistXml(decodeXmlBytes(bytes.data(), bytes.size()), out);
    }
    if (zip.readAll("Visual.xml", bytes)) {
        parser.parseVisualXml(decodeXmlBytes(bytes.data(), bytes.size()), out);
    }

    // Optional .skn.xml sidecar next to the package.
    bool sidecarLoaded = false;
    std::string sidecar = sknPath + ".xml";
    std::string sideXml;
    if (readXmlFile(sidecar, sideXml, error) && !sideXml.empty()) {
        parser.parseSidecarXml(sideXml, out);
        sidecarLoaded = true;
    }
    if (!sidecarLoaded) {
        std::filesystem::path dir = std::filesystem::path(sknPath).parent_path();
        std::string def = (dir / "Default.xml").string();
        std::string defXml;
        if (readXmlFile(def, defXml, error) && !defXml.empty()) {
            parser.parseSidecarXml(defXml, out);
        }
    }
    resolvePlaylistTheme(out);
    return true;
}

}  // namespace tts
