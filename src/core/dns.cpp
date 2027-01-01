#include "core/dns.h"

#include <algorithm>

namespace ghost::dns {
namespace {

void Put16(std::string& out, unsigned v) {
    out.push_back(static_cast<char>(v >> 8));
    out.push_back(static_cast<char>(v & 255));
}
unsigned Get8(std::string_view m, size_t at) { return static_cast<unsigned char>(m[at]); }
unsigned Get16(std::string_view m, size_t at) { return Get8(m, at) << 8 | Get8(m, at + 1); }

// Moves past a name. Compression pointers are not followed, only skipped.
bool SkipName(std::string_view m, size_t& at) {
    while (at < m.size()) {
        const unsigned length = Get8(m, at);
        if (length == 0) { ++at; return true; }
        if (length >= 0xC0) { at += 2; return at <= m.size(); }
        if (length >= 0x40) return false;
        at += length + 1;
    }
    return false;
}

}  // namespace

std::string BuildQuery(std::string_view host, Type type) {
    if (host.ends_with('.')) host.remove_suffix(1);
    if (host.empty() || host.size() > 253) return {};
    std::string q;
    Put16(q, 0);       // id 0, as recommended for DNS over HTTPS
    Put16(q, 0x0100);  // recursion desired
    Put16(q, 1);
    Put16(q, 0);
    Put16(q, 0);
    Put16(q, 1);
    while (true) {
        const auto dot = host.find('.');
        const auto label = host.substr(0, dot);
        if (label.empty() || label.size() > 63) return {};
        q.push_back(static_cast<char>(label.size()));
        q.append(label);
        if (dot == host.npos) break;
        host.remove_prefix(dot + 1);
    }
    q.push_back('\0');
    Put16(q, static_cast<unsigned>(type));
    Put16(q, 1);
    // EDNS record with padding to a multiple of 128 bytes (RFC 8467).
    q.push_back('\0');
    Put16(q, 41);
    Put16(q, 4096);
    Put16(q, 0);
    Put16(q, 0);
    const size_t used = q.size() + 2 + 4;
    const size_t padding = (128 - used % 128) % 128;
    Put16(q, static_cast<unsigned>(padding + 4));
    Put16(q, 12);
    Put16(q, static_cast<unsigned>(padding));
    q.append(padding, '\0');
    return q;
}

std::optional<Answer> ParseResponse(std::string_view m, Type type) {
    if (m.size() < 12) return std::nullopt;
    const unsigned flags = Get16(m, 2), code = flags & 15;
    if (!(flags & 0x8000) || (flags & 0x0200)) return std::nullopt;  // not an answer, or cut off
    if (code != 0 && code != 3) return std::nullopt;
    Answer out;
    out.name_exists = code == 0;
    unsigned questions = Get16(m, 4), answers = Get16(m, 6);
    size_t at = 12;
    for (; questions > 0; --questions) {
        if (!SkipName(m, at) || at + 4 > m.size()) return std::nullopt;
        at += 4;
    }
    uint32_t ttl = ~0u;
    for (; answers > 0; --answers) {
        if (!SkipName(m, at) || at + 10 > m.size()) return std::nullopt;
        const unsigned kind = Get16(m, at), cls = Get16(m, at + 2), length = Get16(m, at + 8);
        const uint32_t record_ttl = Get16(m, at + 4) << 16 | Get16(m, at + 6);
        at += 10;
        if (at + length > m.size()) return std::nullopt;
        ttl = std::min(ttl, record_ttl);
        if (kind == static_cast<unsigned>(type) && cls == 1 && length == (type == Type::A ? 4u : 16u) && out.addresses.size() < 32) {
            Address a;
            a.v6 = type == Type::AAAA;
            for (size_t i = 0; i < length; ++i) a.bytes[i] = static_cast<uint8_t>(m[at + i]);
            out.addresses.push_back(a);
        }
        at += length;
    }
    out.ttl = ttl == ~0u ? 0 : ttl;
    return out;
}

bool IsPrivateAddress(const Address& a) {
    const auto& b = a.bytes;
    if (!a.v6) {
        return b[0] == 0 || b[0] == 10 || b[0] == 127 || b[0] >= 224 || (b[0] == 100 && (b[1] & 0xC0) == 64) || (b[0] == 169 && b[1] == 254) ||
               (b[0] == 172 && (b[1] & 0xF0) == 16) || (b[0] == 192 && b[1] == 168) || (b[0] == 192 && b[1] == 0 && b[2] == 0) || (b[0] == 198 && (b[1] & 0xFE) == 18);
    }
    const bool zero_start = std::all_of(b.begin(), b.begin() + 10, [](uint8_t x) { return x == 0; });
    // IPv4 inside IPv6, in the mapped, compatible and translated forms.
    const bool translated = b[0] == 0 && b[1] == 0x64 && b[2] == 0xFF && b[3] == 0x9B;
    if ((zero_start && ((b[10] == 0xFF && b[11] == 0xFF) || (b[10] == 0 && b[11] == 0))) || translated) {
        Address v4;
        std::copy(b.begin() + 12, b.end(), v4.bytes.begin());
        return IsPrivateAddress(v4);
    }
    return (b[0] & 0xFE) == 0xFC || (b[0] == 0xFE && (b[1] & 0xC0) >= 0x80) || b[0] == 0xFF;
}

bool IsLocalName(std::string_view host) {
    if (host.ends_with('.')) host.remove_suffix(1);
    if (host.find('.') == host.npos) return true;
    for (const std::string_view end : {".local", ".localhost", ".lan", ".home", ".internal", ".intranet", ".corp", ".private", ".home.arpa", ".fritz.box", ".localdomain"})
        if (host.ends_with(end)) return true;
    return false;
}

}  // namespace ghost::dns
