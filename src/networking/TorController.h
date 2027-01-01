#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winsock2.h>

#include <atomic>
#include <filesystem>
#include <functional>
#include <string>
#include <thread>

namespace ghost::networking {

enum class TorBootstrapStatus : uint8_t {
    NOT_STARTED,
    STARTING,
    BOOTSTRAPPING,  // 1–99%
    READY,          // 100%
    FAILED,
    STOPPED,
};

class TorController {
public:
    TorController();
    ~TorController();

    // Start tor.exe and wait until it bootstraps.
    // data_dir: directory for Tor's state files (should be on a RAMDisk for TOR mode).
    // timeout_ms: maximum milliseconds to wait for 100% bootstrap.
    bool Start(const std::filesystem::path& tor_exe_path,
               const std::filesystem::path& data_dir,
               uint32_t timeout_ms = 60000);

    void Stop();

    bool                IsReady()             const;
    TorBootstrapStatus  GetStatus()           const;
    uint8_t             GetBootstrapPercent() const;
    uint16_t            GetSocksPort()        const { return socks_port_; }
    uint16_t            GetControlPort()      const { return control_port_; }

    // Returns "socks5h://127.0.0.1:{port}" — hostname resolution inside Tor.
    std::string GetSocksProxyUrl() const;

    // Returns a unique per-call SOCKS5 URL with random credentials.
    // Tor isolates circuits when different credentials are used (IsolateSOCKSAuth).
    std::string GetIsolatedSocksProxyUrl();

    // Send SIGNAL NEWNYM — ask Tor to build new circuits.
    // Rate-limited by Tor itself to once per 10 seconds.
    bool RequestNewCircuit();

    void SetStatusCallback(
        std::function<void(TorBootstrapStatus, uint8_t)> cb);

    TorController(const TorController&)            = delete;
    TorController& operator=(const TorController&) = delete;

private:
    bool SpawnTorProcess(const std::filesystem::path& tor_exe,
                         const std::filesystem::path& data_dir);
    bool ConnectControlPort();
    bool Authenticate();
    bool WaitForBootstrap(uint32_t timeout_ms);
    void ControlPortReader();
    void ProcessMonitor();
    bool SendControlCommand(const std::string& cmd, std::string* out = nullptr);
    bool RecvControlLine(std::string& out);

    HANDLE  tor_process_  = INVALID_HANDLE_VALUE;
    SOCKET  ctrl_sock_    = INVALID_SOCKET;
    uint16_t socks_port_   = 0;
    uint16_t control_port_ = 9051;

    std::atomic<TorBootstrapStatus> status_{TorBootstrapStatus::NOT_STARTED};
    std::atomic<uint8_t>            bootstrap_pct_{0};
    std::atomic<bool>               stop_flag_{false};

    std::thread ctrl_thread_;
    std::thread monitor_thread_;

    std::function<void(TorBootstrapStatus, uint8_t)> status_cb_;
    std::filesystem::path data_dir_;
};

} // namespace ghost::networking