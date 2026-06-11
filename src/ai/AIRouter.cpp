#include "AIRouter.h"
#include <spdlog/spdlog.h>
namespace ghost { namespace ai {
AIRouter::AIRouter() = default;
AIRouter::~AIRouter() = default;
bool AIRouter::Initialize() { spdlog::info("AIRouter initialized"); return true; }
void AIRouter::Shutdown() { spdlog::info("AIRouter shut down"); }
}}