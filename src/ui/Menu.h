#pragma once
#include <SDL3/SDL_events.h>
#include <SDL3/SDL_mouse.h>
#include <SDL3/SDL_video.h>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace tts {

// Contexts correspond to the menus found in the original TTPlayer 5.7.9
// resources (ttpres.dll string/menu tables), not to the Qt reimplementation.
enum class MenuContext {
    Invalid = 0,

    // System tray / notification area menu.
    Tray,

    // Main player window right-click menu.
    MainWindow,

    // Playlist window title/toolbar background right-click menu.
    PlaylistTitleBar,

    // Playlist song-list area right-click menu.
    PlaylistList,

    // Left playlist-tabs panel right-click menu.
    PlaylistTabs,

    // The seven toolbar menus under 添加/删除/列表/排序/查找/编辑/模式.
    PlaylistToolbarAdd,
    PlaylistToolbarDelete,
    PlaylistToolbarList,
    PlaylistToolbarSort,
    PlaylistToolbarFind,
    PlaylistToolbarEdit,
    PlaylistToolbarMode,

    // Lyric window right-click menu.
    LyricWindow,

    // Desktop-lyric right-click menu.
    DesktopLyric,

    // Equalizer preset / context menu.
    EqualizerPreset,

    // Fullscreen visualisation menu.
    Fullscreen,

    // Download-manager context menus.
    DownloadManager,
    DownloadedRecords,

    // Music-window / media-library context menu.
    MediaLibrary,
};

// Stable action identifiers for menu entries. Actual command implementation
// is intentionally left empty; UI code should map these IDs to player/playlist
// operations later.
enum class MenuId {
    Invalid = 0,

    // Tray / shell menu.
    TrayOptions,
    RelatedLinks,
    PlaybackControl,
    VolumeControl,
    PlayMode,
    PlaybackTrack,
    VisualEffect,
    LyricShow,
    LyricEdit,
    Equalizer,
    Skin,
    Transparency,
    View,
    ShowDesktopLyric,
    Minimize,
    Fullscreen,
    Exit,

    // Playback.
    Play,
    Pause,
    Stop,
    Backward5,
    Forward5,
    Previous,
    Next,
    OpenFile,
    PlayCDVCD,
    PlayUrl,
    CloseFile,

    // Play mode submenu.
    PlayModeSingle,
    PlayModeSingleRepeat,
    PlayModeSequential,
    PlayModeLoop,
    PlayModeShuffle,
    PlayModeFollowCursor,
    PlayModeAutoSwitchList,

    // Volume.
    VolumeUp,
    VolumeDown,
    Mute,

    // Main-window visibility / window operations.
    ShowLyricWindow,
    ShowEqualizerWindow,
    ShowPlaylistWindow,
    ShowMusicWindow,
    FileProperties,
    MediaLibraryMode,
    MiniMode,
    RearrangeWindows,
    AlwaysOnTop,
    Options,

    // Visual effect submenu.
    VisualDreamStar,
    VisualSpectrum,
    VisualOscilloscope,
    VisualCover,
    VisualNone,
    ExitFullscreen,

    // Lyric window.
    LyricAdjust,
    LyricEarlierCurrent05,
    LyricLaterCurrent05,
    LyricEarlierFollowing05,
    LyricLaterFollowing05,
    LyricEarlierAll05,
    LyricLaterAll05,
    LyricAdjustAll,
    LyricMouseWheelAdjust,
    LyricOnlineSearch,
    LyricAssociate,
    LyricCopy,
    LyricUndo,
    LyricReload,
    LyricUpload,
    LyricEmbedToFile,
    LyricReadFromFile,
    LyricRemoveFromFile,
    LyricHorizontalScroll,
    LyricKaraokeMode,
    LyricTransparentBackground,
    LyricFadeCurrentLine,
    LyricSimplifiedToTraditional,
    LyricTraditionalToSimplified,
    LyricEncodingSystemDefault,
    LyricAlwaysOnTop,
    LyricFullscreen,
    LyricExitFullscreen,
    LyricOptions,

    // Desktop lyric.
    DesktopLyricPreset,
    DesktopLyricSingleLine,
    DesktopLyricDoubleLine,
    DesktopLyricAlwaysOnTop,
    DesktopLyricOnlineSearch,
    DesktopLyricBackgroundPenetrate,
    DesktopLyricLock,
    DesktopLyricReturnWindow,
    DesktopLyricOptions,
    FullscreenLyricOnly,
    FullscreenVisualOnly,
    FullscreenLyricVisual,

    // Equalizer.
    EqEnable,
    EqEnableDolby,
    EqPreset1,
    EqModifyPreset,
    EqModifyPreset1,
    EqOptions,

    // Playlist toolbar: 添加.
    PlaylistAddFiles,
    PlaylistAddFolder,
    PlaylistLocalSearch,
    PlaylistOnlineSearch,
    PlaylistAddUrl,

    // Playlist toolbar: 删除.
    PlaylistDeleteSelected,
    PlaylistDeleteDuplicates,
    PlaylistDeleteInvalid,
    PlaylistDeleteAll,
    PlaylistPhysicalDelete,

    // Playlist toolbar: 列表.
    PlaylistNew,
    PlaylistAddList,
    PlaylistOpenList,
    PlaylistSaveList,
    PlaylistDeleteList,
    PlaylistSaveAllLists,

    // Playlist toolbar: 排序.
    PlaylistSortDisplayTitle,
    PlaylistSortFileName,
    PlaylistSortPathName,
    PlaylistSortAlbum,
    PlaylistSortRating,
    PlaylistSortFileTime,
    PlaylistSortTrackNumber,
    PlaylistSortDuration,
    PlaylistSortRandom,

    // Playlist toolbar: 查找.
    PlaylistQuickLocate,
    PlaylistFindSong,
    PlaylistFindNext,

    // Playlist toolbar: 编辑.
    PlaylistCut,
    PlaylistCopy,
    PlaylistPaste,
    PlaylistMoveToList,
    PlaylistCopyToList,
    PlaylistSelectAll,
    PlaylistUnselectAll,
    PlaylistInvertSelection,

    // Playlist song-list context menu.
    PlaylistPlay,
    PlaylistFileProperties,
    PlaylistFreedbQuery,
    PlaylistRating1,
    PlaylistRating2,
    PlaylistRating3,
    PlaylistRating4,
    PlaylistRating5,
    PlaylistAllowMouseRating,
    PlaylistRemove,
    PlaylistPhysicalRemove,
    PlaylistConvertFormat,
    PlaylistScanReplayGain,
    PlaylistRemoveReplayGain,
    PlaylistRenameSongNameExt,
    PlaylistRenameArtistSongExt,
    PlaylistRenameSongArtistExt,
    PlaylistRenameCustom,
    PlaylistSendToFolder,
    PlaylistDownloadSong,
    PlaylistBrowseFile,
    PlaylistReportSong,
    PlaylistOptions,

    // Test-only actions: add/delete a fake item so the list-overflow / scrollbar
    // behaviour can be exercised without real media.
    PlaylistAddFakeItem,
    PlaylistDeleteFakeItem,

    // Playlist title-bar context menu.
    PlaylistTitleAddFiles,
    PlaylistTitleAddFolder,
    PlaylistTitleClear,

    // Playlist tabs context menu.
    PlaylistTabSwitch,
    PlaylistTabRename,
    PlaylistTabSortByName,
    PlaylistTabLoadFromFile,
    PlaylistTabSaveToFile,

    // Download manager.
    DownloadStart,
    DownloadPause,
    DownloadDeleteTask,
    DownloadSelectAll,
    DownloadPlaySong,
    DownloadAddToList,
    DownloadDeleteRecord,
    DownloadDeleteFile,
    DownloadRedownload,
    DownloadBrowseFile,
    DownloadSendToFolder,

    // Music-window / media library.
    MediaLoadFromFile,
    MediaSaveToFile,
    MediaFileProperties,
    MediaSaveList,
    MediaSelectAll,
    MediaDelete,
    MediaRefresh,
    MediaOptions,
};

struct MenuItem {
    enum class Kind {
        Action,
        Separator,
    };

    Kind kind = Kind::Action;
    MenuId id = MenuId::Invalid;
    std::string text;
    std::string shortcut;
    bool checkable = false;
    bool radio = false;
    std::vector<MenuItem> children;
};

using Menu = std::vector<MenuItem>;

// Implement this interface in Application/WindowManager to receive original
// TTPlayer menu commands. MenuManager currently only owns menu definitions;
// popup rendering and command dispatch are reserved for a later stage.
class MenuActionHandler {
public:
    virtual ~MenuActionHandler() = default;
    virtual void onMenuAction(MenuContext context, MenuId id) = 0;
};

class FontManager;
struct MenuPopup;

// SDL popup-window based menu presenter. Menu definitions are static;
// this class owns only presentation state (popup windows, hover state).
class MenuManager {
public:
    MenuManager();
    ~MenuManager();

    MenuManager(const MenuManager&) = delete;
    MenuManager& operator=(const MenuManager&) = delete;

    // Must be called once after WindowManager::fonts_ is initialised.
    // applyCursor, when provided, is used so X11 windows get the themed
    // system cursor immediately (SDL_CreateWindow otherwise exposes X11's
    // black core cursor). The bool requests a forced native rebind after a
    // popup has actually received pointer focus.
    void initialize(FontManager* fonts,
                    std::function<void(SDL_Window*, bool)> applyCursor = {});
    void shutdown();

    const Menu* findMenu(MenuContext context) const;
    const std::unordered_map<MenuContext, Menu>& menus() const { return menus_; }

    // Open a popup menu at parent-local coordinates. Presentation only;
    // item commands are forwarded to MenuActionHandler when one is set.
    void open(MenuContext context, int x, int y, SDL_Window* parent);
    void closeAll();
    bool isOpen() const { return root_ != nullptr; }

    // Returns true when the event was consumed by an open menu.
    bool handleEvent(const SDL_Event& e);
    void render();

    void setActionHandler(MenuActionHandler* handler) { handler_ = handler; }
    MenuActionHandler* actionHandler() const { return handler_; }

private:
    void createPopup(MenuPopup* parentPopup, SDL_Window* sdlParent,
                     int x, int y, const Menu& items, MenuContext context);
    void closeChildPopups(MenuPopup* popup);
    void activateItem(MenuPopup* popup, int row);
    void setHover(MenuPopup* popup, int row);
    MenuPopup* findPopup(SDL_WindowID windowId) const;
    void renderPopup(MenuPopup& popup);

    FontManager* fonts_ = nullptr;
    SDL_Cursor* cursor_ = nullptr;
    std::function<void(SDL_Window*, bool)> applyCursor_;
    std::unordered_map<MenuContext, Menu> menus_;
    MenuActionHandler* handler_ = nullptr;
    MenuPopup* root_ = nullptr;
    std::vector<std::unique_ptr<MenuPopup>> popups_;
};

}  // namespace tts
