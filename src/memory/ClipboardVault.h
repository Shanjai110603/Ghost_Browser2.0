#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace ghost::memory {

// ClipboardVault intercepts clipboard operations for ISOLATED/TOR tabs.
// Sensitive text is stored in an encrypted in-process buffer rather than
// the OS clipboard. The OS clipboard is only populated when the user
// explicitly confirms via a native dialog.
class ClipboardVault {
public:
    ClipboardVault();
    ~ClipboardVault();

    // Store text into the private encrypted vault buffer.
    // Any previously stored content is wiped first.
    void Store(const std::string& plaintext);

    // Retrieve the vault contents (decrypted in-place, copied, re-encrypted).
    // Returns empty string if vault is empty or decryption fails.
    std::string Retrieve();

    // Wipe the vault (three-pass: 0x00, 0xFF, random).
    void Clear();

    bool IsEmpty() const;

    // Show a native Win32 dialog asking the user whether to allow the stored
    // content to be pasted into the OS clipboard.
    // If confirmed: populates the OS clipboard and returns true.
    // If cancelled: does nothing and returns false.
    bool PromptAndReleaseToOS(HWND parent_hwnd,
                               const std::wstring& tab_label = L"Isolated Tab");

    // Read current OS clipboard text (does NOT go through vault).
    static std::string ReadOSClipboard();

    ClipboardVault(const ClipboardVault&)            = delete;
    ClipboardVault& operator=(const ClipboardVault&) = delete;

private:
    void Encrypt();
    void Decrypt();

    // Buffer holding the CryptProtectMemory-encrypted content.
    // Size is always rounded up to CRYPTPROTECTMEMORY_BLOCK_SIZE.
    std::vector<uint8_t>  buf_;
    size_t                plaintext_len_ = 0; // original length before padding
    bool                  encrypted_     = false;
    mutable std::mutex    mutex_;
};

} // namespace ghost::memory