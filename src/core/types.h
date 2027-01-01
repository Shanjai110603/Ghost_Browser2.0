#pragma once
#include <cstdint>
#include <optional>
#include <string_view>

namespace ghost {

enum class SecurityMode : uint8_t { Normal, Stealth, Isolated, Tor };

constexpr std::string_view ModeName(SecurityMode mode) {
    switch (mode) {
        case SecurityMode::Normal: return "normal";
        case SecurityMode::Stealth: return "stealth";
        case SecurityMode::Isolated: return "isolated";
        case SecurityMode::Tor: return "tor";
    }
    return "normal";
}

constexpr std::optional<SecurityMode> ParseMode(std::string_view name) {
    if (name == "normal") return SecurityMode::Normal;
    if (name == "stealth") return SecurityMode::Stealth;
    if (name == "isolated") return SecurityMode::Isolated;
    if (name == "tor") return SecurityMode::Tor;
    return std::nullopt;
}

// Only Normal tabs may ever leave a trace on disk (session, history, ...).
constexpr bool ModePersists(SecurityMode mode) { return mode == SecurityMode::Normal; }

// Modes that can be opened in this build. Tor is refused rather than silently
// opened without Tor.
constexpr bool ModeAvailable(SecurityMode mode) { return mode != SecurityMode::Tor; }

using TabId = uint32_t;
constexpr size_t kMaxTabs = 200;

}  // namespace ghost
