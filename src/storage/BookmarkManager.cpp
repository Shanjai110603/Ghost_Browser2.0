#include "BookmarkManager.h"
#include <spdlog/spdlog.h>
namespace ghost { namespace storage {
BookmarkManager::BookmarkManager() = default;
BookmarkManager::~BookmarkManager() = default;
bool BookmarkManager::Initialize(const std::string& profile_path) {
    spdlog::info("BookmarkManager initialized at {}", profile_path);
    return true;
}
void BookmarkManager::Shutdown() { spdlog::info("BookmarkManager shut down"); }
}}