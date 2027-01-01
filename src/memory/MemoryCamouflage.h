#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>
#include <cstdint>
#include <cstring>
#include <type_traits>

#pragma comment(lib, "bcrypt.lib")

namespace ghost::memory {

// MemoryCamouflage provides:
//   - CryptProtectMemory in-place encryption/decryption for sensitive objects
//   - VirtualLock to prevent pages from swapping to the pagefile
//   - Three-pass secure wipe (0x00 → 0xFF → CSPRNG → 0x00)

// Alignment requirement for CryptProtectMemory
static constexpr DWORD kCpmBlockSize = CRYPTPROTECTMEMORY_BLOCK_SIZE; // 16 bytes

class MemoryCamouflage {
public:
    MemoryCamouflage()  = default;
    ~MemoryCamouflage() = default;

    // Encrypt an object in-place using CryptProtectMemory.
    // T must be trivially copyable and its size must be a multiple of 16 bytes.
    // Use Protect<T>(obj) / Unprotect<T>(obj) for convenience.
    template<typename T>
    static bool Protect(T& obj) noexcept {
        static_assert(std::is_trivially_copyable_v<T>,
                      "MemoryCamouflage::Protect requires trivially copyable type");
        static_assert(sizeof(T) % kCpmBlockSize == 0,
                      "sizeof(T) must be a multiple of CRYPTPROTECTMEMORY_BLOCK_SIZE (16)");
        return CryptProtectMemory(&obj, sizeof(T),
                                   CRYPTPROTECTMEMORY_SAME_PROCESS) == TRUE;
    }

    template<typename T>
    static bool Unprotect(T& obj) noexcept {
        static_assert(std::is_trivially_copyable_v<T>,
                      "MemoryCamouflage::Unprotect requires trivially copyable type");
        static_assert(sizeof(T) % kCpmBlockSize == 0,
                      "sizeof(T) must be a multiple of CRYPTPROTECTMEMORY_BLOCK_SIZE (16)");
        return CryptUnprotectMemory(&obj, sizeof(T),
                                     CRYPTPROTECTMEMORY_SAME_PROCESS) == TRUE;
    }

    // Encrypt an arbitrary byte buffer in-place.
    // size must be a multiple of CRYPTPROTECTMEMORY_BLOCK_SIZE.
    static bool ProtectBuffer(void* buf, size_t size) noexcept;
    static bool UnprotectBuffer(void* buf, size_t size) noexcept;

    // Lock pages containing [ptr, ptr+size) in RAM.
    // Returns true if VirtualLock succeeded.
    static bool LockPages(void* ptr, size_t size) noexcept;

    // Unlock previously locked pages.
    static void UnlockPages(void* ptr, size_t size) noexcept;

    // Secure wipe: 4 passes — 0x00, 0xFF, CSPRNG random, 0x00.
    static void SecureWipe(void* ptr, size_t size) noexcept;

    // Wipe a std::string and release its memory.
    // Overwrites the internal buffer before clearing.
    static void WipeString(std::string& s) noexcept;

    MemoryCamouflage(const MemoryCamouflage&)            = delete;
    MemoryCamouflage& operator=(const MemoryCamouflage&) = delete;
};

// ─── RAII Guard ───────────────────────────────────────────────────────────────
// Automatically decrypts on construction, re-encrypts on destruction.

template<typename T>
class ProtectedGuard {
public:
    explicit ProtectedGuard(T& obj) : obj_(obj) {
        ok_ = MemoryCamouflage::Unprotect(obj_);
    }
    ~ProtectedGuard() {
        if (ok_) MemoryCamouflage::Protect(obj_);
    }
    bool IsDecrypted() const { return ok_; }

    ProtectedGuard(const ProtectedGuard&)            = delete;
    ProtectedGuard& operator=(const ProtectedGuard&) = delete;

private:
    T&   obj_;
    bool ok_ = false;
};

} // namespace ghost::memory