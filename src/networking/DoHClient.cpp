#include "DoHClient.h"
#include <spdlog/spdlog.h>
namespace ghost { namespace networking {
DoHClient::DoHClient() = default;
DoHClient::~DoHClient() = default;
bool DoHClient::Initialize() { spdlog::info("DoHClient initialized"); return true; }
void DoHClient::Shutdown() { spdlog::info("DoHClient shut down"); }
}}