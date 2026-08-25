#pragma once
#include "ui/WindowManager.h"
#include <string>
#include <vector>

namespace tts {

class Application {
public:
    int run(int argc, char** argv);

private:
    bool parseArgs(int argc, char** argv);
    std::string resolveDefaultSkin() const;
    std::string findSkinFile(const std::string& path) const;
    void scanSkinsInDirectory(const std::string& skinPath);
    void cycleSkin(int direction);
    bool applyLoadedSkin(bool keepPlayerPosition);

    WindowManager windows_;
    std::string skinPath_;
    std::vector<std::string> skinFiles_;
    int skinIndex_ = -1;
    bool running_ = true;
};

}  // namespace tts
