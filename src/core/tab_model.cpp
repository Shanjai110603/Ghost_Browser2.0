#include "core/tab_model.h"

#include <algorithm>
#include <nlohmann/json.hpp>

namespace ghost {
namespace {
constexpr size_t kMaxClosed = 25;
}

std::string_view SecurityName(Security s) {
    switch (s) {
        case Security::Unknown: return "unknown";
        case Security::Secure: return "secure";
        case Security::NotSecure: return "notSecure";
        case Security::Dangerous: return "dangerous";
    }
    return "unknown";
}

std::string_view PageKindName(PageKind k) {
    switch (k) {
        case PageKind::NewTab: return "newtab";
        case PageKind::Web: return "web";
        case PageKind::Crashed: return "crashed";
        case PageKind::Tor: return "tor";
        case PageKind::History: return "history";
        case PageKind::Bookmarks: return "bookmarks";
        case PageKind::Downloads: return "downloads";
        case PageKind::Settings: return "settings";
        case PageKind::Passwords: return "passwords";
    }
    return "web";
}

std::optional<PageKind> ParseBuiltInPage(std::string_view name) {
    for (const auto k : {PageKind::History, PageKind::Bookmarks, PageKind::Downloads, PageKind::Settings, PageKind::Passwords})
        if (PageKindName(k) == name) return k;
    return std::nullopt;
}

Security ParseSecurityEvent(std::string_view text) {
    const auto doc = nlohmann::json::parse(text, nullptr, false);
    if (!doc.is_object()) return Security::Unknown;
    const auto visible = doc.find("visibleSecurityState");
    if (visible == doc.end() || !visible->is_object()) return Security::Unknown;
    const auto state = visible->find("securityState");
    if (state == visible->end() || !state->is_string()) return Security::Unknown;
    const auto value = state->get<std::string>();
    if (value == "secure") return Security::Secure;
    if (value == "insecure-broken") return Security::Dangerous;
    if (value == "insecure" || value == "neutral") return Security::NotSecure;
    return Security::Unknown;
}

std::optional<size_t> TabModel::IndexOf(TabId id) const {
    for (size_t i = 0; i < tabs_.size(); ++i)
        if (tabs_[i].id == id) return i;
    return std::nullopt;
}

TabState* TabModel::Find(TabId id) {
    const auto i = IndexOf(id);
    return i ? &tabs_[*i] : nullptr;
}

const TabState* TabModel::Find(TabId id) const {
    const auto i = IndexOf(id);
    return i ? &tabs_[*i] : nullptr;
}

TabId TabModel::Add(SecurityMode mode, std::optional<TabId> after) {
    if (tabs_.size() >= kMaxTabs) return 0;
    TabState tab;
    tab.id = next_id_++;
    tab.mode = mode;
    size_t at = tabs_.size();
    if (after)
        if (const auto i = IndexOf(*after)) at = *i + 1;
    const TabId id = tab.id;
    tabs_.insert(tabs_.begin() + static_cast<std::ptrdiff_t>(at), std::move(tab));
    if (active_ == 0) active_ = id;
    return id;
}

bool TabModel::Close(TabId id) {
    const auto i = IndexOf(id);
    if (!i) return false;
    const auto& tab = tabs_[*i];
    if (ModePersists(tab.mode) && !tab.url.empty()) {
        closed_.push_back(tab.url);
        if (closed_.size() > kMaxClosed) closed_.erase(closed_.begin());
    }
    tabs_.erase(tabs_.begin() + static_cast<std::ptrdiff_t>(*i));
    if (active_ == id) active_ = tabs_.empty() ? 0 : tabs_[std::min(*i, tabs_.size() - 1)].id;
    return true;
}

bool TabModel::Activate(TabId id) {
    if (!IndexOf(id)) return false;
    active_ = id;
    return true;
}

bool TabModel::ActivateIndex(size_t index) {
    if (index >= tabs_.size()) return false;
    active_ = tabs_[index].id;
    return true;
}

void TabModel::ActivateRelative(int delta) {
    const auto i = IndexOf(active_);
    if (!i) return;
    const auto n = static_cast<long long>(tabs_.size());
    const auto next = ((static_cast<long long>(*i) + delta) % n + n) % n;
    active_ = tabs_[static_cast<size_t>(next)].id;
}

bool TabModel::Move(TabId id, size_t index) {
    const auto i = IndexOf(id);
    if (!i) return false;
    TabState tab = std::move(tabs_[*i]);
    tabs_.erase(tabs_.begin() + static_cast<std::ptrdiff_t>(*i));
    index = std::min(index, tabs_.size());
    tabs_.insert(tabs_.begin() + static_cast<std::ptrdiff_t>(index), std::move(tab));
    return true;
}

std::optional<std::string> TabModel::PopClosed() {
    if (closed_.empty()) return std::nullopt;
    auto url = std::move(closed_.back());
    closed_.pop_back();
    return url;
}

}  // namespace ghost
