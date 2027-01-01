#include "app/privacy.h"

#include <windows.h>

#include <chrono>
#include <thread>

#include "app/resource.h"
#include "app/ui_files.h"
#include "app/win_util.h"

namespace ghost::app {
namespace fs = std::filesystem;
namespace {

constexpr auto kListAge = std::chrono::hours(4 * 24);
constexpr size_t kMaxList = 32'000'000;
struct List { const wchar_t* file; const wchar_t* url; int resource; };
constexpr List kLists[] = {
    {L"easylist.txt", L"https://easylist.to/easylist/easylist.txt", IDR_EASYLIST},
    {L"easyprivacy.txt", L"https://easylist.to/easylist/easyprivacy.txt", IDR_EASYPRIVACY},
};

fs::path ListFolder() { return DataFolder() / L"lists"; }

// Compiled into the program, so it can't be missing or replaced.
std::string_view BuiltIn(int id) {
    const HRSRC found = FindResourceW(nullptr, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10) /* RT_RCDATA */);
    const HGLOBAL loaded = found ? LoadResource(nullptr, found) : nullptr;
    const void* data = loaded ? LockResource(loaded) : nullptr;
    return data ? std::string_view(static_cast<const char*>(data), SizeofResource(nullptr, found)) : std::string_view();
}
std::string_view PageFile(std::string_view name) {
    for (size_t i = 0; i < kUiFileCount; ++i)
        if (name == kUiFiles[i].name) return {reinterpret_cast<const char*>(kUiFiles[i].data), kUiFiles[i].size};
    return {};
}
std::string NewKey() { return ToUtf8(RandomName()); }

}  // namespace

Privacy::Privacy(Store& store, Post post, std::function<void()> dns_unreachable)
    : store_(store), post_(std::move(post)), normal_key_(NewKey()), stealth_key_(NewKey()) {
    for (auto& site : store_.UnprotectedSites()) saved_[std::move(site)] = false;
    first_load_ = std::async(std::launch::async, Load, ListFolder());

    // Never lets a website learn the PC's own network addresses through WebRTC.
    arguments_ = L"--force-webrtc-ip-handling-policy=default_public_interface_only";

    system_proxy_ = SystemHasProxy();
    if (store_.settings().dns == "system" || system_proxy_) return;
    doh_ = std::make_shared<DohClient>();
    doh_->UseCloudflare(store_.settings().dns == "cloudflare");
    resolver_ = std::make_unique<net::Resolver>([doh = doh_](const std::string& query) { return doh->Send(query); }, net::SystemResolve,
                                                [post = post_, unreachable = std::move(dns_unreachable)] { post(unreachable); });
    proxy_ = std::make_unique<net::SocksProxy>([r = resolver_.get()](const std::string& host, net::SocksProxy::Done done) { r->Resolve(host, std::move(done)); });
    if (proxy_->Start()) {
        arguments_ += L" --proxy-server=socks5://127.0.0.1:" + std::to_wstring(proxy_->port());
    } else {
        Log("The local DNS proxy could not start");
        proxy_.reset();
        resolver_.reset();
    }
}

// ── Websites ─────────────────────────────────────────────────

Privacy::Engine Privacy::Load(const fs::path& folder) {
    auto engine = std::make_shared<FilterEngine>(SuffixList(BuiltIn(IDR_SUFFIXES)));
    for (const auto& list : kLists) {
        const auto newer = ReadWholeFile(folder / list.file);
        engine->AddList(LooksLikeFilterList(newer) ? std::string_view(newer) : BuiltIn(list.resource));
    }
    return engine;
}

const FilterEngine& Privacy::filters() {
    if (!engine_) engine_ = first_load_.get();
    return *engine_;
}

std::string Privacy::SiteOf(std::string_view host) { return std::string(filters().suffixes().SiteOf(host)); }

bool Privacy::IsProtected(SecurityMode mode, std::string_view host) {
    if (saved_.empty() && private_.empty()) return true;
    const auto site = SiteOf(host);
    if (!ModePersists(mode))
        if (const auto it = private_.find(site); it != private_.end()) return it->second;
    const auto it = saved_.find(site);
    return it == saved_.end() || it->second;
}

void Privacy::SetProtected(SecurityMode mode, std::string_view host, bool on) {
    const auto site = SiteOf(host);
    if (site.empty()) return;
    if (!ModePersists(mode)) {
        private_[site] = on;  // forgotten when the browser closes
        return;
    }
    if (on) saved_.erase(site);
    else saved_[site] = false;
    if (!store_.SetProtected(mode, site, on)) Log("A protection exception could not be saved");
}

std::wstring Privacy::PageScript(SecurityMode mode, std::wstring_view salt) {
    if (!store_.settings().fingerprint) return {};
    std::vector<std::string> off;
    for (const auto& [site, on] : saved_)
        if (!on && (ModePersists(mode) || !private_.contains(site))) off.push_back(site);
    if (!ModePersists(mode))
        for (const auto& [site, on] : private_)
            if (!on) off.push_back(site);
    const auto key = mode == SecurityMode::Normal ? normal_key_ : mode == SecurityMode::Stealth ? stealth_key_ : normal_key_ + ToUtf8(salt);
    return ToWide(FingerprintScript(PageFile("inject/fingerprint.js"), key, off));
}

std::wstring Privacy::HideScript(const std::string& css) { return ToWide(HidingScript(PageFile("inject/hide.js"), css)); }
void Privacy::StealthEnded() { stealth_key_ = NewKey(); }

// ── Filter lists ─────────────────────────────────────────────

void Privacy::UpdateLists(std::function<void(bool)> done) {
    if (updating_) return;
    updating_ = true;
    // Detached, because a download can outlast the browser. It only touches its
    // own data; `post_` ignores it once the browser is closing.
    std::thread([this, post = post_, done = std::move(done)] {
        std::vector<std::string> bodies;
        for (const auto& list : kLists) {
            auto body = HttpGet(list.url, kMaxList).value_or("");
            // Half a rule at the end of a broken download could block far too much.
            body.resize(body.rfind('\n') + 1);
            bodies.push_back(std::move(body));
        }
        post([this, bodies = std::move(bodies), done] {
            updating_ = false;
            bool ok = true;
            std::error_code ec;
            fs::create_directories(ListFolder(), ec);
            // Both or neither, so the two always belong together.
            for (const auto& body : bodies) ok = ok && LooksLikeFilterList(body);
            for (size_t i = 0; ok && i < bodies.size(); ++i) ok = WriteFileAtomically(ListFolder() / kLists[i].file, bodies[i]);
            if (!ok) {
                Log("The filter lists could not be updated");
                return done(false);
            }
            filters();  // the first load must be finished before the next starts
            if (reload_.valid()) reload_.wait();
            reload_ = std::async(std::launch::async, [this, post = post_, done] {
                post([this, done, engine = Load(ListFolder())] {
                    engine_ = engine;
                    done(true);
                });
            });
        });
    }).detach();
}

void Privacy::UpdateListsIfOld() {
    if (!store_.settings().block_ads) return;
    std::error_code ec;
    const auto written = fs::last_write_time(ListFolder() / kLists[0].file, ec);
    if (ec || fs::file_time_type::clock::now() - written > kListAge) UpdateLists([](bool) {});
}

// ── DNS ──────────────────────────────────────────────────────

void Privacy::DnsSettingChanged() {
    if (!resolver_) return;
    const auto& dns = store_.settings().dns;
    fallback_ = false;
    doh_->UseCloudflare(dns == "cloudflare");
    resolver_->UseSystem(dns == "system");
}

void Privacy::UseNormalDnsForNow() {
    if (!resolver_) return;
    fallback_ = true;
    resolver_->UseSystem(true);
}

PrivacyStatus Privacy::status() const {
    PrivacyStatus s;
    s.updating = updating_;
    if (engine_) s.rules = engine_->rule_count();
    WIN32_FILE_ATTRIBUTE_DATA info{};
    if (GetFileAttributesExW((ListFolder() / kLists[0].file).c_str(), GetFileExInfoStandard, &info)) {
        const auto ticks = static_cast<int64_t>(static_cast<uint64_t>(info.ftLastWriteTime.dwHighDateTime) << 32 | info.ftLastWriteTime.dwLowDateTime);
        s.lists_updated = ticks / 10'000'000 - 11'644'473'600;  // 1601 to 1970
    }
    s.dns = store_.settings().dns == "system" ? "system" : system_proxy_ ? "proxy" : !resolver_ ? "restart" : fallback_ ? "fallback" : "encrypted";
    return s;
}

}  // namespace ghost::app
