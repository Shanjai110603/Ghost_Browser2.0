#pragma once
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "app/http.h"
#include "core/filter.h"
#include "core/page_data.h"
#include "core/store.h"
#include "net/resolver.h"
#include "net/socks_proxy.h"

namespace ghost::app {

// Ad blocking, fingerprint protection and encrypted DNS. UI thread only,
// except where it says otherwise.
class Privacy {
public:
    // Runs a task on the UI thread, from any thread. Must drop it once the
    // browser is closing.
    using Post = std::function<void(std::function<void()>)>;

    Privacy(Store& store, Post post, std::function<void()> dns_unreachable);

    // Switches for Chromium. The same for every tab, and fixed at start.
    const std::wstring& browser_arguments() const { return arguments_; }

    // ── Websites ─────────────────────────
    const FilterEngine& filters();  // waits for the first load
    std::string SiteOf(std::string_view host);
    bool IsProtected(SecurityMode mode, std::string_view host);
    void SetProtected(SecurityMode mode, std::string_view host, bool on);
    bool BlocksOn(SecurityMode mode, std::string_view host) { return store_.settings().block_ads && IsProtected(mode, host); }
    // Runs in every page before its own code. Empty if switched off. `salt`
    // separates Isolated tabs from each other.
    std::wstring PageScript(SecurityMode mode, std::wstring_view salt);
    std::wstring HideScript(const std::string& css);
    // Later Stealth tabs must not be linkable to earlier ones.
    void StealthEnded();

    // ── Filter lists ─────────────────────
    // `done` gets false if nothing could be downloaded.
    void UpdateLists(std::function<void(bool)> done);
    void UpdateListsIfOld();

    // ── DNS ──────────────────────────────
    void DnsSettingChanged();
    void UseNormalDnsForNow();
    bool dns_encrypted() const { return status().dns == "encrypted"; }
    net::Resolver::Counts dns_counts() const { return resolver_ ? resolver_->counts() : net::Resolver::Counts{}; }

    PrivacyStatus status() const;

private:
    using Engine = std::shared_ptr<const FilterEngine>;
    static Engine Load(const std::filesystem::path& folder);
    void Reload();

    Store& store_;
    Post post_;
    std::map<std::string, bool, std::less<>> saved_, private_;  // site -> protected
    std::string normal_key_, stealth_key_;

    Engine engine_;
    std::future<Engine> first_load_;
    std::future<void> reload_;
    bool updating_ = false;

    std::shared_ptr<DohClient> doh_;
    std::unique_ptr<net::Resolver> resolver_;
    std::unique_ptr<net::SocksProxy> proxy_;  // stops before the resolver
    bool system_proxy_ = false;
    bool fallback_ = false;
    std::wstring arguments_;
};

}  // namespace ghost::app
