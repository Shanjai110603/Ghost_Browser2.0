#pragma once
#include <optional>
#include <string>
#include <vector>

#include "core/types.h"

namespace ghost {

// What the connection indicator shows. Values come from Chromium itself and
// are never guessed from the URL.
enum class Security : uint8_t { Unknown, Secure, NotSecure, Dangerous };
std::string_view SecurityName(Security s);
// Parses the parameters of the DevTools event Security.visibleSecurityStateChanged.
Security ParseSecurityEvent(std::string_view json);

// Which page fills the content area.
enum class PageKind : uint8_t {
    NewTab,   // drawn by the browser UI
    Web,      // the tab's own WebView
    Crashed,  // drawn by the browser UI
    Tor,      // drawn by the browser UI: a Tor tab waiting for Tor
    // Built-in pages, also drawn by the browser UI. Always in Normal tabs.
    History, Bookmarks, Downloads, Settings, Passwords,
};
std::string_view PageKindName(PageKind k);
// One of the built-in pages, by name.
std::optional<PageKind> ParseBuiltInPage(std::string_view name);

struct TabState {
    TabId id = 0;
    SecurityMode mode = SecurityMode::Normal;
    PageKind page = PageKind::NewTab;
    std::string url;
    std::string title;
    std::string favicon;  // data: URI or empty
    Security security = Security::Unknown;
    bool loading = false;
    bool can_go_back = false;
    bool can_go_forward = false;
    bool audible = false;
    bool muted = false;
    int zoom_percent = 100;
    int blocked = 0;  // requests stopped on this page
};

// Ordered tab list. Pure bookkeeping: no windows, no locks, UI thread only.
class TabModel {
public:
    // Returns 0 when the tab limit is reached. `after` places the new tab next
    // to its opener.
    TabId Add(SecurityMode mode, std::optional<TabId> after = std::nullopt);
    // Removes a tab and picks the next active one. Returns false if unknown.
    bool Close(TabId id);
    bool Activate(TabId id);
    bool ActivateIndex(size_t index);
    void ActivateRelative(int delta);
    bool Move(TabId id, size_t index);

    TabState* Find(TabId id);
    const TabState* Find(TabId id) const;
    TabState* Active() { return Find(active_); }
    const TabState* Active() const { return Find(active_); }
    TabId active_id() const { return active_; }
    const std::vector<TabState>& tabs() const { return tabs_; }
    size_t size() const { return tabs_.size(); }
    bool empty() const { return tabs_.empty(); }

    // Most recently closed Normal tab's URL. Private tabs are never remembered.
    std::optional<std::string> PopClosed();

private:
    std::optional<size_t> IndexOf(TabId id) const;
    std::vector<TabState> tabs_;
    std::vector<std::string> closed_;
    TabId active_ = 0;
    TabId next_id_ = 1;
};

}  // namespace ghost
