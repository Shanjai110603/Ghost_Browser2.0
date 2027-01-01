#pragma once
#include <windows.h>

#include <functional>
#include <future>
#include <memory>
#include <string>

#include "vault/vault.h"

namespace ghost::app {

// The vault file, unlocking it in the background, locking it again, and the
// clipboard. UI thread only.
class Passwords {
public:
    using Post = std::function<void(std::function<void()>)>;  // as in Privacy
    using Done = std::function<void(bool)>;
    // `changed` runs when the vault opens, locks or gets other logins.
    Passwords(Post post, std::function<void()> changed);

    Vault& vault() { return *vault_; }
    bool open() const { return vault_->state() == Vault::State::Open; }
    bool busy() const { return busy_; }

    // Creates the vault or changes its lock. An empty password means that
    // Windows locks it.
    void SetLock(std::string password, Done done);
    void Unlock(std::string password, Done done);
    void Lock();
    bool DeleteAll();

    // Copies a secret that leaves the clipboard again after a while and stays
    // out of the clipboard history.
    bool Copy(HWND owner, const std::string& secret);
    void ClearClipboard();
    // Once a second. 0 minutes means no automatic lock.
    void Tick(int lock_after_minutes);

private:
    void Load();
    void Derive(std::string password, KeySettings settings, std::function<void(const Key*)> then);

    Post post_;
    std::function<void()> changed_;
    std::unique_ptr<Vault> vault_;
    bool busy_ = false;
    std::future<void> work_;
    HWND clipboard_owner_ = nullptr;
    DWORD clipboard_number_ = 0;
    ULONGLONG clipboard_until_ = 0;
};

}  // namespace ghost::app
