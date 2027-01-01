#include "WireGuardClient.h"
#include <spdlog/spdlog.h>

namespace ghost::networking {

void WireGuardClient::Configure(
    const std::string& endpoint,
    const std::string& allowed_ips,
    const std::string& private_key,
    const std::string& peer_public_key,
    const std::string& preshared_key)
{
    endpoint_        = endpoint;
    allowed_ips_     = allowed_ips;
    private_key_     = private_key;
    peer_public_key_ = peer_public_key;
    preshared_key_   = preshared_key;
    configured_      = true;

    spdlog::info("WireGuardClient: configured for endpoint={} (full tunnel in Phase 7)",
                 endpoint);
}

void WireGuardClient::SetProxyUrl(const std::string& proxy_url) {
    proxy_url_  = proxy_url;
    configured_ = true;
}

std::string WireGuardClient::GetProxyUrl() const {
    return proxy_url_;
}

bool WireGuardClient::IsConfigured() const {
    return configured_;
}

} // namespace ghost::networking