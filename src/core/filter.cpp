#include "core/filter.h"

#include <algorithm>
#include <unordered_set>

#include "core/url.h"

namespace ghost {
namespace {

char Lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }
std::string LowerAll(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = Lower(c);
    return out;
}
bool IsToken(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '%'; }
// What "^" stands for: anything that can end a name in a URL.
bool IsSeparator(char c) { return !IsToken(c) && c != '-' && c != '_' && c != '.' && static_cast<unsigned char>(c) < 0x80; }

uint32_t Hash(std::string_view s) {
    uint32_t h = 2166136261u;
    for (const char c : s) h = (h ^ static_cast<unsigned char>(Lower(c))) * 16777619u;
    return h;
}
constexpr uint32_t kNoToken = 0;

template <class F>
void Split(std::string_view s, char by, F fn) {
    for (;;) {
        const auto at = s.find(by);
        fn(s.substr(0, at));
        if (at == s.npos) return;
        s.remove_prefix(at + 1);
    }
}

// Does `part` (no '*') match at exactly `at`? Returns the end, or npos.
size_t MatchAt(std::string_view part, std::string_view url, size_t at, bool match_case) {
    for (const char p : part) {
        if (p == '^') {
            if (at == url.size()) continue;  // also matches the end
            if (!IsSeparator(url[at])) return url.npos;
        } else {
            if (at >= url.size() || (match_case ? url[at] != p : Lower(url[at]) != p)) return url.npos;
        }
        ++at;
    }
    return at;
}
size_t FindPart(std::string_view part, std::string_view url, size_t from, bool match_case, size_t& end) {
    for (size_t at = from; at <= url.size(); ++at) {
        end = MatchAt(part, url, at, match_case);
        if (end != url.npos) return at;
    }
    return url.npos;
}

// The pattern from one fixed starting point. `fixed` says whether the first
// part must match right there.
bool MatchFrom(std::string_view pattern, std::string_view url, size_t at, bool fixed, bool end_anchor, bool match_case) {
    while (true) {
        const auto star = pattern.find('*');
        const auto part = pattern.substr(0, star);
        const bool last = star == pattern.npos;
        if (last && end_anchor) {
            // The last part has to end at the end of the URL.
            for (const size_t length : {part.size(), part.size() - (part.ends_with('^') ? 1 : 0)}) {
                if (length > url.size()) continue;
                const size_t start = url.size() - length;
                if (start < at || (fixed && start != at)) continue;
                if (MatchAt(part, url, start, match_case) == url.size()) return true;
            }
            return false;
        }
        size_t end = 0;
        if (fixed) {
            end = MatchAt(part, url, at, match_case);
            if (end == url.npos) return false;
        } else if (FindPart(part, url, at, match_case, end) == url.npos) {
            return false;
        }
        if (last) return true;
        at = end;
        fixed = false;
        pattern.remove_prefix(star + 1);
    }
}

// A selector goes into one big style sheet, so it must not be able to end its
// own rule or swallow the next one.
bool IsSafeSelector(std::string_view s) {
    if (s.empty() || s.size() > 1000 || s.back() == '\\') return false;
    std::string open;
    char quote = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (static_cast<unsigned char>(c) < 0x20) return false;
        if (c == '\\') { ++i; continue; }
        if (quote) { if (c == quote) quote = 0; continue; }
        switch (c) {
            case '"': case '\'': quote = c; break;
            case '(': case '[': open.push_back(c); break;
            case ')': if (open.empty() || open.back() != '(') return false; open.pop_back(); break;
            case ']': if (open.empty() || open.back() != '[') return false; open.pop_back(); break;
            case '{': case '}': case ';': case '<': return false;
            case '/': if (i + 1 < s.size() && s[i + 1] == '*') return false; break;
            case '@': return false;
            default: break;
        }
    }
    if (quote || !open.empty()) return false;
    for (const auto* extended : {":-abp-", ":has-text(", ":contains(", ":xpath(", ":matches-", ":upward(", ":remove(", ":style(", ":min-text", ":watch-attr", "+js("})
        if (s.find(extended) != s.npos) return false;
    return true;
}

uint32_t TypeBit(std::string_view name) {
    static const std::unordered_map<std::string_view, uint32_t> types = {
        {"script", kScript}, {"image", kImage}, {"stylesheet", kStyle}, {"css", kStyle}, {"xmlhttprequest", kXhr}, {"xhr", kXhr}, {"subdocument", kSubdocument},
        {"frame", kSubdocument}, {"websocket", kWebSocket}, {"media", kMedia}, {"font", kFont}, {"object", kObject}, {"object-subrequest", kObject}, {"ping", kPing},
        {"beacon", kPing}, {"other", kOther}, {"document", kPageAll}, {"doc", kPageAll}, {"elemhide", kPageHiding}, {"ehide", kPageHiding},
        {"generichide", kPageGenericHiding}, {"ghide", kPageGenericHiding}, {"genericblock", kPageGenericBlocking}};
    const auto it = types.find(name);
    return it == types.end() ? 0 : it->second;
}

}  // namespace

bool LooksLikeFilterList(std::string_view text) {
    return text.starts_with("[Adblock") && text.size() > 300'000 && text.size() < 32'000'000 && text.find('\0') == text.npos &&
           std::count(text.begin(), text.end(), '\n') > 10'000;
}

struct FilterEngine::Context {
    std::string_view url;
    size_t host_start = 0, host_end = 0;
    std::string_view page_host;
    bool third_party = false;
    uint32_t type = 0;
    uint32_t page_flags = 0;
    std::vector<uint32_t> tokens;
};

void FilterEngine::AddList(std::string_view text) {
    Split(text, '\n', [this](std::string_view line) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.remove_suffix(1);
        while (!line.empty() && line.front() == ' ') line.remove_prefix(1);
        if (line.empty() || line.front() == '!' || line.front() == '[' || line.size() > 8192) return;
        bool ok = false;
        const auto mark = line.find('#');
        const auto rest = mark == line.npos ? std::string_view() : line.substr(mark);
        if (rest.starts_with("##")) ok = AddHidingRule(line.substr(0, mark), rest.substr(2), false);
        else if (rest.starts_with("#@#")) ok = AddHidingRule(line.substr(0, mark), rest.substr(3), true);
        else if (rest.starts_with("#?#") || rest.starts_with("#$#") || rest.starts_with("#%#") || rest.starts_with("#@?#") || rest.starts_with("#@$#")) ok = false;
        else ok = AddNetworkRule(line);
        if (!ok) ++dropped_;
    });
}

bool FilterEngine::AddNetworkRule(std::string_view line) {
    Rule rule;
    const bool exception = line.starts_with("@@");
    if (exception) line.remove_prefix(2);

    const auto dollar = line.rfind('$');
    if (dollar != line.npos && dollar + 1 < line.size() && !line.ends_with('/')) {
        uint32_t include = 0, exclude = 0;
        bool ok = true;
        Split(line.substr(dollar + 1), ',', [&](std::string_view raw) {
            const auto option = LowerAll(raw);
            std::string_view o = option;
            const bool negated = o.starts_with('~');
            if (negated) o.remove_prefix(1);
            if (o == "third-party" || o == "3p") rule.party = negated ? -1 : 1;
            else if (o == "first-party" || o == "1p") rule.party = negated ? 1 : -1;
            else if (o == "match-case" && !negated) rule.match_case = true;
            else if (o == "important" && !negated) rule.important = true;
            else if (o == "popup" && !negated) include |= 1u << 31;  // handled by the popup blocker
            else if ((o.starts_with("domain=") || o.starts_with("from=")) && !negated) {
                Split(o.substr(o.find('=') + 1), '|', [&](std::string_view d) {
                    auto& list = d.starts_with('~') ? rule.not_on : rule.only_on;
                    if (d.starts_with('~')) d.remove_prefix(1);
                    if (d.empty() || d.find('*') != d.npos || d.find('/') != d.npos) ok = false;
                    else list.emplace_back(d);
                });
            } else if (const auto bit = TypeBit(o)) (negated ? exclude : include) |= bit;
            else ok = false;
        });
        if (!ok) return false;
        rule.types = include ? include : kAnyRequest;
        rule.types &= ~exclude;
        // Page-wide options only make sense as exceptions.
        if (!exception) rule.types &= kAnyRequest;
        rule.types &= ~(1u << 31);
        if (rule.types == 0) return false;
        line = line.substr(0, dollar);
    }
    if (line.size() > 1 && line.front() == '/' && line.back() == '/') return false;  // regular expressions

    if (line.starts_with("||")) { rule.host_anchor = true; line.remove_prefix(2); }
    else if (line.starts_with('|')) { rule.start_anchor = true; line.remove_prefix(1); }
    if (line.ends_with('|')) { rule.end_anchor = true; line.remove_suffix(1); }
    while (line.starts_with('*')) { line.remove_prefix(1); rule.host_anchor = rule.start_anchor = false; }
    while (line.ends_with('*')) { line.remove_suffix(1); rule.end_anchor = false; }
    if (line.find(' ') != line.npos || (line.empty() && rule.only_on.empty())) return false;
    rule.pattern = rule.match_case ? std::string(line) : LowerAll(line);

    // File the rule under its least common complete word, so that a request
    // only has to be compared with rules sharing a word with its URL.
    const std::string_view p = rule.pattern;
    uint32_t best = kNoToken, best_use = ~0u;
    for (size_t i = 0; i < p.size();) {
        if (!IsToken(p[i])) { ++i; continue; }
        size_t end = i;
        while (end < p.size() && IsToken(p[end])) ++end;
        const bool left = i == 0 ? rule.host_anchor || rule.start_anchor : p[i - 1] != '*';
        const bool right = end == p.size() ? rule.end_anchor : p[end] != '*';
        if (left && right && end - i >= 2) {
            const auto token = Hash(p.substr(i, end - i));
            const auto used = token_use_[token] + (end - i < 4 ? 50 : 0);
            if (used < best_use) { best = token; best_use = used; }
        }
        i = end;
    }
    if (best != kNoToken) ++token_use_[best];
    const auto id = static_cast<uint32_t>(rules_.size());
    auto& index = exception ? allow_ : rule.important ? important_ : block_;
    index[best].push_back(id);
    rules_.push_back(std::move(rule));
    return true;
}

bool FilterEngine::AddHidingRule(std::string_view domains, std::string_view selector, bool exception) {
    if (!IsSafeSelector(selector)) return false;
    const auto [it, added] = selector_ids_.try_emplace(std::string(selector), static_cast<uint32_t>(selectors_.size()));
    if (added) selectors_.emplace_back(selector);
    const uint32_t id = it->second;
    bool generic = true;
    if (!domains.empty()) {
        Split(domains, ',', [&](std::string_view raw) {
            auto d = LowerAll(raw);
            const bool negated = d.starts_with('~');
            if (negated) d.erase(0, 1);
            if (!negated) generic = false;
            if (d.empty() || d.find('*') != d.npos) return;
            (negated != exception ? show_on_ : hide_on_)[d].push_back(id);
        });
        if (generic && exception) return true;
    }
    if (generic && !exception) generic_.push_back(id);
    if (generic && exception) show_on_[""].push_back(id);  // switched off everywhere
    return true;
}

bool FilterEngine::PatternMatches(const Rule& r, std::string_view url, size_t host_start, size_t host_end) {
    if (r.pattern.empty()) return true;
    if (!r.host_anchor) return MatchFrom(r.pattern, url, 0, r.start_anchor, r.end_anchor, r.match_case);
    for (size_t at = host_start; at < host_end;) {
        if (MatchFrom(r.pattern, url, at, true, r.end_anchor, r.match_case)) return true;
        const auto dot = url.find('.', at);
        if (dot == url.npos || dot >= host_end) break;
        at = dot + 1;
    }
    return false;
}

bool FilterEngine::Applies(const Rule& r, const Context& c) const {
    if (!(r.types & c.type)) return false;
    if (r.party && (r.party > 0) != c.third_party) return false;
    if ((c.page_flags & kPageGenericBlocking) && r.only_on.empty()) return false;
    const auto covers = [&](const std::string& d) { return IsWithin(c.page_host, d); };
    if (!r.only_on.empty() && std::none_of(r.only_on.begin(), r.only_on.end(), covers)) return false;
    if (std::any_of(r.not_on.begin(), r.not_on.end(), covers)) return false;
    return PatternMatches(r, c.url, c.host_start, c.host_end);
}

bool FilterEngine::AnyMatch(const Index& index, const Context& c) const {
    for (const auto token : c.tokens) {
        const auto it = index.find(token);
        if (it == index.end()) continue;
        for (const auto id : it->second)
            if (Applies(rules_[id], c)) return true;
    }
    return false;
}

static void Prepare(std::string_view url, size_t& host_start, size_t& host_end, std::vector<uint32_t>& tokens) {
    const auto scheme = url.find("://");
    host_start = scheme == url.npos ? 0 : scheme + 3;
    host_end = std::min(url.find_first_of("/?#", host_start), url.size());
    if (const auto at = url.substr(host_start, host_end - host_start).rfind('@'); at != url.npos) host_start += at + 1;
    tokens.push_back(kNoToken);
    for (size_t i = 0; i < url.size();) {
        if (!IsToken(url[i])) { ++i; continue; }
        size_t end = i;
        while (end < url.size() && IsToken(url[end])) ++end;
        if (end - i >= 2) tokens.push_back(Hash(url.substr(i, end - i)));
        i = end;
    }
    std::sort(tokens.begin(), tokens.end());
    tokens.erase(std::unique(tokens.begin(), tokens.end()), tokens.end());
}

bool FilterEngine::ShouldBlock(const FilterRequest& request) const {
    if (request.page_flags & kPageAll) return false;
    if (!request.url.starts_with("http") && !request.url.starts_with("ws")) return false;
    Context c;
    c.url = request.url.substr(0, 4096);
    c.page_host = request.page_host;
    c.type = request.type & kAnyRequest;
    c.page_flags = request.page_flags;
    Prepare(c.url, c.host_start, c.host_end, c.tokens);
    const auto host = url::HostOf(request.url);
    c.third_party = suffixes_.SiteOf(host) != suffixes_.SiteOf(c.page_host);
    if (AnyMatch(important_, c)) return true;
    return AnyMatch(block_, c) && !AnyMatch(allow_, c);
}

uint32_t FilterEngine::PageFlags(std::string_view page_url) const {
    Context c;
    c.url = page_url.substr(0, 4096);
    const auto host = url::HostOf(page_url);
    c.page_host = host;
    Prepare(c.url, c.host_start, c.host_end, c.tokens);
    uint32_t flags = 0;
    for (const uint32_t bit : {kPageAll, kPageHiding, kPageGenericHiding, kPageGenericBlocking}) {
        c.type = bit;
        if (AnyMatch(allow_, c)) flags |= bit;
    }
    return flags;
}

std::string FilterEngine::HidingCss(std::string_view page_host, uint32_t page_flags) const {
    std::string css;
    if (page_flags & (kPageAll | kPageHiding)) return css;
    std::unordered_set<uint32_t> shown;
    std::vector<uint32_t> hidden;
    const auto collect = [&](const std::string& name) {
        if (const auto it = show_on_.find(name); it != show_on_.end()) shown.insert(it->second.begin(), it->second.end());
        if (const auto it = hide_on_.find(name); it != hide_on_.end()) hidden.insert(hidden.end(), it->second.begin(), it->second.end());
    };
    collect("");
    for (auto name = page_host; !name.empty();) {
        collect(std::string(name));
        const auto dot = name.find('.');
        name = dot == name.npos ? std::string_view() : name.substr(dot + 1);
    }
    // One rule each: a selector the browser doesn't know then only costs itself.
    const auto add = [&](uint32_t id) {
        if (!shown.contains(id)) css.append(selectors_[id]).append("{display:none!important}\n");
    };
    if (!(page_flags & kPageGenericHiding)) {
        css.reserve(generic_.size() * 48);
        for (const auto id : generic_) add(id);
    }
    std::sort(hidden.begin(), hidden.end());
    hidden.erase(std::unique(hidden.begin(), hidden.end()), hidden.end());
    for (const auto id : hidden) add(id);
    return css;
}

}  // namespace ghost
