#include "app/self_test.h"

#include <algorithm>
#include <thread>
#include <utility>

#include "app/win_util.h"

namespace ghost::app {
namespace fs = std::filesystem;

SelfTest* SelfTest::current_ = nullptr;

namespace {
constexpr char kSite[] = "https://example.com/";
constexpr DWORD kWatchdogMs = 10 * 60 * 1000;
}  // namespace

SelfTest::SelfTest(BrowserWindow& window, fs::path report) : window_(window), report_(std::move(report)) { AddSteps(); }

void SelfTest::Start() {
    current_ = this;
    // If the window ever hangs, the report on disk still shows how far it got.
    std::thread([] {
        Sleep(kWatchdogMs);
        TerminateProcess(GetCurrentProcess(), 3);
    }).detach();
    Write("INCOMPLETE: the browser stopped or hung at this point");
    SetTimer(nullptr, 0, 100, OnTimer);
}

void CALLBACK SelfTest::OnTimer(HWND, UINT, UINT_PTR, DWORD) {
    if (current_) current_->Tick();
}

TabState* SelfTest::state(TabId id) { return window_.model_.Find(id); }
TabId SelfTest::Newest() const {
    TabId newest = 0;
    for (const auto& t : window_.model_.tabs()) newest = std::max(newest, t.id);
    return newest;
}
void SelfTest::Script(TabId id, const wchar_t* code) {
    if (auto* tab = window_.FindTab(id); tab && tab->webview()) tab->webview()->ExecuteScript(code, nullptr);
}
void SelfTest::ScriptAsUser(TabId id, const wchar_t* code) {
    const auto parameters = std::wstring(L"{\"userGesture\":true,\"expression\":\"") + code + L"\"}";
    if (auto* tab = window_.FindTab(id); tab && tab->webview()) tab->webview()->CallDevToolsProtocolMethod(L"Runtime.evaluate", parameters.c_str(), nullptr);
}
void SelfTest::Type(TabId id, const wchar_t* method, const wchar_t* parameters) {
    if (auto* tab = window_.FindTab(id); tab && tab->webview()) tab->webview()->CallDevToolsProtocolMethod(method, parameters, nullptr);
}
fs::path SelfTest::FolderOf(TabId id) {
    auto* tab = window_.FindTab(id);
    return tab ? tab->environment()->folder() : fs::path();
}

void SelfTest::AddSteps() {
    const auto loaded = [this](TabId id) {
        auto* s = state(id);
        auto* tab = window_.FindTab(id);
        return s && tab && tab->ready() && !s->loading && s->url == kSite && s->title == "Example Domain";
    };
    const auto title_is = [this](TabId id, const char* title) { auto* s = state(id); return s && s->title == title; };
    const auto open = [this](SecurityMode mode, const char* url) { return window_.OpenTab(mode, url, true); };
    constexpr auto kShowCookie = L"document.title = 'cookie=' + document.cookie";

    // A form that goes away when it is sent, as in many web apps.
    constexpr auto kSignIn = L"document.body.innerHTML = '<form><input name=user value=ghost><input type=password><button>Go</button></form>'; document.forms[0].onsubmit = () => { document.forms[0].remove(); return false; }; document.querySelector('[type=password]').focus()";

    steps_ = {
        {"toolbar starts", [] {}, [this] { return window_.ui_ready_; }, 60000},
        {"page loads and sets its title", [=, this] { first_ = open(SecurityMode::Normal, kSite); }, [=, this] { return loaded(first_); }, 60000},
        {"https page is reported secure", [] {}, [this] { auto* s = state(first_); return s && s->security == Security::Secure; }},
        {"page appears below the toolbar", [] {}, [this] {
            auto* tab = window_.FindTab(first_);
            RECT r{};
            BOOL visible = FALSE;
            return tab && tab->GetPlacement(&r, &visible) && visible && r.top > 20 && r.bottom > r.top;
        }},
        {"names are looked up through encrypted DNS only", [] {}, [this] {
            const auto counts = window_.privacy_->dns_counts();
            return window_.privacy_->dns_encrypted() && counts.encrypted > 0 && counts.system == 0;
        }},
        {"tracker is blocked and counted", [this] {
            Script(first_, L"(() => { const s = document.createElement('script'); s.onerror = () => { document.title = 'blocked'; }; s.onload = () => { document.title = 'loaded'; }; s.src = 'https://www.google-analytics.com/analytics.js'; document.head.append(s); })()");
        }, [=, this] { auto* s = state(first_); return title_is(first_, "blocked") && s->blocked == 1; }},
        {"ad box is hidden", [this] {
            Script(first_, L"(() => { const d = document.createElement('div'); d.className = 'AdSense'; d.textContent = 'ad'; document.body.append(d); document.title = 'ad ' + getComputedStyle(d).display; })()");
        }, [=, this] { return title_is(first_, "ad none"); }},
        {"fingerprint protection runs in pages", [this] {
            Script(first_, L"document.title = 'fp ' + [navigator.getBattery === undefined, String(HTMLCanvasElement.prototype.toDataURL).includes('[native code]')]");
        }, [=, this] { return title_is(first_, "fp true,true"); }},
        {"WebRTC shows no local address", [this] {
            Script(first_, L"(async () => { const c = new RTCPeerConnection(), found = []; c.createDataChannel('x'); c.onicecandidate = e => { if (e.candidate) found.push(e.candidate.candidate); }; await c.setLocalDescription(); setTimeout(() => { document.title = 'rtc ' + found.some(x => / typ host/.test(x) && /\\.local | (10|192\\.168|172\\.(1[6-9]|2\\d|3[01]))\\.\\d/.test(x)); }, 3000); })()");
        }, [=, this] { return title_is(first_, "rtc false"); }},
        {"protection can be switched off for a site", [this] { window_.SetProtection("example.com", false); count_ = 0; }, [=, this] {
            if (count_ == 0 && loaded(first_)) {
                count_ = 1;
                Script(first_, L"document.title = 'battery ' + typeof navigator.getBattery");
            }
            return title_is(first_, "battery function");
        }},
        {"and on again", [this] { window_.SetProtection("example.com", true); count_ = 0; }, [=, this] {
            if (count_ == 0 && loaded(first_)) {
                count_ = 1;
                Script(first_, L"document.title = 'battery ' + typeof navigator.getBattery");
            }
            return title_is(first_, "battery undefined");
        }},
        {"filter lists can be updated", [this] { count_ = 0; window_.privacy_->UpdateLists([this](bool ok) { count_ = ok ? 1 : 2; }); },
         [this] { return count_ == 1 && window_.privacy_->status().lists_updated > 0 && window_.privacy_->status().rules > 50000; }, 90000},
        {"zoom changes", [this] { window_.Zoom(1); }, [this] { auto* s = state(first_); return s && s->zoom_percent == 110; }},
        {"page cannot send messages to the browser", [this] {
            if (auto* tab = window_.FindTab(first_); tab && tab->webview()) {
                EventRegistrationToken token{};
                tab->webview()->add_WebMessageReceived(GHOST_CALLBACK(ICoreWebView2WebMessageReceivedEventHandler, [this](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs*) { ++page_messages_; }), &token);
            }
            Script(first_, L"try { window.chrome.webview.postMessage({cmd:'closeTab'}) } catch {}");
        }, [this] { return page_messages_ == 0; }, 2000, true},
        {"popup without a click is blocked", [this] { count_ = window_.model_.size(); Script(first_, L"void window.open('https://example.com/')"); },
         [this] { return window_.model_.size() == count_; }, 2000, true},
        {"popup after a click opens as a tab", [this] { count_ = window_.model_.size(); ScriptAsUser(first_, L"void window.open('https://example.com/')"); },
         [=, this] { return window_.model_.size() == count_ + 1 && loaded(Newest()); }},
        {"popup tab closes itself", [this] { count_ = window_.model_.size(); Script(Newest(), L"window.close()"); },
         [this] { return window_.model_.size() == count_ - 1; }},
        {"Normal tab stores a cookie", [=, this] { window_.ActivateTab(first_); Script(first_, L"document.cookie = 'ghost=1; max-age=3600; path=/; secure'; document.title = 'cookie=' + document.cookie"); },
         [=, this] { return title_is(first_, "cookie=ghost=1"); }},
        {"second Normal tab sees the cookie", [=, this] { second_ = open(SecurityMode::Normal, kSite); }, [=, this] {
            if (loaded(second_)) Script(second_, kShowCookie);
            return title_is(second_, "cookie=ghost=1");
        }},
        {"Stealth tab does not see it", [=, this] { second_ = open(SecurityMode::Stealth, kSite); }, [=, this] {
            if (loaded(second_)) Script(second_, kShowCookie);
            return title_is(second_, "cookie=");
        }},
        {"Stealth cookie is set", [this] { Script(second_, L"document.cookie = 'stealth=1; max-age=3600; path=/; secure'; document.title = 'cookie=' + document.cookie"); },
         [=, this] { return title_is(second_, "cookie=stealth=1"); }},
        {"Stealth cookie is gone after closing", [=, this] { window_.CloseTab(second_); second_ = 0; }, [=, this] {
            // Give the profile a moment to be torn down before reopening.
            if (!second_ && GetTickCount64() - started_ > 3000) second_ = open(SecurityMode::Stealth, kSite);
            if (second_ && loaded(second_)) Script(second_, kShowCookie);
            return second_ && title_is(second_, "cookie=");
        }, 30000},
        {"Isolated tab runs in its own folder", [=, this] { second_ = open(SecurityMode::Isolated, kSite); isolated_folder_ = FolderOf(second_); }, [=, this] {
            std::error_code ec;
            return loaded(second_) && isolated_folder_ != DataFolder() / L"profile" && fs::exists(isolated_folder_, ec);
        }, 60000},
        {"Isolated tab does not see the cookie", [=, this] { Script(second_, kShowCookie); }, [=, this] { return title_is(second_, "cookie="); }},
        {"Isolated folder is deleted after closing", [this] { window_.CloseTab(second_); }, [this] {
            std::error_code ec;
            auto renamed = isolated_folder_;
            renamed += L".delete";
            return !fs::exists(isolated_folder_, ec) && !fs::exists(renamed, ec);
        }, 60000},
        {"history has Normal pages only", [=, this] { second_ = open(SecurityMode::Stealth, "https://www.iana.org/"); }, [=, this] {
            auto* s = state(second_);
            if (!s || s->loading || s->title.empty()) return false;
            return window_.store_->History("example.com", 0, 10).size() == 1 && window_.store_->History("iana", 0, 10).empty();
        }},
        {"bookmark is added and refused in Stealth", [=, this] {
            UiMessage m;
            m.command = Command::ToggleBookmark;
            window_.Execute(m);  // the Stealth tab is in front
            window_.ActivateTab(first_);
            window_.Execute(m);
        }, [this] { return window_.store_->Bookmarks(10).size() == 1 && window_.store_->FindBookmark(kSite).has_value(); }},
        {"suggestions appear above the page", [=, this] {
            window_.CloseTab(second_);
            UiMessage m;
            m.command = Command::Layout;
            m.height = window_.toolbar_height_;
            m.overlay = 100;
            window_.Execute(m);
        }, [this] {
            RECT bar{}, page{};
            BOOL visible = FALSE;
            auto* tab = window_.FindTab(first_);
            GetWindowRect(window_.toolbar_, &bar);
            const bool ok = tab && tab->GetPlacement(&page, &visible) && bar.bottom - bar.top > page.top && GetTopWindow(window_.hwnd_) == window_.toolbar_;
            window_.overlay_height_ = 0;
            window_.Layout();
            return ok;
        }},
        {"download is saved and listed", [this] {
            ScriptAsUser(first_, L"(() => { const a = document.createElement('a'); a.href = 'data:application/octet-stream,hello'; a.download = 'ghost-test.txt'; document.body.append(a); a.click(); })()");
        }, [this] {
            const auto list = window_.downloads_->List();
            return list.size() == 1 && list[0].state == DownloadState::Done && list[0].row != 0 && ReadWholeFile(window_.download_folder_ / L"ghost-test.txt") == "hello";
        }},
        {"risky download waits for an answer", [this] {
            ScriptAsUser(first_, L"(() => { const a = document.createElement('a'); a.href = 'data:application/octet-stream,echo'; a.download = 'ghost-test.bat'; document.body.append(a); a.click(); })()");
        }, [this] {
            std::error_code ec;
            // Chromium may first ask whether this page may download again.
            if (!window_.permissions_.empty() && window_.permissions_.front().prompt.kind == "downloads") {
                auto first = std::move(window_.permissions_.front());
                window_.permissions_.pop_front();
                first.Answer(true);
            }
            return !window_.permissions_.empty() && window_.permissions_.front().prompt.kind == "riskyDownload" && !fs::exists(window_.download_folder_ / L"ghost-test.bat", ec);
        }},
        {"discarded download leaves no file", [this] { window_.DropPermissions(first_, true); }, [this] {
            std::error_code ec;
            return !fs::exists(window_.download_folder_ / L"ghost-test.bat", ec) && window_.downloads_->List().size() == 1;
        }, 2000, true},
        {"built-in pages open", [this] { for (const auto p : {PageKind::History, PageKind::Bookmarks, PageKind::Downloads, PageKind::Passwords, PageKind::Settings}) window_.OpenPage(p); }, [this] {
            auto* s = window_.model_.Active();
            return s && s->page == PageKind::Settings;
        }},
        {"Windows locks and unlocks the passwords", [this] { window_.passwords_->SetLock("", [](bool) {}); window_.passwords_->Lock(); window_.passwords_->Unlock("", [](bool) {}); }, [this] { return window_.passwords_->open() && !window_.passwords_->vault().uses_password(); }},
        {"signing in offers to save the password", [=, this] {
            window_.ActivateTab(first_);
            Script(first_, kSignIn);
            Type(first_, L"Input.insertText", L"{\"text\":\"ghost-secret\"}");
            Type(first_, L"Input.dispatchKeyEvent", L"{\"type\":\"keyDown\",\"key\":\"Enter\",\"code\":\"Enter\",\"windowsVirtualKeyCode\":13,\"text\":\"\\r\"}");
        }, [this] {
            auto& asks = window_.permissions_;
            const auto it = std::find_if(asks.begin(), asks.end(), [](const auto& a) { return a.prompt.kind == "savePassword"; });
            if (it == asks.end()) return false;
            auto ask = std::move(*it);
            asks.erase(it);
            ask.Answer(true);
            return true;
        }},
        {"the password is saved, and not readable in the file", [] {}, [this] {
            const auto* login = window_.passwords_->vault().Find("https://example.com", "ghost");
            const auto file = ReadWholeFile(DataFolder() / L"vault.dat");
            return login && login->password == "ghost-secret" && !file.empty() && file.find("example") == std::string::npos && file.find("ghost-secret") == std::string::npos;
        }},
        {"a saved login is filled in", [=, this] {
            Script(first_, kSignIn);
            UiMessage m;
            m.command = Command::FillPassword;
            if (const auto* login = window_.passwords_->vault().Find("https://example.com", "ghost")) m.request = login->id;
            window_.ExecutePasswordCommand(m);
        }, [=, this] {
            Script(first_, L"document.title = 'filled ' + [...document.querySelectorAll('input')].map(e => e.value)");
            return title_is(first_, "filled ghost,ghost-secret");
        }},
        {"another website gets nothing", [this] {
            count_ = 0;
            if (auto* tab = window_.FindTab(first_)) tab->RunLogin("fill", "https://www.iana.org", "ghost", "wrong-site", [this](const std::string& result) { count_ = result == "moved" ? 1 : 2; });
        }, [this] { return count_ == 1; }},
        {"a master password locks the passwords", [this] {
            count_ = 0;
            window_.passwords_->SetLock("four random words", [this](bool ok) {
                window_.passwords_->Lock();
                if (ok) window_.Post([this] { window_.passwords_->Unlock("wrong", [this](bool opened) {
                    if (!opened) window_.Post([this] { window_.passwords_->Unlock("four random words", [this](bool again) { count_ = again ? 1 : 2; }); });
                }); });
            });
        }, [this] { return count_ == 1 && window_.passwords_->open() && window_.passwords_->vault().logins().size() == 1; }, 30000},
        {"clearing data removes history and cookies", [this] { window_.ClearData(0, kClearHistory | kClearSiteData); second_ = 0; }, [=, this] {
            if (!second_ && GetTickCount64() - started_ > 3000) second_ = open(SecurityMode::Normal, kSite);
            if (second_ && loaded(second_)) Script(second_, kShowCookie);
            return second_ && title_is(second_, "cookie=");
        }, 30000},
        {"Tor tab waits until Tor is ready", [=, this] { second_ = open(SecurityMode::Tor, "https://check.torproject.org/api/ip"); }, [this] {
            auto* s = state(second_);
            auto* tab = window_.FindTab(second_);
            return s && tab && (window_.tor_->ready() || (s->page == PageKind::Tor && !tab->ready()));
        }, 1000, true},
        {"Tor connects", [] {}, [this] { return window_.tor_->ready(); }, 120000},
        {"website sees a Tor address", [this] { count_ = 0; }, [this] {
            auto* s = state(second_);
            if (s && s->page == PageKind::Web && !s->loading) Script(second_, L"document.title = document.body.innerText.includes('\"IsTor\":true') + ' ' + Intl.DateTimeFormat().resolvedOptions().timeZone + ' ' + navigator.language");
            return s && s->title == "true UTC en-US";
        }, 90000},
        {"Tor tab gives no WebRTC address", [this] {
            Script(second_, L"(async () => { const c = new RTCPeerConnection({iceServers: [{urls: 'stun:stun.l.google.com:19302'}]}), found = []; c.createDataChannel('x'); c.onicecandidate = e => { if (e.candidate && e.candidate.candidate) found.push(e.candidate.candidate); }; await c.setLocalDescription(); setTimeout(() => { document.title = 'rtc ' + found.length; }, 4000); })()");
        }, [=, this] { return title_is(second_, "rtc 0"); }},
        {"new identity replaces the Tor tabs", [this] { isolated_folder_ = FolderOf(second_); window_.NewTorIdentity(false); }, [this] {
            std::error_code ec;
            auto renamed = isolated_folder_;
            renamed += L".delete";
            return !state(second_) && state(Newest())->mode == SecurityMode::Tor && !fs::exists(isolated_folder_, ec) && !fs::exists(renamed, ec);
        }, 60000},
        {"Tor tab stops when Tor ends", [=, this] { second_ = open(SecurityMode::Tor, kSite); count_ = 0; }, [=, this] {
            if (count_ == 0 && loaded(second_)) {
                count_ = 1;
                window_.tor_->KillForTest();
            }
            auto* s = state(second_);
            return count_ == 1 && s && s->page == PageKind::Tor && !window_.FindTab(second_)->ready() && window_.tor_->status().state == TorStatus::State::Failed;
        }, 60000},
        {"crashed page is shown and recovers", [this] {
            window_.ActivateTab(first_);
            if (auto* tab = window_.FindTab(first_); tab && tab->webview()) tab->webview()->CallDevToolsProtocolMethod(L"Page.crash", L"{}", nullptr);
        }, [=, this] {
            auto* s = state(first_);
            if (s && s->page == PageKind::Crashed) {
                count_ = 0;
                window_.FindTab(first_)->Reload(false);
                s->title.clear();
            }
            return count_ == 0 && loaded(first_);
        }, 30000},
        {"session file holds only Normal tabs", [=, this] { open(SecurityMode::Stealth, "https://www.iana.org/"); window_.SaveSession(); }, [] {
            const auto text = ReadWholeFile(DataFolder() / L"session.json");
            return text.find("example.com") != std::string::npos && text.find("iana.org") == std::string::npos;
        }, 3000, true},
        {"20 tabs open and close", [=, this] {
            count_ = window_.model_.size();
            std::vector<TabId> ids;
            for (int i = 0; i < 20; ++i) ids.push_back(open(i % 2 ? SecurityMode::Stealth : SecurityMode::Normal, "about:blank"));
            // Closing while pages are still being created is the hard case.
            for (const TabId id : ids) window_.CloseTab(id);
        }, [this] { return window_.model_.size() == count_; }, 3000, true},
        {"still loads pages afterwards", [=, this] { second_ = open(SecurityMode::Normal, kSite); }, [=, this] { return loaded(second_); }},
    };
}

void SelfTest::Tick() {
    if (finished_) return;
    if (at_ >= steps_.size()) {
        finished_ = true;
        Write(failures_ == 0 ? "RESULT: all checks passed" : "RESULT: some checks FAILED");
        PostMessageW(window_.hwnd_, WM_CLOSE, 0, 0);
        return;
    }
    const auto& step = steps_[at_];
    if (!begun_) {
        begun_ = true;
        started_ = GetTickCount64();
        step.begin();
        return;
    }
    const bool ok = step.passed();
    const ULONGLONG took = GetTickCount64() - started_;
    const bool timed_out = took >= step.timeout_ms;
    if (step.must_hold ? (ok && !timed_out) : (!ok && !timed_out)) return;
    Record(step, ok, took);
    begun_ = false;
    ++at_;
}

std::string SelfTest::Describe() const {
    // Only test pages are open, so this contains nothing personal.
    std::string out;
    for (const auto& t : window_.model_.tabs())
        out += "         tab " + std::to_string(t.id) + " " + std::string(ModeName(t.mode)) + " " + std::string(PageKindName(t.page)) + " " + t.url + " \"" + t.title +
               "\" security=" + std::string(SecurityName(t.security)) + (t.loading ? " loading" : "") + "\n";
    return out;
}

void SelfTest::Record(const Step& step, bool ok, ULONGLONG took) {
    lines_ += std::string(ok ? "[ ok ] " : "[FAIL] ") + step.name + " (" + std::to_string(took) + " ms)\n";
    if (!ok) {
        ++failures_;
        lines_ += Describe();
    }
    Write("INCOMPLETE: the browser stopped or hung at this point");
}

void SelfTest::Write(const char* ending) {
    CoString runtime;
    GetAvailableCoreWebView2BrowserVersionString(nullptr, runtime.put());
    WriteFileAtomically(report_, "Ghost Browser self test\nWindows " + WindowsVersion() + ", WebView2 " + ToUtf8(runtime.str()) + "\n\n" + lines_ + "\n" + ending + "\n" +
                                     (failures_ ? "\nerrors.log:\n" + ReadWholeFile(DataFolder() / L"errors.log") : std::string()));
}

}  // namespace ghost::app
