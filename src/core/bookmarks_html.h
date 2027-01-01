#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ghost {

struct Bookmark {
    int64_t id = 0;
    std::string url;
    std::string title;
    std::string folder;  // "Work / Projects", or empty for the top level
};

inline constexpr size_t kMaxImportedBookmarks = 50000;

// Reads the bookmark file every major browser exports. Keeps only http and
// https addresses, so an imported file can't smuggle in scripts.
std::vector<Bookmark> ParseBookmarksHtml(std::string_view html);
std::string WriteBookmarksHtml(const std::vector<Bookmark>& bookmarks);

}  // namespace ghost
