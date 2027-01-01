#pragma once
#include <string>
#include <string_view>
#include <vector>

#include "core/store.h"

namespace ghost {

struct PrivacyStatus {
    int64_t lists_updated = 0;  // 0 for the lists that came with the browser
    size_t rules = 0;
    bool updating = false;
    std::string dns;  // "encrypted", "system", "restart", "proxy" or "fallback"
};

// Messages that fill the built-in pages.
std::string HistoryMessage(std::string_view query, size_t offset, const std::vector<HistoryEntry>& entries, bool more);
std::string BookmarksMessage(const std::vector<Bookmark>& bookmarks);
std::string DownloadsMessage(const std::vector<Download>& downloads);
std::string SettingsMessage(const Settings& settings, const PrivacyStatus& privacy, std::string_view version);
// Our scripts for web pages: the function in `source`, called with data.
std::string HidingScript(std::string_view source, std::string_view css);
std::string FingerprintScript(std::string_view source, std::string_view key, const std::vector<std::string>& off_for);
std::string SuggestionsMessage(std::string_view text, const std::vector<Suggestion>& items);
struct PasswordRow {
    uint32_t id;
    std::string origin, username;
    int64_t changed;
};
// Everything but the passwords, which are sent one at a time on request.
std::string PasswordsMessage(const std::vector<PasswordRow>& rows);
std::string SecretMessage(std::string_view type, uint32_t id, std::string_view secret);
std::string NoticeMessage(std::string_view text);

}  // namespace ghost
