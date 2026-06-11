// Ghost Secure Browser — Tab Manager (Header)
#pragma once
#include <string>
#include <vector>
#include <unordered_map>
#include <cstdint>
#include <memory>
#include <mutex>
#include <atomic>
#include "src/ipc/MessageTypes.h"
#include "src/ipc/IPCChannel.h"
#include "src/renderer/PixelPipe.h"

namespace ghost {

// Forward declare AppWindow to avoid circular dependency
namespace orchestrator {
class AppWindow;
}

namespace orchestrator {

struct TLSInfo {
    uint8_t version = 0;    // 0=none 1=1.2 2=1.3
    uint8_t grade = 0;      // 0=F … 4=A+
    bool ech_active = false;
    bool doh_active = false;
    bool cert_valid = false;
    std::string cipher_suite;
    std::string issuer;
};

struct TabRecord {
    uint32_t tab_id = 0;
    std::string url;
    std::string title;
    ipc::SecurityMode shield_mode = ipc::SecurityMode::NORMAL;
    uint32_t renderer_pid = 0;
    std::string ipc_channel_name;
    bool is_isolated = false;
    bool is_loading = false;
    float load_progress = 0.0f;
    TLSInfo tls_info;
    std::vector<uint8_t> favicon_png;
    size_t memory_bytes = 0;
    int64_t created_at_ms = 0;
    bool has_ramdisk = false;
    std::string ramdisk_id;

    // Added in Phase 3:
    std::unique_ptr<ghost::IPCChannel> ipc_channel;
    std::unique_ptr<ghost::PixelPipeReader> pixel_reader;
    HANDLE process_handle = INVALID_HANDLE_VALUE;
};

class TabManager {
public:
    TabManager();
    ~TabManager();

    uint32_t CreateTab(ipc::SecurityMode mode, const std::string& url = "");
    void CloseTab(uint32_t tab_id);
    void SwitchToTab(int index);
    void SetActiveTab(uint32_t tab_id);
    uint32_t GetActiveTabId() const;
    
    const TabRecord* GetTab(uint32_t tab_id) const;
    TabRecord* GetTab(uint32_t tab_id);
    
    const TabRecord* GetActiveTab() const;
    TabRecord* GetActiveTab();

    std::vector<uint32_t> GetTabIds() const;
    size_t TabCount() const;

    void OnNavigateComplete(uint32_t tab_id, const std::string& url, const TLSInfo& tls);
    void OnTitleUpdate(uint32_t tab_id, const std::string& title);
    void OnLoadProgress(uint32_t tab_id, float progress);
    void OnProcessCrash(uint32_t tab_id, int exit_code);

    // Phase 3 additions:
    void SetAppWindow(AppWindow* app_window);
    void SetPixelReader(uint32_t tab_id, std::unique_ptr<PixelPipeReader> reader);
    void NavigateTab(uint32_t tab_id, const std::string& url);

private:
    void OnRendererMessage(uint32_t tab_id, ipc::IPCMessage msg);
    void OnRendererDisconnect(uint32_t tab_id);
    void PostAppWindowMessage(ipc::MessageType type, uint32_t tab_id, ipc::IPCMessage msg);
    void HandleRendererCrash(uint32_t tab_id, const ipc::MsgProcessCrashReport& crash);
    // Internal navigate: caller must already hold mutex_
    void NavigateTabLocked(uint32_t tab_id, const std::string& url);

    struct ACCleanupInfo {
        std::wstring profile_name;
        std::wstring udf_path;
    };

    mutable std::mutex mutex_;
    std::unordered_map<uint32_t, TabRecord> tabs_;
    uint32_t active_tab_id_ = 0;

    AppWindow* app_window_ = nullptr;
    std::unordered_map<uint32_t, std::shared_ptr<std::atomic<bool>>> pending_hellos_;
    std::unordered_map<uint32_t, ACCleanupInfo> pending_ac_cleanup_;
};

} // namespace orchestrator
} // namespace ghost
