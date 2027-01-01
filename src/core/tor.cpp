#include "core/tor.h"

#include <algorithm>
#include <charconv>
#include <nlohmann/json.hpp>

namespace ghost {
namespace {

// The value of KEY=value or KEY="value with \"escapes\"".
std::string Value(std::string_view line, std::string_view key) {
    const auto wanted = " " + std::string(key) + "=";
    auto at = line.find(wanted);
    if (at == line.npos) return {};
    at += wanted.size();
    std::string out;
    const bool quoted = at < line.size() && line[at] == '"';
    for (at += quoted; at < line.size() && out.size() < 300; ++at) {
        if (line[at] == (quoted ? '"' : ' ')) break;
        if (quoted && line[at] == '\\' && at + 1 < line.size()) ++at;
        out.push_back(line[at]);
    }
    return out;
}

bool AllOf(std::string_view s, std::string_view allowed) { return !s.empty() && s.find_first_not_of(allowed) == s.npos; }
constexpr std::string_view kHex = "0123456789abcdefABCDEF";

bool IsEndpoint(std::string_view s) {
    const auto colon = s.rfind(':');
    if (colon == s.npos || colon == 0) return false;
    const auto host = s.substr(0, colon), port = s.substr(colon + 1);
    unsigned n = 0;
    const auto [end, error] = std::from_chars(port.data(), port.data() + port.size(), n);
    if (error != std::errc() || end != port.data() + port.size() || n == 0 || n > 65535) return false;
    if (host.front() == '[') return host.back() == ']' && AllOf(host.substr(1, host.size() - 2), "0123456789abcdefABCDEF:.");
    return AllOf(host, "0123456789.") && std::count(host.begin(), host.end(), '.') == 3;
}

bool IsBridge(std::string_view line) {
    // '#' starts a comment and quotes change how Tor reads a line.
    for (const char c : line)
        if (c <= 0x1F || c >= 0x7F || c == '#' || c == '"' || c == '\\') return false;
    std::vector<std::string_view> words;
    while (!line.empty()) {
        const auto space = line.find(' ');
        if (space != 0) words.push_back(line.substr(0, space));
        if (space == line.npos) break;
        line.remove_prefix(space + 1);
    }
    size_t at = 0;
    if (!words.empty())
        for (const std::string_view transport : {"obfs4", "webtunnel", "snowflake", "meek_lite"}) at += words[0] == transport;
    if (words.size() <= at || !IsEndpoint(words[at])) return false;
    return words.size() == at + 1 || (words[at + 1].size() == 40 && AllOf(words[at + 1], kHex)) || (at == 1 && words[at + 1].find('=') != words[at + 1].npos);
}

}  // namespace

std::string_view TorStateName(TorStatus::State state) {
    switch (state) {
        case TorStatus::State::Starting: return "starting";
        case TorStatus::State::Ready: return "ready";
        case TorStatus::State::Failed: return "failed";
        default: return "off";
    }
}

std::optional<TorBootstrap> ParseTorBootstrap(std::string_view line) {
    const bool warning = line.find("WARN BOOTSTRAP ") != line.npos;
    if (!warning && line.find("NOTICE BOOTSTRAP ") == line.npos) return std::nullopt;
    const auto number = Value(line, "PROGRESS");
    TorBootstrap out;
    const auto [end, error] = std::from_chars(number.data(), number.data() + number.size(), out.progress);
    if (number.empty() || error != std::errc() || end != number.data() + number.size() || out.progress < 0 || out.progress > 100) return std::nullopt;
    out.summary = Value(line, "SUMMARY");
    if (warning) out.warning = Value(line, "WARNING");
    return out;
}

std::optional<uint16_t> ParseTorListener(std::string_view line) {
    constexpr std::string_view start = "net/listeners/socks=\"127.0.0.1:";
    const auto at = line.find(start);
    if (at == line.npos) return std::nullopt;
    line.remove_prefix(at + start.size());
    uint16_t port = 0;
    const auto [end, error] = std::from_chars(line.data(), line.data() + line.size(), port);
    if (error != std::errc() || port == 0 || end == line.data() + line.size() || *end != '"') return std::nullopt;
    return port;
}

std::optional<std::vector<std::string>> ParseBridges(std::string_view text) {
    std::vector<std::string> out;
    while (!text.empty()) {
        const auto newline = text.find('\n');
        auto line = text.substr(0, newline);
        text = newline == text.npos ? std::string_view() : text.substr(newline + 1);
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.remove_suffix(1);
        while (line.starts_with(' ')) line.remove_prefix(1);
        if (line.starts_with("Bridge ")) line.remove_prefix(7);
        while (line.starts_with(' ')) line.remove_prefix(1);
        if (line.empty()) continue;
        if (line.size() > 1500 || out.size() >= 50 || !IsBridge(line)) return std::nullopt;
        out.emplace_back(line);
    }
    return out;
}

std::vector<std::string> BuiltInBridges(std::string_view pt_config, std::string_view kind) {
    std::vector<std::string> out;
    const auto doc = nlohmann::json::parse(pt_config, nullptr, false);
    const auto pointer = nlohmann::json::json_pointer("/bridges/" + std::string(kind));
    if (!doc.is_object() || !doc.contains(pointer) || !doc[pointer].is_array()) return out;
    for (const auto& line : doc[pointer])
        if (line.is_string() && IsBridge(line.get_ref<const std::string&>())) out.push_back(line.get<std::string>());
    return out;
}

std::string TorConfig(const std::vector<std::string>& bridges, unsigned long owner_process) {
    std::string out =
        "DataDirectory data\n"
        // Connections with different logins never share a circuit. Each tab has
        // its own login.
        "SocksPort 127.0.0.1:auto IPv6Traffic PreferIPv6 IsolateSOCKSAuth KeepAliveIsolateSOCKSAuth\n"
        "ControlPort 127.0.0.1:auto\n"
        "ControlPortWriteToFile " + std::string(kTorPortFile) + "\n"
        "CookieAuthentication 1\n"
        "CookieAuthFile " + std::string(kTorCookieFile) + "\n"
        "Log warn file " + std::string(kTorLogFile) + "\n"
        "SafeLogging 1\n"
        "ClientOnly 1\n"
        "AvoidDiskWrites 1\n"
        "DormantCanceledByStartup 1\n"
        "__OwningControllerProcess " + std::to_string(owner_process) + "\n";
    if (!bridges.empty()) {
        out += "UseBridges 1\nClientTransportPlugin obfs4,webtunnel,snowflake,meek_lite exec lyrebird.exe\n";
        for (const auto& b : bridges) out += "Bridge " + b + "\n";
    }
    return out;
}

}  // namespace ghost
