#pragma once
#include <span>
#include <string>
#include <string_view>

namespace ghost {

struct SearchEngine {
    std::string_view id, name, url;  // "%s" in the URL is replaced by the query
};
std::span<const SearchEngine> SearchEngines();

struct Settings {
    std::string search = "duckduckgo";
    bool restore_tabs = true;
    bool save_history = true;
    bool ask_download = false;
    bool block_ads = true;
    bool fingerprint = true;     // make device readings differ per site
    std::string dns = "quad9";   // or "cloudflare", or "system" for normal DNS
    std::string tor_bridge = "none";  // or "snowflake", "obfs4", "meek", "custom"
    std::string tor_bridge_lines;     // for "custom"
    bool save_passwords = true;  // offer to
    int vault_lock_minutes = 15;  // 0 locks only when the browser closes
    int history_days = 90;  // 0 keeps history until it is deleted by hand

    std::string_view SearchUrl() const;
};

// Changes one setting. Returns false, changing nothing, for unknown names or
// values. Used for both the settings page and the saved file.
bool ApplySetting(Settings& settings, std::string_view name, std::string_view value);

}  // namespace ghost
