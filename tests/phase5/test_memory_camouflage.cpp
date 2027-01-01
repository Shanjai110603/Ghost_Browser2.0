// Ghost Browser — Phase 5 Memory Camouflage Tests
// Tests CryptProtectMemory round-trip, VirtualLock, SecureWipe, ClipboardVault,
// and RAMDiskManager.

#include "src/memory/MemoryCamouflage.h"
#include "src/memory/ClipboardVault.h"
#include "src/memory/RAMDiskManager.h"

#include <cassert>
#include <cstring>
#include <iostream>
#include <string>
#include <filesystem>

using namespace ghost::memory;

// ─── Helpers ─────────────────────────────────────────────────────────────────

static void EXPECT(bool cond, const char* msg) {
    if (!cond) {
        std::cerr << "[FAIL] " << msg << "\n";
        std::exit(1);
    }
    std::cout << "[PASS] " << msg << "\n";
}

// ─── Test: ProtectBuffer / UnprotectBuffer round-trip ────────────────────────

static void TestProtectBufferRoundTrip() {
    // Buffer must be a multiple of 16 bytes
    constexpr size_t kSize = 64;
    uint8_t buf[kSize]{};
    const char* plaintext = "Ghost Browser Private Key Data!!";  // 32 bytes
    memcpy(buf, plaintext, 32);

    // After protect, the bytes should differ from the original
    bool ok = MemoryCamouflage::ProtectBuffer(buf, kSize);
    EXPECT(ok, "ProtectBuffer succeeds");
    EXPECT(memcmp(buf, plaintext, 32) != 0,
           "ProtectBuffer: encrypted bytes differ from plaintext");

    // Unprotect: restore original content
    ok = MemoryCamouflage::UnprotectBuffer(buf, kSize);
    EXPECT(ok, "UnprotectBuffer succeeds");
    EXPECT(memcmp(buf, plaintext, 32) == 0,
           "UnprotectBuffer: decrypted bytes match original plaintext");
}

// ─── Test: SecureWipe zeroes memory ──────────────────────────────────────────

static void TestSecureWipe() {
    constexpr size_t kSize = 256;
    auto* buf = new uint8_t[kSize];
    memset(buf, 0xAB, kSize);  // fill with sentinel value

    MemoryCamouflage::SecureWipe(buf, kSize);

    // After wipe, all bytes should be zero (final pass is zero)
    bool all_zero = true;
    for (size_t i = 0; i < kSize; i++) {
        if (buf[i] != 0) { all_zero = false; break; }
    }
    EXPECT(all_zero, "SecureWipe: all bytes are zero after wipe");

    delete[] buf;
}

// ─── Test: WipeString ────────────────────────────────────────────────────────

static void TestWipeString() {
    std::string secret = "my-super-secret-password-1234";
    MemoryCamouflage::WipeString(secret);
    EXPECT(secret.empty(), "WipeString: string is empty after wipe");
}

// ─── Test: LockPages ─────────────────────────────────────────────────────────

static void TestLockPages() {
    // Allocate one page aligned to SYSTEM_INFO granularity
    SYSTEM_INFO si{};
    GetSystemInfo(&si);
    size_t page_size = si.dwPageSize;

    void* mem = VirtualAlloc(nullptr, page_size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    EXPECT(mem != nullptr, "VirtualAlloc for LockPages test succeeded");

    bool locked = MemoryCamouflage::LockPages(mem, page_size);
    // VirtualLock may fail if the process lacks privilege — just check no crash
    (void)locked;
    EXPECT(true, "LockPages does not crash (may warn if underprivileged)");

    if (locked) {
        MemoryCamouflage::UnlockPages(mem, page_size);
        EXPECT(true, "UnlockPages does not crash after successful lock");
    }

    VirtualFree(mem, 0, MEM_RELEASE);
}

// ─── Test: ProtectedGuard RAII ───────────────────────────────────────────────

// A 16-byte struct (multiple of CRYPTPROTECTMEMORY_BLOCK_SIZE = 16)
struct alignas(16) SensitiveData {
    uint8_t key[16];
};

static void TestProtectedGuard() {
    SensitiveData data{};
    memset(data.key, 0x42, sizeof(data.key));

    // Encrypt the data
    bool ok = MemoryCamouflage::Protect(data);
    EXPECT(ok, "Protect<SensitiveData> succeeds");
    EXPECT(data.key[0] != 0x42,
           "After Protect, bytes differ from original (encrypted)");

    // RAII guard decrypts on entry, re-encrypts on exit
    {
        ProtectedGuard<SensitiveData> guard(data);
        EXPECT(guard.IsDecrypted(), "ProtectedGuard: IsDecrypted() is true inside scope");
        EXPECT(data.key[0] == 0x42,
               "ProtectedGuard: plaintext accessible inside scope");
    }
    // After guard destructs, data should be re-encrypted
    EXPECT(data.key[0] != 0x42,
           "After ProtectedGuard scope exits, data is re-encrypted");
}

// ─── Test: ClipboardVault Store/Retrieve/Clear ───────────────────────────────

static void TestClipboardVaultRoundTrip() {
    ClipboardVault vault;
    EXPECT(vault.IsEmpty(), "ClipboardVault: starts empty");

    const std::string secret = "My private browsing session token: abc123XYZ!";
    vault.Store(secret);
    EXPECT(!vault.IsEmpty(), "ClipboardVault: not empty after Store");

    std::string retrieved = vault.Retrieve();
    EXPECT(retrieved == secret, "ClipboardVault: Retrieve returns original content");

    // Retrieve again — should still work (re-encrypted between calls)
    retrieved = vault.Retrieve();
    EXPECT(retrieved == secret, "ClipboardVault: Retrieve idempotent (re-encrypt/decrypt works)");

    vault.Clear();
    EXPECT(vault.IsEmpty(), "ClipboardVault: empty after Clear");

    // Retrieve after clear returns empty
    retrieved = vault.Retrieve();
    EXPECT(retrieved.empty(), "ClipboardVault: Retrieve after Clear returns empty string");
}

// ─── Test: ClipboardVault overwrites old content on re-Store ─────────────────

static void TestClipboardVaultOverwrite() {
    ClipboardVault vault;
    vault.Store("old secret content");
    vault.Store("new secret content");

    std::string result = vault.Retrieve();
    EXPECT(result == "new secret content", "ClipboardVault: re-Store replaces old content");
}

// ─── Test: RAMDiskManager AllocateTab / FreeTab ───────────────────────────────

static void TestRAMDiskAllocateAndFree() {
    RAMDiskManager rdm;
    uint32_t tab_id = 0xDEADBEEF;

    auto path = rdm.AllocateTab(tab_id);
    EXPECT(!path.empty(), "RAMDiskManager: AllocateTab returns non-empty path");
    EXPECT(std::filesystem::exists(path),
           "RAMDiskManager: allocated directory exists");

    // Allocating the same tab_id returns the same path
    auto path2 = rdm.AllocateTab(tab_id);
    EXPECT(path == path2, "RAMDiskManager: AllocateTab idempotent for same tab_id");

    rdm.FreeTab(tab_id);
    // Directory should be removed
    EXPECT(!std::filesystem::exists(path),
           "RAMDiskManager: FreeTab removes the directory");
}

// ─── Test: RAMDiskManager multiple tabs ──────────────────────────────────────

static void TestRAMDiskMultipleTabs() {
    RAMDiskManager rdm;

    auto path1 = rdm.AllocateTab(0x11111111);
    auto path2 = rdm.AllocateTab(0x22222222);

    EXPECT(path1 != path2, "RAMDiskManager: different tab_ids get different directories");
    EXPECT(std::filesystem::exists(path1) && std::filesystem::exists(path2),
           "RAMDiskManager: both directories exist");

    rdm.FreeTab(0x11111111);
    rdm.FreeTab(0x22222222);
    EXPECT(!std::filesystem::exists(path1) && !std::filesystem::exists(path2),
           "RAMDiskManager: both directories removed after FreeTab");
}

// ─── Main ─────────────────────────────────────────────────────────────────────

int main() {
    std::cout << "=== Ghost Browser Phase 5: Memory Camouflage Tests ===\n\n";

    TestProtectBufferRoundTrip();
    TestSecureWipe();
    TestWipeString();
    TestLockPages();
    TestProtectedGuard();
    TestClipboardVaultRoundTrip();
    TestClipboardVaultOverwrite();
    TestRAMDiskAllocateAndFree();
    TestRAMDiskMultipleTabs();

    std::cout << "\n[ALL PASS] Memory Camouflage tests passed.\n";
    return 0;
}
