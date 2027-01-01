#pragma once
#include <string>
#include <vector>

namespace ghost::networking {

class ECHForcer {
public:
    ECHForcer()  = default;
    ~ECHForcer() = default;

    // Returns Chromium CLI flags for standard modes (NORMAL, STEALTH).
    std::vector<std::wstring> GetChromiumFlags() const;

    // Returns flags for TOR/ISOLATED modes (adds QUIC disable + proxy enforcement).
    std::vector<std::wstring> GetTorModeFlags() const;
};

} // namespace ghost::networking