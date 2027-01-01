#pragma once
#include "src/ipc/SecurityUtils.h"
#include "BlocklistEngine.h"
#include "DoHClient.h"
#include "ECHForcer.h"
#include "SSHSocksProxy.h"
#include "TorController.h"
#include "WireGuardClient.h"

#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace ghost::networking {

class NetworkEngine {
public:
    NetworkEngine()  = default;
    ~NetworkEngine() = default;

    // Initialize subsystems. Returns false on critical failure.
    bool Initialize();
    void Shutdown();

    // Start Tor (async bootstrap). data_dir should be on RAMDisk for TOR mode.
    // Returns immediately if Tor is already running or if tor.exe is missing.
    bool StartTor(const std::filesystem::path& data_dir);
    void StopTor();

    // Returns the Chromium CLI flags appropriate for this security mode.
    std::vector<std::wstring> GetAdditionalBrowserArgs(ipc::SecurityMode mode) const;

    // Returns true if the given request should be blocked by the blocklist.
    bool ShouldBlockRequest(const std::string& request_url,
                             const std::string& page_url,
                             ResourceType       resource_type) const;

    // Returns the proxy URL for this mode (empty = direct connection).
    std::string GetProxyForMode(ipc::SecurityMode mode) const;

    // Direct access to sub-clients (for advanced configuration from AppWindow)
    DoHClient*       GetDoHClient()       const { return doh_client_.get(); }
    TorController*   GetTorController()   const { return tor_ctrl_.get(); }
    BlocklistEngine* GetBlocklistEngine() const { return blocklist_.get(); }
    WireGuardClient* GetWireGuardClient() const { return wireguard_.get(); }
    SSHSocksProxy*   GetSSHProxy()        const { return ssh_proxy_.get(); }

    bool IsInitialized() const { return initialized_; }
    bool IsTorReady()    const { return tor_ctrl_ && tor_ctrl_->IsReady(); }

    // Callback fired on Tor bootstrap status change
    void SetTorStatusCallback(std::function<void(TorBootstrapStatus, uint8_t)> cb);

    NetworkEngine(const NetworkEngine&)            = delete;
    NetworkEngine& operator=(const NetworkEngine&) = delete;

private:
    static std::filesystem::path GetAssetsDirectory();
    static std::wstring Utf8ToWide(const std::string& s);

    std::unique_ptr<DoHClient>       doh_client_;
    std::unique_ptr<TorController>   tor_ctrl_;
    std::unique_ptr<BlocklistEngine> blocklist_;
    std::unique_ptr<ECHForcer>       ech_forcer_;
    std::unique_ptr<WireGuardClient> wireguard_;
    std::unique_ptr<SSHSocksProxy>   ssh_proxy_;

    bool initialized_ = false;
    std::function<void(TorBootstrapStatus, uint8_t)> tor_status_cb_;
};

} // namespace ghost::networking