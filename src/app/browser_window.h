#pragma once
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>

#include "app/com.h"
#include "app/tab.h"
#include "app/web_environment.h"
#include "app/win_util.h"
#include "core/commands.h"
#include "core/session.h"
#include "core/tab_model.h"

namespace ghost::app {

inline constexpr wchar_t kWindowClass[] = L"GhostBrowserMainWindow";
inline constexpr ULONG_PTR kOpenUrlMessage = 0x47484F53;  // WM_COPYDATA from a second instance

// The main window. Everything here runs on one thread, so there are no locks.
class BrowserWindow final : private TabHost {
public:
    explicit BrowserWindow(HINSTANCE instance);
    ~BrowserWindow();
    BrowserWindow(const BrowserWindow&) = delete;
    BrowserWindow& operator=(const BrowserWindow&) = delete;

    bool Create(int show);
    // Opens the saved tabs, or a new tab. `url` comes from the command line.
    void Start(const std::string& url, bool restore);

private:
    friend class SelfTest;

    static LRESULT CALLBACK WindowProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT Handle(UINT msg, WPARAM wp, LPARAM lp);
    void Shutdown();

    // Runs later on this thread, outside any WebView2 event handler.
    void Post(std::function<void()> task);
    void RunTasks();

    // Toolbar
    void CreateToolbar();
    void SetupToolbar(ICoreWebView2Controller* controller);
    void ServeUiFile(ICoreWebView2WebResourceRequestedEventArgs* args);
    void OnToolbarMessage(ICoreWebView2WebMessageReceivedEventArgs* args);
    void SendToToolbar(const std::string& json);
    void FocusToolbar(const char* message);
    void ScheduleUpdate();
    void Update();
    void Layout();

    void Execute(const UiMessage& message);
    void ShowMainMenu();
    void ShowTabMenu(TabId id);

    // Tabs
    TabId OpenTab(SecurityMode mode, const std::string& url, bool activate, std::optional<TabId> after = std::nullopt);
    void CloseTab(TabId id);
    void ActivateTab(TabId id);
    void WakeActiveTab();
    Tab* FindTab(TabId id);
    std::shared_ptr<WebEnvironment> EnvironmentFor(SecurityMode mode);
    void SaveSession();
    void DropPermissions(TabId id);
    void SetFullScreen(bool on);
    void Zoom(int direction);

    // TabHost
    HWND ParentWindow() override { return hwnd_; }
    TabState* StateOf(TabId id) override { return model_.Find(id); }
    void TabChanged(TabId id) override;
    void TabReady(TabId id) override;
    void TabCloseRequested(TabId id) override;
    void TabPopup(TabId opener, std::shared_ptr<PopupRequest> request) override;
    void TabPermission(PermissionRequest request) override;
    void TabNavigated(TabId id) override { DropPermissions(id); }
    void TabFullScreen(TabId id, bool on) override;
    void TabFindResult(TabId id, int matches, int active) override;
    void TabBrowserProcessGone(TabId id) override;
    bool HandleKey(ICoreWebView2AcceleratorKeyPressedEventArgs* args) override;

    HINSTANCE instance_;
    HWND hwnd_ = nullptr;
    bool closing_ = false;

    std::deque<std::function<void()>> tasks_;
    // Shared with Isolated environments, which may outlive this window briefly.
    std::shared_ptr<FolderJanitor> janitor_;
    TabModel model_;
    std::shared_ptr<WebEnvironment> main_environment_;
    std::shared_ptr<WebEnvironment> ui_environment_;
    std::map<TabId, std::unique_ptr<Tab>> tabs_;

    ComPtr<ICoreWebView2Controller> ui_controller_;
    ComPtr<ICoreWebView2> ui_;
    bool ui_ready_ = false;
    bool update_scheduled_ = false;
    bool save_scheduled_ = false;
    int ui_failures_ = 0;
    int toolbar_height_ = 88;  // CSS pixels, reported by the toolbar page
    std::string focus_when_ready_;

    std::deque<PermissionRequest> permissions_;
    uint32_t next_permission_ = 1;
    int find_matches_ = 0, find_active_ = 0;

    bool full_screen_ = false;
    bool page_full_screen_ = false;
    WINDOWPLACEMENT saved_placement_{};
    std::string last_session_;
};

}  // namespace ghost::app
