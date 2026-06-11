#include "BlocklistEngine.h"
#include <spdlog/spdlog.h>
namespace ghost { namespace networking {
BlocklistEngine::BlocklistEngine() = default;
BlocklistEngine::~BlocklistEngine() = default;
bool BlocklistEngine::Initialize() { spdlog::info("BlocklistEngine initialized"); return true; }
void BlocklistEngine::Shutdown() { spdlog::info("BlocklistEngine shut down"); }
}}