#pragma once
#include <cstdint>
#include <functional>
#include <memory>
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

    explicit SocksProxy(Resolve resolve);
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
