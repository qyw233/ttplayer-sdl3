#include "ui/Menu.h"

#include "core/Log.h"
#include "core/RenderConfig.h"
#include "render/FontManager.h"

#include <SDL3/SDL_render.h>
#include <cstdlib>
#ifdef _WIN32
#include "platform/WindowsRenderer.h"
#endif

namespace tts {

namespace {
// Read once instead of on every menu event.
bool menuDebug() {
    static const bool on = std::getenv("TTPLAYER_MENU_DEBUG") != nullptr;
    return on;
}
}  // namespace

namespace {

MenuItem action(MenuId id, const std::string& text,
                const std::string& shortcut = {},
                bool checkable = false, bool radio = false) {
    MenuItem m;
    m.id = id;
    m.text = text;
    m.shortcut = shortcut;
    m.checkable = checkable;
    m.radio = radio;
    return m;
}

MenuItem separator() {
    MenuItem m;
    m.kind = MenuItem::Kind::Separator;
    return m;
}

MenuItem submenu(const std::string& text, std::vector<MenuItem> children) {
    MenuItem m;
    m.text = text;
    m.children = std::move(children);
    return m;
}

// 单曲播放 / 单曲循环 / 顺序播放 / 循环播放 / 随机播放
// 播放跟随光标 / 自动切换列表.
std::vector<MenuItem> playModeItems() {
    return {
        action(MenuId::PlayModeSingle, "单曲播放(&S)", {}, false, true),
        action(MenuId::PlayModeSingleRepeat, "单曲循环(&I)", {}, false, true),
        action(MenuId::PlayModeSequential, "顺序播放(&N)", {}, false, true),
        action(MenuId::PlayModeLoop, "循环播放(&C)", {}, false, true),
        action(MenuId::PlayModeShuffle, "随机播放(&R)", {}, false, true),
        action(MenuId::PlayModeFollowCursor, "播放跟随光标(&F)", {}, false, true),
        action(MenuId::PlayModeAutoSwitchList, "自动切换列表(&A)", {}, false, true),
    };
}

std::vector<MenuItem> visualEffectItems() {
    return {
        action(MenuId::VisualDreamStar, "梦幻星空(&G)", {}, false, true),
        action(MenuId::VisualSpectrum, "频谱分析(&S)", {}, false, true),
        action(MenuId::VisualOscilloscope, "示波显示(&O)", {}, false, true),
        action(MenuId::VisualCover, "专辑封面(&T)", {}, false, true),
        action(MenuId::VisualNone, "不显示(&N)", {}, false, true),
        separator(),
        action(MenuId::Fullscreen, "全屏显示"),
        action(MenuId::ExitFullscreen, "退出全屏(&F)"),
        separator(),
        action(MenuId::Options, "选项(&P)..."),
    };
}

std::vector<MenuItem> lyricAdjustItems() {
    return {
        action(MenuId::LyricEarlierCurrent05, "本句提前0.5秒"),
        action(MenuId::LyricLaterCurrent05, "本句延后0.5秒"),
        action(MenuId::LyricEarlierFollowing05, "其后提前0.5秒"),
        action(MenuId::LyricLaterFollowing05, "其后延后0.5秒"),
        action(MenuId::LyricEarlierAll05, "全部提前0.5秒"),
        action(MenuId::LyricLaterAll05, "全部延后0.5秒"),
        action(MenuId::LyricAdjustAll, "全部调整..."),
        separator(),
        action(MenuId::LyricMouseWheelAdjust, "鼠标滚轮调整", {}, true),
    };
}

std::vector<MenuItem> lyricSimpleTraditionalItems() {
    return {
        action(MenuId::LyricSimplifiedToTraditional, "简体 -> 繁体"),
        action(MenuId::LyricTraditionalToSimplified, "繁体 -> 简体"),
    };
}

std::vector<MenuItem> lyricEmbeddedItems() {
    return {
        action(MenuId::LyricEmbedToFile, "嵌入到音频文件"),
        action(MenuId::LyricReadFromFile, "从音频文件中读取"),
        action(MenuId::LyricRemoveFromFile, "从音频文件中删除"),
    };
}

Menu buildTrayMenu() {
    return {
        action(MenuId::TrayOptions, "千千选项..."),
        action(MenuId::RelatedLinks, "相关链接"),
        separator(),
        submenu("播放控制", {
            action(MenuId::Play, "播放(&P)"),
            action(MenuId::Pause, "暂停(&P)"),
            action(MenuId::Stop, "停止(&S)"),
            action(MenuId::Backward5, "快退5秒(&B)"),
            action(MenuId::Forward5, "快进5秒(&F)"),
            action(MenuId::Previous, "上一首(&R)"),
            action(MenuId::Next, "下一首(&N)"),
        }),
        submenu("音量控制", {
            action(MenuId::VolumeUp, "增大(&U)"),
            action(MenuId::VolumeDown, "减小(&D)"),
            action(MenuId::Mute, "静音(&M)", {}, true),
        }),
        submenu("播放模式", playModeItems()),
        action(MenuId::PlaybackTrack, "播放曲目"),
        separator(),
        submenu("视觉效果", visualEffectItems()),
        action(MenuId::LyricShow, "歌词秀", {}, true),
        action(MenuId::LyricEdit, "歌词编辑"),
        action(MenuId::Equalizer, "均衡器", {}, true),
        action(MenuId::Skin, "皮肤"),
        action(MenuId::Transparency, "透明", {}, true),
        action(MenuId::View, "查看"),
        separator(),
        action(MenuId::ShowDesktopLyric, "显示桌面歌词", {}, true),
        action(MenuId::Minimize, "最小化"),
        action(MenuId::Fullscreen, "全屏显示"),
        separator(),
        action(MenuId::Exit, "退出(&X)"),
    };
}

Menu buildMainWindowMenu() {
    return {
        action(MenuId::Play, "播放(&P)"),
        action(MenuId::Pause, "暂停(&P)"),
        action(MenuId::Stop, "停止(&S)"),
        action(MenuId::Backward5, "快退5秒(&B)"),
        action(MenuId::Forward5, "快进5秒(&F)"),
        action(MenuId::Previous, "上一首(&R)"),
        action(MenuId::Next, "下一首(&N)"),
        separator(),
        action(MenuId::OpenFile, "播放文件(&O)..."),
        action(MenuId::PlayCDVCD, "播放 C&D/VCD"),
        action(MenuId::PlayUrl, "播放 &URL"),
        action(MenuId::CloseFile, "关闭文件(&C)"),
        separator(),
        action(MenuId::ShowLyricWindow, "歌词秀(&L)", {}, true),
        action(MenuId::ShowEqualizerWindow, "均衡器(&E)", {}, true),
        action(MenuId::ShowPlaylistWindow, "播放列表(&P)", {}, true),
        action(MenuId::ShowMusicWindow, "音乐窗口(&B)", {}, true),
        action(MenuId::FileProperties, "文件属性(&I)"),
        action(MenuId::MediaLibraryMode, "媒体库模式", {}, true),
        action(MenuId::MiniMode, "迷你模式(&M)"),
        action(MenuId::RearrangeWindows, "重新排列(&R)"),
        action(MenuId::AlwaysOnTop, "总在最前(&T)", {}, true),
        separator(),
        action(MenuId::Options, "选项(&P)..."),
    };
}

Menu buildPlaylistTitleBarMenu() {
    return {
        action(MenuId::PlaylistTitleAddFiles, "添加文件(&A)..."),
        action(MenuId::PlaylistTitleAddFolder, "添加文件夹(&F)..."),
        separator(),
        action(MenuId::PlaylistTitleClear, "清空列表(&L)"),
    };
}

Menu buildPlaylistListMenu() {
    return {
        action(MenuId::PlaylistAddFakeItem, "增加假项目"),
        action(MenuId::PlaylistDeleteFakeItem, "删除假项目"),
        separator(),
        action(MenuId::PlaylistPlay, "播放(&P)"),
        separator(),
        action(MenuId::PlaylistFileProperties, "文件属性(&I)..."),
        action(MenuId::PlaylistFreedbQuery, "freedb 查询..."),
        separator(),
        submenu("评级", {
            action(MenuId::PlaylistRating1, "1 星级(&1)", {}, false, true),
            action(MenuId::PlaylistRating2, "2 星级(&2)", {}, false, true),
            action(MenuId::PlaylistRating3, "3 星级(&3)", {}, false, true),
            action(MenuId::PlaylistRating4, "4 星级(&4)", {}, false, true),
            action(MenuId::PlaylistRating5, "5 星级(&5)", {}, false, true),
            separator(),
            action(MenuId::PlaylistAllowMouseRating, "允许鼠标左键评级", {}, true),
        }),
        submenu("删除", {
            action(MenuId::PlaylistRemove, "删除(&E)"),
            action(MenuId::PlaylistPhysicalRemove, "物理删除(&P)"),
        }),
        submenu("编辑列表", {
            action(MenuId::PlaylistCut, "剪切(&T)"),
            action(MenuId::PlaylistCopy, "复制(&C)"),
            action(MenuId::PlaylistPaste, "粘贴(&P)"),
            action(MenuId::PlaylistMoveToList, "移动到列表..."),
            action(MenuId::PlaylistCopyToList, "复制到列表..."),
        }),
        action(MenuId::PlaylistConvertFormat, "转换格式(&C)..."),
        submenu("回放增益", {
            action(MenuId::PlaylistScanReplayGain, "扫描增益信息"),
            action(MenuId::PlaylistRemoveReplayGain, "删除增益信息"),
        }),
        submenu("重命名文件", {
            action(MenuId::PlaylistRenameSongNameExt, "歌曲名.扩展名"),
            action(MenuId::PlaylistRenameArtistSongExt, "歌手 - 歌曲名.扩展名"),
            action(MenuId::PlaylistRenameSongArtistExt, "歌曲名 - 歌手.扩展名"),
            action(MenuId::PlaylistRenameCustom, "自定义格式..."),
        }),
        submenu("发送到", {
            action(MenuId::PlaylistSendToFolder, "文件夹(&F)..."),
        }),
        action(MenuId::PlaylistDownloadSong, "下载歌曲(&D)"),
        action(MenuId::PlaylistOnlineSearch, "网上搜索(&O)..."),
        action(MenuId::PlaylistBrowseFile, "浏览文件(&F)..."),
        action(MenuId::PlaylistReportSong, "网络歌曲举报(&R)..."),
        separator(),
        action(MenuId::PlaylistOptions, "选项(&O)..."),
    };
}

Menu buildPlaylistTabsMenu() {
    return {
        action(MenuId::PlaylistAddFakeItem, "增加假项目"),
        action(MenuId::PlaylistDeleteFakeItem, "删除假项目"),
        separator(),
        action(MenuId::PlaylistTabSwitch, "切换列表(&W)"),
        separator(),
        action(MenuId::PlaylistNew, "新建列表(&N)"),
        action(MenuId::PlaylistAddList, "添加列表(&A)..."),
        action(MenuId::PlaylistSaveList, "保存列表(&S)..."),
        action(MenuId::PlaylistDeleteList, "删除列表(&D)"),
        action(MenuId::PlaylistSaveAllLists, "保存所有列表..."),
        separator(),
        action(MenuId::PlaylistTabRename, "重命名(&R)"),
        action(MenuId::PlaylistTabSortByName, "按名称排序"),
        separator(),
        action(MenuId::PlaylistTabLoadFromFile, "从文件加载..."),
        action(MenuId::PlaylistTabSaveToFile, "保存到文件..."),
    };
}

Menu buildPlaylistToolbarAddMenu() {
    return {
        action(MenuId::PlaylistAddFiles, "文件(&F)..."),
        action(MenuId::PlaylistAddFolder, "文件夹(&P)..."),
        action(MenuId::PlaylistLocalSearch, "本地搜索(&S)..."),
        action(MenuId::PlaylistOnlineSearch, "网上搜索(&O)..."),
        action(MenuId::PlaylistAddUrl, "添加 &URL..."),
    };
}

Menu buildPlaylistToolbarDeleteMenu() {
    return {
        action(MenuId::PlaylistDeleteSelected, "选中的文件(&S)"),
        action(MenuId::PlaylistDeleteDuplicates, "重复的文件(&D)"),
        action(MenuId::PlaylistDeleteInvalid, "错误的文件(&I)"),
        action(MenuId::PlaylistDeleteAll, "全部删除(&A)"),
        action(MenuId::PlaylistPhysicalDelete, "物理删除(&P)"),
    };
}

Menu buildPlaylistToolbarListMenu() {
    return {
        action(MenuId::PlaylistNew, "新建列表(&N)"),
        action(MenuId::PlaylistAddList, "添加列表(&A)..."),
        action(MenuId::PlaylistOpenList, "打开列表(&O)..."),
        action(MenuId::PlaylistSaveList, "保存列表(&S)..."),
        action(MenuId::PlaylistDeleteList, "删除列表(&D)"),
        action(MenuId::PlaylistSaveAllLists, "保存所有列表..."),
        separator(),
        action(MenuId::MediaLibraryMode, "媒体库模式", {}, true),
    };
}

Menu buildPlaylistToolbarSortMenu() {
    return {
        action(MenuId::PlaylistSortDisplayTitle, "按显示标题(&T)"),
        action(MenuId::PlaylistSortFileName, "按文件名(&N)"),
        action(MenuId::PlaylistSortPathName, "按路径名(&P)"),
        action(MenuId::PlaylistSortAlbum, "按专辑名(&A)"),
        action(MenuId::PlaylistSortRating, "按星级(&R)"),
        action(MenuId::PlaylistSortFileTime, "按文件时间(&T)"),
        action(MenuId::PlaylistSortTrackNumber, "按音轨序号(&I)"),
        action(MenuId::PlaylistSortDuration, "按播放长度(&D)"),
        separator(),
        action(MenuId::PlaylistSortRandom, "随机乱序(&S)"),
    };
}

Menu buildPlaylistToolbarFindMenu() {
    return {
        action(MenuId::PlaylistQuickLocate, "快速定位(&J)"),
        action(MenuId::PlaylistFindSong, "查找歌曲(&F)..."),
        action(MenuId::PlaylistFindNext, "查找下一个(&N)"),
    };
}

Menu buildPlaylistToolbarEditMenu() {
    return {
        action(MenuId::PlaylistCut, "剪切(&T)"),
        action(MenuId::PlaylistCopy, "复制(&C)"),
        action(MenuId::PlaylistPaste, "粘贴(&P)"),
        action(MenuId::PlaylistMoveToList, "移动到列表..."),
        action(MenuId::PlaylistCopyToList, "复制到列表..."),
        separator(),
        action(MenuId::PlaylistSelectAll, "全部选中(&A)"),
        action(MenuId::PlaylistUnselectAll, "全部不选(&N)"),
        action(MenuId::PlaylistInvertSelection, "反向选中(&I)"),
    };
}

Menu buildPlaylistToolbarModeMenu() {
    return playModeItems();
}

Menu buildLyricWindowMenu() {
    return {
        submenu("调整歌词", lyricAdjustItems()),
        separator(),
        action(MenuId::LyricOnlineSearch, "在线搜索(&D)..."),
        action(MenuId::LyricAssociate, "关联歌词(&L)..."),
        action(MenuId::LyricEdit, "编辑歌词(&E)"),
        action(MenuId::LyricCopy, "复制歌词(&C)"),
        action(MenuId::LyricUndo, "撤消歌词(&U)"),
        action(MenuId::LyricReload, "重新载入(&R)"),
        action(MenuId::LyricUpload, "上传歌词(U)..."),
        separator(),
        submenu("内嵌歌词", lyricEmbeddedItems()),
        submenu("显示方式", {
            action(MenuId::LyricHorizontalScroll, "水平滚动(&M)"),
            action(MenuId::LyricKaraokeMode, "卡拉OK方式"),
            action(MenuId::LyricTransparentBackground, "以背景色透明"),
            action(MenuId::LyricFadeCurrentLine, "淡入淡出当前行"),
        }),
        submenu("简繁转换", lyricSimpleTraditionalItems()),
        submenu("字符编码", {
            action(MenuId::LyricEncodingSystemDefault, "系统默认"),
        }),
        separator(),
        action(MenuId::LyricAlwaysOnTop, "总在最前(&T)", {}, true),
        action(MenuId::ShowDesktopLyric, "显示桌面歌词", {}, true),
        action(MenuId::LyricFullscreen, "全屏显示"),
        action(MenuId::LyricExitFullscreen, "退出全屏(&F)"),
        separator(),
        action(MenuId::LyricOptions, "选项(&P)..."),
    };
}

Menu buildDesktopLyricMenu() {
    return {
        action(MenuId::DesktopLyricPreset, "预设方案"),
        submenu("显示方式", {
            action(MenuId::DesktopLyricSingleLine, "单行显示"),
            action(MenuId::DesktopLyricDoubleLine, "双行显示"),
        }),
        submenu("简繁转换", lyricSimpleTraditionalItems()),
        separator(),
        action(MenuId::DesktopLyricAlwaysOnTop, "总在最前", {}, true),
        submenu("调整歌词", lyricAdjustItems()),
        action(MenuId::DesktopLyricOnlineSearch, "在线搜索(&D)..."),
        separator(),
        action(MenuId::DesktopLyricBackgroundPenetrate, "歌词背景穿透", {}, true),
        action(MenuId::DesktopLyricLock, "锁定桌面歌词", {}, true),
        action(MenuId::DesktopLyricReturnWindow, "返回窗口模式"),
        separator(),
        action(MenuId::DesktopLyricOptions, "选项(&P)..."),
    };
}

Menu buildEqualizerPresetMenu() {
    return {
        action(MenuId::EqPreset1, "方案一", {}, false, true),
        separator(),
        action(MenuId::EqModifyPreset, "修改预设方案"),
        action(MenuId::EqModifyPreset1, "修改方案一"),
        separator(),
        action(MenuId::EqOptions, "选项(&P)..."),
    };
}

Menu buildFullscreenMenu() {
    return {
        action(MenuId::FullscreenLyricOnly, "歌词全屏"),
        action(MenuId::FullscreenVisualOnly, "视觉全屏"),
        action(MenuId::FullscreenLyricVisual, "歌词视觉同屏"),
        separator(),
        action(MenuId::ExitFullscreen, "退出全屏(&F)"),
    };
}

Menu buildDownloadManagerMenu() {
    return {
        action(MenuId::DownloadStart, "开始下载(&S)"),
        action(MenuId::DownloadPause, "暂停下载(&P)"),
        action(MenuId::DownloadDeleteTask, "删除任务(&E)"),
        separator(),
        action(MenuId::DownloadSelectAll, "全部选中(&A)"),
    };
}

Menu buildDownloadedRecordsMenu() {
    return {
        action(MenuId::DownloadPlaySong, "播放歌曲(&P)"),
        action(MenuId::DownloadAddToList, "添加到列表(&D)..."),
        separator(),
        action(MenuId::DownloadDeleteRecord, "删除记录(&E)"),
        action(MenuId::DownloadDeleteFile, "删除文件(&L)"),
        action(MenuId::DownloadRedownload, "重新下载(&R)"),
        separator(),
        action(MenuId::DownloadSelectAll, "全部选中(&A)"),
        action(MenuId::DownloadBrowseFile, "浏览文件(&F)..."),
        submenu("发送到", {
            action(MenuId::DownloadSendToFolder, "文件夹(&F)..."),
        }),
    };
}

Menu buildMediaLibraryMenu() {
    return {
        action(MenuId::MediaFileProperties, "文件属性(&I)..."),
        action(MenuId::MediaSaveList, "保存列表(&S)..."),
        separator(),
        action(MenuId::MediaSelectAll, "全部选中(&A)"),
        action(MenuId::MediaDelete, "删除(&D)"),
        separator(),
        action(MenuId::MediaLoadFromFile, "从文件加载..."),
        action(MenuId::MediaSaveToFile, "保存到文件..."),
        separator(),
        action(MenuId::MediaRefresh, "刷新(&R)"),
        action(MenuId::MediaOptions, "选项(&O)..."),
    };
}

}  // namespace

MenuManager::MenuManager() {
    menus_[MenuContext::Tray] = buildTrayMenu();
    menus_[MenuContext::MainWindow] = buildMainWindowMenu();
    menus_[MenuContext::PlaylistTitleBar] = buildPlaylistTitleBarMenu();
    menus_[MenuContext::PlaylistList] = buildPlaylistListMenu();
    menus_[MenuContext::PlaylistTabs] = buildPlaylistTabsMenu();
    menus_[MenuContext::PlaylistToolbarAdd] = buildPlaylistToolbarAddMenu();
    menus_[MenuContext::PlaylistToolbarDelete] = buildPlaylistToolbarDeleteMenu();
    menus_[MenuContext::PlaylistToolbarList] = buildPlaylistToolbarListMenu();
    menus_[MenuContext::PlaylistToolbarSort] = buildPlaylistToolbarSortMenu();
    menus_[MenuContext::PlaylistToolbarFind] = buildPlaylistToolbarFindMenu();
    menus_[MenuContext::PlaylistToolbarEdit] = buildPlaylistToolbarEditMenu();
    menus_[MenuContext::PlaylistToolbarMode] = buildPlaylistToolbarModeMenu();
    menus_[MenuContext::LyricWindow] = buildLyricWindowMenu();
    menus_[MenuContext::DesktopLyric] = buildDesktopLyricMenu();
    menus_[MenuContext::EqualizerPreset] = buildEqualizerPresetMenu();
    menus_[MenuContext::Fullscreen] = buildFullscreenMenu();
    menus_[MenuContext::DownloadManager] = buildDownloadManagerMenu();
    menus_[MenuContext::DownloadedRecords] = buildDownloadedRecordsMenu();
    menus_[MenuContext::MediaLibrary] = buildMediaLibraryMenu();
}

const Menu* MenuManager::findMenu(MenuContext context) const {
    auto it = menus_.find(context);
    return it == menus_.end() ? nullptr : &it->second;
}

struct MenuPopup {
    SDL_Window* window = nullptr;
    SDL_Renderer* renderer = nullptr;
    MenuContext context = MenuContext::Invalid;
    std::vector<const MenuItem*> rows;
    std::vector<int> rowHeights;
    int x = 0, y = 0, w = 0, h = 0;
    int hover = -1;
    bool fallbackTopLevel = false;
    MenuPopup* parent = nullptr;
    MenuPopup* child = nullptr;
    // The create-time cursor request can precede X11 window mapping. Confirm
    // it once the popup receives a real enter/motion event.
    bool cursorConfirmed = false;
    int childRow = -1;
};

namespace {

std::string displayText(const std::string& text) {
    std::string out;
    out.reserve(text.size());
    for (char c : text) {
        if (c != '&') out.push_back(c);
    }
    return out;
}

int rowAt(const MenuPopup& popup, int y) {
    int top = 4;
    for (int row = 0; row < (int)popup.rowHeights.size(); ++row) {
        const int bottom = top + popup.rowHeights[row];
        if (y >= top && y < bottom) return row;
        top = bottom;
    }
    return -1;
}

int rowY(const MenuPopup& popup, int row) {
    int y = 4;
    for (int i = 0; i < row && i < (int)popup.rowHeights.size(); ++i) {
        y += popup.rowHeights[i];
    }
    return y;
}

void drawMenuText(SDL_Renderer* renderer, FontManager* fonts, TTF_Font* font,
                  const std::string& text, int x, int y, Color color) {
    if (!renderer || !fonts || !font || text.empty()) return;
    SDL_Surface* surface = fonts->renderUtf8(font, text, color);
    if (!surface) return;
    SDL_Texture* texture = SDL_CreateTextureFromSurface(renderer, surface);
    SDL_DestroySurface(surface);
    if (!texture) return;
    SDL_FRect dst{(float)x, (float)y, (float)texture->w, (float)texture->h};
    SDL_RenderTexture(renderer, texture, nullptr, &dst);
    SDL_DestroyTexture(texture);
}

Color itemColor(const MenuItem& item, bool hovered) {
    (void)item;
    return hovered ? Color(255, 255, 255, 255) : Color(32, 32, 32, 255);
}

}  // namespace

MenuManager::~MenuManager() {
    shutdown();
}

void MenuManager::initialize(FontManager* fonts,
                            std::function<void(SDL_Window*, bool)> applyCursor) {
    fonts_ = fonts;
    applyCursor_ = std::move(applyCursor);
    if (!cursor_) cursor_ = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_DEFAULT);
}

void MenuManager::shutdown() {
    closeAll();
    applyCursor_ = nullptr;
    if (cursor_) SDL_DestroyCursor(cursor_);
    cursor_ = nullptr;
    fonts_ = nullptr;
}

void MenuManager::closeAll() {
    // Destroy children before parents.
    for (auto it = popups_.rbegin(); it != popups_.rend(); ++it) {
        MenuPopup& popup = **it;
        if (popup.renderer) SDL_DestroyRenderer(popup.renderer);
        if (popup.window) SDL_DestroyWindow(popup.window);
        popup.renderer = nullptr;
        popup.window = nullptr;
    }
    popups_.clear();
    root_ = nullptr;
}

MenuPopup* MenuManager::findPopup(SDL_WindowID windowId) const {
    for (const auto& popup : popups_) {
        if (popup->window && SDL_GetWindowID(popup->window) == windowId) return popup.get();
    }
    return nullptr;
}

void MenuManager::renderPopup(MenuPopup& popup) {
    if (!popup.renderer) return;

    SDL_SetRenderDrawColor(popup.renderer, 245, 245, 245, 255);
    SDL_RenderClear(popup.renderer);

    constexpr int kPadX = 10;
    constexpr int kPadY = 4;
    TTF_Font* font = fonts_ ? fonts_->font("SimSun", 13) : nullptr;

    int y = kPadY;
    for (int row = 0; row < (int)popup.rows.size(); ++row) {
        const MenuItem& item = *popup.rows[row];
        const int h = popup.rowHeights[row];
        const bool hovered = popup.hover == row;

        if (item.kind == MenuItem::Kind::Separator) {
            SDL_SetRenderDrawColor(popup.renderer, 190, 190, 190, 255);
            SDL_FRect line{(float)kPadX, (float)(y + h / 2), (float)(popup.w - kPadX * 2), 1.0f};
            SDL_RenderFillRect(popup.renderer, &line);
            y += h;
            continue;
        }

        if (hovered) {
            SDL_SetRenderDrawColor(popup.renderer, 45, 111, 221, 255);
            SDL_FRect bg{(float)2, (float)y, (float)(popup.w - 4), (float)h};
            SDL_RenderFillRect(popup.renderer, &bg);
        }

        const std::string text = displayText(item.text);
        int textW = 0, textH = 0;
        if (font) fonts_->measureUtf8(font, text, textW, textH);
        const int textY = y + (h - textH) / 2;
        drawMenuText(popup.renderer, fonts_, font, text, kPadX, textY, itemColor(item, hovered));

        if (!item.children.empty()) {
            drawMenuText(popup.renderer, fonts_, font, "\xE2\x96\xB6",
                         popup.w - kPadX - 14, textY, itemColor(item, hovered));
        }
        y += h;
    }

    SDL_SetRenderDrawColor(popup.renderer, 160, 160, 160, 255);
    SDL_RenderRect(popup.renderer, nullptr);
    SDL_RenderPresent(popup.renderer);
}

void MenuManager::render() {
    for (const auto& popup : popups_) renderPopup(*popup);
}

void MenuManager::createPopup(MenuPopup* parentPopup, SDL_Window* sdlParent,
                              int x, int y, const Menu& items, MenuContext context) {
    if (!fonts_ || !sdlParent || items.empty()) return;

    auto popup = std::make_unique<MenuPopup>();
    popup->context = context;
    popup->x = x;
    popup->y = y;
    popup->parent = parentPopup;
    for (const auto& item : items) popup->rows.push_back(&item);

    TTF_Font* font = fonts_->font("SimSun", 13);
    const int itemHeight = font ? std::clamp(fonts_->lineHeight(font) + 8, 18, 32) : 22;
    constexpr int kPadX = 10;
    constexpr int kPadY = 4;

    int width = 120;
    int height = kPadY * 2;
    for (const MenuItem& item : items) {
        if (item.kind == MenuItem::Kind::Separator) {
            popup->rowHeights.push_back(7);
            height += 7;
            continue;
        }
        popup->rowHeights.push_back(itemHeight);
        height += itemHeight;

        int textW = 0, textH = 0;
        if (font) fonts_->measureUtf8(font, displayText(item.text), textW, textH);
        width = std::max(width, textW + kPadX * 2 + (item.children.empty() ? 8 : 34));
    }
    popup->w = width;
    popup->h = height;

    // A menu popup is an opaque rectangle.  Under the CPU renderer a
    // transparent window would have DWM composite the framebuffer's fourth
    // byte as per-pixel alpha, and the software renderer writes 0 there for
    // every filled rectangle (see WindowLayeredSurface.h), which would leave
    // the popup background see-through.
    SDL_WindowFlags flags = SDL_WINDOW_POPUP_MENU;
    if (renderBackend() != RenderBackend::Software) flags |= SDL_WINDOW_TRANSPARENT;
    popup->window = SDL_CreatePopupWindow(sdlParent, x, y, width, height, flags);
    if (!popup->window) {
        popup->window = SDL_CreatePopupWindow(sdlParent, x, y, width, height, SDL_WINDOW_POPUP_MENU);
    }
    if (!popup->window) {
        // Some video backends (notably the dummy driver) do not implement
        // SDL popup windows. Fall back to a borderless top-level window so
        // the menu still appears.  It must be a utility window: a plain
        // top-level menu shows up as its own task bar entry.
        int parentX = 0, parentY = 0;
        SDL_GetWindowPosition(sdlParent, &parentX, &parentY);
        SDL_WindowFlags fallbackFlags = SDL_WINDOW_BORDERLESS |
                                        SDL_WINDOW_ALWAYS_ON_TOP | SDL_WINDOW_UTILITY;
        if (renderBackend() != RenderBackend::Software) {
            fallbackFlags |= SDL_WINDOW_TRANSPARENT;
        }
        popup->window = SDL_CreateWindow("ttplayer-menu", width, height, fallbackFlags);
        if (popup->window) {
            SDL_SetWindowPosition(popup->window, parentX + x, parentY + y);
            popup->fallbackTopLevel = true;
        }
    }
    if (!popup->window) {
        TTS_WARN("MenuManager: menu window creation failed: %s", SDL_GetError());
        return;
    }

    // Follow the same renderer selection as the skin windows (CPU-only mode
    // must apply to menus too), with an automatic fallback.
#ifdef _WIN32
    popup->renderer = createWindowsRenderer(popup->window, renderDriverName());
#else
    popup->renderer = SDL_CreateRenderer(popup->window, renderDriverName());
    if (!popup->renderer && renderDriverName()) {
        popup->renderer = SDL_CreateRenderer(popup->window, nullptr);
    }
#endif
    if (!popup->renderer) {
        SDL_DestroyWindow(popup->window);
        popup->window = nullptr;
        return;
    }
    SDL_SetRenderDrawBlendMode(popup->renderer, SDL_BLENDMODE_BLEND);
    if (applyCursor_) applyCursor_(popup->window, false);
    else if (cursor_) SDL_SetCursor(cursor_);

    MenuPopup* raw = popup.get();
    popups_.push_back(std::move(popup));
    if (parentPopup) {
        parentPopup->child = raw;
        parentPopup->childRow = parentPopup->hover;
    } else {
        root_ = raw;
    }
    renderPopup(*raw);
}

void MenuManager::closeChildPopups(MenuPopup* popup) {
    if (!popup || !popup->child) return;
    MenuPopup* child = popup->child;
    popup->child = nullptr;
    popup->childRow = -1;

    std::vector<MenuPopup*> doomed;
    std::vector<MenuPopup*> stack{child};
    while (!stack.empty()) {
        MenuPopup* current = stack.back();
        stack.pop_back();
        doomed.push_back(current);
        if (current->child) stack.push_back(current->child);
    }
    for (auto it = doomed.rbegin(); it != doomed.rend(); ++it) {
        MenuPopup* current = *it;
        if (current->renderer) SDL_DestroyRenderer(current->renderer);
        if (current->window) SDL_DestroyWindow(current->window);
        current->renderer = nullptr;
        current->window = nullptr;
    }
    for (auto it = popups_.begin(); it != popups_.end();) {
        bool remove = false;
        for (MenuPopup* current : doomed) remove = remove || it->get() == current;
        if (remove) it = popups_.erase(it);
        else ++it;
    }
}

void MenuManager::setHover(MenuPopup* popup, int row) {
    if (!popup || row < 0 || row >= (int)popup->rows.size()) {
        if (popup) {
            popup->hover = -1;
            closeChildPopups(popup);
            renderPopup(*popup);
        }
        return;
    }

    popup->hover = row;
    const MenuItem& item = *popup->rows[row];
    if (!item.children.empty()) {
        if (popup->childRow != row) {
            closeChildPopups(popup);
            const int y = rowY(*popup, row);
            createPopup(popup, popup->window, popup->w - 2, y, item.children, popup->context);
        }
    } else {
        closeChildPopups(popup);
    }
    renderPopup(*popup);
}

void MenuManager::activateItem(MenuPopup* popup, int row) {
    if (!popup || row < 0 || row >= (int)popup->rows.size()) {
        closeAll();
        return;
    }

    const MenuItem& item = *popup->rows[row];
    if (item.kind == MenuItem::Kind::Separator) return;

    if (!item.children.empty()) {
        if (popup->childRow == row) return;
        popup->hover = row;
        closeChildPopups(popup);
        const int y = rowY(*popup, row);
        createPopup(popup, popup->window, popup->w - 2, y, item.children, popup->context);
        renderPopup(*popup);
        return;
    }

    const MenuContext context = popup->context;
    const MenuId id = item.id;
    closeAll();
    if (handler_) handler_->onMenuAction(context, id);
}

void MenuManager::open(MenuContext context, int x, int y, SDL_Window* parent) {
    if (!parent) return;
    const Menu* menu = findMenu(context);
    if (!menu || menu->empty()) return;
    if (menuDebug()) {
        TTS_LOG("MenuManager::open context=%d at=%d,%d parent=%p",
                (int)context, x, y, (void*)parent);
    }
    closeAll();
    createPopup(nullptr, parent, x, y, *menu, context);
}

bool MenuManager::handleEvent(const SDL_Event& e) {
    if (!root_) return false;

    if (e.type == SDL_EVENT_KEY_DOWN && e.key.key == SDLK_ESCAPE) {
        closeAll();
        return true;
    }

    if (e.type == SDL_EVENT_WINDOW_MOUSE_ENTER) {
        if (MenuPopup* popup = findPopup(e.window.windowID)) {
            // A popup may have been assigned a cursor before X11 mapped it.
            // Rebind after the pointer actually enters; bypass the cache.
            if (applyCursor_) applyCursor_(popup->window, true);
            else if (cursor_) SDL_SetCursor(cursor_);
            popup->cursorConfirmed = true;
        }
        return true;
    }

    if (e.type == SDL_EVENT_WINDOW_MOUSE_LEAVE) {
        if (MenuPopup* popup = findPopup(e.window.windowID)) {
            // Reconfirm on a later outside-to-inside transition. Some X11
            // window managers restore their own cursor during popup grabs.
            popup->cursorConfirmed = false;
        }
        return true;
    }

    if (e.type == SDL_EVENT_MOUSE_MOTION) {
        if (MenuPopup* popup = findPopup(e.motion.windowID)) {
            // Be robust to backends that deliver the first motion without a
            // preceding WINDOW_MOUSE_ENTER notification.
            if (!popup->cursorConfirmed) {
                if (applyCursor_) applyCursor_(popup->window, true);
                else if (cursor_) SDL_SetCursor(cursor_);
                popup->cursorConfirmed = true;
            }
            setHover(popup, rowAt(*popup, (int)e.motion.y));
            return true;
        }
        return true;  // Modal: keep hover state while pointer is outside.
    }

    if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN && e.button.button == SDL_BUTTON_LEFT) {
        if (MenuPopup* popup = findPopup(e.button.windowID)) {
            activateItem(popup, rowAt(*popup, (int)e.button.y));
        } else {
            closeAll();
        }
        return true;
    }

    // Popup menus are modal in this first presentation pass: swallow other
    // input until they are dismissed by a click, action or Escape.
    return true;
}

}  // namespace tts
