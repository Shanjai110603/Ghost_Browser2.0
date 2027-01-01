#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <atomic>
#include <string>
#include <thread>

namespace ghost::networking {

class SSHSocksProxy {
public:
    SSHSocksProxy()  = default;
    ~SSHSocksProxy() = default;

    // Configure connection parameters.
    void Configure(const std::string& host,
                   uint16_t           port,
                   const std::string& username,
                   const std::string& identity_file,
                   uint16_t           local_socks_port = 0); // 0 = auto-assign

    // Spawn ssh.exe -D <local_port> -N ...
    // Returns true if the process starts (does not guarantee successful auth).
    bool Start();

    void Stop();

    bool     IsRunning()    const;
    uint16_t GetSocksPort() const { return local_socks_port_; }

    // Returns "socks5://127.0.0.1:{port}" or empty if not running.
    std::string GetProxyUrl() const;

    SSHSocksProxy(const SSHSocksProxy&)            = delete;
    SSHSocksProxy& operator=(const SSHSocksProxy&) = delete;

private:
    void MonitorProcess();
    uint16_t FindFreePort() const;

    std::string host_;
    uint16_t    remote_port_    = 22;
    std::string username_;
    std::string identity_file_;
    uint16_t    local_socks_port_ = 0;

    HANDLE              ssh_process_ = INVALID_HANDLE_VALUE;
    std::atomic<bool>   running_{false};
    std::thread         monitor_thread_;
};

} // namespace ghost::networking