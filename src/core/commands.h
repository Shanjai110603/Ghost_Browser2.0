#pragma once
#include <optional>
#include <string>
#include <string_view>

#include "core/tab_model.h"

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
};

struct UiMessage {
    Command command = Command::None;
    TabId tab = 0;  // 0 means the active tab
    uint32_t request = 0;
    int index = 0;
    int height = 0;
    bool allow = false;
    SecurityMode mode = SecurityMode::Normal;
    std::string text;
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
};

struct UiState {
    const TabModel* model = nullptr;
    std::optional<PermissionPrompt> permission;
    int find_matches = 0;
    int find_active = 0;
};
// The full state message sent to the toolbar page.
std::string SerializeUiState(const UiState& state);

}  // namespace ghost
