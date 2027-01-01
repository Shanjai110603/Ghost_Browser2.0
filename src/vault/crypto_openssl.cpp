// Only for running the tests on other systems. The browser uses crypto_win.cpp.
#include <openssl/evp.h>
#include <openssl/rand.h>

#include <memory>

#include "vault/crypto.h"

namespace ghost {
namespace {
bool Run(int encrypt, const Key& key, const uint8_t* nonce, std::string_view context, std::string_view in, uint8_t* out, uint8_t* tag) {
    const std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)> c(EVP_CIPHER_CTX_new(), &EVP_CIPHER_CTX_free);
    int n = 0;
    const auto* text = reinterpret_cast<const uint8_t*>(in.data());
    const auto* extra = reinterpret_cast<const uint8_t*>(context.data());
    if (EVP_CipherInit_ex(c.get(), EVP_aes_256_gcm(), nullptr, key.data(), nonce, encrypt) != 1 || EVP_CipherUpdate(c.get(), nullptr, &n, extra, static_cast<int>(context.size())) != 1) return false;
    if (!in.empty() && EVP_CipherUpdate(c.get(), out, &n, text, static_cast<int>(in.size())) != 1) return false;
    if (!encrypt && EVP_CIPHER_CTX_ctrl(c.get(), EVP_CTRL_GCM_SET_TAG, kTagSize, tag) != 1) return false;
    uint8_t rest[16];
    return EVP_CipherFinal_ex(c.get(), rest, &n) == 1 && (!encrypt || EVP_CIPHER_CTX_ctrl(c.get(), EVP_CTRL_GCM_GET_TAG, kTagSize, tag) == 1);
}
}  // namespace

bool RandomBytes(void* out, size_t size) { return RAND_bytes(static_cast<unsigned char*>(out), static_cast<int>(size)) == 1; }
bool detail::Encrypt(const Key& key, const uint8_t* nonce, std::string_view context, std::string_view in, uint8_t* out, uint8_t* tag) { return Run(1, key, nonce, context, in, out, tag); }
bool detail::Decrypt(const Key& key, const uint8_t* nonce, std::string_view context, std::string_view in, uint8_t* out, const uint8_t* tag) { return Run(0, key, nonce, context, in, out, const_cast<uint8_t*>(tag)); }
}  // namespace ghost
