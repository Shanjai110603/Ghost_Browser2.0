#include "TorController.h"
#include <spdlog/spdlog.h>
namespace ghost { namespace networking {
TorController::TorController() = default;
TorController::~TorController() = default;
bool TorController::Initialize() { spdlog::info("TorController initialized"); return true; }
void TorController::Shutdown() { spdlog::info("TorController shut down"); }
}}