#include "core/commands.h"

#include <limits>
#include <nlohmann/json.hpp>
#include <unordered_map>

#include "core/url.h"

namespace ghost {
namespace {

using nlohmann::json;
constexpr size_t kMaxText = 64 * 1024;
constexpr size_t kMaxMessage = 512 * 1024;

const std::unordered_map<std::string_view, Command>& Names() {
    static const std::unordered_map<std::string_view, Command> names = {
        {"ready", Command::Ready},
        {"layout", Command::Layout},
        {"newTab", Command::NewTab},
        {"closeTab", Command::CloseTab},
        {"activateTab", Command::ActivateTab},
        {"moveTab", Command::MoveTab},
        {"toggleMute", Command::ToggleMute},
        {"tabMenu", Command::TabMenu},
        {"navigate", Command::Navigate},
        {"back", Command::Back},
        {"forward", Command::Forward},
        {"reload", Command::Reload},
        {"stop", Command::Stop},
        {"focusPage", Command::FocusPage},
        {"menu", Command::Menu},
        {"find", Command::Find},
        {"findNext", Command::FindNext},
        {"findPrevious", Command::FindPrevious},
        {"closeFind", Command::CloseFind},
        {"zoomReset", Command::ZoomReset},
        {"answerPermission", Command::AnswerPermission},
        {"suggest", Command::Suggest},
        {"openUrl", Command::OpenUrl},
        {"openPage", Command::OpenPage},
        {"loadHistory", Command::LoadHistory},
        {"removeHistory", Command::RemoveHistory},
        {"clearData", Command::ClearData},
        {"loadBookmarks", Command::LoadBookmarks},
        {"toggleBookmark", Command::ToggleBookmark},
        {"editBookmark", Command::EditBookmark},
        {"removeBookmark", Command::RemoveBookmark},
        {"importBookmarks", Command::ImportBookmarks},
        {"exportBookmarks", Command::ExportBookmarks},
        {"loadDownloads", Command::LoadDownloads},
        {"downloadAction", Command::DownloadAction},
        {"clearDownloads", Command::ClearDownloads},
        {"loadSettings", Command::LoadSettings},
        {"setSetting", Command::SetSetting},
        {"setProtection", Command::SetProtection},
        {"updateLists", Command::UpdateLists},
        {"restartTor", Command::RestartTor},
        {"newIdentity", Command::NewIdentity},
        {"loadPasswords", Command::LoadPasswords},
        {"setVaultLock", Command::SetVaultLock},
        {"unlockVault", Command::UnlockVault},
        {"lockVault", Command::LockVault},
        {"deleteVault", Command::DeleteVault},
        {"savePassword", Command::SavePassword},
        {"removePassword", Command::RemovePassword},
        {"showPassword", Command::ShowPassword},
        {"copyPassword", Command::CopyPassword},
        {"fillPassword", Command::FillPassword},
        {"generatePassword", Command::GeneratePassword},
        {"fillNewPassword", Command::FillNewPassword},
    };
    return names;
}

bool ReadInt(const json& doc, const char* key, int64_t min, int64_t max, int64_t& out) {
    const auto it = doc.find(key);
    if (it == doc.end() || !it->is_number_integer()) return false;
    if (it->is_number_unsigned() && it->get<uint64_t>() > static_cast<uint64_t>(max)) return false;
    const auto value = it->get<int64_t>();
    if (value < min || value > max) return false;
    out = value;
    return true;
}

bool ReadText(const json& doc, const char* key, std::string& out) {
    const auto it = doc.find(key);
    if (it == doc.end() || !it->is_string()) return false;
    out = it->get<std::string>();
    return out.size() <= kMaxText;
}

bool ReadBool(const json& doc, const char* key, bool& out) {
    const auto it = doc.find(key);
    if (it == doc.end() || !it->is_boolean()) return false;
    out = it->get<bool>();
    return true;
}

UiMessage Make(Command command, int index = 0) {
    UiMessage m;
    m.command = command;
    m.index = index;
    return m;
}
UiMessage MakePage(PageKind page) {
    auto m = Make(Command::OpenPage);
    m.page = page;
    return m;
}

}  // namespace

std::optional<UiMessage> ParseUiMessage(std::string_view text) {
    if (text.size() > kMaxMessage) return std::nullopt;
    const auto doc = json::parse(text, nullptr, false);
    if (!doc.is_object()) return std::nullopt;
    const auto name = doc.find("cmd");
    if (name == doc.end() || !name->is_string()) return std::nullopt;
    const auto found = Names().find(name->get_ref<const std::string&>());
    if (found == Names().end()) return std::nullopt;

    UiMessage msg;
    msg.command = found->second;
    constexpr int64_t kMaxId = std::numeric_limits<uint32_t>::max();
    int64_t n = 0;

    switch (msg.command) {
        case Command::CloseTab:
        case Command::ActivateTab:
        case Command::ToggleMute:
        case Command::TabMenu:
        case Command::MoveTab:
            if (!ReadInt(doc, "tab", 1, kMaxId, n)) return std::nullopt;
            msg.tab = static_cast<TabId>(n);
            if (msg.command == Command::MoveTab) {
                if (!ReadInt(doc, "index", 0, static_cast<int64_t>(kMaxTabs), n)) return std::nullopt;
                msg.index = static_cast<int>(n);
            }
            break;
        case Command::NewTab: {
            const auto mode = doc.find("mode");
            if (mode == doc.end() || !mode->is_string()) return std::nullopt;
            const auto parsed = ParseMode(mode->get_ref<const std::string&>());
            if (!parsed) return std::nullopt;
            msg.mode = *parsed;
            break;
        }
        case Command::Navigate:
        case Command::Find:
        case Command::Suggest:
        case Command::RemoveHistory:
            if (!ReadText(doc, "text", msg.text)) return std::nullopt;
            break;
        case Command::OpenUrl:
            if (!ReadText(doc, "text", msg.text) || !url::IsWebUrl(msg.text) || !ReadBool(doc, "background", msg.background)) return std::nullopt;
            break;
        case Command::OpenPage: {
            if (!ReadText(doc, "name", msg.name)) return std::nullopt;
            const auto page = ParseBuiltInPage(msg.name);
            if (!page) return std::nullopt;
            msg.page = *page;
            break;
        }
        case Command::LoadHistory:
            if (!ReadText(doc, "text", msg.text) || !ReadInt(doc, "index", 0, 1000000, n)) return std::nullopt;
            msg.index = static_cast<int>(n);
            break;
        case Command::LoadBookmarks:
            if (!ReadInt(doc, "index", 1, 100000, n)) return std::nullopt;  // how many
            msg.index = static_cast<int>(n);
            break;
        case Command::ClearData: {
            if (!ReadInt(doc, "hours", 0, 24 * 366, n)) return std::nullopt;  // 0 means everything
            msg.index = static_cast<int>(n);
            bool history = false, downloads = false, site_data = false, cache = false;
            if (!ReadBool(doc, "history", history) || !ReadBool(doc, "downloads", downloads) || !ReadBool(doc, "siteData", site_data) || !ReadBool(doc, "cache", cache))
                return std::nullopt;
            msg.flags = (history ? kClearHistory : 0) | (downloads ? kClearDownloads : 0) | (site_data ? kClearSiteData : 0) | (cache ? kClearCache : 0);
            break;
        }
        case Command::EditBookmark:
            if (!ReadText(doc, "text", msg.text) || !ReadText(doc, "name", msg.name)) return std::nullopt;
            [[fallthrough]];
        case Command::RemoveBookmark:
        case Command::RemovePassword:
        case Command::ShowPassword:
        case Command::FillPassword:
            if (!ReadInt(doc, "request", 1, kMaxId, n)) return std::nullopt;
            msg.request = static_cast<uint32_t>(n);
            break;
        case Command::DownloadAction:
            if (!ReadText(doc, "name", msg.name) || !ReadInt(doc, "request", 1, kMaxId, n)) return std::nullopt;
            msg.request = static_cast<uint32_t>(n);
            break;
        case Command::SetSetting:
            if (!ReadText(doc, "name", msg.name) || !ReadText(doc, "text", msg.text)) return std::nullopt;
            break;
        case Command::SetVaultLock:
        case Command::UnlockVault:
            if (!ReadText(doc, "secret", msg.secret)) return std::nullopt;  // empty for Windows
            break;
        case Command::FillNewPassword:
            if (!ReadText(doc, "secret", msg.secret) || msg.secret.empty()) return std::nullopt;
            break;
        case Command::CopyPassword:  // a saved one, or one that was just generated
            if (!ReadInt(doc, "request", 0, kMaxId, n) || !ReadText(doc, "secret", msg.secret)) return std::nullopt;
            msg.request = static_cast<uint32_t>(n);
            break;
        case Command::SavePassword:
            if (!ReadInt(doc, "request", 0, kMaxId, n) || !ReadText(doc, "text", msg.text) || !ReadText(doc, "name", msg.name) || !ReadText(doc, "secret", msg.secret)) return std::nullopt;
            msg.request = static_cast<uint32_t>(n);
            break;
        case Command::GeneratePassword:
            if (!ReadInt(doc, "index", 8, 128, n) || !ReadBool(doc, "allow", msg.allow)) return std::nullopt;
            msg.index = static_cast<int>(n);
            break;
        case Command::SetProtection:
            // The site is named, so a click can't hit a page that just changed.
            if (!ReadText(doc, "text", msg.text) || msg.text.empty() || !ReadBool(doc, "allow", msg.allow)) return std::nullopt;
            break;
        case Command::Layout:
            if (!ReadInt(doc, "height", 0, 2000, n)) return std::nullopt;
            msg.height = static_cast<int>(n);
            if (!ReadInt(doc, "overlay", 0, 2000, n)) return std::nullopt;
            msg.overlay = static_cast<int>(n);
            break;
        case Command::AnswerPermission: {
            if (!ReadInt(doc, "request", 1, kMaxId, n)) return std::nullopt;
            msg.request = static_cast<uint32_t>(n);
            const auto allow = doc.find("allow");
            if (allow == doc.end() || !allow->is_boolean()) return std::nullopt;
            msg.allow = allow->get<bool>();
            break;
        }
        default:
            break;
    }
    return msg;
}

std::optional<UiMessage> ShortcutFor(const KeyChord& k) {
    constexpr unsigned kTab = 0x09, kF4 = 0x73, kF5 = 0x74, kF6 = 0x75, kF11 = 0x7A;
    constexpr unsigned kLeft = 0x25, kRight = 0x27, kPageUp = 0x21, kPageDown = 0x22;
    constexpr unsigned kPlus = 0xBB, kMinus = 0xBD, kNumPlus = 0x6B, kNumMinus = 0x6D, kNum0 = 0x60;

    if (k.ctrl && k.alt) return std::nullopt;  // AltGr types characters
    if (k.alt) {
        if (k.key == kLeft) return Make(Command::Back);
        if (k.key == kRight) return Make(Command::Forward);
        if (k.key == 'D') return Make(Command::FocusAddress);
        return std::nullopt;
    }
    if (k.ctrl && k.shift) {
        if (k.key == 'T') return Make(Command::ReopenTab);
        if (k.key == 'R') return Make(Command::HardReload);
        if (k.key == kTab) return Make(Command::PreviousTab);
        if (k.key == 'N') {  // Stealth tab
            auto m = Make(Command::NewTab);
            m.mode = SecurityMode::Stealth;
            return m;
        }
        if (k.key == kPlus) return Make(Command::ZoomIn);
        if (k.key == 'U') return Make(Command::NewIdentity);
        if (k.key == 'O') return MakePage(PageKind::Bookmarks);
        return std::nullopt;
    }
    if (k.ctrl) {
        if (k.key >= '1' && k.key <= '8') return Make(Command::TabByIndex, static_cast<int>(k.key - '1'));
        switch (k.key) {
            case '9': return Make(Command::LastTab);
            case '0': case kNum0: return Make(Command::ZoomReset);
            case 'T': return Make(Command::NewTab);
            case 'W': case kF4: return Make(Command::CloseTab);
            case 'L': return Make(Command::FocusAddress);
            case 'R': return Make(Command::Reload);
            case 'F': return Make(Command::OpenFind);
            case 'D': return Make(Command::ToggleBookmark);
            case 'H': return MakePage(PageKind::History);
            case 'J': return MakePage(PageKind::Downloads);
            case kTab: case kPageDown: return Make(Command::NextTab);
            case kPageUp: return Make(Command::PreviousTab);
            case kPlus: case kNumPlus: return Make(Command::ZoomIn);
            case kMinus: case kNumMinus: return Make(Command::ZoomOut);
            case kF5: return Make(Command::HardReload);
            default: return std::nullopt;
        }
    }
    if (k.key == kF5) return Make(k.shift ? Command::HardReload : Command::Reload);
    if (!k.shift && k.key == kF6) return Make(Command::FocusAddress);
    if (!k.shift && k.key == kF11) return Make(Command::FullScreen);
    return std::nullopt;
}

std::string SerializeUiState(const UiState& state) {
    json tabs = json::array();
    for (const auto& t : state.model->tabs()) {
        tabs.push_back({
            {"id", t.id},
            {"mode", std::string(ModeName(t.mode))},
            {"page", std::string(PageKindName(t.page))},
            {"url", t.url},
            {"host", url::HostOf(t.url)},
            {"title", t.title},
            {"favicon", t.favicon},
            {"security", std::string(SecurityName(t.security))},
            {"loading", t.loading},
            {"canGoBack", t.can_go_back},
            {"canGoForward", t.can_go_forward},
            {"audible", t.audible},
            {"muted", t.muted},
            {"zoom", t.zoom_percent},
            {"blocked", t.blocked},
        });
    }
    json matches = json::array();
    for (const auto& m : state.passwords.matches) matches.push_back({{"id", m.id}, {"username", m.username}});
    json doc = {{"type", "state"},
                {"tabs", tabs},
                {"active", state.model->active_id()},
                {"permission", nullptr},
                {"find", {{"matches", state.find_matches}, {"active", state.find_active}}},
                {"protection", {{"site", state.protection_site}, {"on", state.protection_on}}},
                {"tor", {{"state", std::string(TorStateName(state.tor.state))}, {"progress", state.tor.progress}, {"summary", state.tor.summary}, {"problem", state.tor.problem}}},
                {"passwords", {{"usable", state.passwords.usable}, {"busy", state.passwords.busy}, {"usesPassword", state.passwords.uses_password}, {"waiting", state.passwords.waiting}, {"state", state.passwords.state}, {"matches", matches}}},
                {"bookmarked", state.bookmarked},
                {"downloads", {{"active", state.downloads_active}, {"percent", state.downloads_percent}}}};
    if (state.permission)
        doc["permission"] = {{"request", state.permission->request},
                             {"origin", state.permission->origin},
                             {"kind", state.permission->kind},
                             {"detail", state.permission->detail}};
    return doc.dump(-1, ' ', false, json::error_handler_t::replace);
}

}  // namespace ghost
