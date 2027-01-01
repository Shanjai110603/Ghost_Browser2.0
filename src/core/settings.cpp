#include "core/settings.h"

#include "core/tor.h"

namespace ghost {
namespace {
constexpr SearchEngine kEngines[] = {
    {"duckduckgo", "DuckDuckGo", "https://duckduckgo.com/?q=%s"},
    {"brave", "Brave Search", "https://search.brave.com/search?q=%s"},
    {"startpage", "Startpage", "https://www.startpage.com/sp/search?query=%s"},
    {"google", "Google", "https://www.google.com/search?q=%s"},
    {"bing", "Bing", "https://www.bing.com/search?q=%s"},
};
bool SetBool(bool& out, std::string_view value) {
    if (value != "true" && value != "false") return false;
    out = value == "true";
    return true;
}
}  // namespace

std::span<const SearchEngine> SearchEngines() { return kEngines; }

std::string_view Settings::SearchUrl() const {
    for (const auto& e : kEngines)
        if (e.id == search) return e.url;
    return kEngines[0].url;
}

bool ApplySetting(Settings& s, std::string_view name, std::string_view value) {
    if (name == "restoreTabs") return SetBool(s.restore_tabs, value);
    if (name == "saveHistory") return SetBool(s.save_history, value);
    if (name == "askDownload") return SetBool(s.ask_download, value);
    if (name == "blockAds") return SetBool(s.block_ads, value);
    if (name == "savePasswords") return SetBool(s.save_passwords, value);
    if (name == "fingerprint") return SetBool(s.fingerprint, value);
    if (name == "dns") {
        if (value != "quad9" && value != "cloudflare" && value != "system") return false;
        s.dns = value;
        return true;
    }
    if (name == "torBridge") {
        for (const std::string_view kind : {"none", "snowflake", "obfs4", "meek", "custom"}) {
            if (value != kind) continue;
            s.tor_bridge = value;
            return true;
        }
        return false;
    }
    if (name == "torBridgeLines") {
        if (!ParseBridges(value)) return false;
        s.tor_bridge_lines = value;
        return true;
    }
    if (name == "search") {
        for (const auto& e : kEngines) {
            if (e.id != value) continue;
            s.search = value;
            return true;
        }
    }
    if (name == "vaultLockMinutes") {
        for (const int minutes : {0, 1, 5, 15, 60}) {
            if (value != std::to_string(minutes)) continue;
            s.vault_lock_minutes = minutes;
            return true;
        }
    }
    if (name == "historyDays") {
        for (const int days : {0, 7, 30, 90, 365}) {
            if (value != std::to_string(days)) continue;
            s.history_days = days;
            return true;
        }
    }
    return false;
}

}  // namespace ghost
