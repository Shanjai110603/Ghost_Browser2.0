#include "SSHSocksProxy.h"
#include <spdlog/spdlog.h>
namespace ghost { namespace networking {
SSHSocksProxy::SSHSocksProxy() = default;
SSHSocksProxy::~SSHSocksProxy() = default;
bool SSHSocksProxy::Initialize() { spdlog::info("SSHSocksProxy initialized"); return true; }
void SSHSocksProxy::Shutdown() { spdlog::info("SSHSocksProxy shut down"); }
}}