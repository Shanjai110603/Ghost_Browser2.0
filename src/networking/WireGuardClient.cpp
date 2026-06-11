#include "WireGuardClient.h"
#include <spdlog/spdlog.h>
namespace ghost { namespace networking {
WireGuardClient::WireGuardClient() = default;
WireGuardClient::~WireGuardClient() = default;
bool WireGuardClient::Initialize() { spdlog::info("WireGuardClient initialized"); return true; }
void WireGuardClient::Shutdown() { spdlog::info("WireGuardClient shut down"); }
}}