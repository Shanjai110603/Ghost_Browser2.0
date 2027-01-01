#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "core/dns.h"

namespace ghost::net {

// A SOCKS5 proxy on 127.0.0.1. Chromium hands it website names instead of
// looking them up itself, which is what makes encrypted DNS possible. It only
// passes bytes on: HTTPS stays encrypted between the page and the website.
class SocksProxy {
public:
    using Done = std::function<void(std::vector<dns::Address>)>;
    using Resolve = std::function<void(const std::string& host, Done done)>;

    // Looks names up with `resolve` and connects directly.
    explicit SocksProxy(Resolve resolve);

    // Passes everything to another SOCKS5 proxy, which is Tor, names included.
    // Never connects anywhere else: without a route every connection is refused.
    struct Route {
        uint16_t port = 0;
        std::string user, password;
    };
    SocksProxy();
    // Ends all open connections, so nothing continues on the old route.
    void SetRoute(std::optional<Route> route);
    ~SocksProxy();
    SocksProxy(const SocksProxy&) = delete;
    SocksProxy& operator=(const SocksProxy&) = delete;

    bool Start();
    uint16_t port() const { return port_; }

private:
    struct Loop;
    Resolve resolve_;
    std::shared_ptr<Loop> loop_;
    std::thread thread_;
    uint16_t port_ = 0;
};

}  // namespace ghost::net
