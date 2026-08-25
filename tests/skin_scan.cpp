#include "skin/SkinLoader.h"
#include "core/Log.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <string>

int main(int argc, char** argv) {
    if (argc < 2) { std::fprintf(stderr, "usage: skin_scan <directory|skin-file>\n"); return 2; }
    std::string path = argv[1];
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    if (!SDL_Init(SDL_INIT_VIDEO)) { std::fprintf(stderr, "SDL_Init failed\n"); return 3; }

    namespace fs = std::filesystem;
    std::vector<fs::path> files;
    std::error_code ec;
    if (fs::is_directory(path, ec)) {
        for (auto& e : fs::directory_iterator(path, ec)) {
            if (ec) break;
            std::string ext = e.path().extension().string();
            std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c){ return (char)std::tolower(c); });
            if (e.is_regular_file() && ext == ".skn") files.push_back(e.path());
        }
        std::sort(files.begin(), files.end());
    } else {
        files.emplace_back(path);
    }

    int ok = 0, fail = 0;
    for (auto& f : files) {
        tts::SkinData data;
        std::string err;
        if (tts::loadSkinPackage(f.string(), data, err)) {
            ++ok;
            TTS_LOG("OK %s name=%s player=%dx%d eq=%dx%d pl=%dx%d lyric=%dx%d",
                    f.filename().string().c_str(), data.name.c_str(),
                    data.playerWindow.background ? data.playerWindow.background->width : 0,
                    data.playerWindow.background ? data.playerWindow.background->height : 0,
                    data.equalizerWindow.background ? data.equalizerWindow.background->width : 0,
                    data.equalizerWindow.background ? data.equalizerWindow.background->height : 0,
                    data.playlistWindow.background ? data.playlistWindow.background->width : 0,
                    data.playlistWindow.background ? data.playlistWindow.background->height : 0,
                    data.lyricWindow.background ? data.lyricWindow.background->width : 0,
                    data.lyricWindow.background ? data.lyricWindow.background->height : 0);
        } else {
            ++fail;
            TTS_WARN("FAIL %s: %s", f.filename().string().c_str(), err.c_str());
        }
    }
    TTS_LOG("SUMMARY total=%d ok=%d fail=%d", (int)files.size(), ok, fail);
    SDL_Quit();
    return fail ? 1 : 0;
}
