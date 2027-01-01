#include "NetworkEngine.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <filesystem>
#include <string>

namespace ghost::networking {

// ─── Helpers ─────────────────────────────────────────────────────────────────

std::wstring NetworkEngine::Utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    std::wstring ws(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, ws.data(), len);
    if (!ws.empty() && ws.back() == L'\0') ws.pop_back();
    return ws;
}

std::filesystem::path NetworkEngine::GetAssetsDirectory() {
    wchar_t module_path[MAX_PATH]{};
    GetModuleFileNameW(nullptr, module_path, MAX_PATH);
    auto exe_dir = std::filesystem::path(module_path).parent_path();

    // Try next to the executable first
    auto assets = exe_dir / "assets";
    if (std::filesystem::exists(assets)) return assets;

    // Fallback: walk up from exe to find the project root (dev builds)
    auto cur = exe_dir;
    for (int i = 0; i < 6; i++) {
        auto candidate = cur / "assets";
        if (std::filesystem::exists(candidate)) return candidate;
        if (cur.has_parent_path()) cur = cur.parent_path();
        else break;
    }
    return exe_dir / "assets"; // best guess
}

// ─── Initialize / Shutdown ────────────────────────────────────────────────────

bool NetworkEngine::Initialize() {
    // 1. DoH client
    doh_client_ = std::make_unique<DoHClient>();
    doh_client_->SetResolver(DoHClient::kCloudflareUrl);
    doh_client_->AddFallback(DoHClient::kGoogleUrl);
    doh_client_->AddFallback(DoHClient::kQuad9Url);
    spdlog::info("NetworkEngine: DoH client initialized (primary=Cloudflare)");

    // 2. Blocklist engine — load EasyList + EasyPrivacy
    blocklist_ = std::make_unique<BlocklistEngine>();
    auto assets = GetAssetsDirectory();
    auto lists_dir = assets / "lists";

    size_t total_rules = 0;
    for (const auto& list_name : {"easylist.txt", "easyprivacy.txt"}) {
        auto list_path = lists_dir / list_name;
        if (std::filesystem::exists(list_path)) {
            total_rules += blocklist_->LoadList(list_path);
        } else {
            spdlog::warn("NetworkEngine: blocklist not found: {}", list_path.string());
        }
    }
    spdlog::info("NetworkEngine: {} blocklist rules loaded", total_rules);

    // 3. ECH flag generator
    ech_forcer_ = std::make_unique<ECHForcer>();

    // 4. WireGuard client (config-only in Phase 5)
    wireguard_ = std::make_unique<WireGuardClient>();

    // 5. SSH SOCKS proxy
    ssh_proxy_ = std::make_unique<SSHSocksProxy>();

    initialized_ = true;
    spdlog::info("NetworkEngine: initialized");
    return true;
}

void NetworkEngine::Shutdown() {
    StopTor();
    if (ssh_proxy_ && ssh_proxy_->IsRunning()) ssh_proxy_->Stop();
    initialized_ = false;
    spdlog::info("NetworkEngine: shut down");
}

// ─── Tor management ───────────────────────────────────────────────────────────

bool NetworkEngine::StartTor(const std::filesystem::path& data_dir) {
    if (tor_ctrl_ && tor_ctrl_->IsReady()) return true; // already running

    tor_ctrl_ = std::make_unique<TorController>();

    if (tor_status_cb_) {
        tor_ctrl_->SetStatusCallback(tor_status_cb_);
    }

    auto tor_exe = GetAssetsDirectory() / "tor" / "tor.exe";
    if (!std::filesystem::exists(tor_exe)) {
        spdlog::error("NetworkEngine: tor.exe not found at {}", tor_exe.string());
        tor_ctrl_.reset();
        return false;
    }

    std::filesystem::create_directories(data_dir);
    spdlog::info("NetworkEngine: starting Tor ({}) data_dir={}",
                 tor_exe.string(), data_dir.string());

    bool ok = tor_ctrl_->Start(tor_exe, data_dir, 60000);
    if (!ok) {
        spdlog::error("NetworkEngine: Tor failed to bootstrap");
        tor_ctrl_.reset();
    }
    return ok;
}

void NetworkEngine::StopTor() {
    if (tor_ctrl_) {
        tor_ctrl_->Stop();
        tor_ctrl_.reset();
    }
}

void NetworkEngine::SetTorStatusCallback(
    std::function<void(TorBootstrapStatus, uint8_t)> cb)
{
    tor_status_cb_ = std::move(cb);
    if (tor_ctrl_) tor_ctrl_->SetStatusCallback(tor_status_cb_);
}

// ─── GetAdditionalBrowserArgs ────────────────────────────────────────────────

std::vector<std::wstring> NetworkEngine::GetAdditionalBrowserArgs(
    ipc::SecurityMode mode) const
{
    std::vector<std::wstring> args;

    // ECH + TLS flags vary by mode
    if (mode == ipc::SecurityMode::ISOLATED || mode == ipc::SecurityMode::TOR) {
        auto flags = ech_forcer_ ? ech_forcer_->GetTorModeFlags()
                                 : std::vector<std::wstring>{};
        args.insert(args.end(), flags.begin(), flags.end());
    } else {
        auto flags = ech_forcer_ ? ech_forcer_->GetChromiumFlags()
                                 : std::vector<std::wstring>{};
        args.insert(args.end(), flags.begin(), flags.end());
    }

    // DoH flag (STEALTH, ISOLATED, TOR)
    if (mode == ipc::SecurityMode::STEALTH ||
        mode == ipc::SecurityMode::ISOLATED ||
        mode == ipc::SecurityMode::TOR) {
        // Tell Chromium to use DoH (belt+suspenders alongside our DoHClient)
        args.push_back(
            L"--enable-features=DnsOverHttps"
            L"&DnsOverHttpsMode=secure"
            L"&DnsOverHttpsTemplates=https://1.1.1.1/dns-query{?dns}");
    }

    // Proxy (TOR mode — use per-circuit isolated URL)
    if ((mode == ipc::SecurityMode::ISOLATED || mode == ipc::SecurityMode::TOR)
        && tor_ctrl_ && tor_ctrl_->IsReady())
    {
        // Non-const: GetIsolatedSocksProxyUrl() generates random credentials.
        // Cast away const is safe here because the only mutable state is BCryptGenRandom.
        auto proxy_url = const_cast<TorController*>(tor_ctrl_.get())
                         ->GetIsolatedSocksProxyUrl();
        args.push_back(L"--proxy-server=" + Utf8ToWide(proxy_url));
    } else if ((mode == ipc::SecurityMode::ISOLATED ||
                mode == ipc::SecurityMode::TOR) && tor_ctrl_) {
        spdlog::warn("NetworkEngine: Tor mode requested but Tor is not ready "
                     "({}% bootstrap) — connecting directly",
                     tor_ctrl_->GetBootstrapPercent());
    }

    // WireGuard proxy override
    if (wireguard_ && wireguard_->IsConfigured() &&
        !wireguard_->GetProxyUrl().empty()) {
        args.push_back(L"--proxy-server=" + Utf8ToWide(wireguard_->GetProxyUrl()));
    }

    // SSH SOCKS proxy override
    if (ssh_proxy_ && ssh_proxy_->IsRunning()) {
        args.push_back(L"--proxy-server=" + Utf8ToWide(ssh_proxy_->GetProxyUrl()));
    }

    return args;
}

// ─── ShouldBlockRequest ───────────────────────────────────────────────────────

bool NetworkEngine::ShouldBlockRequest(
    const std::string& request_url,
    const std::string& page_url,
    ResourceType       resource_type) const
{
    if (!blocklist_) return false;
    bool blocked = blocklist_->ShouldBlock(request_url, page_url, resource_type);
    if (blocked) {
        spdlog::debug("Blocklist: blocked {}", request_url);
    }
    return blocked;
}

// ─── GetProxyForMode ──────────────────────────────────────────────────────────

std::string NetworkEngine::GetProxyForMode(ipc::SecurityMode mode) const {
    if ((mode == ipc::SecurityMode::ISOLATED || mode == ipc::SecurityMode::TOR)
        && tor_ctrl_ && tor_ctrl_->IsReady()) {
        return tor_ctrl_->GetSocksProxyUrl();
    }
    if (wireguard_ && wireguard_->IsConfigured())
        return wireguard_->GetProxyUrl();
    if (ssh_proxy_ && ssh_proxy_->IsRunning())
        return ssh_proxy_->GetProxyUrl();
    return {};
}

} // namespace ghost::networking