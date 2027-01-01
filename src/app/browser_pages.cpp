// The parts of BrowserWindow behind the built-in pages: history, bookmarks,
// downloads, settings, and clearing data.
#include <windows.h>

#include <commdlg.h>
#include <netlistmgr.h>
#include <shellapi.h>
#include <shlobj.h>

#include <algorithm>
#include <ctime>
#include <cwchar>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <utility>

#include "app/browser_window.h"
#include "core/page_data.h"
#include "core/url.h"

namespace ghost::app {
namespace fs = std::filesystem;
namespace {

constexpr size_t kHistoryPage = 100;
constexpr size_t kMaxBookmarkFile = 64 * 1024 * 1024;

// Spelled out, because not every SDK has them in a library.
constexpr GUID kNetworkListManager = {0xDCB00C01, 0x570F, 0x4A9B, {0x8D, 0x69, 0x19, 0x9F, 0xDB, 0xA5, 0x72, 0x3B}};
constexpr GUID kINetworkListManager = {0xDCB00000, 0x570F, 0x4A9B, {0x8D, 0x69, 0x19, 0x9F, 0xDB, 0xA5, 0x72, 0x3B}};

int64_t Now() { return static_cast<int64_t>(std::time(nullptr)); }

std::wstring PickFile(HWND owner, bool save, const wchar_t* filter, const wchar_t* extension, const std::wstring& suggestion) {
    // File dialogs return paths longer than MAX_PATH only with a larger buffer.
    std::wstring path(32768, L'\0');
    if (suggestion.size() < path.size()) std::copy(suggestion.begin(), suggestion.end(), path.begin());
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = owner;
    dialog.lpstrFilter = filter;
    dialog.lpstrFile = path.data();
    dialog.nMaxFile = static_cast<DWORD>(path.size());
    dialog.lpstrDefExt = extension;
    dialog.Flags = OFN_NOCHANGEDIR | OFN_EXPLORER | OFN_HIDEREADONLY | (save ? OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST : OFN_FILEMUSTEXIST);
    if (!(save ? GetSaveFileNameW(&dialog) : GetOpenFileNameW(&dialog))) return {};
    path.resize(std::wcslen(path.c_str()));
    return path;
}

}  // namespace

void BrowserWindow::OpenPage(PageKind page) {
    for (const auto& t : model_.tabs()) {
        if (t.page != page) continue;
        ActivateTab(t.id);
        return;
    }
    // Reuse an empty tab rather than leaving it behind.
    const auto* active = model_.Active();
    TabId id = active && active->page == PageKind::NewTab && active->mode == SecurityMode::Normal ? active->id : OpenTab(SecurityMode::Normal, "", false);
    auto* state = model_.Find(id);
    if (!state) return;
    state->page = page;
    state->title = page == PageKind::History ? "History" : page == PageKind::Bookmarks ? "Bookmarks" : page == PageKind::Downloads ? "Downloads" : page == PageKind::Passwords ? "Passwords" : "Settings";
    ActivateTab(id);
    if (ui_controller_) ui_controller_->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
}

void BrowserWindow::Notice(const std::string& text) { SendToToolbar(NoticeMessage(text)); }
void BrowserWindow::PageChanged(const char* name) { SendToToolbar(std::string("{\"type\":\"changed\",\"what\":\"") + name + "\"}"); }

bool BrowserWindow::ExecutePageCommand(const UiMessage& m) {
    switch (m.command) {
        case Command::OpenPage: OpenPage(m.page); return true;
        case Command::OpenUrl: OpenTab(SecurityMode::Normal, m.text, !m.background, model_.active_id()); return true;
        case Command::Suggest: SendToToolbar(SuggestionsMessage(m.text, store_->Suggest(m.text, 6))); return true;

        case Command::LoadHistory: {
            auto entries = store_->History(m.text, static_cast<size_t>(m.index), kHistoryPage + 1);
            const bool more = entries.size() > kHistoryPage;
            if (more) entries.pop_back();
            SendToToolbar(HistoryMessage(m.text, static_cast<size_t>(m.index), entries, more));
            return true;
        }
        case Command::RemoveHistory: store_->RemoveHistory(m.text); return true;
        case Command::ClearData: ClearData(m.index, m.flags); return true;

        case Command::LoadBookmarks: SendToToolbar(BookmarksMessage(store_->Bookmarks(static_cast<size_t>(m.index)))); return true;
        case Command::ToggleBookmark: {
            const auto* state = model_.Active();
            if (!state || state->page != PageKind::Web) return true;
            if (const auto id = store_->FindBookmark(state->url)) {
                if (state->mode == SecurityMode::Normal) store_->RemoveBookmark(*id);
            } else {
                store_->AddBookmark(state->mode, {0, state->url, state->title, ""});
            }
            ScheduleUpdate();
            return true;
        }
        case Command::EditBookmark:
            store_->EditBookmark(m.request, m.text, m.name);
            PageChanged("bookmarks");
            return true;
        case Command::RemoveBookmark:
            store_->RemoveBookmark(m.request);
            PageChanged("bookmarks");
            return true;
        case Command::ImportBookmarks: ImportBookmarks(); return true;
        case Command::ExportBookmarks: ExportBookmarks(); return true;

        case Command::LoadDownloads: SendToToolbar(DownloadsMessage(downloads_->List())); return true;
        case Command::DownloadAction: RunDownloadAction(m.request, m.name); return true;
        case Command::ClearDownloads: downloads_->RemoveFinished(); return true;

        case Command::LoadSettings: SendSettings(); return true;
        case Command::SetSetting:
            if (!store_->SetSetting(m.name, m.text)) Notice(m.name == "torBridgeLines" ? "These are not valid bridge lines. Paste them exactly as you received them." : "This setting could not be saved.");
            else if (m.name == "historyDays") store_->ExpireHistory(Now());
            else if (m.name == "fingerprint") for (auto& [id, tab] : tabs_) tab->RefreshScript(nullptr);
            else if (m.name == "dns") {
                privacy_->DnsSettingChanged();
                PageChanged("settings");
            } else if (m.name.starts_with("torBridge")) {
                PageChanged("settings");
                const bool waiting = std::any_of(model_.tabs().begin(), model_.tabs().end(), [](const TabState& t) { return t.mode == SecurityMode::Tor; });
                if (tor_->ready()) {
                    Notice("Saved. Restart the browser to use it.");
                } else if (tor_->status().state != TorStatus::State::Off) {
                    tor_->Stop();
                    if (waiting) StartTor();
                }
            }
            return true;
        case Command::SetProtection: SetProtection(m.text, m.allow); return true;
        case Command::RestartTor: StartTor(); return true;
        case Command::NewIdentity: NewTorIdentity(true); return true;
        case Command::UpdateLists:
            privacy_->UpdateLists([this](bool ok) {
                Notice(ok ? "Filter lists updated." : "The filter lists could not be updated. The current ones stay in use.");
                PageChanged("settings");
            });
            PageChanged("settings");
            return true;
        default: return false;
    }
}

// ── Privacy ──────────────────────────────────────────────────

void BrowserWindow::SetProtection(const std::string& site, bool on) {
    const auto* state = model_.Active();
    // The page may have changed since the button was drawn.
    if (!state || state->page != PageKind::Web || privacy_->SiteOf(url::HostOf(state->url)) != site) return;
    privacy_->SetProtected(state->mode, site, on);
    for (auto& [id, tab] : tabs_)
        tab->RefreshScript([this, id] {
            if (id == model_.active_id())
                if (auto* t = FindTab(id)) t->Reload(false);
        });
    ScheduleUpdate();
}

void BrowserWindow::AskForNormalDns() {
    // Without any network the question would make no sense.
    ComPtr<INetworkListManager> networks;
    NLM_CONNECTIVITY connectivity{};
    const bool offline = SUCCEEDED(CoCreateInstance(kNetworkListManager, nullptr, CLSCTX_ALL, kINetworkListManager, reinterpret_cast<void**>(networks.put()))) &&
                         SUCCEEDED(networks->GetConnectivity(&connectivity)) && connectivity == NLM_CONNECTIVITY_DISCONNECTED;
    const auto now = GetTickCount64();
    const bool waiting = std::any_of(permissions_.begin(), permissions_.end(), [](const auto& r) { return r.prompt.kind == "dns"; });
    if (offline || waiting || !privacy_->dns_encrypted() || !model_.Active() || (dns_asked_ && now - dns_asked_ < 10000)) return;
    dns_asked_ = now;
    PermissionRequest ask;
    ask.tab = model_.active_id();
    ask.prompt.kind = "dns";
    ask.answer = [this](bool use) {
        if (!use) return;
        privacy_->UseNormalDnsForNow();
        Post([this] { if (auto* tab = FindTab(model_.active_id())) tab->Reload(false); });
    };
    TabPermission(std::move(ask));
}

void BrowserWindow::SendSettings() {
    CoString runtime;
    GetAvailableCoreWebView2BrowserVersionString(nullptr, runtime.put());
    SendToToolbar(SettingsMessage(store_->settings(), privacy_->status(), "Ghost Browser 2.0, WebView2 " + ToUtf8(runtime.str())));
}

// ── History ──────────────────────────────────────────────────

void BrowserWindow::TabVisited(TabId id) {
    if (const auto* state = model_.Find(id)) store_->RecordVisit(state->mode, state->url, state->title, Now());
}
void BrowserWindow::TabTitled(TabId id) {
    if (const auto* state = model_.Find(id)) store_->UpdateTitle(state->mode, state->url, state->title);
}

void BrowserWindow::ClearData(int hours, int flags) {
    const int64_t since = hours > 0 ? Now() - int64_t{3600} * hours : 0;
    if (flags & kClearHistory) {
        store_->ClearHistory(since);
        PageChanged("history");
    }
    if (flags & kClearDownloads) downloads_->RemoveFinished();

    // WebView2 keeps its own copies inside the saved profile.
    int kinds = 0;
    if (flags & kClearHistory) kinds |= COREWEBVIEW2_BROWSING_DATA_KINDS_BROWSING_HISTORY;
    if (flags & kClearDownloads) kinds |= COREWEBVIEW2_BROWSING_DATA_KINDS_DOWNLOAD_HISTORY;
    if (flags & kClearSiteData) kinds |= COREWEBVIEW2_BROWSING_DATA_KINDS_ALL_SITE;
    if (flags & kClearCache) kinds |= COREWEBVIEW2_BROWSING_DATA_KINDS_DISK_CACHE;
    if (!kinds) return;

    // Done through a hidden helper, because there may be no Normal page open.
    main_environment_->CreateController(hwnd_, false, [this, since, kinds](HRESULT hr, ICoreWebView2Controller* raw) {
        const ComPtr<ICoreWebView2Controller> controller(raw);
        const auto done = [this, controller](HRESULT result) {
            if (FAILED(result)) LogError("Clearing data", result);
            // Runs inside a WebView2 event, where closing is not allowed.
            if (closing_) return;
            Post([this, controller, result] {
                if (controller) controller->Close();
                Notice(SUCCEEDED(result) ? "Browsing data cleared." : "Some data could not be cleared. Restart the browser and try again.");
            });
        };
        if (closing_) {
            if (controller) controller->Close();
            return;
        }
        if (FAILED(hr)) return done(hr);
        controller->put_IsVisible(FALSE);
        ComPtr<ICoreWebView2> view;
        ComPtr<ICoreWebView2Profile> profile;
        controller->get_CoreWebView2(view.put());
        if (const auto view13 = GHOST_QUERY(ICoreWebView2_13, view.get())) view13->get_Profile(profile.put());
        const auto profile2 = GHOST_QUERY(ICoreWebView2Profile2, profile.get());
        if (!profile2) return done(E_NOINTERFACE);
        const auto what = static_cast<COREWEBVIEW2_BROWSING_DATA_KINDS>(kinds);
        const auto handler = MakeCallback<ICoreWebView2ClearBrowsingDataCompletedHandler>(IID_ICoreWebView2ClearBrowsingDataCompletedHandler, done);
        const HRESULT started = since ? profile2->ClearBrowsingDataInTimeRange(what, static_cast<double>(since), static_cast<double>(Now() + 60), handler.get())
                                      : profile2->ClearBrowsingData(what, handler.get());
        if (FAILED(started)) done(started);
    });
}

// ── Bookmarks ────────────────────────────────────────────────

void BrowserWindow::ImportBookmarks() {
    const auto file = PickFile(hwnd_, false, L"Bookmark files (*.html)\0*.html;*.htm\0All files\0*.*\0", L"html", L"");
    if (file.empty() || closing_) return;
    std::error_code ec;
    const auto size = fs::file_size(file, ec);
    if (ec || size > kMaxBookmarkFile) return Notice("This file could not be read.");
    const auto bookmarks = ParseBookmarksHtml(ReadWholeFile(file));
    if (bookmarks.empty()) return Notice("No bookmarks were found in this file.");
    const auto added = store_->ImportBookmarks(bookmarks);
    PageChanged("bookmarks");
    Notice("Imported " + std::to_string(added) + " bookmarks." + (added < bookmarks.size() ? " You already had " + std::to_string(bookmarks.size() - added) + "." : ""));
}

void BrowserWindow::ExportBookmarks() {
    const auto file = PickFile(hwnd_, true, L"Bookmark files (*.html)\0*.html\0", L"html", L"bookmarks.html");
    if (file.empty() || closing_) return;
    Notice(WriteFileAtomically(file, WriteBookmarksHtml(store_->Bookmarks(1000000))) ? "Bookmarks exported." : "The file could not be saved.");
}

// ── Downloads ────────────────────────────────────────────────

void BrowserWindow::TabDownload(TabId id, std::shared_ptr<DownloadRequest> request) {
    Post([this, id, request = std::move(request)] {
        if (!model_.Find(id)) return;
        if (!download_folder_.empty()) request->path = (download_folder_ / fs::path(request->path).filename()).wstring();
        if (!IsRiskyFile(ToUtf8(request->path))) return AcceptDownload(id, request);
        PermissionRequest ask;
        ask.tab = id;
        ask.prompt.origin = url::OriginOf(request->url);
        ask.prompt.kind = "riskyDownload";
        ask.prompt.detail = std::string(FileNameOf(ToUtf8(request->path)));
        ask.answer = [this, id, request](bool keep) {
            if (keep) Post([this, id, request] { AcceptDownload(id, request); });
        };
        TabPermission(std::move(ask));
    });
}

void BrowserWindow::AcceptDownload(TabId id, const std::shared_ptr<DownloadRequest>& request) {
    if (store_->settings().ask_download) {
        auto path = PickFile(hwnd_, true, L"All files\0*.*\0", nullptr, request->path);
        if (path.empty()) return;  // dropping the request cancels it
        request->path = std::move(path);
    }
    // The dialog ran messages, so look the tab up only now.
    const auto* state = model_.Find(id);
    if (!state || closing_) return;
    downloads_->Start(id, state->mode, *request);

    // A tab that a page opened just for this download has nothing to show.
    const bool blank = state->url.empty() || state->url == "about:blank" || state->url == request->url;
    if (popups_.contains(id) && blank && !state->can_go_back && model_.size() > 1) CloseTab(id);
}

void BrowserWindow::RunDownloadAction(uint32_t id, const std::string& action) {
    if (action == "pause") return downloads_->Pause(id);
    if (action == "resume") return downloads_->Resume(id);
    if (action == "cancel") return downloads_->Cancel(id);
    if (action == "remove") return downloads_->Remove(id);
    const auto* found = downloads_->Find(id);
    if (!found || found->state != DownloadState::Done || (action != "open" && action != "show")) return;
    const Download d = *found;
    const auto path = ToWide(d.path);
    std::error_code ec;
    if (!fs::exists(path, ec)) return Notice("The file was moved or deleted.");

    if (action == "show") {
        if (PIDLIST_ABSOLUTE item = ILCreateFromPathW(path.c_str())) {
            SHOpenFolderAndSelectItems(item, 0, nullptr, 0);
            ILFree(item);
        }
        return;
    }
    if (d.mode == SecurityMode::Tor && MessageBoxW(hwnd_, L"The program that opens this file doesn't use Tor. If the file loads anything from the internet, your real IP address is visible.\n\nOpen it anyway?",
                                                  L"Ghost Browser", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) return;
    if (IsRiskyFile(d.path)) {
        const auto text = L"\"" + ToWide(FileNameOf(d.path)) + L"\" can run programs and change your PC.\n\nOpen it only if you trust where it came from. Open it now?";
        if (MessageBoxW(hwnd_, text.c_str(), L"Ghost Browser", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) return;
    }
    // Windows checks the file's "downloaded from the internet" mark here.
    SHELLEXECUTEINFOW run{};
    run.cbSize = sizeof(run);
    run.hwnd = hwnd_;
    run.lpFile = path.c_str();
    run.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&run) && GetLastError() != ERROR_CANCELLED) Notice("Windows could not open this file.");
}

void BrowserWindow::DownloadsChanged() {
    // Progress arrives many times a second; the page needs far less.
    if (!std::exchange(downloads_dirty_, true)) SetTimer(hwnd_, kDownloadTimer, 200, nullptr);
}

void BrowserWindow::ReleaseDrainedTab(TabId id) {
    if (!closing_) Post([this, id] { draining_.erase(id); });
}

bool BrowserWindow::ConfirmClose() {
    const int running = downloads_->running();
    if (running == 0) return true;
    const auto text = std::to_wstring(running) + (running == 1 ? L" download is" : L" downloads are") + L" still running. Closing the browser cancels " + (running == 1 ? L"it." : L"them.") + L"\n\nClose anyway?";
    return MessageBoxW(hwnd_, text.c_str(), L"Ghost Browser", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) == IDYES;
}

}  // namespace ghost::app
