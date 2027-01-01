#pragma once
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>

#include "app/com.h"
#include "app/downloads.h"
#include "app/passwords.h"
#include "app/privacy.h"
#include "app/tab.h"
#include "app/tor.h"
#include "app/web_environment.h"
#include "app/win_util.h"
#include "core/commands.h"
#include "core/session.h"
#include "core/store.h"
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

    static constexpr UINT_PTR kSaveTimer = 1, kJanitorTimer = 2, kDownloadTimer = 3, kListTimer = 4;

    // Work handed over by other threads. Shared with them, because they can
    // outlive this window.
    struct Mailbox {
        std::mutex mutex;
        std::deque<std::function<void()>> tasks;
        HWND window = nullptr;  // null before the window opens and while closing
    };

    static LRESULT CALLBACK ToolbarProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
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
    bool RunShortcut(const KeyChord& chord, bool later);

    // Built-in pages, in browser_pages.cpp
    bool ExecutePageCommand(const UiMessage& message);
    void OpenPage(PageKind page);
    void Notice(const std::string& text);
    void PageChanged(const char* name);
    void SendSettings();
    void ClearData(int hours, int flags);
    void ImportBookmarks();
    void ExportBookmarks();
    void AcceptDownload(TabId id, const std::shared_ptr<DownloadRequest>& request);
    void RunDownloadAction(uint32_t id, const std::string& action);
    void DownloadsChanged();
    void ReleaseDrainedTab(TabId id);
    bool ConfirmClose();

    // Privacy
    void SetProtection(const std::string& site, bool on);
    void AskForNormalDns();

    // Passwords, in browser_passwords.cpp
    bool ExecutePasswordCommand(const UiMessage& message);
    std::string PasswordOrigin(const TabState* tab) const;
    PasswordState PasswordUiState();
    void PasswordsChanged();
    void KeepLogin(LoginEvent login);
    void SavePending();
    void ForgetPending();
    void Unlocked(bool ok);
    void PasswordTick();
    void FillResult(const std::string& result);

    // Tor
    void TorChanged();
    void StartTor();
    void DropTorPages();
    void NewTorIdentity(bool ask);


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
    // `all` includes questions that outlive the page, like saving a password.
    void DropPermissions(TabId id, bool all);
    void SetFullScreen(bool on);
    void Zoom(int direction);

    // TabHost
    HWND ParentWindow() override { return hwnd_; }
    TabState* StateOf(TabId id) override { return model_.Find(id); }
    Privacy& PrivacyOf() override { return *privacy_; }
    bool TorReady() override { return tor_->ready(); }
    void TabChanged(TabId id) override;
    void TabReady(TabId id) override;
    void TabCloseRequested(TabId id) override;
    void TabPopup(TabId opener, std::shared_ptr<PopupRequest> request) override;
    void TabPermission(PermissionRequest request) override;
    void TabDownload(TabId id, std::shared_ptr<DownloadRequest> request) override;
    void TabVisited(TabId id) override;
    void TabTitled(TabId id) override;
    void TabNavigated(TabId id) override { DropPermissions(id, false); }
    bool WatchesLogins(TabId id) override { const auto* t = model_.Find(id); return t && t->mode == SecurityMode::Normal && store_->settings().save_passwords; }
    void TabLogin(TabId id, LoginEvent login) override;
    void TabFullScreen(TabId id, bool on) override;
    void TabFindResult(TabId id, int matches, int active) override;
    void TabBrowserProcessGone(TabId id) override;
    bool HandleKey(ICoreWebView2AcceleratorKeyPressedEventArgs* args) override;

    HINSTANCE instance_;
    HWND hwnd_ = nullptr;
    HWND toolbar_ = nullptr;  // holds the toolbar page, always above the tabs
    bool closing_ = false;
    bool asking_to_close_ = false;

    std::deque<std::function<void()>> tasks_;
    // Shared with Isolated environments, which may outlive this window briefly.
    std::shared_ptr<FolderJanitor> janitor_;
    TabModel model_;
    std::shared_ptr<WebEnvironment> main_environment_;
    std::shared_ptr<WebEnvironment> ui_environment_;
    std::map<TabId, std::unique_ptr<Tab>> tabs_;
    std::map<TabId, std::unique_ptr<Tab>> draining_;  // closed, but still downloading
    std::set<TabId> popups_;                          // opened by a page
    std::unique_ptr<Store> store_;
    std::shared_ptr<Mailbox> mailbox_ = std::make_shared<Mailbox>();
    std::unique_ptr<Privacy> privacy_;
    std::unique_ptr<TorService> tor_;
    std::unique_ptr<Passwords> passwords_;
    std::optional<LoginEvent> pending_login_;  // waits for the vault to open
    ULONGLONG pending_until_ = 0;
    std::map<const WebEnvironment*, std::weak_ptr<TorService::Circuit>> circuits_;
    ULONGLONG dns_asked_ = 0;
    std::unique_ptr<DownloadManager> downloads_;
    std::filesystem::path download_folder_;  // replaces the user's folder in the self test
    bool downloads_dirty_ = false;

    ComPtr<ICoreWebView2Controller> ui_controller_;
    ComPtr<ICoreWebView2> ui_;
    bool ui_ready_ = false;
    bool update_scheduled_ = false;
    bool save_scheduled_ = false;
    int ui_failures_ = 0;
    int toolbar_height_ = 88;  // CSS pixels, reported by the toolbar page
    int overlay_height_ = 0;   // suggestions drawn over the web page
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
