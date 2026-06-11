#include "NetworkEngine.h"
#include <spdlog/spdlog.h>
namespace ghost { namespace networking {
NetworkEngine::NetworkEngine() = default;
NetworkEngine::~NetworkEngine() = default;
bool NetworkEngine::Initialize() { spdlog::info("NetworkEngine initialized"); return true; }
void NetworkEngine::Shutdown() { spdlog::info("NetworkEngine shut down"); }
}}