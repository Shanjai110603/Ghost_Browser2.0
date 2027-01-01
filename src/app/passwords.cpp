#include "app/passwords.h"

#include <dpapi.h>

#include <cstring>
#include <filesystem>
#include <utility>

#include "app/win_util.h"

namespace ghost::app {
namespace fs = std::filesystem;
namespace {

constexpr ULONGLONG kClipboardMs = 30 * 1000;
fs::path VaultFile() { return DataFolder() / L"vault.dat"; }

// Windows ties the data to the user's Windows account.
std::optional<std::string> WithWindows(std::string_view text, bool protect) {
    static char purpose[] = "Ghost Browser vault";
    DATA_BLOB in{static_cast<DWORD>(text.size()), reinterpret_cast<BYTE*>(const_cast<char*>(text.data()))}, out{};
    DATA_BLOB extra{sizeof(purpose), reinterpret_cast<BYTE*>(purpose)};
    const BOOL ok = protect ? CryptProtectData(&in, nullptr, &extra, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)
                            : CryptUnprotectData(&in, nullptr, &extra, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out);
    if (!ok) return std::nullopt;
    std::string result(reinterpret_cast<char*>(out.pbData), out.cbData);
    Wipe(out.pbData, out.cbData);
    LocalFree(out.pbData);
    return result;
}
const Vault::Protector kWindows{[](std::string_view s) { return WithWindows(s, true); }, [](std::string_view s) { return WithWindows(s, false); }};

bool SetFormat(UINT format, const void* data, size_t size) {
    const HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, size);
    void* target = memory ? GlobalLock(memory) : nullptr;
    if (target) {
        std::memcpy(target, data, size);
        GlobalUnlock(memory);
        if (SetClipboardData(format, memory)) return true;  // Windows owns it now
    }
    if (memory) GlobalFree(memory);
    return false;
}

}  // namespace

Passwords::Passwords(Post post, std::function<void()> changed) : post_(std::move(post)), changed_(std::move(changed)) { Load(); }

void Passwords::Load() {
    auto text = ReadWholeFile(VaultFile());
    std::error_code ec;
    // A file that is there but can't be read must not look like no vault.
    if (text.empty() && fs::exists(VaultFile(), ec)) text = "unreadable";
    vault_ = std::make_unique<Vault>(text, [](const std::string& content) {
        const bool ok = WriteFileAtomically(VaultFile(), content);
        if (!ok) Log("The password vault could not be saved");
        return ok;
    });
}

void Passwords::Derive(std::string password, KeySettings settings, std::function<void(const Key*)> then) {
    busy_ = true;
    work_ = std::async(std::launch::async, [this, post = post_, password = std::move(password), settings = std::move(settings), then = std::move(then)]() mutable {
        auto key = DeriveKey(password, settings);
        Wipe(password);
        post([this, key = std::move(key), then = std::move(then)] {
            busy_ = false;
            then(key ? &*key : nullptr);
            changed_();
        });
    });
    changed_();
}

void Passwords::SetLock(std::string password, Done done) {
    if (busy_) return done(false);
    if (password.empty()) {
        done(vault_->LockWithWindows(kWindows));
        return changed_();
    }
    const auto settings = NewKeySettings();
    if (!settings) return done(false);
    Derive(std::move(password), *settings, [this, settings = *settings, done = std::move(done)](const Key* key) { done(key && vault_->LockWithPassword(*key, settings)); });
}

void Passwords::Unlock(std::string password, Done done) {
    if (busy_ || vault_->state() != Vault::State::Locked) return done(false);
    if (!vault_->uses_password()) {
        done(vault_->UnlockWithWindows(kWindows));
        return changed_();
    }
    Derive(std::move(password), vault_->key_settings(), [this, done = std::move(done)](const Key* key) { done(key && vault_->Unlock(*key)); });
}

void Passwords::Lock() {
    if (!open()) return;
    vault_->Lock();
    changed_();
}

bool Passwords::DeleteAll() {
    if (busy_) return false;
    std::error_code ec;
    fs::remove(VaultFile(), ec);
    if (ec) return false;
    Load();
    changed_();
    return true;
}

bool Passwords::Copy(HWND owner, const std::string& secret) {
    auto wide = ToWide(secret);
    if (!OpenClipboard(owner)) return false;
    EmptyClipboard();
    const DWORD no = 0;
    // Set first, so clipboard tools never see the text without them.
    bool ok = SetFormat(RegisterClipboardFormatW(L"ExcludeClipboardContentFromMonitorProcessing"), &no, sizeof(no)) &&
              SetFormat(RegisterClipboardFormatW(L"CanIncludeInClipboardHistory"), &no, sizeof(no)) &&
              SetFormat(RegisterClipboardFormatW(L"CanUploadToCloudClipboard"), &no, sizeof(no));
    ok = ok && SetFormat(CF_UNICODETEXT, wide.c_str(), (wide.size() + 1) * sizeof(wchar_t));
    CloseClipboard();
    Wipe(wide.data(), wide.size() * sizeof(wchar_t));
    clipboard_owner_ = owner;
    clipboard_number_ = GetClipboardSequenceNumber();
    clipboard_until_ = GetTickCount64() + kClipboardMs;
    return ok;
}

void Passwords::ClearClipboard() {
    if (!std::exchange(clipboard_until_, 0) || GetClipboardSequenceNumber() != clipboard_number_) return;  // something else was copied since
    if (OpenClipboard(clipboard_owner_)) {
        EmptyClipboard();
        CloseClipboard();
    } else {
        clipboard_until_ = 1;  // in use by another program, so try again
    }
}

void Passwords::Tick(int lock_after_minutes) {
    if (clipboard_until_ && GetTickCount64() >= clipboard_until_) ClearClipboard();
    LASTINPUTINFO input{sizeof(input), 0};
    if (lock_after_minutes > 0 && open() && GetLastInputInfo(&input) && GetTickCount() - input.dwTime >= static_cast<DWORD>(lock_after_minutes) * 60000) Lock();
}

}  // namespace ghost::app
