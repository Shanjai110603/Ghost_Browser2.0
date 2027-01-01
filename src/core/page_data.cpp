#include "core/page_data.h"

#include <nlohmann/json.hpp>

#include "core/url.h"

namespace ghost {
namespace {
using nlohmann::json;
std::string Dump(const json& doc) { return doc.dump(-1, ' ', false, json::error_handler_t::replace); }
}  // namespace

std::string HistoryMessage(std::string_view query, size_t offset, const std::vector<HistoryEntry>& entries, bool more) {
    json items = json::array();
    for (const auto& e : entries) items.push_back({{"url", e.url}, {"title", e.title}, {"time", e.last_visit}});
    return Dump({{"type", "history"}, {"query", std::string(query)}, {"offset", offset}, {"items", items}, {"more", more}});
}

std::string BookmarksMessage(const std::vector<Bookmark>& bookmarks) {
    json items = json::array();
    for (const auto& b : bookmarks) items.push_back({{"id", b.id}, {"url", b.url}, {"title", b.title}, {"folder", b.folder}});
    return Dump({{"type", "bookmarks"}, {"items", items}});
}

std::string DownloadsMessage(const std::vector<Download>& downloads) {
    json items = json::array();
    for (const auto& d : downloads)
        items.push_back({{"id", d.id}, {"name", std::string(FileNameOf(d.path))}, {"from", url::OriginOf(d.url)}, {"mode", std::string(ModeName(d.mode))},
                         {"state", std::string(DownloadStateName(d.state))}, {"received", d.received}, {"total", d.total}, {"time", d.started}});
    return Dump({{"type", "downloads"}, {"items", items}});
}

std::string SettingsMessage(const Settings& s, const PrivacyStatus& privacy, std::string_view version) {
    json engines = json::array();
    for (const auto& e : SearchEngines()) engines.push_back({{"id", std::string(e.id)}, {"name", std::string(e.name)}});
    return Dump({{"type", "settings"}, {"engines", engines}, {"version", std::string(version)},
                 {"values", {{"search", s.search}, {"restoreTabs", s.restore_tabs}, {"saveHistory", s.save_history},
                             {"askDownload", s.ask_download}, {"blockAds", s.block_ads}, {"fingerprint", s.fingerprint}, {"dns", s.dns}, {"torBridge", s.tor_bridge}, {"torBridgeLines", s.tor_bridge_lines}, {"savePasswords", s.save_passwords}, {"vaultLockMinutes", std::to_string(s.vault_lock_minutes)}, {"historyDays", std::to_string(s.history_days)}}},
                 {"privacy", {{"listsUpdated", privacy.lists_updated}, {"rules", privacy.rules}, {"updating", privacy.updating}, {"dns", privacy.dns}}}});
}

static std::string CallScript(std::string_view source, const std::string& arguments) {
    while (source.ends_with('\n') || source.ends_with('\r')) source.remove_suffix(1);
    return std::string(source) + "(" + arguments + ");";
}
std::string HidingScript(std::string_view source, std::string_view css) { return CallScript(source, Dump(json(std::string(css)))); }
std::string FingerprintScript(std::string_view source, std::string_view key, const std::vector<std::string>& off_for) {
    return CallScript(source, Dump(json(std::string(key))) + "," + Dump(json(off_for)));
}

std::string SuggestionsMessage(std::string_view text, const std::vector<Suggestion>& suggestions) {
    json items = json::array();
    for (const auto& s : suggestions) items.push_back({{"url", s.url}, {"title", s.title}, {"bookmarked", s.bookmarked}});
    return Dump({{"type", "suggestions"}, {"text", std::string(text)}, {"items", items}});
}

std::string PasswordsMessage(const std::vector<PasswordRow>& rows) {
    json items = json::array();
    for (const auto& r : rows) items.push_back({{"id", r.id}, {"origin", r.origin}, {"username", r.username}, {"changed", r.changed}});
    return Dump({{"type", "passwords"}, {"items", items}});
}
std::string SecretMessage(std::string_view type, uint32_t id, std::string_view secret) { return Dump({{"type", std::string(type)}, {"id", id}, {"text", std::string(secret)}}); }

std::string NoticeMessage(std::string_view text) { return Dump({{"type", "notice"}, {"text", std::string(text)}}); }

}  // namespace ghost
