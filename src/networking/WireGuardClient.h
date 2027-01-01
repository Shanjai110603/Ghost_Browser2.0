#pragma once
#include <string>

namespace ghost::networking {

class WireGuardClient {
public:
    WireGuardClient()  = default;
    ~WireGuardClient() = default;

    // Store tunnel configuration. Actual tunnel management is Phase 7.
    void Configure(const std::string& endpoint,
                   const std::string& allowed_ips,
                   const std::string& private_key,
                   const std::string& peer_public_key,
                   const std::string& preshared_key = "");

    // Returns the local SOCKS5 proxy URL for routing traffic through WireGuard.
    // Phase 7: this returns the actual wireguard-go SOCKS5 port.
    // Phase 5: returns the configured proxy_url if set, else empty.
    std::string GetProxyUrl() const;

    // Override: force a specific proxy URL (e.g., local wg-quick sets up a tun interface
    // and the user provides the SOCKS5 endpoint that routes over it).
    void SetProxyUrl(const std::string& proxy_url);

    bool IsConfigured() const;

private:
    std::string endpoint_;
    std::string allowed_ips_;
    std::string private_key_;
    std::string peer_public_key_;
    std::string preshared_key_;
    std::string proxy_url_;
    bool        configured_ = false;
};

} // namespace ghost::networking