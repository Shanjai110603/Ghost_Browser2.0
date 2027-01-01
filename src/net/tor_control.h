#pragma once
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <thread>

#include "core/tor.h"

namespace ghost::net {

// Talks to a Tor process that was just started: reports how far it is and when
// it can be used. Tor stops by itself when this object goes away.
class TorControl {
public:
    // All of these run on a background thread.
    struct Events {
        std::function<bool()> alive;  // whether the process still runs
        std::function<void(const TorBootstrap&)> progress;
        std::function<void(uint16_t socks_port)> ready;
        std::function<void()> lost;  // at most once, and never after destruction began
    };
    // `folder` is the folder Tor was started in.
    TorControl(std::filesystem::path folder, Events events);
    ~TorControl();
    TorControl(const TorControl&) = delete;
    TorControl& operator=(const TorControl&) = delete;

    // Forget circuits and lookups, so later connections can't be linked to
    // earlier ones.
    void NewIdentity() { new_identity_ = true; }

private:
    void Run();
    bool Talk(uint16_t port, const std::string& cookie);

    const std::filesystem::path folder_;
    const Events events_;
    std::atomic<bool> stop_{false}, new_identity_{false};
    std::thread thread_;
};

}  // namespace ghost::net
