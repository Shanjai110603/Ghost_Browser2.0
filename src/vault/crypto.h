#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace ghost {

void Wipe(void* data, size_t size);
inline void Wipe(std::string& text) {
    Wipe(text.data(), text.size());
    text.clear();
}

// 256 secret bits, erased from memory when no longer needed.
struct Key : std::array<uint8_t, 32> {
    Key() : std::array<uint8_t, 32>{} {}
    Key(const Key&) = default;
    Key& operator=(const Key&) = default;
    ~Key() { Wipe(data(), size()); }
};

// From the operating system. False only if that is broken; never continue then.
[[nodiscard]] bool RandomBytes(void* out, size_t size);

// AES-256-GCM. `context` is not secret, but opening fails unless it is the
// same. The result is nonce, ciphertext and tag in one string.
std::optional<std::string> Seal(const Key& key, std::string_view text, std::string_view context);
std::optional<std::string> Open(const Key& key, std::string_view sealed, std::string_view context);

// Argon2id. Slow on purpose, so run it on another thread.
struct KeySettings {
    std::string salt;  // 16 bytes
    uint32_t memory_kib = 128 * 1024;
    uint32_t passes = 3;
};
std::optional<KeySettings> NewKeySettings();
std::optional<Key> DeriveKey(std::string_view password, const KeySettings& settings);

// Bytes of the two Windows/OpenSSL implementations behind Seal and Open.
inline constexpr size_t kNonceSize = 12, kTagSize = 16;
namespace detail {
bool Encrypt(const Key& key, const uint8_t* nonce, std::string_view context, std::string_view in, uint8_t* out, uint8_t* tag);
bool Decrypt(const Key& key, const uint8_t* nonce, std::string_view context, std::string_view in, uint8_t* out, const uint8_t* tag);
}  // namespace detail

}  // namespace ghost
