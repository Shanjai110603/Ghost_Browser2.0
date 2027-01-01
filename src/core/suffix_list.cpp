#include "core/suffix_list.h"

#include <functional>

namespace ghost {

bool IsWithin(std::string_view host, std::string_view domain) {
    return host.size() == domain.size() ? host == domain
                                        : host.size() > domain.size() && host.ends_with(domain) && host[host.size() - domain.size() - 1] == '.';
}

SuffixList::SuffixList(std::string_view text) {
    size_t i = 0;
    while ((i = text.find('"', i)) != text.npos) {
        const auto end = text.find('"', i + 1);
        if (end == text.npos) break;
        if (end - i > 1 && end - i < 256) rules_.emplace(text.substr(i + 1, end - i - 1));
        i = end + 1;
    }
}

std::string_view SuffixList::SiteOf(std::string_view host) const {
    if (host.empty() || host.front() == '[' || (host.back() >= '0' && host.back() <= '9')) return host;
    // Walk from the full name towards the top, so the longest rule wins.
    size_t previous = host.npos;  // start of the name one label longer
    std::string probe;
    for (size_t at = 0;;) {
        const auto name = host.substr(at);
        const auto dot = name.find('.');
        probe.assign("!").append(name);
        if (rules_.contains(probe)) return name;  // exception to a wildcard
        bool suffix = rules_.contains(name);
        if (!suffix && dot != name.npos) {
            probe.assign("*").append(name.substr(dot));
            suffix = rules_.contains(probe);
        }
        if (suffix || dot == name.npos) return previous == host.npos ? host : host.substr(previous);
        previous = at;
        at += dot + 1;
    }
}

}  // namespace ghost
