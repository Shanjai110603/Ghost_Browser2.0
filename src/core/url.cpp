#include "core/url.h"

#include <algorithm>
#include <cstdint>

namespace ghost::url {
namespace {

bool IsAlpha(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
bool IsDigit(char c) { return c >= '0' && c <= '9'; }
bool IsNonAscii(char c) { return static_cast<unsigned char>(c) >= 0x80; }
char Lower(char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + 32) : c; }

std::string ToLower(std::string_view s) {
    std::string out(s);
    std::transform(out.begin(), out.end(), out.begin(), Lower);
    return out;
}

// Removes control characters (pasted newlines and tabs) and outer spaces.
std::string Clean(std::string_view input) {
    std::string out;
    for (char c : input) {
        const auto u = static_cast<unsigned char>(c);
        if (u >= 0x20 && u != 0x7f) out.push_back(c);
    }
    const auto first = out.find_first_not_of(' ');
    if (first == std::string::npos) return {};
    return out.substr(first, out.find_last_not_of(' ') - first + 1);
}

bool AllDigits(std::string_view s) { return !s.empty() && std::all_of(s.begin(), s.end(), IsDigit); }

bool IsValidPort(std::string_view port) {
    if (!AllDigits(port) || port.size() > 5) return false;
    int value = 0;
    for (char c : port) value = value * 10 + (c - '0');
    return value > 0 && value <= 65535;
}

bool IsIPv4(std::string_view host) {
    int parts = 0;
    while (true) {
        const auto dot = host.find('.');
        const auto part = host.substr(0, dot);
        if (!AllDigits(part) || part.size() > 3) return false;
        int value = 0;
        for (char c : part) value = value * 10 + (c - '0');
        if (value > 255) return false;
        ++parts;
        if (dot == std::string_view::npos) break;
        host.remove_prefix(dot + 1);
    }
    return parts == 4;
}

bool IsIPv6Literal(std::string_view host) {
    if (host.size() < 4 || host.front() != '[' || host.back() != ']') return false;
    const auto inner = host.substr(1, host.size() - 2);
    int colons = 0;
    for (char c : inner) {
        const char l = Lower(c);
        if (c == ':') ++colons;
        else if (!IsDigit(c) && !(l >= 'a' && l <= 'f') && c != '.') return false;
    }
    return colons >= 2;
}

bool IsValidHostname(std::string_view host) {
    if (host.empty() || host.size() > 253) return false;
    if (host.back() == '.') host.remove_suffix(1);
    while (true) {
        const auto dot = host.find('.');
        const auto label = host.substr(0, dot);
        if (label.empty() || label.size() > 63 || label.front() == '-' || label.back() == '-') return false;
        for (char c : label)
            if (!IsAlpha(c) && !IsDigit(c) && c != '-' && c != '_' && !IsNonAscii(c)) return false;
        if (dot == std::string_view::npos) return true;
        host.remove_prefix(dot + 1);
    }
}

bool IsLocalName(std::string_view host) {
    const auto lower = ToLower(host);
    return lower == "localhost" || lower.ends_with(".localhost");
}

// "example.com" and "пример.рф" yes; "3.14" and "hello" no.
bool LooksLikeDomain(std::string_view host) {
    if (!IsValidHostname(host)) return false;
    if (host.back() == '.') host.remove_suffix(1);
    const auto dot = host.rfind('.');
    if (dot == std::string_view::npos) return false;
    const auto tld = host.substr(dot + 1);
    if (ToLower(tld).starts_with("xn--")) return true;
    return tld.size() >= 2 &&
           std::all_of(tld.begin(), tld.end(), [](char c) { return IsAlpha(c) || IsNonAscii(c); });
}

struct Authority {
    std::string_view userinfo, host, port;
    bool has_port = false;
};

// Chromium treats '\' like '/' in web URLs, so it must end the host here too.
size_t AuthorityEnd(std::string_view s) { return std::min(s.find_first_of("/\\?#"), s.size()); }

Authority SplitAuthority(std::string_view text) {
    Authority a;
    if (const auto at = text.rfind('@'); at != std::string_view::npos) {
        a.userinfo = text.substr(0, at);
        text.remove_prefix(at + 1);
    }
    size_t colon = std::string_view::npos;
    if (!text.empty() && text.front() == '[') {
        const auto close = text.find(']');
        if (close != std::string_view::npos && close + 1 < text.size() && text[close + 1] == ':') colon = close + 1;
    } else {
        colon = text.rfind(':');
    }
    a.host = text.substr(0, colon);
    if (colon != std::string_view::npos) {
        a.has_port = true;
        a.port = text.substr(colon + 1);
    }
    return a;
}

std::string_view AfterScheme(std::string_view url) {
    const auto colon = url.find(':');
    if (colon == std::string_view::npos || url.substr(colon, 3) != "://") return {};
    return url.substr(colon + 3);
}

std::string EscapeSpaces(std::string_view s) {
    std::string out;
    for (char c : s) {
        if (c == ' ') out += "%20";
        else out.push_back(c);
    }
    return out;
}

ResolvedInput Search(std::string_view query, std::string_view search_template) {
    std::string out(search_template);
    const auto slot = out.find("%s");
    const auto encoded = PercentEncode(query);
    if (slot == std::string::npos) out += encoded;
    else out.replace(slot, 2, encoded);
    return {InputKind::Search, std::move(out)};
}

}  // namespace

std::string PercentEncode(std::string_view text) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out;
    for (char c : text) {
        if (IsAlpha(c) || IsDigit(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back(c);
        } else {
            const auto u = static_cast<unsigned char>(c);
            out.push_back('%');
            out.push_back(kHex[u >> 4]);
            out.push_back(kHex[u & 15]);
        }
    }
    return out;
}

std::string SchemeOf(std::string_view url) {
    const auto colon = url.find(':');
    if (colon == std::string_view::npos || colon == 0 || !IsAlpha(url[0])) return {};
    for (char c : url.substr(0, colon))
        if (!IsAlpha(c) && !IsDigit(c) && c != '+' && c != '-' && c != '.') return {};
    return ToLower(url.substr(0, colon));
}

std::string HostOf(std::string_view url) {
    const auto rest = AfterScheme(url);
    return ToLower(SplitAuthority(rest.substr(0, AuthorityEnd(rest))).host);
}

std::string OriginOf(std::string_view url) {
    const auto scheme = SchemeOf(url);
    const auto rest = AfterScheme(url);
    const auto a = SplitAuthority(rest.substr(0, AuthorityEnd(rest)));
    if (scheme.empty() || a.host.empty()) return {};
    std::string out = scheme + "://" + ToLower(a.host);
    const bool is_default = (scheme == "https" && a.port == "443") || (scheme == "http" && a.port == "80");
    if (!a.port.empty() && !is_default) out += ":" + std::string(a.port);
    return out;
}

bool IsWebUrl(std::string_view url) {
    const auto scheme = SchemeOf(url);
    if (scheme != "http" && scheme != "https") return false;
    if (std::any_of(url.begin(), url.end(), [](char c) {
            const auto u = static_cast<unsigned char>(c);
            return u <= 0x20 || u == 0x7f;
        }))
        return false;
    const auto rest = AfterScheme(url);
    const auto a = SplitAuthority(rest.substr(0, AuthorityEnd(rest)));
    if (a.has_port && !IsValidPort(a.port)) return false;
    return IsIPv6Literal(a.host) || IsValidHostname(a.host);
}

ResolvedInput ResolveInput(std::string_view raw, std::string_view search_template) {
    const std::string input = Clean(raw);
    if (input.empty()) return {};
    if (input.front() == '?') {
        const auto query = Clean(std::string_view(input).substr(1));
        if (query.empty()) return {};
        return Search(query, search_template);
    }
    if (input == "about:blank") return {InputKind::Navigate, input};

    const auto scheme = SchemeOf(input);
    if (scheme == "http" || scheme == "https") {
        const auto candidate = EscapeSpaces(input);
        const auto rest = AfterScheme(input);
        const bool space_in_host = rest.substr(0, AuthorityEnd(rest)).find(' ') != std::string_view::npos;
        if (!space_in_host && IsWebUrl(candidate)) return {InputKind::Navigate, candidate};
        return Search(input, search_template);
    }
    if (scheme == "file" && AfterScheme(input).size() > 1) return {InputKind::Navigate, EscapeSpaces(input)};
    // Running pasted script or opening attacker-supplied documents from the
    // address bar is a classic trick, so these never load and are never sent
    // to a search engine either.
    if (scheme == "javascript" || scheme == "data" || scheme == "vbscript") return {InputKind::Blocked, {}};

    const std::string_view text(input);
    const auto end = AuthorityEnd(text);
    const auto authority = text.substr(0, end);
    const auto a = SplitAuthority(authority);
    const bool plausible = authority.find(' ') == std::string_view::npos && a.userinfo.empty() &&
                           authority.find('@') == std::string_view::npos && (!a.has_port || IsValidPort(a.port));
    if (plausible) {
        const bool local = IsLocalName(a.host) || IsIPv4(a.host) || IsIPv6Literal(a.host);
        // Onion services are encrypted by Tor itself and rarely have a certificate.
        if (local || IsOnion(a.host)) return {InputKind::Navigate, "http://" + EscapeSpaces(input)};
        if (LooksLikeDomain(a.host)) return {InputKind::Navigate, "https://" + EscapeSpaces(input)};
    }
    return Search(input, search_template);
}

bool IsOnion(std::string_view host) {
    if (host.ends_with('.')) host.remove_suffix(1);
    return host.size() > 6 && ToLower(host).ends_with(".onion");
}

}  // namespace ghost::url
