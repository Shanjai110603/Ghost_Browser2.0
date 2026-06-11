#include "HistoryManager.h"
#include <spdlog/spdlog.h>
namespace ghost { namespace storage {
HistoryManager::HistoryManager() = default;
HistoryManager::~HistoryManager() = default;
bool HistoryManager::Initialize(const std::string& profile_path) {
    spdlog::info("HistoryManager initialized at {}", profile_path);
    return true;
}
void HistoryManager::Shutdown() { spdlog::info("HistoryManager shut down"); }
}}