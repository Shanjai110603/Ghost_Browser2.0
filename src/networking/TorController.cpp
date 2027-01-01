#include "TorController.h"

#include <bcrypt.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "ws2_32.lib")

namespace ghost::networking {

// ─── Lifecycle ────────────────────────────────────────────────────────────────

TorController::TorController() {
    WSADATA wsa{};
    WSAStartup(MAKEWORD(2, 2), &wsa);
}

TorController::~TorController() {
    Stop();
    WSACleanup();
}

// ─── Start ────────────────────────────────────────────────────────────────────

bool TorController::Start(const std::filesystem::path& tor_exe,
                          const std::filesystem::path& data_dir,
                          uint32_t timeout_ms)
{
    stop_flag_ = false;
    status_    = TorBootstrapStatus::STARTING;
    data_dir_  = data_dir;

    // Pick a free SOCKS port by binding to port 0 and reading back
    {
        SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (s != INVALID_SOCKET) {
            sockaddr_in a{};
            a.sin_family      = AF_INET;
            a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            a.sin_port        = 0;
            if (bind(s, reinterpret_cast<sockaddr*>(&a), sizeof(a)) == 0) {
                int len = sizeof(a);
                getsockname(s, reinterpret_cast<sockaddr*>(&a), &len);
                socks_port_ = ntohs(a.sin_port);
            }
            closesocket(s);
        }
        if (socks_port_ == 0) socks_port_ = 9150; // fallback
    }

    std::filesystem::create_directories(data_dir);

    if (!SpawnTorProcess(tor_exe, data_dir)) {
        status_ = TorBootstrapStatus::FAILED;
        return false;
    }

    // Wait for cookie file (written when Tor binds the control port)
    auto cookie_path = data_dir / "control_auth_cookie";
    auto deadline    = std::chrono::steady_clock::now()
                       + std::chrono::milliseconds(timeout_ms);

    while (!std::filesystem::exists(cookie_path)) {
        if (std::chrono::steady_clock::now() > deadline || stop_flag_.load()) {
            spdlog::error("TorController: timed out waiting for auth cookie");
            Stop();
            status_ = TorBootstrapStatus::FAILED;
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
    }

    if (!ConnectControlPort() || !Authenticate()) {
        Stop();
        status_ = TorBootstrapStatus::FAILED;
        return false;
    }

    status_ = TorBootstrapStatus::BOOTSTRAPPING;

    // Subscribe to events and start async reader
    SendControlCommand("SETEVENTS STATUS_CLIENT CIRC\r\n");
    ctrl_thread_ = std::thread([this] { ControlPortReader(); });

    // Query current bootstrap progress in case Tor is already up
    std::string info;
    SendControlCommand("GETINFO status/bootstrap-phase\r\n", &info);
    // Parse any PROGRESS= in the response
    {
        auto p = info.find("PROGRESS=");
        if (p != std::string::npos) {
            int pct = std::stoi(info.substr(p + 9));
            bootstrap_pct_ = static_cast<uint8_t>(pct);
            if (pct >= 100) status_ = TorBootstrapStatus::READY;
        }
    }

    return WaitForBootstrap(timeout_ms);
}

// ─── SpawnTorProcess ──────────────────────────────────────────────────────────

bool TorController::SpawnTorProcess(const std::filesystem::path& tor_exe,
                                    const std::filesystem::path& data_dir)
{
    // Build command line
    std::wstring cmd = L"\"" + tor_exe.wstring() + L"\""
        + L" --SocksPort "      + std::to_wstring(socks_port_)
        + L" --ControlPort "    + std::to_wstring(control_port_)
        + L" --CookieAuthentication 1"
        + L" --CookieAuthFileGroupReadable 0"
        + L" --DataDirectory \"" + data_dir.wstring() + L"\""
        + L" --PublishServerDescriptor 0"
        + L" --ExitPolicyRejectPrivate 1"
        + L" --IsolateSOCKSAuth 1"
        + L" --StrictNodes 0";

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags    = STARTF_USESTDHANDLES;
    si.hStdInput  = INVALID_HANDLE_VALUE;
    si.hStdOutput = INVALID_HANDLE_VALUE;
    si.hStdError  = INVALID_HANDLE_VALUE;

    PROCESS_INFORMATION pi{};
    BOOL ok = CreateProcessW(
        nullptr, cmd.data(), nullptr, nullptr,
        FALSE, CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP,
        nullptr, nullptr, &si, &pi);

    if (!ok) {
        spdlog::error("TorController: CreateProcessW failed: {}", GetLastError());
        return false;
    }

    tor_process_ = pi.hProcess;
    CloseHandle(pi.hThread);
    spdlog::info("TorController: tor.exe PID={}, SOCKS5={}", pi.dwProcessId, socks_port_);

    monitor_thread_ = std::thread([this] { ProcessMonitor(); });
    return true;
}

// ─── ConnectControlPort ───────────────────────────────────────────────────────

bool TorController::ConnectControlPort() {
    for (int i = 0; i < 60; i++) { // retry 60 × 500ms = 30 seconds
        SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (s == INVALID_SOCKET) break;

        sockaddr_in addr{};
        addr.sin_family      = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port        = htons(control_port_);

        if (connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0) {
            ctrl_sock_ = s;
            spdlog::debug("TorController: connected to control port {}", control_port_);
            return true;
        }
        closesocket(s);
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
    }
    spdlog::error("TorController: failed to connect to control port {}", control_port_);
    return false;
}

// ─── Authenticate ────────────────────────────────────────────────────────────

bool TorController::Authenticate() {
    auto cookie_path = data_dir_ / "control_auth_cookie";
    std::ifstream f(cookie_path, std::ios::binary);
    if (!f) {
        spdlog::error("TorController: cannot read auth cookie: {}", cookie_path.string());
        return false;
    }

    std::vector<uint8_t> cookie(
        std::istreambuf_iterator<char>(f),
        std::istreambuf_iterator<char>());

    std::string hex; hex.reserve(cookie.size() * 2);
    for (uint8_t b : cookie) {
        char buf[3];
        snprintf(buf, sizeof(buf), "%02x", b);
        hex += buf;
    }

    std::string resp;
    if (!SendControlCommand("AUTHENTICATE " + hex + "\r\n", &resp)) return false;

    if (resp.find("250 OK") == std::string::npos) {
        spdlog::error("TorController: AUTHENTICATE rejected: {}", resp);
        return false;
    }
    spdlog::info("TorController: authenticated");
    return true;
}

// ─── SendControlCommand ───────────────────────────────────────────────────────

bool TorController::SendControlCommand(const std::string& cmd, std::string* out) {
    if (ctrl_sock_ == INVALID_SOCKET) return false;

    if (send(ctrl_sock_, cmd.c_str(), static_cast<int>(cmd.size()), 0) <= 0)
        return false;

    if (!out) return true;

    out->clear();
    char buf[4096];
    while (true) {
        int n = recv(ctrl_sock_, buf, static_cast<int>(sizeof(buf)) - 1, 0);
        if (n <= 0) break;
        buf[n] = '\0';
        *out += buf;
        // Stop reading when we see a final response line (3-digit code + ' ')
        auto nl = out->rfind('\n');
        size_t check = (nl == std::string::npos || nl < 3) ? 0 : nl - 3;
        bool final_line = false;
        for (size_t p = check; p + 3 < out->size(); p++) {
            if (std::isdigit(static_cast<unsigned char>((*out)[p]))   &&
                std::isdigit(static_cast<unsigned char>((*out)[p+1])) &&
                std::isdigit(static_cast<unsigned char>((*out)[p+2])) &&
                (*out)[p+3] == ' ') {
                final_line = true; break;
            }
        }
        if (final_line) break;
    }
    return true;
}

// ─── WaitForBootstrap ────────────────────────────────────────────────────────

bool TorController::WaitForBootstrap(uint32_t timeout_ms) {
    auto deadline = std::chrono::steady_clock::now()
                    + std::chrono::milliseconds(timeout_ms);

    while (std::chrono::steady_clock::now() < deadline) {
        auto s = status_.load();
        if (s == TorBootstrapStatus::READY)  return true;
        if (s == TorBootstrapStatus::FAILED) return false;
        if (stop_flag_.load())               return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
    }

    spdlog::error("TorController: bootstrap timed out at {}%", bootstrap_pct_.load());
    status_ = TorBootstrapStatus::FAILED;
    return false;
}

// ─── ControlPortReader (async event loop) ────────────────────────────────────

void TorController::ControlPortReader() {
    char buf[8192];
    std::string acc;

    while (!stop_flag_.load() && ctrl_sock_ != INVALID_SOCKET) {
        int n = recv(ctrl_sock_, buf, static_cast<int>(sizeof(buf)) - 1, 0);
        if (n <= 0) break;
        buf[n] = '\0';
        acc += buf;

        size_t pos;
        while ((pos = acc.find("\r\n")) != std::string::npos) {
            std::string line = acc.substr(0, pos);
            acc.erase(0, pos + 2);

            spdlog::trace("Tor ctrl: {}", line);

            // "650 STATUS_CLIENT NOTICE BOOTSTRAP PROGRESS=100 TAG=done ..."
            if (line.find("BOOTSTRAP") != std::string::npos &&
                line.find("PROGRESS=")  != std::string::npos) {
                auto pp = line.find("PROGRESS=");
                try {
                    int pct = std::stoi(line.substr(pp + 9));
                    pct = std::max(0, std::min(100, pct));
                    bootstrap_pct_ = static_cast<uint8_t>(pct);
                    spdlog::info("Tor bootstrap: {}%", pct);

                    if (pct >= 100) {
                        status_ = TorBootstrapStatus::READY;
                        if (status_cb_) status_cb_(TorBootstrapStatus::READY, 100);
                    } else {
                        status_ = TorBootstrapStatus::BOOTSTRAPPING;
                        if (status_cb_)
                            status_cb_(TorBootstrapStatus::BOOTSTRAPPING,
                                       static_cast<uint8_t>(pct));
                    }
                } catch (...) {}
            }
        }
    }
}

// ─── ProcessMonitor ───────────────────────────────────────────────────────────

void TorController::ProcessMonitor() {
    while (!stop_flag_.load()) {
        if (WaitForSingleObject(tor_process_, 2000) == WAIT_OBJECT_0) {
            if (stop_flag_.load()) break;
            DWORD code = 0;
            GetExitCodeProcess(tor_process_, &code);
            spdlog::warn("TorController: tor.exe exited unexpectedly (code={})", code);
            status_ = TorBootstrapStatus::FAILED;
            if (status_cb_)
                status_cb_(TorBootstrapStatus::FAILED, bootstrap_pct_.load());
            break;
        }
    }
}

// ─── Public methods ───────────────────────────────────────────────────────────

bool TorController::IsReady() const {
    return status_.load() == TorBootstrapStatus::READY;
}

TorBootstrapStatus TorController::GetStatus() const {
    return status_.load();
}

uint8_t TorController::GetBootstrapPercent() const {
    return bootstrap_pct_.load();
}

std::string TorController::GetSocksProxyUrl() const {
    return "socks5h://127.0.0.1:" + std::to_string(socks_port_);
}

std::string TorController::GetIsolatedSocksProxyUrl() {
    // Unique per-call credentials so Tor uses separate circuits (IsolateSOCKSAuth)
    uint8_t user_bytes[8]{}, pass_bytes[8]{};
    BCryptGenRandom(nullptr, user_bytes, 8, BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    BCryptGenRandom(nullptr, pass_bytes, 8, BCRYPT_USE_SYSTEM_PREFERRED_RNG);

    auto to_hex = [](const uint8_t* b, int n) -> std::string {
        std::string s;
        s.reserve(static_cast<size_t>(n) * 2);
        for (int i = 0; i < n; i++) {
            char buf[3];
            snprintf(buf, sizeof(buf), "%02x", b[i]);
            s += buf;
        }
        return s;
    };

    return "socks5h://" + to_hex(user_bytes, 8)
         + ":"          + to_hex(pass_bytes, 8)
         + "@127.0.0.1:" + std::to_string(socks_port_);
}

bool TorController::RequestNewCircuit() {
    std::string resp;
    if (SendControlCommand("SIGNAL NEWNYM\r\n", &resp) &&
        resp.find("250 OK") != std::string::npos) {
        spdlog::info("TorController: NEWNYM — new circuits requested");
        return true;
    }
    spdlog::warn("TorController: NEWNYM failed: {}", resp);
    return false;
}

void TorController::SetStatusCallback(
    std::function<void(TorBootstrapStatus, uint8_t)> cb)
{
    status_cb_ = std::move(cb);
}

void TorController::Stop() {
    stop_flag_ = true;

    if (ctrl_sock_ != INVALID_SOCKET) {
        // Tell Tor to exit cleanly
        send(ctrl_sock_, "SIGNAL HALT\r\n", 13, 0);
        closesocket(ctrl_sock_);
        ctrl_sock_ = INVALID_SOCKET;
    }

    if (ctrl_thread_.joinable())    ctrl_thread_.join();

    if (tor_process_ != INVALID_HANDLE_VALUE) {
        if (WaitForSingleObject(tor_process_, 3000) != WAIT_OBJECT_0)
            TerminateProcess(tor_process_, 0);
        CloseHandle(tor_process_);
        tor_process_ = INVALID_HANDLE_VALUE;
    }

    if (monitor_thread_.joinable()) monitor_thread_.join();

    status_ = TorBootstrapStatus::STOPPED;
    spdlog::info("TorController: stopped");
}

} // namespace ghost::networking