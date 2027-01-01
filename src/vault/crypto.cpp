#include "vault/crypto.h"

#include <monocypher.h>

#include <cstdlib>
#include <memory>

namespace ghost {
namespace {
const uint8_t* Bytes(std::string_view s) { return reinterpret_cast<const uint8_t*>(s.data()); }
uint8_t* Bytes(std::string& s) { return reinterpret_cast<uint8_t*>(s.data()); }
constexpr size_t kMaxText = 64 * 1024 * 1024;
}  // namespace

void Wipe(void* data, size_t size) { crypto_wipe(data, size); }

std::optional<std::string> Seal(const Key& key, std::string_view text, std::string_view context) {
    if (text.size() > kMaxText) return std::nullopt;
    std::string out(kNonceSize + text.size() + kTagSize, '\0');
    auto* p = Bytes(out);
    if (!RandomBytes(p, kNonceSize) || !detail::Encrypt(key, p, context, text, p + kNonceSize, p + kNonceSize + text.size())) return std::nullopt;
    return out;
}

std::optional<std::string> Open(const Key& key, std::string_view sealed, std::string_view context) {
    if (sealed.size() < kNonceSize + kTagSize || sealed.size() > kMaxText + kNonceSize + kTagSize) return std::nullopt;
    const auto* p = Bytes(sealed);
    const auto text = sealed.substr(kNonceSize, sealed.size() - kNonceSize - kTagSize);
    std::string out(text.size(), '\0');
    if (!detail::Decrypt(key, p, context, text, Bytes(out), p + kNonceSize + text.size())) {
        Wipe(out);
        return std::nullopt;
    }
    return out;
}

std::optional<KeySettings> NewKeySettings() {
    KeySettings out;
    out.salt.resize(16);
    if (!RandomBytes(out.salt.data(), out.salt.size())) return std::nullopt;
    return out;
}

std::optional<Key> DeriveKey(std::string_view password, const KeySettings& s) {
    // Limits for values that come from a file.
    if (password.empty() || password.size() > 64 * 1024 || s.salt.size() != 16 || s.memory_kib < 8 || s.memory_kib > 1024 * 1024 || s.passes < 1 || s.passes > 20) return std::nullopt;
    const std::unique_ptr<void, decltype(&std::free)> memory(std::malloc(size_t{s.memory_kib} * 1024), &std::free);
    if (!memory) return std::nullopt;
    Key out;
    crypto_argon2_config config{};
    config.algorithm = CRYPTO_ARGON2_ID;
    config.nb_blocks = s.memory_kib;
    config.nb_passes = s.passes;
    config.nb_lanes = 1;
    crypto_argon2_inputs inputs{};
    inputs.pass = Bytes(password);
    inputs.pass_size = static_cast<uint32_t>(password.size());
    inputs.salt = Bytes(s.salt);
    inputs.salt_size = static_cast<uint32_t>(s.salt.size());
    crypto_argon2(out.data(), static_cast<uint32_t>(out.size()), memory.get(), config, inputs, crypto_argon2_no_extras);
    return out;
}

}  // namespace ghost
