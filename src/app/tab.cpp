#include "app/tab.h"

#include <cmath>
#include <utility>
#include <vector>

#include "app/win_util.h"
#include "core/url.h"

namespace ghost::app {
namespace {

constexpr size_t kMaxFavicon = 24 * 1024;

// Name used by the toolbar, or nullptr for things that are always refused.
const char* PermissionName(COREWEBVIEW2_PERMISSION_KIND kind) {
    switch (kind) {
        case COREWEBVIEW2_PERMISSION_KIND_MICROPHONE: return "microphone";
        case COREWEBVIEW2_PERMISSION_KIND_CAMERA: return "camera";
        case COREWEBVIEW2_PERMISSION_KIND_GEOLOCATION: return "geolocation";
        case COREWEBVIEW2_PERMISSION_KIND_NOTIFICATIONS: return "notifications";
        case COREWEBVIEW2_PERMISSION_KIND_CLIPBOARD_READ: return "clipboard";
        case COREWEBVIEW2_PERMISSION_KIND_MULTIPLE_AUTOMATIC_DOWNLOADS: return "downloads";
        case COREWEBVIEW2_PERMISSION_KIND_FILE_READ_WRITE: return "files";
        case COREWEBVIEW2_PERMISSION_KIND_AUTOPLAY: return "autoplay";
        case COREWEBVIEW2_PERMISSION_KIND_MIDI_SYSTEM_EXCLUSIVE_MESSAGES: return "midi";
        case COREWEBVIEW2_PERMISSION_KIND_WINDOW_MANAGEMENT: return "windows";
        case COREWEBVIEW2_PERMISSION_KIND_LOCAL_NETWORK:
        case COREWEBVIEW2_PERMISSION_KIND_LOOPBACK_NETWORK: return "network";
        default: return nullptr;  // sensors and font lists mostly serve fingerprinting
    }
}

std::vector<unsigned char> ReadStream(IStream* stream, size_t limit) {
    std::vector<unsigned char> out;
    unsigned char buffer[4096];
    while (stream) {
        ULONG got = 0;
        if (FAILED(stream->Read(buffer, sizeof(buffer), &got)) || got == 0) break;
        if (out.size() + got > limit) return {};
        out.insert(out.end(), buffer, buffer + got);
    }
    return out;
}

}  // namespace

Tab::Tab(TabId id, SecurityMode mode, std::shared_ptr<WebEnvironment> environment, TabHost& host)
    : id_(id), mode_(mode), environment_(std::move(environment)), host_(host) {}

Tab::~Tab() {
    alive_.reset();
    Reset();
}

void Tab::Reset() {
    security_events_.reset();
    webview_.reset();
    find_listening_ = false;
    reported_security_ = Security::Unknown;
    // Close() can run events, so the member is cleared first.
    if (const auto controller = std::exchange(controller_, {})) controller->Close();
}

void Tab::Ensure() {
    if (webview_ || creating_) return;
    creating_ = true;
    environment_->CreateController(
        host_.ParentWindow(), mode_ != SecurityMode::Normal,
        [this, alive = std::weak_ptr<bool>(alive_)](HRESULT hr, ICoreWebView2Controller* controller) {
            if (alive.expired()) {
                // The tab was closed while its page was still being created.
                if (controller) controller->Close();
                return;
            }
            creating_ = false;
            if (FAILED(hr)) {
                LogError("Tab creation", hr);
                pending_popup_.reset();
                if (auto* state = host_.StateOf(id_)) {
                    state->page = PageKind::Crashed;
                    state->loading = false;
                }
                host_.TabChanged(id_);
                return;
            }
            Setup(controller);
        });
}

void Tab::Setup(ICoreWebView2Controller* controller) {
    controller_ = controller;
    controller_->get_CoreWebView2(webview_.put());
    if (!webview_) return;

    ComPtr<ICoreWebView2Settings> settings;
    if (SUCCEEDED(webview_->get_Settings(settings.put()))) {
        // Websites must have no way to talk to the browser.
        settings->put_IsWebMessageEnabled(FALSE);
        settings->put_AreHostObjectsAllowed(FALSE);
        if (const auto s4 = GHOST_QUERY(ICoreWebView2Settings4, settings.get())) {
            s4->put_IsPasswordAutosaveEnabled(FALSE);
            s4->put_IsGeneralAutofillEnabled(FALSE);
        }
    }
    ListenToPage();
    ListenToNavigation();
    ListenToRequests();
    ListenToSecurity();

    if (const auto popup = std::exchange(pending_popup_, nullptr)) {
        popup->args->put_NewWindow(webview_.get());
        popup->args->put_Handled(TRUE);
        // about:blank popups never report a navigation.
        if (auto* state = host_.StateOf(id_)) state->loading = false;
    } else if (!pending_url_.empty()) {
        webview_->Navigate(ToWide(std::exchange(pending_url_, {})).c_str());
    }
    host_.TabReady(id_);
}

void Tab::ListenToPage() {
    EventRegistrationToken token{};
    webview_->add_DocumentTitleChanged(GHOST_CALLBACK(ICoreWebView2DocumentTitleChangedEventHandler, Guard([this](ICoreWebView2* view, IUnknown*) {
        CoString title;
        view->get_DocumentTitle(title.put());
        if (auto* state = host_.StateOf(id_)) state->title = ToUtf8(title.str().substr(0, 512));
        host_.TabTitled(id_);
        host_.TabChanged(id_);
    })), &token);

    webview_->add_ContainsFullScreenElementChanged(GHOST_CALLBACK(ICoreWebView2ContainsFullScreenElementChangedEventHandler, Guard([this](ICoreWebView2* view, IUnknown*) {
        BOOL on = FALSE;
        view->get_ContainsFullScreenElement(&on);
        host_.TabFullScreen(id_, on != FALSE);
    })), &token);

    webview_->add_WindowCloseRequested(GHOST_CALLBACK(ICoreWebView2WindowCloseRequestedEventHandler, Guard([this](ICoreWebView2*, IUnknown*) {
        host_.TabCloseRequested(id_);
    })), &token);

    webview_->add_ProcessFailed(GHOST_CALLBACK(ICoreWebView2ProcessFailedEventHandler, Guard([this](ICoreWebView2*, ICoreWebView2ProcessFailedEventArgs* args) {
        COREWEBVIEW2_PROCESS_FAILED_KIND kind{};
        args->get_ProcessFailedKind(&kind);
        // Chromium restarts its helper processes and a dead frame on its own.
        if (kind != COREWEBVIEW2_PROCESS_FAILED_KIND_BROWSER_PROCESS_EXITED && kind != COREWEBVIEW2_PROCESS_FAILED_KIND_RENDER_PROCESS_EXITED) return;
        Log("A page process ended, kind " + std::to_string(static_cast<int>(kind)));
        if (auto* state = host_.StateOf(id_)) {
            state->page = PageKind::Crashed;
            state->loading = state->audible = false;
        }
        host_.TabChanged(id_);
        if (kind == COREWEBVIEW2_PROCESS_FAILED_KIND_BROWSER_PROCESS_EXITED) host_.TabBrowserProcessGone(id_);
    })), &token);

    if (const auto view8 = GHOST_QUERY(ICoreWebView2_8, webview_.get())) {
        view8->add_IsDocumentPlayingAudioChanged(GHOST_CALLBACK(ICoreWebView2IsDocumentPlayingAudioChangedEventHandler, Guard([this](ICoreWebView2* view, IUnknown*) {
            BOOL playing = FALSE;
            if (const auto v8 = GHOST_QUERY(ICoreWebView2_8, view)) v8->get_IsDocumentPlayingAudio(&playing);
            if (auto* state = host_.StateOf(id_)) state->audible = playing != FALSE;
            host_.TabChanged(id_);
        })), &token);
    }
    if (const auto view15 = GHOST_QUERY(ICoreWebView2_15, webview_.get())) {
        view15->add_FaviconChanged(GHOST_CALLBACK(ICoreWebView2FaviconChangedEventHandler, Guard([this](ICoreWebView2*, IUnknown*) { LoadFavicon(); })), &token);
    }
    controller_->add_ZoomFactorChanged(GHOST_CALLBACK(ICoreWebView2ZoomFactorChangedEventHandler, Guard([this](ICoreWebView2Controller* controller, IUnknown*) {
        double zoom = 1;
        controller->get_ZoomFactor(&zoom);
        if (auto* state = host_.StateOf(id_)) state->zoom_percent = static_cast<int>(std::lround(zoom * 100));
        host_.TabChanged(id_);
    })), &token);
    controller_->add_AcceleratorKeyPressed(GHOST_CALLBACK(ICoreWebView2AcceleratorKeyPressedEventHandler, Guard([this](ICoreWebView2Controller*, ICoreWebView2AcceleratorKeyPressedEventArgs* args) {
        if (host_.HandleKey(args)) args->put_Handled(TRUE);
    })), &token);
}

void Tab::ListenToNavigation() {
    EventRegistrationToken token{};
    webview_->add_NavigationStarting(GHOST_CALLBACK(ICoreWebView2NavigationStartingEventHandler, Guard([this](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs*) {
        if (auto* state = host_.StateOf(id_)) {
            state->loading = true;
            state->page = PageKind::Web;
        }
        host_.TabNavigated(id_);
        host_.TabChanged(id_);
    })), &token);

    webview_->add_SourceChanged(GHOST_CALLBACK(ICoreWebView2SourceChangedEventHandler, Guard([this](ICoreWebView2* view, ICoreWebView2SourceChangedEventArgs* args) {
        CoString source;
        view->get_Source(source.put());
        if (auto* state = host_.StateOf(id_)) {
            auto next = ToUtf8(source.str());
            if (url::OriginOf(next) != url::OriginOf(state->url)) state->favicon.clear();
            state->url = std::move(next);
        }
        // Pages that change their address without loading a new document.
        BOOL new_document = TRUE;
        args->get_IsNewDocument(&new_document);
        if (!new_document) host_.TabVisited(id_);
        host_.TabChanged(id_);
    })), &token);

    webview_->add_HistoryChanged(GHOST_CALLBACK(ICoreWebView2HistoryChangedEventHandler, Guard([this](ICoreWebView2*, IUnknown*) { RefreshHistory(); })), &token);

    webview_->add_NavigationCompleted(GHOST_CALLBACK(ICoreWebView2NavigationCompletedEventHandler, Guard([this](ICoreWebView2* view, ICoreWebView2NavigationCompletedEventArgs* args) {
        // A cancelled load or a download leaves the previous page in place.
        CoString source;
        view->get_Source(source.put());
        if (auto* state = host_.StateOf(id_)) {
            state->loading = false;
            state->url = ToUtf8(source.str());
            state->security = reported_security_;
        }
        BOOL success = FALSE;
        args->get_IsSuccess(&success);
        if (success) host_.TabVisited(id_);
        host_.TabChanged(id_);
    })), &token);
}

void Tab::ListenToRequests() {
    EventRegistrationToken token{};
    webview_->add_NewWindowRequested(GHOST_CALLBACK(ICoreWebView2NewWindowRequestedEventHandler, Guard([this](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* args) {
        args->put_Handled(TRUE);  // never let WebView2 open its own bare window
        BOOL by_user = FALSE;
        args->get_IsUserInitiated(&by_user);
        if (!by_user) return;  // popup blocker
        auto request = std::make_shared<PopupRequest>();
        request->args = args;
        if (SUCCEEDED(args->GetDeferral(request->deferral.put()))) host_.TabPopup(id_, std::move(request));
    })), &token);

    webview_->add_PermissionRequested(GHOST_CALLBACK(ICoreWebView2PermissionRequestedEventHandler, Guard([this](ICoreWebView2*, ICoreWebView2PermissionRequestedEventArgs* args) {
        args->put_State(COREWEBVIEW2_PERMISSION_STATE_DENY);
        // Every answer counts once; nothing is remembered in the profile.
        if (const auto args3 = GHOST_QUERY(ICoreWebView2PermissionRequestedEventArgs3, args)) {
            args3->put_SavesInProfile(FALSE);
            args3->put_Handled(TRUE);
        }
        COREWEBVIEW2_PERMISSION_KIND kind{};
        args->get_PermissionKind(&kind);
        const char* name = PermissionName(kind);
        if (!name) return;
        CoString uri;
        args->get_Uri(uri.put());
        PermissionRequest request;
        request.tab = id_;
        request.prompt.origin = url::OriginOf(ToUtf8(uri.str()));
        request.prompt.kind = name;
        ComPtr<ICoreWebView2Deferral> deferral;
        if (FAILED(args->GetDeferral(deferral.put()))) return;
        request.answer = [args = ComPtr<ICoreWebView2PermissionRequestedEventArgs>(args), deferral](bool allow) {
            args->put_State(allow ? COREWEBVIEW2_PERMISSION_STATE_ALLOW : COREWEBVIEW2_PERMISSION_STATE_DENY);
            deferral->Complete();
        };
        host_.TabPermission(std::move(request));
    })), &token);

    if (const auto view4 = GHOST_QUERY(ICoreWebView2_4, webview_.get())) {
        view4->add_DownloadStarting(GHOST_CALLBACK(ICoreWebView2DownloadStartingEventHandler, Guard([this](ICoreWebView2*, ICoreWebView2DownloadStartingEventArgs* args) {
            args->put_Handled(TRUE);  // the browser has its own list
            auto request = std::make_shared<DownloadRequest>();
            request->args = args;
            CoString path, uri;
            if (FAILED(args->GetDeferral(request->deferral.put())) || FAILED(args->get_DownloadOperation(request->operation.put())) ||
                FAILED(args->get_ResultFilePath(path.put()))) {
                args->put_Cancel(TRUE);
                return;
            }
            request->operation->get_Uri(uri.put());
            request->path = path.str();
            request->url = ToUtf8(uri.str());
            host_.TabDownload(id_, std::move(request));
        })), &token);
    }
}

void Tab::ListenToSecurity() {
    // The connection state comes from Chromium's own verdict, which also covers
    // mixed content and accepted certificate errors.
    webview_->GetDevToolsProtocolEventReceiver(L"Security.visibleSecurityStateChanged", security_events_.put());
    if (!security_events_) return;
    EventRegistrationToken token{};
    security_events_->add_DevToolsProtocolEventReceived(GHOST_CALLBACK(ICoreWebView2DevToolsProtocolEventReceivedEventHandler, Guard([this](ICoreWebView2*, ICoreWebView2DevToolsProtocolEventReceivedEventArgs* args) {
        CoString json;
        args->get_ParameterObjectAsJson(json.put());
        reported_security_ = ParseSecurityEvent(ToUtf8(json.str()));
        if (auto* state = host_.StateOf(id_)) state->security = reported_security_;
        host_.TabChanged(id_);
    })), &token);
    webview_->CallDevToolsProtocolMethod(L"Security.enable", L"{}", nullptr);
}

void Tab::LoadFavicon() {
    const auto view15 = GHOST_QUERY(ICoreWebView2_15, webview_.get());
    if (!view15) return;
    view15->GetFavicon(COREWEBVIEW2_FAVICON_IMAGE_FORMAT_PNG, GHOST_CALLBACK(ICoreWebView2GetFaviconCompletedHandler, Guard([this](HRESULT hr, IStream* stream) {
        auto* state = host_.StateOf(id_);
        if (!state) return;
        const auto bytes = SUCCEEDED(hr) ? ReadStream(stream, kMaxFavicon) : std::vector<unsigned char>{};
        state->favicon = bytes.empty() ? std::string() : "data:image/png;base64," + Base64(bytes);
        host_.TabChanged(id_);
    })));
}

void Tab::RefreshHistory() {
    auto* state = host_.StateOf(id_);
    if (!state || !webview_) return;
    BOOL back = FALSE, forward = FALSE;
    webview_->get_CanGoBack(&back);
    webview_->get_CanGoForward(&forward);
    state->can_go_back = back != FALSE;
    state->can_go_forward = forward != FALSE;
    host_.TabChanged(id_);
}

void Tab::Navigate(const std::string& target) {
    if (auto* state = host_.StateOf(id_)) {
        state->page = PageKind::Web;
        state->url = target;
        state->loading = true;
        state->security = Security::Unknown;
    }
    host_.TabChanged(id_);
    if (webview_) {
        if (FAILED(webview_->Navigate(ToWide(target).c_str())))
            if (auto* state = host_.StateOf(id_)) state->loading = false;
        return;
    }
    pending_url_ = target;
    Ensure();
}

void Tab::AdoptPopup(std::shared_ptr<PopupRequest> popup) {
    if (auto* state = host_.StateOf(id_)) {
        state->page = PageKind::Web;
        state->loading = true;
    }
    pending_popup_ = std::move(popup);
    Ensure();
}

void Tab::Back() { if (webview_) webview_->GoBack(); }
void Tab::Forward() { if (webview_) webview_->GoForward(); }
void Tab::Stop() { if (webview_) webview_->Stop(); }

void Tab::Reload(bool ignore_cache) {
    if (!webview_) {
        const auto* state = host_.StateOf(id_);
        if (state && !state->url.empty()) Navigate(std::string(state->url));
        return;
    }
    if (ignore_cache) webview_->CallDevToolsProtocolMethod(L"Page.reload", L"{\"ignoreCache\":true}", nullptr);
    else webview_->Reload();
}

void Tab::ToggleMute() {
    const auto view8 = GHOST_QUERY(ICoreWebView2_8, webview_.get());
    if (!view8) return;
    BOOL muted = FALSE;
    view8->get_IsMuted(&muted);
    view8->put_IsMuted(muted ? FALSE : TRUE);
    if (auto* state = host_.StateOf(id_)) state->muted = !muted;
    host_.TabChanged(id_);
}

void Tab::SetZoom(int percent) { if (controller_) controller_->put_ZoomFactor(percent / 100.0); }

ComPtr<ICoreWebView2Find> Tab::Finder() const {
    ComPtr<ICoreWebView2Find> find;
    if (const auto view28 = GHOST_QUERY(ICoreWebView2_28, webview_.get())) view28->get_Find(find.put());
    return find;
}

void Tab::Find(const std::string& text) {
    const auto find = Finder();
    const auto env15 = GHOST_QUERY(ICoreWebView2Environment15, environment_->get());
    if (!find || !env15) return;
    if (text.empty()) {
        find->Stop();
        host_.TabFindResult(id_, 0, 0);
        return;
    }
    if (!find_listening_) {
        find_listening_ = true;
        EventRegistrationToken token{};
        const auto report = [this] {
            const auto f = Finder();
            INT32 count = 0, active = 0;
            if (f) {
                f->get_MatchCount(&count);
                f->get_ActiveMatchIndex(&active);
            }
            host_.TabFindResult(id_, count, active);
        };
        find->add_MatchCountChanged(GHOST_CALLBACK(ICoreWebView2FindMatchCountChangedEventHandler, Guard([report](ICoreWebView2Find*, IUnknown*) { report(); })), &token);
        find->add_ActiveMatchIndexChanged(GHOST_CALLBACK(ICoreWebView2FindActiveMatchIndexChangedEventHandler, Guard([report](ICoreWebView2Find*, IUnknown*) { report(); })), &token);
    }
    ComPtr<ICoreWebView2FindOptions> options;
    if (FAILED(env15->CreateFindOptions(options.put()))) return;
    options->put_FindTerm(ToWide(text).c_str());
    options->put_ShouldHighlightAllMatches(TRUE);
    options->put_SuppressDefaultFindDialog(TRUE);
    find->Start(options.get(), GHOST_CALLBACK(ICoreWebView2FindStartCompletedHandler, [](HRESULT) {}));
}

void Tab::FindMove(bool forward) {
    const auto find = Finder();
    if (!find) return;
    if (forward) find->FindNext();
    else find->FindPrevious();
}

void Tab::CloseFind() {
    if (const auto find = Finder()) find->Stop();
}

void Tab::Place(const RECT& bounds, bool visible) {
    if (!controller_) return;
    if (visible) controller_->put_Bounds(bounds);
    controller_->put_IsVisible(visible ? TRUE : FALSE);
}

void Tab::Drain() {
    Place({}, false);
    if (const auto view8 = GHOST_QUERY(ICoreWebView2_8, webview_.get())) view8->put_IsMuted(TRUE);
    if (webview_) webview_->Navigate(L"about:blank");
}

void Tab::Focus() { if (controller_) controller_->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC); }
void Tab::ParentMoved() { if (controller_) controller_->NotifyParentWindowPositionChanged(); }
bool Tab::GetPlacement(RECT* bounds, BOOL* visible) const {
    return controller_ && SUCCEEDED(controller_->get_Bounds(bounds)) && SUCCEEDED(controller_->get_IsVisible(visible));
}

}  // namespace ghost::app
