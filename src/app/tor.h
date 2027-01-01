#pragma once
#include <windows.h>

#include <filesystem>
#include <functional>
#include <future>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "core/settings.h"
#include "core/tor.h"
#include "net/socks_proxy.h"
#include "net/tor_control.h"

namespace ghost::app {

class Handle {
public:
    Handle() = default;
    explicit Handle(HANDLE h) : handle_(h == INVALID_HANDLE_VALUE ? nullptr : h) {}
    Handle(Handle&& other) noexcept : handle_(std::exchange(other.handle_, nullptr)) {}
    Handle& operator=(Handle&& other) noexcept {
        std::swap(handle_, other.handle_);
        return *this;
    }
    ~Handle() { if (handle_) CloseHandle(handle_); }
    HANDLE get() const { return handle_; }
    explicit operator bool() const { return handle_ != nullptr; }

private:
    HANDLE handle_ = nullptr;
};

// A running tor.exe. It and everything it starts end with this object, even if
// the browser crashes.
struct TorProcess {
    std::string problem;  // not empty if Tor could not be started
    Handle files[2];      // keep the checked programs from being replaced
    Handle job, process;
};
// `programs` holds tor.exe and lyrebird.exe, `folder` is for Tor's own files.
// Both programs must be exactly the ones this browser was built with.
TorProcess LaunchTor(const std::filesystem::path& programs, const std::filesystem::path& folder, const std::string& config);

// Starts Tor when the first Tor tab opens and keeps every Tor tab on a circuit
// of its own. UI thread only.
class TorService {
public:
    using Post = std::function<void(std::function<void()>)>;  // as in Privacy
    // `changed` runs after every change of status().
    TorService(Post post, std::function<void()> changed);
    ~TorService();

    void Start(const Settings& settings);  // does nothing while Tor runs or starts
    void Stop();
    const TorStatus& status() const { return status_; }
    bool ready() const { return status_.state == TorStatus::State::Ready; }

    // One per browser process of a Tor tab. Refuses every connection unless Tor
    // is ready, so nothing can ever bypass it.
    class Circuit {
    public:
        std::wstring BrowserArguments() const;

    private:
        friend class TorService;
        net::SocksProxy proxy_;
        bool started_ = false;
        std::string user_, password_;
    };
    std::shared_ptr<Circuit> NewCircuit();
    void RenewCircuit(Circuit& circuit);
    // Nothing done from now on can be linked to earlier circuits.
    void NewIdentity();

    // Ends tor.exe the hard way, as a crash would.
    void KillForTest() { if (process_) TerminateProcess(process_->process.get(), 1); }

private:
    void Launched(TorProcess process);
    void Fail(std::string problem);
    void Route(Circuit& circuit);
    void RouteAll();

    Post post_;
    std::function<void()> changed_;
    TorStatus status_;
    unsigned run_ = 0;  // tells late events of an earlier start apart
    uint16_t port_ = 0;
    std::vector<std::weak_ptr<Circuit>> circuits_;
    std::shared_ptr<TorProcess> process_;
    std::unique_ptr<net::TorControl> control_;  // stops before the process
    std::future<void> launch_;
};

}  // namespace ghost::app
