#include "TabManager.h"
#include "AppWindow.h"
#include "src/ipc/ProcessSpawner.h"
#include "src/isolation/AppContainerWin.h"
#include <spdlog/spdlog.h>
#include <bcrypt.h>
#include <sstream>
#include <iomanip>
#include <chrono>
#include <thread>
#include <filesystem>

#pragma comment(lib, "bcrypt.lib")

namespace ghost {
namespace orchestrator {

namespace {

std::string ToHex(const void* data, size_t len) {
    const uint8_t* bytes = static_cast<const uint8_t*>(data);
    std::stringstream ss;
    for (size_t i = 0; i < len; ++i) {
        ss << std::hex << std::setw(2) << std::setfill('0') << static_cast<int>(bytes[i]);
    }
    return ss.str();
}

std::string GetRendererExePath() {
    std::filesystem::path path = std::filesystem::current_path() / "ghost_renderer.exe";
    if (!std::filesystem::exists(path)) {
        wchar_t module_path[MAX_PATH];
        GetModuleFileNameW(nullptr, module_path, MAX_PATH);
        auto parent_path = std::filesystem::path(module_path).parent_path();
        path = parent_path / "ghost_renderer.exe";
    }
    return path.string();
}

uint64_t GetCurrentTimestampMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}

} // namespace

TabManager::TabManager() = default;

TabManager::~TabManager() {
    // Take a snapshot of tabs to shut down without holding the lock during Disconnect
    // (Disconnect joins recv thread which may call OnRendererDisconnect -> OnProcessCrash -> mutex_)
    std::vector<std::pair<uint32_t, std::unique_ptr<IPCChannel>>> channels_to_close;
    std::vector<uint32_t> pids_to_kill;
    {
        std::lock_guard lock(mutex_);
        for (auto& [tab_id, record] : tabs_) {
            if (record.ipc_channel) {
                channels_to_close.emplace_back(tab_id, std::move(record.ipc_channel));
            }
            if (record.renderer_pid) {
                pids_to_kill.push_back(record.renderer_pid);
            }
        }
    }
    // Disconnect outside of mutex to avoid deadlock with recv thread callbacks
    for (auto& [id, ch] : channels_to_close) {
        ch->Disconnect();
    }
    for (uint32_t pid : pids_to_kill) {
        ipc::ProcessSpawner::Kill(pid, true);
    }
}

void TabManager::SetAppWindow(AppWindow* app_window) {
    app_window_ = app_window;
}

uint32_t TabManager::CreateTab(ipc::SecurityMode mode, const std::string& url) {
    std::unique_lock lock(mutex_);  // Use unique_lock to allow manual unlock during hello wait
    if (tabs_.size() >= security::MAX_TABS_PER_PROFILE) {
        spdlog::warn("Tab limit ({}) reached", security::MAX_TABS_PER_PROFILE);
        return 0;
    }

    // 1. Generate tab_id via CSPRNG
    uint32_t tab_id = 0;
    do {
        BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(&tab_id), sizeof(tab_id), BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    } while (tab_id == 0 || tabs_.count(tab_id) > 0);

    // 2. Generate secure token
    SessionToken session_token = ipc::ProcessSpawner::GenerateSessionToken();

    // 3. Build channel name
    std::string channel_name = "tab-" + ToHex(&tab_id, 4);

    // 4. Create IPC server channel BEFORE spawning child
    auto channel = IPCChannel::Listen(
        channel_name,
        session_token,
        [this, tab_id](ipc::IPCMessage msg) { OnRendererMessage(tab_id, std::move(msg)); },
        [this, tab_id]() { OnRendererDisconnect(tab_id); }
    );

    if (!channel) {
        spdlog::error("Failed to listen on IPC channel {}", channel_name);
        return 0;
    }

    // 5. Spawn renderer
    uint32_t renderer_pid = 0;
    HANDLE renderer_handle = INVALID_HANDLE_VALUE;

    if (mode == ipc::SecurityMode::ISOLATED || mode == ipc::SecurityMode::TOR) {
        HWND parent_hwnd = app_window_ ? app_window_->GetHWND() : nullptr;
        auto ac_result = isolation::AppContainerWin::SpawnIsolatedRenderer(
            tab_id, mode, channel_name, session_token, parent_hwnd);

        if (!ac_result.success) {
            spdlog::error("AppContainer spawn failed for tab {}", tab_id);
            return 0;
        }

        renderer_pid = ac_result.pid;
        renderer_handle = ac_result.process_handle;

        pending_ac_cleanup_[tab_id] = {
            ac_result.profile_name,
            ac_result.udf_path
        };
    } else {
        ipc::SpawnConfig spawn_cfg{};
        spawn_cfg.executable_path = GetRendererExePath();
        spawn_cfg.channel_name = channel_name;
        spawn_cfg.argv = {
            "--tab-id="     + std::to_string(tab_id),
            "--mode="       + std::to_string(static_cast<int>(mode)),
        };
        spawn_cfg.session_token = session_token;
        spawn_cfg.type = ipc::ProcessType::RENDERER;

        spdlog::info("Spawning renderer: path={} channel={}", spawn_cfg.executable_path, channel_name);
        ipc::SpawnResult result = ipc::ProcessSpawner::Spawn(spawn_cfg);
        if (!result.success) {
            spdlog::error("Failed to spawn renderer for tab {}", tab_id);
            return 0;
        }

        renderer_pid = result.pid;
        renderer_handle = result.process_handle;
    }

    // 6. Wait for PROCESS_HELLO (handled in OnRendererMessage callback)
    // IMPORTANT: Must release mutex_ before the spin-wait, because OnRendererMessage
    // runs on the IPC recv thread and needs to write to pending_hellos_.
    auto hello_received = std::make_shared<std::atomic<bool>>(false);
    {
        std::lock_guard lock2(mutex_);
        pending_hellos_[tab_id] = hello_received;
    }

    // Temporarily release the main lock so the recv thread can service PROCESS_HELLO
    mutex_.unlock();

    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!hello_received->load() &&
           std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    mutex_.lock(); // Re-acquire to complete the tab record insertion

    pending_hellos_.erase(tab_id);

    if (!hello_received->load()) {
        spdlog::error("Renderer for tab {} did not send PROCESS_HELLO in time", tab_id);
        if (renderer_handle != INVALID_HANDLE_VALUE && renderer_handle != nullptr) {
            TerminateProcess(renderer_handle, 1);
            CloseHandle(renderer_handle);
        } else {
            ipc::ProcessSpawner::Kill(renderer_pid, true);
        }
        return 0;
    }

    // 7. Send PROCESS_HELLO_ACK
    ipc::MsgProcessHelloAck hello_ack{};
    hello_ack.accepted = 1;
    std::copy(session_token.begin(), session_token.end(), hello_ack.authorized_token.begin());
    ipc::IPCMessage ack_msg = ipc::IPCMessage::Create(ipc::MessageType::PROCESS_HELLO_ACK);
    ack_msg.SetPayload(hello_ack);
    channel->Send(ack_msg);

    // 8. Store tab record
    TabRecord record{};
    record.tab_id         = tab_id;
    record.shield_mode    = mode;
    record.renderer_pid   = renderer_pid;
    record.process_handle = renderer_handle;
    record.ipc_channel    = std::move(channel);
    record.is_isolated    = (mode == ipc::SecurityMode::ISOLATED || mode == ipc::SecurityMode::TOR);
    record.is_loading     = false;
    record.created_at_ms  = GetCurrentTimestampMs();
    tabs_[tab_id] = std::move(record);
    active_tab_id_ = tab_id;

    // 9. Send navigation request if URL provided (use internal helper, mutex is already held)
    if (!url.empty()) {
        NavigateTabLocked(tab_id, url);
    }

    spdlog::info("Tab {} created: mode={} pid={}", tab_id, static_cast<int>(mode), renderer_pid);
    return tab_id;
}

void TabManager::CloseTab(uint32_t tab_id) {
    std::lock_guard lock(mutex_);
    auto it = tabs_.find(tab_id);
    if (it == tabs_.end()) return;

    if (it->second.ipc_channel) {
        ipc::IPCMessage msg = ipc::IPCMessage::Create(ipc::MessageType::TAB_CLOSE);
        ipc::MsgTabClose close_payload{ tab_id, it->second.is_isolated ? uint8_t(1) : uint8_t(0) };
        msg.SetPayload(close_payload);
        it->second.ipc_channel->Send(msg);
        it->second.ipc_channel->Disconnect();
    }

    if (it->second.process_handle != INVALID_HANDLE_VALUE && it->second.process_handle != nullptr) {
        DWORD wait_result = WaitForSingleObject(it->second.process_handle, security::PROCESS_SHUTDOWN_TIMEOUT_MS);
        if (wait_result == WAIT_TIMEOUT) {
            spdlog::warn("Tab {} renderer did not exit cleanly — force killing", tab_id);
            TerminateProcess(it->second.process_handle, 1);
        }
        CloseHandle(it->second.process_handle);
        it->second.process_handle = INVALID_HANDLE_VALUE;
    } else {
        ipc::ProcessSpawner::Kill(it->second.renderer_pid, true);
    }

    if (it->second.is_isolated) {
        auto ac_it = pending_ac_cleanup_.find(tab_id);
        if (ac_it != pending_ac_cleanup_.end()) {
            isolation::AppContainerWin::Cleanup(
                ac_it->second.profile_name,
                ac_it->second.udf_path
            );
            pending_ac_cleanup_.erase(ac_it);
        }
    }
    
    spdlog::info("Tab closed: id={:#x}", tab_id);
    tabs_.erase(it);

    if (active_tab_id_ == tab_id) {
        active_tab_id_ = 0;
        if (!tabs_.empty()) {
            active_tab_id_ = tabs_.begin()->first;
        }
    }
}

void TabManager::SwitchToTab(int index) {
    std::lock_guard lock(mutex_);
    if (index >= 0 && static_cast<size_t>(index) < tabs_.size()) {
        auto it = tabs_.begin();
        std::advance(it, index);
        active_tab_id_ = it->first;
    }
}

void TabManager::SetActiveTab(uint32_t tab_id) {
    std::lock_guard lock(mutex_);
    if (tabs_.count(tab_id)) active_tab_id_ = tab_id;
}

uint32_t TabManager::GetActiveTabId() const {
    std::lock_guard lock(mutex_);
    return active_tab_id_;
}

const TabRecord* TabManager::GetTab(uint32_t tab_id) const {
    std::lock_guard lock(mutex_);
    auto it = tabs_.find(tab_id);
    return it != tabs_.end() ? &it->second : nullptr;
}

TabRecord* TabManager::GetTab(uint32_t tab_id) {
    std::lock_guard lock(mutex_);
    auto it = tabs_.find(tab_id);
    return it != tabs_.end() ? &it->second : nullptr;
}

const TabRecord* TabManager::GetActiveTab() const {
    std::lock_guard lock(mutex_);
    auto it = tabs_.find(active_tab_id_);
    return it != tabs_.end() ? &it->second : nullptr;
}

TabRecord* TabManager::GetActiveTab() {
    std::lock_guard lock(mutex_);
    auto it = tabs_.find(active_tab_id_);
    return it != tabs_.end() ? &it->second : nullptr;
}

std::vector<uint32_t> TabManager::GetTabIds() const {
    std::lock_guard lock(mutex_);
    std::vector<uint32_t> ids;
    ids.reserve(tabs_.size());
    for (const auto& [id, _] : tabs_) ids.push_back(id);
    return ids;
}

size_t TabManager::TabCount() const {
    std::lock_guard lock(mutex_);
    return tabs_.size();
}

void TabManager::OnNavigateComplete(uint32_t tab_id, const std::string& url, const TLSInfo& tls) {
    std::lock_guard lock(mutex_);
    auto it = tabs_.find(tab_id);
    if (it != tabs_.end()) {
        it->second.url = url;
        it->second.tls_info = tls;
        it->second.is_loading = false;
        it->second.load_progress = 1.0f;
    }
}

void TabManager::OnTitleUpdate(uint32_t tab_id, const std::string& title) {
    std::lock_guard lock(mutex_);
    auto it = tabs_.find(tab_id);
    if (it != tabs_.end()) it->second.title = title;
}

void TabManager::OnLoadProgress(uint32_t tab_id, float progress) {
    std::lock_guard lock(mutex_);
    auto it = tabs_.find(tab_id);
    if (it != tabs_.end()) it->second.load_progress = progress;
}

void TabManager::OnProcessCrash(uint32_t tab_id, int exit_code) {
    std::lock_guard lock(mutex_);
    auto it = tabs_.find(tab_id);
    if (it != tabs_.end()) {
        it->second.is_loading = false;
        spdlog::error("Renderer crashed for tab {:#x}, exit code: {}", tab_id, exit_code);
    }
}

void TabManager::NavigateTab(uint32_t tab_id, const std::string& url) {
    std::lock_guard lock(mutex_);
    NavigateTabLocked(tab_id, url);
}

void TabManager::NavigateTabLocked(uint32_t tab_id, const std::string& url) {
    // Internal: caller must already hold mutex_
    auto it = tabs_.find(tab_id);
    if (it != tabs_.end() && it->second.ipc_channel) {
        it->second.is_loading = true;
        it->second.load_progress = 0.0f;

        ipc::MsgTabNavigateRequest nav_req{};
        nav_req.tab_id = tab_id;
        nav_req.security_mode = static_cast<uint8_t>(it->second.shield_mode);

        ipc::IPCMessage msg = ipc::IPCMessage::Create(ipc::MessageType::TAB_NAVIGATE_REQUEST);
        msg.SetPayloadWithString(nav_req, url);
        it->second.ipc_channel->Send(msg);
    }
}

void TabManager::SetPixelReader(uint32_t tab_id, std::unique_ptr<PixelPipeReader> reader) {
    std::lock_guard lock(mutex_);
    auto it = tabs_.find(tab_id);
    if (it != tabs_.end()) {
        it->second.pixel_reader = std::move(reader);
    }
}

void TabManager::OnRendererMessage(uint32_t tab_id, ipc::IPCMessage msg) {
    auto type = static_cast<ipc::MessageType>(msg.header.message_type);

    switch (type) {
        case ipc::MessageType::PROCESS_HELLO: {
            auto it = pending_hellos_.find(tab_id);
            if (it != pending_hellos_.end()) {
                it->second->store(true);
            }
            break;
        }
        case ipc::MessageType::TAB_NAVIGATE_REQUEST:
        case ipc::MessageType::TAB_NAVIGATE_COMPLETE:
        case ipc::MessageType::TAB_TITLE_UPDATE:
        case ipc::MessageType::TAB_FAVICON_UPDATE:
        case ipc::MessageType::TAB_LOAD_PROGRESS:
        case ipc::MessageType::TLS_INFO_UPDATE:
        case ipc::MessageType::SECURITY_EVENT:
        case ipc::MessageType::DOWNLOAD_INTERCEPT:
        case ipc::MessageType::PERMISSION_DENIED:
            PostAppWindowMessage(type, tab_id, std::move(msg));
            break;

        case ipc::MessageType::TAB_PIXEL_FRAME: {
            auto frame = msg.GetPayload<ipc::MsgTabPixelFrame>();
            if (frame && app_window_) {
                // Post as a WM message or Queue it directly if QueuePixelFrame is thread-safe
                // Win32 AppWindow::QueuePixelFrame should be thread-safe or use PostMessage.
                // Let's forward using PostAppWindowMessage to make it thread-safe on UI thread!
                PostAppWindowMessage(type, tab_id, std::move(msg));
            }
            break;
        }
        case ipc::MessageType::TAB_SHM_INIT: {
            PostAppWindowMessage(type, tab_id, std::move(msg));
            break;
        }
        case ipc::MessageType::PROCESS_CRASH_REPORT: {
            auto crash = msg.GetPayload<ipc::MsgProcessCrashReport>();
            if (crash) {
                HandleRendererCrash(tab_id, *crash);
            }
            break;
        }
        default:
            spdlog::warn("TabManager: unhandled message type {:#06x} from tab {}", msg.header.message_type, tab_id);
    }
}

void TabManager::OnRendererDisconnect(uint32_t tab_id) {
    spdlog::warn("Tab {} renderer disconnected", tab_id);
    OnProcessCrash(tab_id, -1);
}

void TabManager::PostAppWindowMessage(ipc::MessageType type, uint32_t tab_id, ipc::IPCMessage msg) {
    if (app_window_ && app_window_->GetHWND()) {
        auto* msg_ptr = new ipc::IPCMessage(std::move(msg));
        PostMessageW(app_window_->GetHWND(), WM_RENDERER_MESSAGE, static_cast<WPARAM>(tab_id), reinterpret_cast<LPARAM>(msg_ptr));
    }
}

void TabManager::HandleRendererCrash(uint32_t tab_id, const ipc::MsgProcessCrashReport& crash) {
    spdlog::error("Tab {} renderer crashed: pid={} exit_code={}", tab_id, crash.pid, crash.exit_code);
    OnProcessCrash(tab_id, crash.exit_code);
}

} // namespace orchestrator
} // namespace ghost
