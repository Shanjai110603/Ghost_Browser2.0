#include "ClipboardVault.h"

#include <dpapi.h>
#include <bcrypt.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <cstring>

#pragma comment(lib, "crypt32.lib")
#pragma comment(lib, "bcrypt.lib")

namespace ghost::memory {

// CryptProtectMemory works on aligned blocks of CRYPTPROTECTMEMORY_BLOCK_SIZE (16 bytes)
static constexpr size_t kBlockSize = CRYPTPROTECTMEMORY_BLOCK_SIZE;

static size_t PaddedSize(size_t len) {
    return ((len + kBlockSize - 1) / kBlockSize) * kBlockSize;
}

// ─── Constructor / Destructor ─────────────────────────────────────────────────

ClipboardVault::ClipboardVault() = default;

ClipboardVault::~ClipboardVault() {
    Clear();
}

// ─── Encrypt / Decrypt ────────────────────────────────────────────────────────

void ClipboardVault::Encrypt() {
    if (buf_.empty() || encrypted_) return;
    BOOL ok = CryptProtectMemory(buf_.data(),
                                  static_cast<DWORD>(buf_.size()),
                                  CRYPTPROTECTMEMORY_SAME_PROCESS);
    if (!ok) {
        spdlog::error("ClipboardVault: CryptProtectMemory failed: {}", GetLastError());
        return;
    }
    encrypted_ = true;
}

void ClipboardVault::Decrypt() {
    if (buf_.empty() || !encrypted_) return;
    BOOL ok = CryptUnprotectMemory(buf_.data(),
                                    static_cast<DWORD>(buf_.size()),
                                    CRYPTPROTECTMEMORY_SAME_PROCESS);
    if (!ok) {
        spdlog::error("ClipboardVault: CryptUnprotectMemory failed: {}", GetLastError());
        return;
    }
    encrypted_ = false;
}

// ─── Store ────────────────────────────────────────────────────────────────────

void ClipboardVault::Store(const std::string& plaintext) {
    std::lock_guard lock(mutex_);

    // Wipe any existing content
    if (!buf_.empty()) {
        if (encrypted_) Decrypt();
        SecureZeroMemory(buf_.data(), buf_.size());
        buf_.clear();
    }

    plaintext_len_ = plaintext.size();
    size_t padded  = PaddedSize(plaintext_len_ + 1); // +1 for null term safety

    buf_.resize(padded, 0x00);
    memcpy(buf_.data(), plaintext.c_str(), plaintext_len_);

    Encrypt();
    spdlog::debug("ClipboardVault: stored {} bytes (encrypted)", plaintext_len_);
}

// ─── Retrieve ─────────────────────────────────────────────────────────────────

std::string ClipboardVault::Retrieve() {
    std::lock_guard lock(mutex_);
    if (buf_.empty()) return {};

    Decrypt();
    std::string result(reinterpret_cast<const char*>(buf_.data()), plaintext_len_);
    Encrypt(); // re-encrypt immediately
    return result;
}

// ─── Clear ───────────────────────────────────────────────────────────────────

void ClipboardVault::Clear() {
    std::lock_guard lock(mutex_);
    if (buf_.empty()) return;

    if (encrypted_) Decrypt();

    // Three-pass wipe
    SecureZeroMemory(buf_.data(), buf_.size());
    memset(buf_.data(), 0xFF, buf_.size());
    _ReadWriteBarrier();
    BCryptGenRandom(nullptr,
                    buf_.data(),
                    static_cast<ULONG>(buf_.size()),
                    BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    _ReadWriteBarrier();
    SecureZeroMemory(buf_.data(), buf_.size());

    buf_.clear();
    plaintext_len_ = 0;
    encrypted_     = false;
    spdlog::debug("ClipboardVault: cleared");
}

bool ClipboardVault::IsEmpty() const {
    std::lock_guard lock(mutex_);
    return buf_.empty();
}

// ─── PromptAndReleaseToOS ────────────────────────────────────────────────────

bool ClipboardVault::PromptAndReleaseToOS(HWND parent_hwnd,
                                           const std::wstring& tab_label)
{
    if (IsEmpty()) return false;

    std::wstring msg = L"Allow pasting from the Ghost Browser Clipboard Vault?\n\n"
                       L"Tab: " + tab_label + L"\n\n"
                       L"This will copy the isolated tab's clipboard content to the "
                       L"system clipboard, where other applications can read it.";

    int result = MessageBoxW(
        parent_hwnd,
        msg.c_str(),
        L"Ghost Browser — Clipboard Security",
        MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2 | MB_TOPMOST);

    if (result != IDYES) return false;

    std::string text = Retrieve();
    if (text.empty()) return false;

    // Write to OS clipboard
    if (!OpenClipboard(parent_hwnd)) return false;
    EmptyClipboard();

    // Allocate global memory for clipboard
    HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, text.size() + 1);
    if (hMem) {
        void* ptr = GlobalLock(hMem);
        if (ptr) {
            memcpy(ptr, text.c_str(), text.size() + 1);
            GlobalUnlock(hMem);
            SetClipboardData(CF_TEXT, hMem);
        }
    }
    CloseClipboard();

    // Wipe the local copy
    SecureZeroMemory(text.data(), text.size());
    spdlog::info("ClipboardVault: user approved — content released to OS clipboard");
    return true;
}

// ─── ReadOSClipboard ─────────────────────────────────────────────────────────

std::string ClipboardVault::ReadOSClipboard() {
    if (!OpenClipboard(nullptr)) return {};
    HANDLE hData = GetClipboardData(CF_TEXT);
    std::string result;
    if (hData) {
        const char* ptr = static_cast<const char*>(GlobalLock(hData));
        if (ptr) result = ptr;
        GlobalUnlock(hData);
    }
    CloseClipboard();
    return result;
}

} // namespace ghost::memory