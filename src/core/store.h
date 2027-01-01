#pragma once
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/bookmarks_html.h"
#include "core/download.h"
#include "core/settings.h"
#include "core/types.h"

struct sqlite3;

namespace ghost {

struct HistoryEntry {
    std::string url;
    std::string title;
    int64_t last_visit = 0;  // seconds since 1970
    int64_t visits = 0;
};
struct Suggestion {
    std::string url;
    std::string title;
    bool bookmarked = false;
};

// Everything the browser remembers, in one SQLite file. UI thread only.
//
// Every function that would record browsing takes the tab's mode and refuses
// private ones here, so no caller can leak a private tab by mistake.
class Store {
public:
    // A damaged file is moved aside and replaced. If nothing can be opened on
    // disk the store works in memory, so the browser still runs.
    static std::unique_ptr<Store> Open(const std::filesystem::path& file);
    ~Store();
    Store(const Store&) = delete;
    Store& operator=(const Store&) = delete;
    bool was_damaged() const { return damaged_; }
    bool in_memory() const { return in_memory_; }

    void RecordVisit(SecurityMode mode, const std::string& url, const std::string& title, int64_t now);
    void UpdateTitle(SecurityMode mode, const std::string& url, const std::string& title);
    std::vector<HistoryEntry> History(std::string_view query, size_t offset, size_t limit);
    void RemoveHistory(const std::string& url);
    void ClearHistory(int64_t since);  // 0 clears everything
    void ExpireHistory(int64_t now);   // applies the history_days setting
    std::vector<Suggestion> Suggest(std::string_view query, size_t limit);

    // Returns 0 if refused. A URL is bookmarked at most once.
    int64_t AddBookmark(SecurityMode mode, const Bookmark& bookmark);
    size_t ImportBookmarks(const std::vector<Bookmark>& bookmarks);  // returns how many were new
    bool EditBookmark(int64_t id, const std::string& title, const std::string& folder);
    void RemoveBookmark(int64_t id);
    std::optional<int64_t> FindBookmark(const std::string& url);
    std::vector<Bookmark> Bookmarks(size_t limit);

    int64_t AddDownload(const Download& download);  // returns the row, 0 if refused
    void UpdateDownload(const Download& download);
    void RemoveDownload(int64_t row);
    std::vector<Download> Downloads(size_t limit);  // newest first

    // Sites where the user switched protection off. Private tabs are refused.
    bool SetProtected(SecurityMode mode, const std::string& site, bool on);
    std::vector<std::string> UnprotectedSites();

    const Settings& settings() const { return settings_; }
    bool SetSetting(std::string_view name, std::string_view value);

private:
    Store() = default;
    bool OpenFile(const std::string& path);
    void LoadSettings();
    void Forget();  // makes sure deleted rows also leave the files

    sqlite3* db_ = nullptr;
    bool damaged_ = false;
    bool in_memory_ = false;
    Settings settings_;
};

}  // namespace ghost
