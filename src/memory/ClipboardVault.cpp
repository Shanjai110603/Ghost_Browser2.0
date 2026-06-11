#include "ClipboardVault.h"
#include <spdlog/spdlog.h>
namespace ghost { namespace memory {
ClipboardVault::ClipboardVault() = default;
ClipboardVault::~ClipboardVault() = default;
bool ClipboardVault::Initialize() { spdlog::info("ClipboardVault initialized"); return true; }
void ClipboardVault::Shutdown() { spdlog::info("ClipboardVault shut down"); }
}}