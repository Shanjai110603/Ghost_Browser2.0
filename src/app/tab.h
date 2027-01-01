#pragma once
#include <WebView2.h>

#include <functional>
#include <memory>
#include <string>

#include "app/com.h"
#include "app/web_environment.h"
#include "core/commands.h"
#include "core/tab_model.h"

namespace ghost::app {

// A page asked for a new window. Completes the request when destroyed, so the
// opener can never be left hanging.
struct PopupRequest {
    ComPtr<ICoreWebView2NewWindowRequestedEventArgs> args;
    ComPtr<ICoreWebView2Deferral> deferral;
    ~PopupRequest() { if (deferral) deferral->Complete(); }
};

struct PermissionRequest {
    TabId tab = 0;
    PermissionPrompt prompt;
    ComPtr<ICoreWebView2PermissionRequestedEventArgs> args;
    ComPtr<ICoreWebView2Deferral> deferral;
    void Answer(bool allow) {
        if (!deferral) return;
        args->put_State(allow ? COREWEBVIEW2_PERMISSION_STATE_ALLOW : COREWEBVIEW2_PERMISSION_STATE_DENY);
        deferral->Complete();
        deferral.reset();
    }
};

// What a tab needs from the window. Called on the UI thread, often from inside
// a WebView2 event, so implementations must not destroy tabs directly.
class TabHost {
public:
    virtual HWND ParentWindow() = 0;
    virtual TabState* StateOf(TabId id) = 0;
    virtual void TabChanged(TabId id) = 0;
    virtual void TabReady(TabId id) = 0;
    virtual void TabCloseRequested(TabId id) = 0;
    virtual void TabPopup(TabId opener, std::shared_ptr<PopupRequest> request) = 0;
    virtual void TabPermission(PermissionRequest request) = 0;
    virtual void TabNavigated(TabId id) = 0;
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

    void Place(const RECT& bounds, bool visible);
    void Focus();
    void ParentMoved();
    bool GetPlacement(RECT* bounds, BOOL* visible) const;
    // Drops the WebView after its process died. The next Navigate recreates it.
    void Reset();

    bool ready() const { return static_cast<bool>(webview_); }
    ICoreWebView2* webview() const { return webview_.get(); }
    const std::shared_ptr<WebEnvironment>& environment() const { return environment_; }
    void set_environment(std::shared_ptr<WebEnvironment> e) { environment_ = std::move(e); }

private:
    void Ensure();
    void Setup(ICoreWebView2Controller* controller);
    void ListenToPage();
    void ListenToNavigation();
    void ListenToRequests();
    void ListenToSecurity();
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

    ComPtr<ICoreWebView2Controller> controller_;
    ComPtr<ICoreWebView2> webview_;
    ComPtr<ICoreWebView2DevToolsProtocolEventReceiver> security_events_;
};

}  // namespace ghost::app
