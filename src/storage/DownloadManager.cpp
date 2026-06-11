#include "DownloadManager.h"
#include <spdlog/spdlog.h>
namespace ghost { namespace storage {
DownloadManager::DownloadManager() = default;
DownloadManager::~DownloadManager() = default;
bool DownloadManager::Initialize(const std::string& profile_path) {
    spdlog::info("DownloadManager initialized at {}", profile_path);
    return true;
}
void DownloadManager::Shutdown() { spdlog::info("DownloadManager shut down"); }
}}