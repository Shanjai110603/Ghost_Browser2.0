#include <windows.h>

#include <bcrypt.h>

#include "vault/crypto.h"

namespace ghost {
namespace {

bool Run(bool encrypt, const Key& key, const uint8_t* nonce, std::string_view context, std::string_view in, uint8_t* out, uint8_t* tag) {
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_KEY_HANDLE handle = nullptr;
    bool ok = BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_AES_ALGORITHM, nullptr, 0) >= 0 &&
              BCryptSetProperty(algorithm, BCRYPT_CHAINING_MODE, reinterpret_cast<PUCHAR>(const_cast<wchar_t*>(BCRYPT_CHAIN_MODE_GCM)), sizeof(BCRYPT_CHAIN_MODE_GCM), 0) >= 0 &&
              BCryptGenerateSymmetricKey(algorithm, &handle, nullptr, 0, const_cast<PUCHAR>(key.data()), static_cast<ULONG>(key.size()), 0) >= 0;
    if (ok) {
        BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
        BCRYPT_INIT_AUTH_MODE_INFO(info);
        info.pbNonce = const_cast<PUCHAR>(nonce);
        info.cbNonce = kNonceSize;
        info.pbAuthData = reinterpret_cast<PUCHAR>(const_cast<char*>(context.data()));
        info.cbAuthData = static_cast<ULONG>(context.size());
        info.pbTag = tag;
        info.cbTag = kTagSize;
        auto* from = reinterpret_cast<PUCHAR>(const_cast<char*>(in.data()));
        const auto size = static_cast<ULONG>(in.size());
        ULONG done = 0;
        const auto status = encrypt ? BCryptEncrypt(handle, from, size, &info, nullptr, 0, out, size, &done, 0) : BCryptDecrypt(handle, from, size, &info, nullptr, 0, out, size, &done, 0);
        ok = status >= 0 && done == size;
    }
    if (handle) BCryptDestroyKey(handle);
    if (algorithm) BCryptCloseAlgorithmProvider(algorithm, 0);
    return ok;
}

}  // namespace

bool RandomBytes(void* out, size_t size) { return BCryptGenRandom(nullptr, static_cast<PUCHAR>(out), static_cast<ULONG>(size), BCRYPT_USE_SYSTEM_PREFERRED_RNG) >= 0; }
bool detail::Encrypt(const Key& key, const uint8_t* nonce, std::string_view context, std::string_view in, uint8_t* out, uint8_t* tag) { return Run(true, key, nonce, context, in, out, tag); }
bool detail::Decrypt(const Key& key, const uint8_t* nonce, std::string_view context, std::string_view in, uint8_t* out, const uint8_t* tag) { return Run(false, key, nonce, context, in, out, const_cast<uint8_t*>(tag)); }

}  // namespace ghost
