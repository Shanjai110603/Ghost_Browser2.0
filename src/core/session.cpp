#include "core/session.h"

#include <nlohmann/json.hpp>

#include "core/url.h"

namespace ghost {

using nlohmann::json;

std::string SerializeSession(const TabModel& model) {
    json tabs = json::array();
    size_t active = 0;
    for (const auto& tab : model.tabs()) {
        if (!ModePersists(tab.mode) || !url::IsWebUrl(tab.url)) continue;
        if (tab.id == model.active_id()) active = tabs.size();
        tabs.push_back({{"url", tab.url}, {"title", tab.title}});
    }
    const json doc = {{"version", 1}, {"active", active}, {"tabs", tabs}};
    // Page titles can hold broken UTF-8; replace it instead of throwing.
    return doc.dump(2, ' ', false, json::error_handler_t::replace);
}

SavedSession ParseSession(std::string_view text) {
    SavedSession out;
    const auto doc = json::parse(text, nullptr, false);
    if (!doc.is_object()) return out;
    const auto tabs = doc.find("tabs");
    if (tabs == doc.end() || !tabs->is_array()) return out;
    for (const auto& item : *tabs) {
        if (out.tabs.size() >= kMaxTabs) break;
        if (!item.is_object()) continue;
        const auto u = item.find("url");
        if (u == item.end() || !u->is_string()) continue;
        SavedTab tab;
        tab.url = u->get<std::string>();
        if (!url::IsWebUrl(tab.url)) continue;
        if (const auto t = item.find("title"); t != item.end() && t->is_string()) tab.title = t->get<std::string>();
        out.tabs.push_back(std::move(tab));
    }
    if (const auto a = doc.find("active"); a != doc.end() && a->is_number_unsigned()) {
        const auto index = a->get<size_t>();
        if (index < out.tabs.size()) out.active = index;
    }
    return out;
}

}  // namespace ghost
