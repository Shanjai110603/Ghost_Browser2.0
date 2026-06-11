#include "RAMDiskManager.h"
#include <spdlog/spdlog.h>
namespace ghost { namespace memory {
RAMDiskManager::RAMDiskManager() = default;
RAMDiskManager::~RAMDiskManager() = default;
bool RAMDiskManager::Initialize() { spdlog::info("RAMDiskManager initialized"); return true; }
void RAMDiskManager::Shutdown() { spdlog::info("RAMDiskManager shut down"); }
}}