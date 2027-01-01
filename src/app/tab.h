#pragma once
#include <WebView2.h>

#include <functional>
#include <memory>
#include <string>
#include <utility>

#include "app/com.h"
#include "app/downloads.h"
#include "app/privacy.h"
#include "app/web_environment.h"
#include "core/commands.h"
#include "core/tab_model.h"
#include "vault/page_login.h"

namespace ghost::app {

// A page asked for a new window. Completes the request when destroyed, so the
// opener can never be left hanging.
struct PopupRequest {
    ComPtr<ICoreWebView2NewWindowRequestedEventArgs> args;
    ComPtr<ICoreWebView2Deferral> deferral;
    ~PopupRequest() { if (deferral) deferral->Complete(); }
};

// A question shown above the page. Every way out of it calls Answer once.
struct PermissionRequest {
    TabId tab = 0;
    PermissionPrompt prompt;
    std::function<void(bool)> answer;
    // For questions that outlive the page they came from. 0 for the others.
    ULONGLONG expires = 0;
    void Answer(bool allow) {
        if (const auto call = std::exchange(answer, nullptr)) call(allow);
    }
};

// What a tab needs from the window. Called on the UI thread, often from inside
// a WebView2 event, so implementations must not destroy tabs directly.
class TabHost {
public:
    virtual HWND ParentWindow() = 0;
    virtual TabState* StateOf(TabId id) = 0;
    virtual Privacy& PrivacyOf() = 0;
    virtual bool TorReady() = 0;
    virtual void TabChanged(TabId id) = 0;
    virtual void TabReady(TabId id) = 0;
    virtual void TabCloseRequested(TabId id) = 0;
    virtual void TabPopup(TabId opener, std::shared_ptr<PopupRequest> request) = 0;
    virtual void TabPermission(PermissionRequest request) = 0;
    virtual void TabDownload(TabId id, std::shared_ptr<DownloadRequest> request) = 0;
    virtual void TabVisited(TabId id) = 0;
    virtual void TabTitled(TabId id) = 0;
    virtual void TabNavigated(TabId id) = 0;
    virtual bool WatchesLogins(TabId id) = 0;
    virtual void TabLogin(TabId id, LoginEvent login) = 0;
    virtual void TabFullScreen(TabId id, bool on) = 0;
    virtual void TabFindResult(TabId id, int matches, int active) = 0;
    virtual void TabBrowserProcessGone(TabId id) = 0;
    virtual bool HandleKey(ICoreWebView2AcceleratorKeyPressedEventArgs* args) = 0;

protected:
    ~TabHost() = default;
};

class Tab {
public:
    Tab(TabId id, SecurityMode mode, std::shared_ptr<WebEnvironment> environment, TabHost& host);
    ~Tab();
    Tab(const Tab&) = delete;
    Tab& operator=(const Tab&) = delete;

    // `url` must already have been checked by the caller.
    void Navigate(const std::string& url);
    void AdoptPopup(std::shared_ptr<PopupRequest> popup);
    void Back();
    void Forward();
    void Reload(bool ignore_cache);
    void Stop();
    void ToggleMute();
    void SetZoom(int percent);
    void Find(const std::string& text);
    void FindMove(bool forward);
    void CloseFind();
    // Registers the current protection script for the next page load, then runs
    // `then`.
    void RefreshScript(std::function<void()> then);

    // Fills in a login ("fill") or a new password ("new"), only if the page still
    // belongs to `origin`. `done` gets what the script reports.
    void RunLogin(const std::string& action, const std::string& origin, const std::string& username, const std::string& password, std::function<void(std::string)> done);

    void Place(const RECT& bounds, bool visible);
    void Focus();
    void ParentMoved();
    bool GetPlacement(RECT* bounds, BOOL* visible) const;
    // Drops the WebView after its process died. The next Navigate recreates it.
    void Reset();
    // Empties the page but keeps the WebView, so its downloads can finish.
    void Drain();

    bool is_tor() const { return mode_ == SecurityMode::Tor; }
    bool ready() const { return static_cast<bool>(webview_); }
    ICoreWebView2* webview() const { return webview_.get(); }
    const std::shared_ptr<WebEnvironment>& environment() const { return environment_; }
    void set_environment(std::shared_ptr<WebEnvironment> e) { environment_ = std::move(e); }

private:
    void Ensure();
    void Setup(ICoreWebView2Controller* controller);
    void HideTimeZone(std::function<void()> then);
    void Begin();
    void EnterPage(const std::string& url);
    void FilterRequest(ICoreWebView2WebResourceRequestedEventArgs* args);
    void HideAds();
    void ListenToPage();
    void ListenToNavigation();
    void ListenToRequests();
    void ListenToSecurity();
    void ListenToLogins();
    void Command(const wchar_t* method, const std::string& parameters, std::function<void(std::string)> done);
    void OpenWorld(std::function<void(int64_t)> then);
    void WatchLogins();
    void LoginLeft();
    void LoadFavicon();
    void RefreshHistory();
    ComPtr<ICoreWebView2Find> Finder() const;

    // Event handlers outlive tabs; this drops calls that arrive too late.
    template <class F>
    auto Guard(F fn) {
        return [alive = std::weak_ptr<bool>(alive_), fn = std::move(fn)](auto... args) mutable {
            if (!alive.expired()) fn(args...);
        };
    }

    const TabId id_;
    const SecurityMode mode_;
    std::shared_ptr<WebEnvironment> environment_;
    TabHost& host_;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
    bool creating_ = false;
    std::string pending_url_;
    std::shared_ptr<PopupRequest> pending_popup_;
    Security reported_security_ = Security::Unknown;
    bool find_listening_ = false;
    std::wstring script_id_;
    unsigned script_version_ = 0;
    // The page being shown or loaded
    std::string page_url_, page_host_;  // url without the part after '#'
    UINT64 navigation_ = 0;             // the newest load
    uint32_t page_flags_ = 0;
    bool blocking_ = false;
    // Sign-in forms
    int64_t world_ = -1;  // where the watching script runs
    LoginEvent attempt_;  // sent, but not known to have worked
    ULONGLONG attempted_ = 0;

    ComPtr<ICoreWebView2Controller> controller_;
    ComPtr<ICoreWebView2> webview_;
    ComPtr<ICoreWebView2DevToolsProtocolEventReceiver> security_events_, login_events_;
};

}  // namespace ghost::app
