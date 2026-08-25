#include "skin/SpriteSheet.h"
#include <unordered_map>

namespace tts {

int fixedButtonStateCount(const std::string& type) {
    static const std::unordered_map<std::string, int> k = {
        {"play", 4}, {"pause", 4}, {"stop", 4}, {"prev", 4}, {"next", 4},
        {"mute", 4}, {"open", 4}, {"close", 4}, {"exit", 4}, {"lyric", 4},
        {"equalizer", 4}, {"playlist", 4}, {"minimize", 4}, {"minimode", 4},
        {"enabled", 4}, {"profile", 4}, {"reset", 4}, {"ontop", 4},
        {"browser", 4}, {"backward", 4}, {"forward", 4}, {"refresh", 4},
        {"startup", 4},
    };
    auto it = k.find(type);
    return it == k.end() ? 0 : it->second;
}

int fixedThumbStateCount(const std::string& type) {
    static const std::unordered_map<std::string, int> k = {
        {"progress", 4}, {"volume", 4}, {"balance", 4}, {"surround", 4},
        {"preamp", 4}, {"eqfactor", 4}, {"scrollbar", 3},
    };
    auto it = k.find(type);
    return it == k.end() ? 0 : it->second;
}

bool isButtonType(const std::string& type) { return fixedButtonStateCount(type) > 0; }

ImagePtr subImage(const RgbaImage& src, int x, int y, int w, int h) {
    if (!src.valid() || w <= 0 || h <= 0) return nullptr;
    x = clamp(x, 0, src.width);
    y = clamp(y, 0, src.height);
    w = std::min(w, src.width - x);
    h = std::min(h, src.height - y);
    if (w <= 0 || h <= 0) return nullptr;
    auto out = std::make_shared<RgbaImage>();
    out->width = w;
    out->height = h;
    out->pixels.resize((size_t)w * h * 4);
    for (int row = 0; row < h; ++row) {
        const uint8_t* s = &src.pixels[((size_t)(y + row) * src.width + x) * 4];
        uint8_t* d = &out->pixels[(size_t)row * w * 4];
        std::copy(s, s + (size_t)w * 4, d);
    }
    return out;
}

void assignSingleState(const ImagePtr& sheet, std::array<ImagePtr, 4>& out, int& stateCount) {
    out.fill(nullptr);
    if (!sheet || !sheet->valid()) { stateCount = 0; return; }
    stateCount = 1;
    out.fill(sheet);
}

namespace {
bool opaqueColumnRuns(const RgbaImage& sheet, int expected, std::vector<int>& bounds) {
    bounds.clear();
    int runStart = -1;
    for (int x = 0; x < sheet.width; ++x) {
        bool has = false;
        for (int y = 0; y < sheet.height; ++y) {
            if (sheet.pixels[((size_t)y * sheet.width + x) * 4 + 3] > 0) { has = true; break; }
        }
        if (has) {
            if (runStart < 0) runStart = x;
        } else if (runStart >= 0) {
            bounds.push_back(runStart);
            bounds.push_back(x);
            runStart = -1;
        }
    }
    if (runStart >= 0) { bounds.push_back(runStart); bounds.push_back(sheet.width); }
    return (int)bounds.size() == expected * 2;
}
}  // namespace

SplitResult splitHorizontal(const RgbaImage& sheet, int expected,
                            std::array<ImagePtr, 4>& out, int& stateCount) {
    out.fill(nullptr);
    if (!sheet.valid() || expected < 2 || expected > 4) return SplitResult::Failed;

    std::vector<int> runs;
    if (opaqueColumnRuns(sheet, expected, runs)) {
        stateCount = expected;
        for (int i = 0; i < expected; ++i) {
            int x1 = runs[i * 2], x2 = runs[i * 2 + 1];
            out[i] = subImage(sheet, x1, 0, x2 - x1, sheet.height);
            if (!out[i]) return SplitResult::Failed;
        }
        for (int i = expected; i < 4; ++i) out[i] = out[0];
        return SplitResult::OpaqueRuns;
    }

    if (sheet.width < expected) return SplitResult::Failed;
    stateCount = expected;
    int start = 0;
    bool even = (sheet.width % expected) == 0;
    for (int i = 0; i < expected; ++i) {
        int end = ((i + 1) * sheet.width) / expected;
        int partW = end - start;
        if (partW <= 0) return SplitResult::Failed;
        out[i] = subImage(sheet, start, 0, partW, sheet.height);
        start = end;
    }
    for (int i = expected; i < 4; ++i) out[i] = out[0];
    return even ? SplitResult::EqualPartitions : SplitResult::ForcedPartitions;
}

bool splitScrollbarButtons(const RgbaImage& sheet,
                           std::array<std::array<ImagePtr, 3>, 2>& out) {
    for (auto& row : out) row.fill(nullptr);
    if (!sheet.valid() || sheet.height < 2) return false;

    int half = sheet.height / 2;
    ImagePtr row0 = subImage(sheet, 0, 0, sheet.width, half);
    ImagePtr row1 = subImage(sheet, 0, half, sheet.width, sheet.height - half);
    if (!row0 || !row1) return false;

    for (int row = 0; row < 2; ++row) {
        const RgbaImage& src = row == 0 ? *row0 : *row1;
        if (src.width < 3) return false;
        for (int state = 0; state < 3; ++state) {
            int start = (state * src.width) / 3;
            int end = ((state + 1) * src.width) / 3;
            out[row][state] = subImage(src, start, 0, end - start, src.height);
            if (!out[row][state]) return false;
        }
    }
    return true;
}

}  // namespace tts
