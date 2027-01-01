#include "app/browser_window.h"

#include <dwmapi.h>
#include <shlwapi.h>
#include <wtsapi32.h>

#include <algorithm>
#include <cmath>
#include <ctime>
#include <iterator>
#include <string_view>
#include <utility>

#include "app/resource.h"
#include "app/ui_files.h"
#include "core/url.h"

namespace ghost::app {
namespace {

constexpr UINT kTaskMessage = WM_APP + 1;
constexpr wchar_t kToolbarClass[] = L"GhostBrowserToolbar";
constexpr size_t kMaxWaitingPermissions = 4;
// The .invalid domain can never exist, and requests for it are answered from
// the executable before they reach the network.
constexpr wchar_t kUiOrigin[] = L"https://ghost-ui.invalid/";
constexpr char kUiHeaders[] =
    "Cache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\n"
    "Content-Security-Policy: default-src 'none'; script-src 'self'; style-src 'self'; img-src data:; base-uri 'none'; form-action 'none'; frame-ancestors 'none'\r\n"
    "Content-Type: ";

bool IsUiUrl(const std::wstring& url) { return url.starts_with(kUiOrigin); }

enum MenuItem : UINT {
    kMenuNewTab = 1, kMenuStealth, kMenuIsolated, kMenuReopen, kMenuFind, kMenuPrint, kMenuZoomIn, kMenuZoomOut,
    kMenuFullScreen, kMenuDevTools, kMenuQuit, kMenuReload, kMenuDuplicate, kMenuMute, kMenuClose, kMenuCloseOthers,
    kMenuHistory, kMenuBookmarks, kMenuDownloads, kMenuSettings, kMenuPasswords, kMenuTor, kMenuIdentity, kMenuCircuit,
};

UINT Popup(HWND hwnd, HMENU menu, POINT at, UINT align) {
    SetForegroundWindow(hwnd);
    return static_cast<UINT>(TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON | align, at.x, at.y, hwnd, nullptr));
}

}  // namespace

BrowserWindow::BrowserWindow(HINSTANCE instance) : instance_(instance), janitor_(std::make_shared<FolderJanitor>(DataFolder() / L"isolated")) {
    saved_placement_.length = sizeof(saved_placement_);
    janitor_->SweepAll();
    store_ = Store::Open(DataFolder() / L"ghost.db");
    if (store_->was_damaged()) Log("The database was damaged and has been replaced");
    if (store_->in_memory()) Log("The database could not be opened");
    store_->ExpireHistory(static_cast<int64_t>(std::time(nullptr)));
    const auto post = [box = mailbox_](std::function<void()> task) {
        std::lock_guard lock(box->mutex);
        if (!box->window) return;
        box->tasks.push_back(std::move(task));
        PostMessageW(box->window, kTaskMessage, 0, 0);
    };
    privacy_ = std::make_unique<Privacy>(*store_, post, [this] { AskForNormalDns(); });
    tor_ = std::make_unique<TorService>(post, [this] { TorChanged(); });
    passwords_ = std::make_unique<Passwords>(post, [this] { PasswordsChanged(); });
    main_environment_ = std::make_shared<WebEnvironment>(DataFolder() / L"profile", privacy_->browser_arguments());
    ui_environment_ = std::make_shared<WebEnvironment>(DataFolder() / L"ui", L"");
    downloads_ = std::make_unique<DownloadManager>(*store_, [this] { DownloadsChanged(); }, [this](TabId id) { ReleaseDrainedTab(id); });
}

BrowserWindow::~BrowserWindow() = default;

bool BrowserWindow::Create(int show) {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WindowProc;
    wc.hInstance = instance_;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(instance_, MAKEINTRESOURCEW(IDI_GHOST));
    wc.hbrBackground = CreateSolidBrush(SystemUsesDarkMode() ? RGB(27, 31, 36) : RGB(248, 249, 251));
    wc.lpszClassName = kWindowClass;
    if (!RegisterClassExW(&wc)) return false;
    WNDCLASSEXW bar{};
    bar.cbSize = sizeof(bar);
    bar.lpfnWndProc = ToolbarProc;
    bar.hInstance = instance_;
    bar.hCursor = wc.hCursor;
    bar.hbrBackground = wc.hbrBackground;
    bar.lpszClassName = kToolbarClass;
    if (!RegisterClassExW(&bar)) return false;
    const UINT dpi = GetDpiForSystem();
    const auto scaled = [dpi](int v) { return MulDiv(v, static_cast<int>(dpi), 96); };
    if (!CreateWindowExW(0, kWindowClass, L"Ghost Browser", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT,
                         scaled(1280), scaled(820), nullptr, nullptr, instance_, this))
        return false;
    toolbar_ = CreateWindowExW(0, kToolbarClass, L"", WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN | WS_CLIPSIBLINGS, 0, 0, 0, 0, hwnd_, nullptr, instance_, this);
    if (!toolbar_) return false;
    const BOOL dark = SystemUsesDarkMode() ? TRUE : FALSE;
    DwmSetWindowAttribute(hwnd_, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof(dark));
    ShowWindow(hwnd_, show);
    {
        std::lock_guard lock(mailbox_->mutex);
        mailbox_->window = hwnd_;
    }
    SetTimer(hwnd_, kJanitorTimer, 1000, nullptr);
    WTSRegisterSessionNotification(hwnd_, NOTIFY_FOR_THIS_SESSION);
    CreateToolbar();
    return true;
}

void BrowserWindow::Start(const std::string& url, bool restore) {
    if (restore) SetTimer(hwnd_, kListTimer, 30 * 1000, nullptr);  // not in the self test
    if (restore && store_->settings().restore_tabs) {
        const auto session = ParseSession(ReadWholeFile(DataFolder() / L"session.json"));
        TabId active = 0;
        for (size_t i = 0; i < session.tabs.size(); ++i) {
            // Restored tabs load only when first shown.
            const TabId id = OpenTab(SecurityMode::Normal, "", false);
            if (auto* state = model_.Find(id)) {
                state->url = session.tabs[i].url;
                state->title = session.tabs[i].title;
                state->page = PageKind::Web;
            }
            if (i == session.active) active = id;
        }
        if (active && url.empty()) ActivateTab(active);
    }
    if (!url.empty()) OpenTab(SecurityMode::Normal, url, true);
    if (model_.empty()) OpenTab(SecurityMode::Normal, "", true);
}

// ── Window ───────────────────────────────────────────────────

LRESULT CALLBACK BrowserWindow::WindowProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) {
        auto* self = static_cast<BrowserWindow*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        self->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    if (auto* self = reinterpret_cast<BrowserWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA))) return self->Handle(msg, wp, lp);
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT CALLBACK BrowserWindow::ToolbarProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams));
    auto* self = reinterpret_cast<BrowserWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_SETFOCUS && self && self->ui_controller_) {
        self->ui_controller_->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT BrowserWindow::Handle(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case kTaskMessage:
            // Carries no data, so a forged message can only run our own queue.
            RunTasks();
            return 0;
        case WM_SIZE:
            if (wp != SIZE_MINIMIZED) Layout();
            return 0;
        case WM_MOVE:
            if (ui_controller_) ui_controller_->NotifyParentWindowPositionChanged();
            if (auto* tab = FindTab(model_.active_id())) tab->ParentMoved();
            return 0;
        case WM_DPICHANGED: {
            const auto* r = reinterpret_cast<const RECT*>(lp);
            SetWindowPos(hwnd_, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
            Layout();
            return 0;
        }
        case WM_GETMINMAXINFO:
            reinterpret_cast<MINMAXINFO*>(lp)->ptMinTrackSize = {480, 320};
            return 0;
        case WM_SETFOCUS: {
            const auto* state = model_.Active();
            auto* tab = FindTab(model_.active_id());
            if (state && state->page == PageKind::Web && tab && tab->ready()) tab->Focus();
            else if (ui_controller_) ui_controller_->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
            return 0;
        }
        case WM_KEYDOWN:
        case WM_SYSKEYDOWN: {
            const KeyChord chord{static_cast<unsigned>(wp), GetKeyState(VK_CONTROL) < 0, GetKeyState(VK_SHIFT) < 0, GetKeyState(VK_MENU) < 0};
            if (RunShortcut(chord, false)) return 0;
            break;
        }
        case WM_COPYDATA: {
            const auto* data = reinterpret_cast<const COPYDATASTRUCT*>(lp);
            if (closing_ || !data || data->dwData != kOpenUrlMessage || data->cbData > 32 * 1024) return FALSE;
            if (IsIconic(hwnd_)) ShowWindow(hwnd_, SW_RESTORE);
            SetForegroundWindow(hwnd_);
            const std::string target(static_cast<const char*>(data->lpData), data->cbData);
            if (url::IsWebUrl(target)) Post([this, target] { OpenTab(SecurityMode::Normal, target, true); });
            return TRUE;
        }
        case WM_TIMER:
            if (wp == kSaveTimer) {
                KillTimer(hwnd_, kSaveTimer);
                save_scheduled_ = false;
                SaveSession();
            } else if (wp == kJanitorTimer) {
                janitor_->Work();
                PasswordTick();
            } else if (wp == kListTimer) {
                SetTimer(hwnd_, kListTimer, 60 * 60 * 1000, nullptr);
                privacy_->UpdateListsIfOld();
            } else if (wp == kDownloadTimer) {
                KillTimer(hwnd_, kDownloadTimer);
                downloads_dirty_ = false;
                PageChanged("downloads");
                ScheduleUpdate();
            }
            return 0;
        case WM_WTSSESSION_CHANGE:
            if (wp == WTS_SESSION_LOCK || wp == WTS_SESSION_LOGOFF) passwords_->Lock();
            return 0;
        case WM_POWERBROADCAST:
            if (wp == PBT_APMSUSPEND) passwords_->Lock();
            return TRUE;
        case WM_ENDSESSION:
            if (wp) SaveSession();
            return 0;
        case WM_CLOSE: {
            if (asking_to_close_) return 0;
            asking_to_close_ = true;
            const bool close = ConfirmClose();
            asking_to_close_ = false;
            if (!close) {
                if (model_.empty()) OpenPage(PageKind::Downloads);
                return 0;
            }
            SaveSession();
            DestroyWindow(hwnd_);
            return 0;
        }
        case WM_DESTROY:
            Shutdown();
            PostQuitMessage(0);
            return 0;
        default:
            break;
    }
    return DefWindowProcW(hwnd_, msg, wp, lp);
}

void BrowserWindow::Shutdown() {
    closing_ = true;
    tasks_.clear();
    {
        std::lock_guard lock(mailbox_->mutex);
        mailbox_->window = nullptr;
        mailbox_->tasks.clear();
    }
    for (auto& request : permissions_) request.Answer(false);
    permissions_.clear();
    WTSUnRegisterSessionNotification(hwnd_);
    ForgetPending();
    passwords_->Lock();
    passwords_->ClearClipboard();
    downloads_->CancelAll();
    draining_.clear();
    tor_->Stop();
    tabs_.clear();  // closes every page; Isolated folders go to the janitor
    ui_.reset();
    if (const auto controller = std::exchange(ui_controller_, {})) controller->Close();
    ShowWindow(hwnd_, SW_HIDE);
    main_environment_.reset();
    ui_environment_.reset();
    // Anything still locked after this is removed at the next start.
    janitor_->WorkUntil(5000);
}

void BrowserWindow::Post(std::function<void()> task) {
    if (closing_) return;
    tasks_.push_back(std::move(task));
    PostMessageW(hwnd_, kTaskMessage, 0, 0);
}

void BrowserWindow::RunTasks() {
    {
        std::lock_guard lock(mailbox_->mutex);
        for (auto& task : mailbox_->tasks) tasks_.push_back(std::move(task));
        mailbox_->tasks.clear();
    }
    // Tasks may open a menu, which runs its own message loop and comes back here.
    while (!closing_ && !tasks_.empty()) {
        const auto task = std::move(tasks_.front());
        tasks_.pop_front();
        task();
    }
}

// ── Toolbar ──────────────────────────────────────────────────

void BrowserWindow::CreateToolbar() {
    ui_environment_->CreateController(toolbar_, true, [this](HRESULT hr, ICoreWebView2Controller* controller) {
        if (closing_) {
            if (controller) controller->Close();
            return;
        }
        if (FAILED(hr)) {
            LogError("Toolbar creation", hr);
            MessageBoxW(hwnd_, L"Ghost Browser could not start its interface.\n\nDetails are in errors.log in the GhostBrowser folder under your local app data.",
                        L"Ghost Browser", MB_OK | MB_ICONERROR);
            DestroyWindow(hwnd_);
            return;
        }
        SetupToolbar(controller);
    });
}

void BrowserWindow::SetupToolbar(ICoreWebView2Controller* controller) {
    ui_controller_ = controller;
    ui_controller_->get_CoreWebView2(ui_.put());
    if (!ui_) return;

    ComPtr<ICoreWebView2Settings> settings;
    if (SUCCEEDED(ui_->get_Settings(settings.put()))) {
        settings->put_AreDevToolsEnabled(FALSE);
        settings->put_AreDefaultContextMenusEnabled(FALSE);
        settings->put_AreHostObjectsAllowed(FALSE);
        settings->put_IsStatusBarEnabled(FALSE);
        settings->put_IsZoomControlEnabled(FALSE);
        if (const auto s3 = GHOST_QUERY(ICoreWebView2Settings3, settings.get())) s3->put_AreBrowserAcceleratorKeysEnabled(FALSE);
    }

    EventRegistrationToken token{};
    ui_->AddWebResourceRequestedFilter(L"*", COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL);
    ui_->add_WebResourceRequested(GHOST_CALLBACK(ICoreWebView2WebResourceRequestedEventHandler, [this](ICoreWebView2*, ICoreWebView2WebResourceRequestedEventArgs* args) { ServeUiFile(args); }), &token);
    ui_->add_WebMessageReceived(GHOST_CALLBACK(ICoreWebView2WebMessageReceivedEventHandler, [this](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* args) { OnToolbarMessage(args); }), &token);
    // The toolbar never leaves its own page.
    ui_->add_NavigationStarting(GHOST_CALLBACK(ICoreWebView2NavigationStartingEventHandler, [](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* args) {
        CoString uri;
        args->get_Uri(uri.put());
        if (!IsUiUrl(uri.str())) args->put_Cancel(TRUE);
    }), &token);
    ui_->add_NewWindowRequested(GHOST_CALLBACK(ICoreWebView2NewWindowRequestedEventHandler, [](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* args) { args->put_Handled(TRUE); }), &token);
    ui_->add_ProcessFailed(GHOST_CALLBACK(ICoreWebView2ProcessFailedEventHandler, [this](ICoreWebView2*, ICoreWebView2ProcessFailedEventArgs* args) {
        COREWEBVIEW2_PROCESS_FAILED_KIND kind{};
        args->get_ProcessFailedKind(&kind);
        if (kind != COREWEBVIEW2_PROCESS_FAILED_KIND_BROWSER_PROCESS_EXITED && kind != COREWEBVIEW2_PROCESS_FAILED_KIND_RENDER_PROCESS_EXITED) return;
        Log("The toolbar process ended");
        Post([this] {
            ui_ready_ = false;
            ui_.reset();
            if (const auto old = std::exchange(ui_controller_, {})) old->Close();
            if (++ui_failures_ > 3) {
                MessageBoxW(hwnd_, L"The browser interface keeps crashing and has to close. Your Normal tabs are saved.", L"Ghost Browser", MB_OK | MB_ICONERROR);
                PostMessageW(hwnd_, WM_CLOSE, 0, 0);
                return;
            }
            ui_environment_ = std::make_shared<WebEnvironment>(DataFolder() / L"ui", L"");
            CreateToolbar();
        });
    }), &token);
    ui_controller_->add_AcceleratorKeyPressed(GHOST_CALLBACK(ICoreWebView2AcceleratorKeyPressedEventHandler, [this](ICoreWebView2Controller*, ICoreWebView2AcceleratorKeyPressedEventArgs* args) {
        if (HandleKey(args)) args->put_Handled(TRUE);
    }), &token);

    Layout();
    ui_->Navigate((std::wstring(kUiOrigin) + L"index.html").c_str());
}

void BrowserWindow::ServeUiFile(ICoreWebView2WebResourceRequestedEventArgs* args) {
    ComPtr<ICoreWebView2WebResourceRequest> request;
    CoString uri;
    if (FAILED(args->get_Request(request.put())) || FAILED(request->get_Uri(uri.put()))) return;
    const auto target = ToUtf8(uri.str());
    if (target.starts_with("data:")) return;

    const UiFile* file = nullptr;
    for (size_t i = 0; i < kUiFileCount; ++i)
        if (target == ToUtf8(kUiOrigin) + kUiFiles[i].name) file = &kUiFiles[i];

    ComPtr<IStream> body;
    std::string headers(kUiHeaders);
    if (file) {
        *body.put() = SHCreateMemStream(file->data, static_cast<UINT>(file->size));
        const std::string_view name(file->name);
        headers += name.ends_with(".html") ? "text/html; charset=utf-8" : name.ends_with(".css") ? "text/css; charset=utf-8" : "text/javascript; charset=utf-8";
    } else {
        headers += "text/plain";
    }
    ComPtr<ICoreWebView2WebResourceResponse> response;
    if (ui_environment_ && ui_environment_->get() &&
        SUCCEEDED(ui_environment_->get()->CreateWebResourceResponse(body.get(), file ? 200 : 404, file ? L"OK" : L"Not Found", ToWide(headers).c_str(), response.put())))
        args->put_Response(response.get());
}

void BrowserWindow::OnToolbarMessage(ICoreWebView2WebMessageReceivedEventArgs* args) {
    CoString source, json;
    args->get_Source(source.put());
    if (!IsUiUrl(source.str()) || FAILED(args->get_WebMessageAsJson(json.put()))) return;
    if (auto message = ParseUiMessage(ToUtf8(json.str()))) Post([this, m = std::move(*message)] { Execute(m); });
    else Log("Rejected a malformed toolbar message");
}

void BrowserWindow::SendToToolbar(const std::string& json) {
    if (ui_ && ui_ready_) ui_->PostWebMessageAsJson(ToWide(json).c_str());
}

void BrowserWindow::FocusToolbar(const char* message) {
    if (!ui_ready_) {
        focus_when_ready_ = message;
        return;
    }
    ui_controller_->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
    SendToToolbar(std::string("{\"type\":\"") + message + "\"}");
}

void BrowserWindow::ScheduleUpdate() {
    if (std::exchange(update_scheduled_, true)) return;
    Post([this] { Update(); });
}

void BrowserWindow::Update() {
    update_scheduled_ = false;
    UiState state;
    state.model = &model_;
    for (const auto& request : permissions_) {
        if (request.tab != model_.active_id()) continue;
        state.permission = request.prompt;
        break;
    }
    state.find_matches = find_matches_;
    state.find_active = find_active_;
    if (const auto* tab = model_.Active(); tab && tab->mode == SecurityMode::Normal && tab->page == PageKind::Web) state.bookmarked = store_->FindBookmark(tab->url).has_value();
    if (const auto* tab = model_.Active(); tab && tab->page == PageKind::Web && url::IsWebUrl(tab->url)) {
        const auto site_host = url::HostOf(tab->url);
        state.protection_site = privacy_->SiteOf(site_host);
        state.protection_on = privacy_->IsProtected(tab->mode, site_host);
    }
    state.tor = tor_->status();
    state.passwords = PasswordUiState();
    state.downloads_active = downloads_->running();
    state.downloads_percent = downloads_->percent();
    SendToToolbar(SerializeUiState(state));

    const auto* active = model_.Active();
    const auto title = active && !active->title.empty() ? ToWide(active->title) + L" - Ghost Browser" : std::wstring(L"Ghost Browser");
    SetWindowTextW(hwnd_, title.c_str());
    Layout();
    // Not restarted while pending, or a page that keeps changing its title
    // would put off saving forever.
    if (!std::exchange(save_scheduled_, true)) SetTimer(hwnd_, kSaveTimer, 1500, nullptr);
}

void BrowserWindow::Layout() {
    RECT client{};
    if (closing_ || !GetClientRect(hwnd_, &client) || client.right <= 0 || client.bottom <= 0) return;
    const auto* state = model_.Active();
    auto* tab = FindTab(model_.active_id());
    const bool page = state && state->page == PageKind::Web && tab && tab->ready();

    double scale = GetDpiForWindow(hwnd_) / 96.0;
    if (const auto c3 = GHOST_QUERY(ICoreWebView2Controller3, ui_controller_.get())) c3->get_RasterizationScale(&scale);
    const bool hide_toolbar = page && page_full_screen_;
    const LONG top = hide_toolbar ? 0 : std::min<LONG>(static_cast<LONG>(std::ceil(toolbar_height_ * scale)), client.bottom);

    for (auto& [id, other] : tabs_)
        if (other.get() != tab || !page) other->Place({}, false);
    if (page) tab->Place({0, top, client.right, client.bottom}, true);
    // The toolbar page fills the window when it draws the page itself.
    // Suggestions cover part of the web page instead of pushing it down.
    const LONG overlay = static_cast<LONG>(std::ceil(overlay_height_ * scale));
    const LONG height = page ? std::min<LONG>(top + overlay, client.bottom) : client.bottom;
    SetWindowPos(toolbar_, HWND_TOP, 0, 0, client.right, height, SWP_NOACTIVATE | (hide_toolbar ? SWP_HIDEWINDOW : SWP_SHOWWINDOW));
    if (ui_controller_) {
        if (!hide_toolbar) ui_controller_->put_Bounds({0, 0, client.right, height});
        ui_controller_->put_IsVisible(hide_toolbar ? FALSE : TRUE);
    }
}

// ── Commands ─────────────────────────────────────────────────

void BrowserWindow::Execute(const UiMessage& m) {
    if (closing_ || ExecutePageCommand(m) || ExecutePasswordCommand(m)) return;
    Tab* tab = FindTab(m.tab ? m.tab : model_.active_id());
    switch (m.command) {
        case Command::Ready:
            ui_ready_ = true;
            Update();
            if (!focus_when_ready_.empty()) FocusToolbar(std::exchange(focus_when_ready_, {}).c_str());
            break;
        case Command::Layout:
            if (toolbar_height_ == m.height && overlay_height_ == m.overlay) break;
            toolbar_height_ = m.height;
            overlay_height_ = m.overlay;
            Layout();
            break;
        case Command::NewTab: OpenTab(m.mode, "", true); break;
        case Command::CloseTab: CloseTab(m.tab ? m.tab : model_.active_id()); break;
        case Command::ActivateTab: ActivateTab(m.tab); break;
        case Command::MoveTab:
            model_.Move(m.tab, static_cast<size_t>(m.index));
            ScheduleUpdate();
            break;
        case Command::ToggleMute: if (tab) tab->ToggleMute(); break;
        case Command::TabMenu: ShowTabMenu(m.tab); break;
        case Command::ReopenTab:
            if (const auto last = model_.PopClosed(); last && url::IsWebUrl(*last)) OpenTab(SecurityMode::Normal, *last, true);
            break;
        case Command::Navigate: {
            const auto target = url::ResolveInput(m.text, store_->settings().SearchUrl());
            if (!tab || (target.kind != url::InputKind::Navigate && target.kind != url::InputKind::Search)) break;
            if (const auto* state = model_.Active(); state && state->mode != SecurityMode::Tor && url::IsOnion(url::HostOf(target.url))) {
                Notice("This address only works in a Tor tab.");
                break;
            }
            tab->Navigate(target.url);
            tab->Focus();
            break;
        }
        case Command::Back: if (tab) tab->Back(); break;
        case Command::Forward: if (tab) tab->Forward(); break;
        case Command::Reload: if (tab) tab->Reload(false); break;
        case Command::HardReload: if (tab) tab->Reload(true); break;
        case Command::Stop: if (tab) tab->Stop(); break;
        case Command::FocusAddress: FocusToolbar("focusAddress"); break;
        case Command::FocusPage: if (tab) tab->Focus(); break;
        case Command::Menu: ShowMainMenu(); break;
        case Command::OpenFind:
            if (const auto* state = model_.Active(); state && state->page == PageKind::Web) FocusToolbar("openFind");
            break;
        case Command::Find: if (tab) tab->Find(m.text); break;
        case Command::FindNext: if (tab) tab->FindMove(true); break;
        case Command::FindPrevious: if (tab) tab->FindMove(false); break;
        case Command::CloseFind:
            // The bar also closes when switching tabs, so stop every search.
            for (auto& [id, t] : tabs_) t->CloseFind();
            find_matches_ = find_active_ = 0;
            break;
        case Command::ZoomIn: Zoom(1); break;
        case Command::ZoomOut: Zoom(-1); break;
        case Command::ZoomReset: Zoom(0); break;
        case Command::NextTab:
        case Command::PreviousTab:
            model_.ActivateRelative(m.command == Command::NextTab ? 1 : -1);
            ActivateTab(model_.active_id());
            break;
        case Command::TabByIndex:
            if (model_.ActivateIndex(static_cast<size_t>(m.index))) ActivateTab(model_.active_id());
            break;
        case Command::LastTab:
            if (!model_.empty() && model_.ActivateIndex(model_.size() - 1)) ActivateTab(model_.active_id());
            break;
        case Command::AnswerPermission:
            for (auto it = permissions_.begin(); it != permissions_.end(); ++it) {
                if (it->prompt.request != m.request) continue;
                auto request = std::move(*it);
                permissions_.erase(it);
                request.Answer(m.allow);
                ScheduleUpdate();
                break;
            }
            break;
        case Command::FullScreen:
            // A page in full screen has to leave it itself.
            if (page_full_screen_ && tab && tab->webview()) tab->webview()->ExecuteScript(L"document.exitFullscreen()", nullptr);
            else SetFullScreen(!full_screen_);
            break;
        case Command::Quit: PostMessageW(hwnd_, WM_CLOSE, 0, 0); break;
        default: break;
    }
}

bool BrowserWindow::RunShortcut(const KeyChord& chord, bool later) {
    auto message = ShortcutFor(chord);
    if (!message) return false;
    // Ctrl+T in a Stealth or Tor tab stays private, like the + button.
    if (const auto* state = model_.Active(); state && message->command == Command::NewTab && message->mode == SecurityMode::Normal && (state->mode == SecurityMode::Stealth || state->mode == SecurityMode::Tor))
        message->mode = state->mode;
    if (later) Post([this, m = *message] { Execute(m); });
    else Execute(*message);
    return true;
}

void BrowserWindow::ShowMainMenu() {
    const auto* state = model_.Active();
    const UINT page = state && state->page == PageKind::Web ? MF_ENABLED : MF_GRAYED;
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, kMenuNewTab, L"New tab\tCtrl+T");
    AppendMenuW(menu, MF_STRING, kMenuStealth, L"New Stealth tab\tCtrl+Shift+N");
    AppendMenuW(menu, MF_STRING, kMenuIsolated, L"New Isolated tab");
    AppendMenuW(menu, MF_STRING, kMenuTor, L"New Tor tab");
    AppendMenuW(menu, MF_STRING, kMenuReopen, L"Reopen closed tab\tCtrl+Shift+T");
    AppendMenuW(menu, MF_STRING | (tor_->ready() ? MF_ENABLED : MF_GRAYED), kMenuIdentity, L"New Tor identity\tCtrl+Shift+U");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kMenuHistory, L"History\tCtrl+H");
    AppendMenuW(menu, MF_STRING, kMenuBookmarks, L"Bookmarks\tCtrl+Shift+O");
    AppendMenuW(menu, MF_STRING, kMenuDownloads, L"Downloads\tCtrl+J");
    AppendMenuW(menu, MF_STRING, kMenuPasswords, L"Passwords");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | page, kMenuZoomIn, L"Zoom in\tCtrl++");
    AppendMenuW(menu, MF_STRING | page, kMenuZoomOut, L"Zoom out\tCtrl+-");
    AppendMenuW(menu, MF_STRING, kMenuFullScreen, L"Full screen\tF11");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | page, kMenuFind, L"Find in page\tCtrl+F");
    AppendMenuW(menu, MF_STRING | page, kMenuPrint, L"Print\tCtrl+P");
    AppendMenuW(menu, MF_STRING | page, kMenuDevTools, L"Developer tools\tF12");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kMenuSettings, L"Settings");
    AppendMenuW(menu, MF_STRING, kMenuQuit, L"Exit");

    RECT client{};
    GetClientRect(hwnd_, &client);
    POINT at{client.right, static_cast<LONG>(toolbar_height_ * GetDpiForWindow(hwnd_) / 96)};
    ClientToScreen(hwnd_, &at);
    const UINT chosen = Popup(hwnd_, menu, at, TPM_RIGHTALIGN);
    DestroyMenu(menu);

    const auto run = [this](Command command, SecurityMode mode = SecurityMode::Normal) {
        UiMessage m;
        m.command = command;
        m.mode = mode;
        Execute(m);
    };
    auto* tab = FindTab(model_.active_id());
    switch (chosen) {
        case kMenuNewTab: run(Command::NewTab); break;
        case kMenuStealth: run(Command::NewTab, SecurityMode::Stealth); break;
        case kMenuIsolated: run(Command::NewTab, SecurityMode::Isolated); break;
        case kMenuTor: run(Command::NewTab, SecurityMode::Tor); break;
        case kMenuIdentity: run(Command::NewIdentity); break;
        case kMenuReopen: run(Command::ReopenTab); break;
        case kMenuZoomIn: run(Command::ZoomIn); break;
        case kMenuZoomOut: run(Command::ZoomOut); break;
        case kMenuFullScreen: run(Command::FullScreen); break;
        case kMenuFind: run(Command::OpenFind); break;
        case kMenuPrint: if (tab && tab->webview()) tab->webview()->ExecuteScript(L"window.print()", nullptr); break;
        case kMenuDevTools: if (tab && tab->webview()) tab->webview()->OpenDevToolsWindow(); break;
        case kMenuQuit: run(Command::Quit); break;
        case kMenuHistory: OpenPage(PageKind::History); break;
        case kMenuBookmarks: OpenPage(PageKind::Bookmarks); break;
        case kMenuDownloads: OpenPage(PageKind::Downloads); break;
        case kMenuPasswords: OpenPage(PageKind::Passwords); break;
        case kMenuSettings: OpenPage(PageKind::Settings); break;
        default: break;
    }
}

void BrowserWindow::ShowTabMenu(TabId id) {
    const auto* state = model_.Find(id);
    if (!state) return;
    const UINT page = state->page == PageKind::Web ? MF_ENABLED : MF_GRAYED;
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING | page, kMenuReload, L"Reload");
    AppendMenuW(menu, MF_STRING | page, kMenuDuplicate, L"Duplicate");
    AppendMenuW(menu, MF_STRING | page, kMenuMute, state->muted ? L"Unmute" : L"Mute");
    if (state->mode == SecurityMode::Tor) AppendMenuW(menu, MF_STRING | (tor_->ready() ? page : MF_GRAYED), kMenuCircuit, L"New route through Tor");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kMenuClose, L"Close");
    AppendMenuW(menu, MF_STRING | (model_.size() > 1 ? MF_ENABLED : MF_GRAYED), kMenuCloseOthers, L"Close other tabs");
    POINT at{};
    GetCursorPos(&at);
    const UINT chosen = Popup(hwnd_, menu, at, TPM_LEFTALIGN);
    DestroyMenu(menu);

    // Messages ran while the menu was open, so the tab may be gone by now.
    state = model_.Find(id);
    auto* tab = FindTab(id);
    if (!state || !tab) return;
    switch (chosen) {
        case kMenuReload: tab->Reload(false); break;
        case kMenuDuplicate: OpenTab(state->mode, std::string(state->url), true, id); break;
        case kMenuMute: tab->ToggleMute(); break;
        case kMenuCircuit:
            if (const auto it = circuits_.find(tab->environment().get()); it != circuits_.end())
                if (const auto circuit = it->second.lock()) tor_->RenewCircuit(*circuit);
            tab->Reload(false);
            break;
        case kMenuClose: CloseTab(id); break;
        case kMenuCloseOthers: {
            std::vector<TabId> others;
            for (const auto& t : model_.tabs())
                if (t.id != id) others.push_back(t.id);
            for (const TabId other : others) CloseTab(other);
            break;
        }
        default: break;
    }
}

// ── Tabs ─────────────────────────────────────────────────────

Tab* BrowserWindow::FindTab(TabId id) {
    const auto it = tabs_.find(id);
    return it == tabs_.end() ? nullptr : it->second.get();
}

std::shared_ptr<WebEnvironment> BrowserWindow::EnvironmentFor(SecurityMode mode) {
    if (mode == SecurityMode::Tor) {
        // The circuit lives as long as the browser process that uses it.
        auto circuit = tor_->NewCircuit();
        auto environment = std::make_shared<WebEnvironment>(janitor_->NewFolder(), circuit->BrowserArguments(),
                                                            [janitor = janitor_, circuit](const std::filesystem::path& folder) { janitor->DeleteLater(folder); }, L"en-US");
        std::erase_if(circuits_, [](const auto& c) { return c.second.expired(); });
        circuits_[environment.get()] = circuit;
        return environment;
    }
    if (mode != SecurityMode::Isolated) return main_environment_;
    return std::make_shared<WebEnvironment>(janitor_->NewFolder(), privacy_->browser_arguments(), [janitor = janitor_](const std::filesystem::path& folder) { janitor->DeleteLater(folder); });
}

TabId BrowserWindow::OpenTab(SecurityMode mode, const std::string& target, bool activate, std::optional<TabId> after) {
    const TabId id = model_.Add(mode, after);
    if (!id) return 0;
    if (mode == SecurityMode::Tor) StartTor();
    auto& tab = tabs_[id] = std::make_unique<Tab>(id, mode, EnvironmentFor(mode), static_cast<TabHost&>(*this));
    if (!target.empty()) tab->Navigate(target);
    if (activate) {
        ActivateTab(id);
        if (target.empty()) FocusToolbar("focusAddress");
    }
    ScheduleUpdate();
    return id;
}

void BrowserWindow::CloseTab(TabId id) {
    if (!model_.Find(id)) return;
    DropPermissions(id, true);
    const bool was_active = model_.active_id() == id;
    const bool was_stealth = model_.Find(id)->mode == SecurityMode::Stealth;
    model_.Close(id);
    popups_.erase(id);
    if (was_stealth && std::none_of(model_.tabs().begin(), model_.tabs().end(), [](const TabState& t) { return t.mode == SecurityMode::Stealth; })) privacy_->StealthEnded();
    auto doomed = std::move(tabs_[id]);
    tabs_.erase(id);
    // Closing the WebView would stop its downloads, so it stays until they end.
    if (downloads_->TabBusy(id)) {
        doomed->Drain();
        draining_[id] = std::move(doomed);
    }
    if (model_.empty()) {
        PostMessageW(hwnd_, WM_CLOSE, 0, 0);
        return;
    }
    if (was_active) ActivateTab(model_.active_id());
    ScheduleUpdate();
}

void BrowserWindow::ActivateTab(TabId id) {
    if (!model_.Activate(id)) return;
    if (page_full_screen_) TabFullScreen(id, false);
    find_matches_ = find_active_ = 0;
    WakeActiveTab();
    ScheduleUpdate();
    auto* tab = FindTab(id);
    const auto* state = model_.Find(id);
    if (!tab || !state) return;
    if (state->page != PageKind::Web) return;
    Layout();
    tab->Focus();
}

void BrowserWindow::WakeActiveTab() {
    auto* state = model_.Active();
    auto* tab = FindTab(model_.active_id());
    if (state && tab && state->page == PageKind::Web && !tab->ready() && !state->loading && !state->url.empty()) tab->Navigate(std::string(state->url));
}

void BrowserWindow::SaveSession() {
    auto text = SerializeSession(model_);
    if (text == last_session_) return;
    if (WriteFileAtomically(DataFolder() / L"session.json", text)) last_session_ = std::move(text);
    else Log("The session could not be saved");
}

void BrowserWindow::DropPermissions(TabId id, bool all) {
    std::erase_if(permissions_, [id, all](PermissionRequest& request) {
        if (request.tab != id || (!all && request.expires)) return false;
        request.Answer(false);
        return true;
    });
    ScheduleUpdate();
}

void BrowserWindow::SetFullScreen(bool on) {
    if (on == full_screen_) return;
    full_screen_ = on;
    const LONG_PTR style = GetWindowLongPtrW(hwnd_, GWL_STYLE);
    if (on) {
        GetWindowPlacement(hwnd_, &saved_placement_);
        MONITORINFO monitor{};
        monitor.cbSize = sizeof(monitor);
        GetMonitorInfoW(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST), &monitor);
        const RECT& r = monitor.rcMonitor;
        SetWindowLongPtrW(hwnd_, GWL_STYLE, style & ~static_cast<LONG_PTR>(WS_OVERLAPPEDWINDOW));
        SetWindowPos(hwnd_, HWND_TOP, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
    } else {
        SetWindowLongPtrW(hwnd_, GWL_STYLE, style | WS_OVERLAPPEDWINDOW);
        SetWindowPlacement(hwnd_, &saved_placement_);
        SetWindowPos(hwnd_, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
    }
    Layout();
}

void BrowserWindow::Zoom(int direction) {
    static constexpr int kSteps[] = {25, 33, 50, 67, 75, 80, 90, 100, 110, 125, 150, 175, 200, 250, 300, 400, 500};
    const auto* state = model_.Active();
    auto* tab = FindTab(model_.active_id());
    if (!state || !tab) return;
    int next = 100;
    if (direction > 0) {
        const auto* it = std::upper_bound(std::begin(kSteps), std::end(kSteps), state->zoom_percent);
        next = it == std::end(kSteps) ? kSteps[std::size(kSteps) - 1] : *it;
    } else if (direction < 0) {
        const auto* it = std::lower_bound(std::begin(kSteps), std::end(kSteps), state->zoom_percent);
        next = it == std::begin(kSteps) ? kSteps[0] : *(it - 1);
    }
    tab->SetZoom(next);
}

// ── Tor ──────────────────────────────────────────────────────

void BrowserWindow::StartTor() { tor_->Start(store_->settings()); }

void BrowserWindow::TorChanged() {
    // Can be called while a tab is being opened, so the work waits its turn.
    Post([this] {
        if (tor_->ready()) {
            for (const auto& t : std::vector<TabState>(model_.tabs()))
                if (auto* tab = FindTab(t.id); tab && t.page == PageKind::Tor) tab->Navigate(t.url);
        } else if (tor_->status().state == TorStatus::State::Failed) {
            DropTorPages();
        }
        ScheduleUpdate();
    });
}

// Tor is gone. Its tabs can't reach anything, and now they stop running too.
void BrowserWindow::DropTorPages() {
    for (const auto& t : std::vector<TabState>(model_.tabs())) {
        auto* tab = FindTab(t.id);
        if (t.mode != SecurityMode::Tor || !tab || t.page == PageKind::NewTab) continue;
        if (t.id == model_.active_id() && page_full_screen_) TabFullScreen(t.id, false);
        DropPermissions(t.id, true);
        downloads_->Abandon(t.id);
        tab->Reset();
        auto* state = model_.Find(t.id);
        state->page = url::IsWebUrl(state->url) ? PageKind::Tor : PageKind::NewTab;
        state->loading = state->audible = state->can_go_back = state->can_go_forward = false;
        state->security = Security::Unknown;
    }
    for (auto it = draining_.begin(); it != draining_.end();) {
        if (!it->second->is_tor()) { ++it; continue; }
        downloads_->Abandon(it->first);
        it = draining_.erase(it);
    }
}

void BrowserWindow::NewTorIdentity(bool ask) {
    const auto is_tor = [](const TabState& t) { return t.mode == SecurityMode::Tor; };
    if (!tor_->ready() || (ask && MessageBoxW(hwnd_, L"This closes all Tor tabs, stops their downloads and starts again with new routes through Tor.\n\nContinue?", L"New Tor identity", MB_YESNO | MB_ICONQUESTION) != IDYES)) return;
    // The question ran messages, so look again.
    if (closing_ || !tor_->ready()) return;
    DropTorPages();
    tor_->NewIdentity();
    std::vector<TabId> old;
    for (const auto& t : model_.tabs())
        if (is_tor(t)) old.push_back(t.id);
    OpenTab(SecurityMode::Tor, "", true);
    for (const TabId id : old) CloseTab(id);
}

// ── Events from tabs ─────────────────────────────────────────

void BrowserWindow::TabChanged(TabId) { ScheduleUpdate(); }

void BrowserWindow::TabReady(TabId id) {
    Layout();
    if (id == model_.active_id())
        if (auto* tab = FindTab(id)) tab->Focus();
    ScheduleUpdate();
}

void BrowserWindow::TabCloseRequested(TabId id) {
    Post([this, id] { CloseTab(id); });
}

void BrowserWindow::TabPopup(TabId opener, std::shared_ptr<PopupRequest> request) {
    Post([this, opener, request = std::move(request)] {
        const auto* state = model_.Find(opener);
        auto* source = FindTab(opener);
        if (!state || !source) return;
        // A popup shares its opener's mode, profile and process, so a private
        // page can never open a tab that remembers things.
        const SecurityMode mode = state->mode;
        const auto environment = source->environment();
        const TabId id = model_.Add(mode, opener);
        if (!id) return;
        auto& tab = tabs_[id] = std::make_unique<Tab>(id, mode, environment, static_cast<TabHost&>(*this));
        tab->AdoptPopup(request);
        popups_.insert(id);
        ActivateTab(id);
    });
}

void BrowserWindow::TabPermission(PermissionRequest request) {
    const auto waiting = std::count_if(permissions_.begin(), permissions_.end(), [&](const auto& r) { return r.tab == request.tab; });
    if (static_cast<size_t>(waiting) >= kMaxWaitingPermissions) {
        request.Answer(false);
        return;
    }
    request.prompt.request = next_permission_++;
    permissions_.push_back(std::move(request));
    ScheduleUpdate();
}

void BrowserWindow::TabFullScreen(TabId id, bool on) {
    if (on && id != model_.active_id()) return;
    if (page_full_screen_ == on) return;
    page_full_screen_ = on;
    SetFullScreen(on);
    Layout();
}

void BrowserWindow::TabFindResult(TabId id, int matches, int active) {
    if (id != model_.active_id()) return;
    find_matches_ = matches;
    find_active_ = active;
    ScheduleUpdate();
}

void BrowserWindow::TabBrowserProcessGone(TabId id) {
    Post([this, id] {
        downloads_->Abandon(id);
        draining_.erase(id);
        auto* tab = FindTab(id);
        const auto* state = model_.Find(id);
        if (!tab || !state) return;
        const auto dead = tab->environment();
        tab->Reset();
        if (state->mode == SecurityMode::Isolated || state->mode == SecurityMode::Tor) {
            tab->set_environment(EnvironmentFor(state->mode));
            return;
        }
        // Normal and Stealth tabs share one process: replace it once, and point
        // every affected tab at the replacement.
        if (dead == main_environment_) main_environment_ = std::make_shared<WebEnvironment>(DataFolder() / L"profile", privacy_->browser_arguments());
        tab->set_environment(main_environment_);
        for (auto& [other_id, other] : tabs_) {
            if (other->environment() != dead) continue;
            if (!other->ready()) other->set_environment(main_environment_);
        }
    });
}

bool BrowserWindow::HandleKey(ICoreWebView2AcceleratorKeyPressedEventArgs* args) {
    COREWEBVIEW2_KEY_EVENT_KIND kind{};
    UINT key = 0;
    args->get_KeyEventKind(&kind);
    args->get_VirtualKey(&key);
    if (kind != COREWEBVIEW2_KEY_EVENT_KIND_KEY_DOWN && kind != COREWEBVIEW2_KEY_EVENT_KIND_SYSTEM_KEY_DOWN) return false;
    const KeyChord chord{key, GetKeyState(VK_CONTROL) < 0, GetKeyState(VK_SHIFT) < 0, GetKeyState(VK_MENU) < 0};
    return RunShortcut(chord, true);
}

}  // namespace ghost::app
