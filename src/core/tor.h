#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ghost {

// What the browser knows about its Tor process.
struct TorStatus {
    enum class State { Off, Starting, Ready, Failed } state = State::Off;
    int progress = 0;      // percent
    std::string summary;   // what Tor is doing, in its own words
    std::string problem;   // why it is slow or has failed
};
std::string_view TorStateName(TorStatus::State state);

// One line of Tor's control protocol.
struct TorBootstrap {
    int progress = 0;
    std::string summary;
    std::string warning;
};
std::optional<TorBootstrap> ParseTorBootstrap(std::string_view line);
std::optional<uint16_t> ParseTorListener(std::string_view line);  // the SOCKS port

// Bridges hide that Tor is being used. One per line, as handed out by the Tor
// Project. nullopt if any line is not a bridge, because the lines end up in
// Tor's configuration file.
std::optional<std::vector<std::string>> ParseBridges(std::string_view text);
// Bridges that come with Tor: "obfs4", "snowflake" or "meek".
std::vector<std::string> BuiltInBridges(std::string_view pt_config, std::string_view kind);

// Names inside Tor's folder. Relative, because Tor can't handle every path.
inline constexpr char kTorPortFile[] = "control-port";
inline constexpr char kTorCookieFile[] = "control-cookie";
inline constexpr char kTorLogFile[] = "tor.log";
std::string TorConfig(const std::vector<std::string>& bridges, unsigned long owner_process);

}  // namespace ghost
