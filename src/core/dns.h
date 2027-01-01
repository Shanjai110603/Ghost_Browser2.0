#pragma once
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ghost::dns {

struct Address {
    bool v6 = false;
    std::array<uint8_t, 16> bytes{};  // the first 4 for IPv4
    bool operator==(const Address&) const = default;
};

enum class Type : uint16_t { A = 1, AAAA = 28 };

// DNS query in wire format, padded so its length doesn't give away the name.
// Empty if `host` is not a valid name.
std::string BuildQuery(std::string_view host, Type type);

struct Answer {
    bool name_exists = true;
    std::vector<Address> addresses;
    uint32_t ttl = 0;  // seconds
};
// nullopt for malformed messages and server failures.
std::optional<Answer> ParseResponse(std::string_view message, Type type);

// Loopback, home and company networks, link-local, multicast and so on.
bool IsPrivateAddress(const Address& address);
// Names that public DNS can't know, like "printer" or "nas.local".
bool IsLocalName(std::string_view host);

}  // namespace ghost::dns
