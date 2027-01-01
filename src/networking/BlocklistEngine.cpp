#include "BlocklistEngine.h"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>
#include <string_view>

namespace ghost::networking {

// ─── Helpers ─────────────────────────────────────────────────────────────────

static std::string ToLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::string BlocklistEngine::ExtractHost(const std::string& url) {
    // Find "://" then extract up to next '/', '?', '#', or end
    auto proto_end = url.find("://");
    size_t host_start = (proto_end == std::string::npos) ? 0 : proto_end + 3;
    // Strip userinfo if present
    auto at = url.find('@', host_start);
    if (at != std::string::npos && at < url.find('/', host_start))
        host_start = at + 1;
    auto host_end = url.find_first_of("/?#:", host_start);
    // Don't strip port — just up to port colon if present
    auto colon = url.find(':', host_start);
    if (colon != std::string::npos && colon < host_end) host_end = colon;
    return ToLower(url.substr(host_start, host_end - host_start));
}

bool BlocklistEngine::IsThirdParty(const std::string& req_host,
                                   const std::string& page_host)
{
    if (req_host.empty() || page_host.empty()) return false;
    if (req_host == page_host) return false;
    // Compare effective TLD+1 (simple: last two dot-separated components)
    auto etld1 = [](const std::string& h) -> std::string {
        auto dot = h.rfind('.');
        if (dot == std::string::npos) return h;
        auto dot2 = h.rfind('.', dot - 1);
        return (dot2 == std::string::npos) ? h : h.substr(dot2 + 1);
    };
    return etld1(req_host) != etld1(page_host);
}

// ─── Rule Parser ─────────────────────────────────────────────────────────────

std::optional<FilterRule> BlocklistEngine::ParseRule(const std::string& raw_line) {
    std::string line = raw_line;
    // Trim CR
    if (!line.empty() && line.back() == '\r') line.pop_back();

    if (line.empty() || line[0] == '!' || line[0] == '[') return std::nullopt;

    // Skip element-hiding / cosmetic rules
    if (line.find("##")  != std::string::npos ||
        line.find("#@#") != std::string::npos ||
        line.find("#?#") != std::string::npos ||
        line.find("#$#") != std::string::npos) return std::nullopt;

    FilterRule rule;
    std::string pattern = line;

    // Exception: @@pattern
    if (pattern.size() >= 2 && pattern[0] == '@' && pattern[1] == '@') {
        rule.is_exception = true;
        pattern = pattern.substr(2);
    }

    // Split options after the last $ that is not inside a regex block
    std::string options_str;
    {
        // Find $ from the right, but not within /regex/
        bool in_regex = false;
        size_t dollar_pos = std::string::npos;
        for (size_t i = 0; i < pattern.size(); i++) {
            if (pattern[i] == '/' && (i == 0 || pattern[i-1] != '\\')) in_regex = !in_regex;
            if (pattern[i] == '$' && !in_regex) dollar_pos = i;
        }
        if (dollar_pos != std::string::npos && dollar_pos > 0) {
            options_str = pattern.substr(dollar_pos + 1);
            pattern     = pattern.substr(0, dollar_pos);
        }
    }

    // Parse options
    if (!options_str.empty()) {
        std::istringstream opts(options_str);
        std::string opt;
        while (std::getline(opts, opt, ',')) {
            opt = ToLower(opt);
            if (opt == "third-party" || opt == "3p")
                rule.third_party_only = true;
            else if (opt == "~third-party" || opt == "first-party" || opt == "1p")
                rule.first_party_only = true;
            else if (opt == "script")          rule.resource_types.insert(ResourceType::SCRIPT);
            else if (opt == "image")           rule.resource_types.insert(ResourceType::IMAGE);
            else if (opt == "stylesheet")      rule.resource_types.insert(ResourceType::STYLESHEET);
            else if (opt == "font")            rule.resource_types.insert(ResourceType::FONT);
            else if (opt == "websocket")       rule.resource_types.insert(ResourceType::WEBSOCKET);
            else if (opt == "subdocument")     rule.resource_types.insert(ResourceType::SUBDOCUMENT);
            else if (opt == "object")          rule.resource_types.insert(ResourceType::OBJECT);
            else if (opt == "xmlhttprequest" || opt == "xhr")
                rule.resource_types.insert(ResourceType::XMLHTTPREQUEST);
            else if (opt.rfind("domain=", 0) == 0) {
                std::istringstream dl(opt.substr(7));
                std::string d;
                while (std::getline(dl, d, '|')) {
                    if (d.empty()) continue;
                    if (d[0] == '~') rule.excl_domains.insert(ToLower(d.substr(1)));
                    else             rule.domains.insert(ToLower(d));
                }
            }
            // Ignore: collapse, elemhide, object-subrequest, other modifiers
        }
    }

    // Domain anchor: ||example.com^
    if (pattern.size() >= 2 && pattern[0] == '|' && pattern[1] == '|') {
        rule.is_domain_anchor = true;
        std::string anchor    = pattern.substr(2);
        // Strip trailing ^ and * separators
        while (!anchor.empty() && (anchor.back() == '^' || anchor.back() == '*' ||
                                    anchor.back() == '/'))
            anchor.pop_back();
        rule.domain_anchor = ToLower(anchor);
        rule.pattern       = rule.domain_anchor;
        return rule;
    }

    rule.pattern = pattern;

    // Detect if pattern needs regex matching
    bool has_wildcard  = (pattern.find('*') != std::string::npos);
    bool has_separator = (pattern.find('^') != std::string::npos);
    bool has_anchor    = (!pattern.empty() && (pattern.front() == '|' ||
                                                pattern.back()  == '|'));

    if (has_wildcard || has_separator || has_anchor) {
        rule.is_regex = true;
        std::string rx;
        rx.reserve(pattern.size() * 2);
        for (size_t i = 0; i < pattern.size(); i++) {
            char c = pattern[i];
            if      (c == '*')                         rx += ".*";
            else if (c == '^')                         rx += "[^a-zA-Z0-9_.%\\-]";
            else if (c == '|' && i == 0)               rx += '^';
            else if (c == '|' && i == pattern.size()-1) rx += '$';
            else if (c == '.' || c == '+' || c == '?' ||
                     c == '{' || c == '}' || c == '(' ||
                     c == ')' || c == '[' || c == ']' || c == '\\')
                rx += std::string("\\") + c;
            else rx += c;
        }
        rule.regex_pattern = rx;
    }

    return rule;
}

// ─── LoadList ─────────────────────────────────────────────────────────────────

size_t BlocklistEngine::LoadList(const std::filesystem::path& path) {
    std::ifstream f(path);
    if (!f) {
        spdlog::warn("BlocklistEngine: cannot open list: {}", path.string());
        return 0;
    }

    size_t loaded = 0;
    std::string line;

    while (std::getline(f, line)) {
        auto rule_opt = ParseRule(line);
        if (!rule_opt.has_value()) continue;

        FilterRule rule = std::move(*rule_opt);

        if (rule.is_domain_anchor && !rule.domain_anchor.empty()) {
            // Reverse the domain for suffix matching
            std::string rev(rule.domain_anchor.rbegin(), rule.domain_anchor.rend());
            rev += '.';
            size_t idx = rules_.size();
            rules_.push_back(std::move(rule));
            domain_trie_[rev] = idx;
        } else {
            rules_.push_back(std::move(rule));
        }
        loaded++;
    }

    spdlog::info("BlocklistEngine: loaded {} rules from {}", loaded, path.string());
    return loaded;
}

// ─── ShouldBlock hot path ─────────────────────────────────────────────────────

bool BlocklistEngine::ShouldBlock(
    const std::string& request_url,
    const std::string& page_url,
    ResourceType       type) const
{
    const std::string req_host  = ExtractHost(request_url);
    const std::string page_host = ExtractHost(page_url);
    const bool        is_third  = IsThirdParty(req_host, page_host);

    bool blocked  = false;
    bool excepted = false;

    auto check_rule = [&](const FilterRule& rule) {
        if (rule.third_party_only  && !is_third)  return;
        if (rule.first_party_only  &&  is_third)  return;
        if (!rule.resource_types.empty() &&
            rule.resource_types.find(type) == rule.resource_types.end()) return;
        if (!rule.domains.empty()) {
            bool domain_ok = false;
            for (const auto& d : rule.domains)
                if (req_host == d || req_host.size() > d.size() &&
                    req_host[req_host.size() - d.size() - 1] == '.' &&
                    req_host.substr(req_host.size() - d.size()) == d) {
                    domain_ok = true; break;
                }
            if (!domain_ok) return;
        }
        for (const auto& d : rule.excl_domains)
            if (req_host == d || (!d.empty() && req_host.size() > d.size() &&
                req_host[req_host.size() - d.size() - 1] == '.' &&
                req_host.substr(req_host.size() - d.size()) == d)) return;

        if (rule.is_exception) excepted = true;
        else                   blocked  = true;
    };

    // Fast path: domain trie (reversed suffix matching for || rules)
    {
        std::string rev_host(req_host.rbegin(), req_host.rend());
        rev_host += '.';

        for (const auto& [rev_anchor, idx] : domain_trie_) {
            // The reversed anchor is a prefix of the reversed+dotted hostname
            if (rev_host.size() >= rev_anchor.size() &&
                rev_host.compare(0, rev_anchor.size(), rev_anchor) == 0) {
                check_rule(rules_[idx]);
                if (excepted) return false;
            }
        }
    }

    if (excepted) return false;

    // Slow path: wildcard/regex/plain substring rules
    // Use thread_local regex cache to avoid re-compiling every call
    static thread_local std::unordered_map<std::string, std::regex> rx_cache;

    for (const auto& rule : rules_) {
        if (rule.is_domain_anchor) continue; // already handled

        bool matched = false;
        if (rule.is_regex && !rule.regex_pattern.empty()) {
            try {
                auto it = rx_cache.find(rule.regex_pattern);
                if (it == rx_cache.end()) {
                    rx_cache.emplace(rule.regex_pattern,
                        std::regex(rule.regex_pattern,
                                   std::regex_constants::optimize |
                                   std::regex_constants::ECMAScript |
                                   std::regex_constants::icase));
                    it = rx_cache.find(rule.regex_pattern);
                }
                matched = std::regex_search(request_url, it->second);
            } catch (...) {
                continue; // malformed regex — skip
            }
        } else if (!rule.pattern.empty()) {
            matched = (ToLower(request_url).find(rule.pattern) != std::string::npos);
        }

        if (matched) check_rule(rule);
        if (excepted) return false;
    }

    return blocked && !excepted;
}

void BlocklistEngine::Clear() {
    rules_.clear();
    domain_trie_.clear();
}

} // namespace ghost::networking