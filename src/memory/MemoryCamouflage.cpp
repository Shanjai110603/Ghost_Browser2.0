#include "MemoryCamouflage.h"

#include <dpapi.h>
#include <spdlog/spdlog.h>
#include <string>

#pragma comment(lib, "crypt32.lib")

namespace ghost::memory {

// ─── ProtectBuffer / UnprotectBuffer ─────────────────────────────────────────

bool MemoryCamouflage::ProtectBuffer(void* buf, size_t size) noexcept {
    if (!buf || size == 0) return false;
    if (size % kCpmBlockSize != 0) {
        spdlog::error("MemoryCamouflage::ProtectBuffer: size {} not a multiple of {}",
                      size, kCpmBlockSize);
        return false;
    }
    BOOL ok = CryptProtectMemory(buf, static_cast<DWORD>(size),
                                  CRYPTPROTECTMEMORY_SAME_PROCESS);
    if (!ok) {
        spdlog::error("MemoryCamouflage::ProtectBuffer: CryptProtectMemory failed: {}",
                      GetLastError());
    }
    return ok == TRUE;
}

bool MemoryCamouflage::UnprotectBuffer(void* buf, size_t size) noexcept {
    if (!buf || size == 0) return false;
    if (size % kCpmBlockSize != 0) {
        spdlog::error("MemoryCamouflage::UnprotectBuffer: size not aligned");
        return false;
    }
    BOOL ok = CryptUnprotectMemory(buf, static_cast<DWORD>(size),
                                    CRYPTPROTECTMEMORY_SAME_PROCESS);
    if (!ok) {
        spdlog::error("MemoryCamouflage::UnprotectBuffer: CryptUnprotectMemory failed: {}",
                      GetLastError());
    }
    return ok == TRUE;
}

// ─── LockPages / UnlockPages ─────────────────────────────────────────────────

bool MemoryCamouflage::LockPages(void* ptr, size_t size) noexcept {
    if (!ptr || size == 0) return false;

    // Expand working set to accommodate the locked pages
    SIZE_T min_ws = 0, max_ws = 0;
    if (GetProcessWorkingSetSize(GetCurrentProcess(), &min_ws, &max_ws)) {
        SetProcessWorkingSetSize(GetCurrentProcess(),
                                 min_ws + size,
                                 max_ws + size);
    }

    BOOL ok = VirtualLock(ptr, size);
    if (!ok) {
        spdlog::warn("MemoryCamouflage::LockPages: VirtualLock failed ({}): "
                     "pages may be paged to disk", GetLastError());
    }
    return ok == TRUE;
}

void MemoryCamouflage::UnlockPages(void* ptr, size_t size) noexcept {
    if (ptr && size > 0) VirtualUnlock(ptr, size);
}

// ─── SecureWipe ──────────────────────────────────────────────────────────────

void MemoryCamouflage::SecureWipe(void* ptr, size_t size) noexcept {
    if (!ptr || size == 0) return;

    // Pass 1: zero
    SecureZeroMemory(ptr, size);

    // Pass 2: 0xFF fill
    memset(ptr, 0xFF, size);
    _ReadWriteBarrier();

    // Pass 3: CSPRNG random
    BCryptGenRandom(nullptr,
                    static_cast<PUCHAR>(ptr),
                    static_cast<ULONG>(size),
                    BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    _ReadWriteBarrier();

    // Pass 4: final zero
    SecureZeroMemory(ptr, size);
}

// ─── WipeString ──────────────────────────────────────────────────────────────

void MemoryCamouflage::WipeString(std::string& s) noexcept {
    if (!s.empty()) {
        SecureZeroMemory(s.data(), s.size());
    }
    s.clear();
    s.shrink_to_fit(); // attempt to release the heap buffer
}

} // namespace ghost::memory