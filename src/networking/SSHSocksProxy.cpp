#include "SSHSocksProxy.h"
#include <winsock2.h>
#include <spdlog/spdlog.h>
#include <string>
#include <thread>
#include <chrono>

#pragma comment(lib, "ws2_32.lib")

namespace ghost::networking {

uint16_t SSHSocksProxy::FindFreePort() const {
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) return 49152;
    sockaddr_in a{};
    a.sin_family      = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    a.sin_port        = 0;
    bind(s, reinterpret_cast<sockaddr*>(&a), sizeof(a));
    int len = sizeof(a);
    getsockname(s, reinterpret_cast<sockaddr*>(&a), &len);
    uint16_t port = ntohs(a.sin_port);
    closesocket(s);
    return port;
}

void SSHSocksProxy::Configure(const std::string& host,
                               uint16_t           port,
                               const std::string& username,
                               const std::string& identity_file,
                               uint16_t           local_socks_port)
{
    host_             = host;
    remote_port_      = port;
    username_         = username;
    identity_file_    = identity_file;
    local_socks_port_ = (local_socks_port == 0) ? FindFreePort() : local_socks_port;
    spdlog::info("SSHSocksProxy: configured for {}@{}:{} -> local SOCKS5 port {}",
                 username, host, port, local_socks_port_);
}

bool SSHSocksProxy::Start() {
    if (host_.empty() || username_.empty()) {
        spdlog::error("SSHSocksProxy: not configured");
        return false;
    }
    if (local_socks_port_ == 0) local_socks_port_ = FindFreePort();

    // Build: ssh -D <local_port> -N -o StrictHostKeyChecking=accept-new
    //             -i <identity_file> -p <remote_port> <user>@<host>
    std::string cmd = "ssh"
        " -D " + std::to_string(local_socks_port_)
        + " -N"
        + " -o StrictHostKeyChecking=accept-new"
        + " -o BatchMode=yes"
        + " -o ServerAliveInterval=30"
        + " -o ServerAliveCountMax=3"
        + " -p " + std::to_string(remote_port_);

    if (!identity_file_.empty())
        cmd += " -i \"" + identity_file_ + "\"";

    cmd += " " + username_ + "@" + host_;

    STARTUPINFOA si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};

    std::string cmd_buf = cmd;
    BOOL ok = CreateProcessA(
        nullptr, cmd_buf.data(), nullptr, nullptr,
        FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);

    if (!ok) {
        spdlog::error("SSHSocksProxy: CreateProcessA failed: {}", GetLastError());
        return false;
    }

    ssh_process_ = pi.hProcess;
    CloseHandle(pi.hThread);
    running_ = true;

    spdlog::info("SSHSocksProxy: started (PID={}) SOCKS5 port={}",
                 pi.dwProcessId, local_socks_port_);

    monitor_thread_ = std::thread([this] { MonitorProcess(); });
    return true;
}

void SSHSocksProxy::MonitorProcess() {
    while (running_.load()) {
        if (WaitForSingleObject(ssh_process_, 2000) == WAIT_OBJECT_0) {
            if (!running_.load()) break;
            DWORD code = 0;
            GetExitCodeProcess(ssh_process_, &code);
            spdlog::warn("SSHSocksProxy: ssh.exe exited (code={})", code);
            running_ = false;
            break;
        }
    }
}

void SSHSocksProxy::Stop() {
    running_ = false;
    if (ssh_process_ != INVALID_HANDLE_VALUE) {
        TerminateProcess(ssh_process_, 0);
        WaitForSingleObject(ssh_process_, 2000);
        CloseHandle(ssh_process_);
        ssh_process_ = INVALID_HANDLE_VALUE;
    }
    if (monitor_thread_.joinable()) monitor_thread_.join();
    spdlog::info("SSHSocksProxy: stopped");
}

bool SSHSocksProxy::IsRunning() const {
    return running_.load();
}

std::string SSHSocksProxy::GetProxyUrl() const {
    if (!running_.load() || local_socks_port_ == 0) return {};
    return "socks5://127.0.0.1:" + std::to_string(local_socks_port_);
}

} // namespace ghost::networking