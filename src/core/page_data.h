#pragma once
#include <string>
#include <string_view>
#include <vector>

#include "core/store.h"

namespace ghost {

// Messages that fill the built-in pages.
std::string HistoryMessage(std::string_view query, size_t offset, const std::vector<HistoryEntry>& entries, bool more);
std::string BookmarksMessage(const std::vector<Bookmark>& bookmarks);
std::string DownloadsMessage(const std::vector<Download>& downloads);
std::string SettingsMessage(const Settings& settings, std::string_view version);
std::string SuggestionsMessage(std::string_view text, const std::vector<Suggestion>& items);
std::string NoticeMessage(std::string_view text);

}  // namespace ghost
