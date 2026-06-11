#include "CloudAPIClient.h"
#include <spdlog/spdlog.h>
namespace ghost { namespace ai {
CloudAPIClient::CloudAPIClient() = default;
CloudAPIClient::~CloudAPIClient() = default;
bool CloudAPIClient::Initialize() { spdlog::info("CloudAPIClient initialized"); return true; }
void CloudAPIClient::Shutdown() { spdlog::info("CloudAPIClient shut down"); }
}}