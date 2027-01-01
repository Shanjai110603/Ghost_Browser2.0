#pragma once
#include <optional>
#include <string>
#include <string_view>

#include "core/tab_model.h"
#include "core/tor.h"

namespace ghost {

// Everything the toolbar can ask the browser to do.
enum class Command {
    None,
    Ready, Layout,
    NewTab, CloseTab, ActivateTab, MoveTab, ToggleMute, TabMenu, ReopenTab,
    Navigate, Back, Forward, Reload, HardReload, Stop,
    FocusAddress, FocusPage, Menu,
    OpenFind, Find, FindNext, FindPrevious, CloseFind,
    ZoomIn, ZoomOut, ZoomReset,
    NextTab, PreviousTab, TabByIndex, LastTab,
    AnswerPermission, FullScreen, Quit,
    Suggest, OpenUrl, OpenPage,
    LoadHistory, RemoveHistory, ClearData,
    LoadBookmarks, ToggleBookmark, EditBookmark, RemoveBookmark, ImportBookmarks, ExportBookmarks,
    LoadDownloads, DownloadAction, ClearDownloads,
    LoadSettings, SetSetting,
    SetProtection, UpdateLists,
    RestartTor, NewIdentity,
    LoadPasswords, SetVaultLock, UnlockVault, LockVault, DeleteVault,
    SavePassword, RemovePassword, ShowPassword, CopyPassword, FillPassword, GeneratePassword, FillNewPassword,
};

// What ClearData removes. Combined as bits.
enum ClearFlags : int { kClearHistory = 1, kClearDownloads = 2, kClearSiteData = 4, kClearCache = 8 };

struct UiMessage {
    Command command = Command::None;
    TabId tab = 0;  // 0 means the active tab
    uint32_t request = 0;
    int index = 0;
    int height = 0;
    int overlay = 0;  // extra height drawn over the page
    int flags = 0;    // ClearFlags
    bool allow = false;
    bool background = false;
    PageKind page = PageKind::NewTab;
    SecurityMode mode = SecurityMode::Normal;
    std::string text;
    std::string name;
    std::string secret{};  // a password; never logged
};

// Strict parser for messages from the toolbar page. Unknown commands, wrong
// types and out-of-range numbers are rejected.
std::optional<UiMessage> ParseUiMessage(std::string_view json);

// Keyboard shortcuts. `key` is a Windows virtual key code.
struct KeyChord {
    unsigned key = 0;
    bool ctrl = false, shift = false, alt = false;
};
std::optional<UiMessage> ShortcutFor(const KeyChord& chord);

struct PermissionPrompt {
    uint32_t request = 0;
    std::string origin;
    std::string kind;
    std::string detail{};  // file name for downloads
};

struct PasswordState {
    bool usable = false;  // on the page in front
    bool busy = false;
    bool uses_password = false;
    bool waiting = false;  // a login is saved once the vault opens
    std::string state = "none";  // or "locked", "open", "damaged"
    struct Match { uint32_t id; std::string username; };
    std::vector<Match> matches{};
};

struct UiState {
    const TabModel* model = nullptr;
    std::optional<PermissionPrompt> permission;
    int find_matches = 0;
    int find_active = 0;
    std::string protection_site{};  // empty when the active tab shows no website
    bool protection_on = true;
    TorStatus tor{};
    PasswordState passwords{};
    bool bookmarked = false;  // the active tab's address
    int downloads_active = 0;
    int downloads_percent = -1;  // -1 when unknown
};
// The full state message sent to the toolbar page.
std::string SerializeUiState(const UiState& state);

}  // namespace ghost
