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

std::string SettingsMessage(const Settings& s, std::string_view version) {
    json engines = json::array();
    for (const auto& e : SearchEngines()) engines.push_back({{"id", std::string(e.id)}, {"name", std::string(e.name)}});
    return Dump({{"type", "settings"}, {"engines", engines}, {"version", std::string(version)},
                 {"values", {{"search", s.search}, {"restoreTabs", s.restore_tabs}, {"saveHistory", s.save_history},
                             {"askDownload", s.ask_download}, {"historyDays", std::to_string(s.history_days)}}}});
}

std::string SuggestionsMessage(std::string_view text, const std::vector<Suggestion>& suggestions) {
    json items = json::array();
    for (const auto& s : suggestions) items.push_back({{"url", s.url}, {"title", s.title}, {"bookmarked", s.bookmarked}});
    return Dump({{"type", "suggestions"}, {"text", std::string(text)}, {"items", items}});
}

std::string NoticeMessage(std::string_view text) { return Dump({{"type", "notice"}, {"text", std::string(text)}}); }

}  // namespace ghost
