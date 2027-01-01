#pragma once
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "vault/crypto.h"

namespace ghost {

struct Login {
    uint32_t id = 0;
    std::string origin;  // https://host[:port], see LoginOrigin
    std::string username;
    std::string password;
    int64_t changed = 0;
};

// The origin a password may be saved for and filled into. Empty for pages that
// aren't encrypted, except on this PC itself.
std::string LoginOrigin(std::string_view url);

// A random password with at least one character of each kind. Empty on failure.
std::string GeneratePassword(size_t length, bool symbols);

// Saved logins, encrypted as a whole in one file. A random key encrypts them,
// and that key is itself encrypted by the master password or by Windows.
class Vault {
public:
    enum class State { None, Locked, Open, Damaged };
    // Encrypts for the current Windows user. Another protector for the tests.
    struct Protector {
        std::function<std::optional<std::string>(std::string_view)> protect, unprotect;
    };

    // `file` is the saved vault, or empty if there is none. `write` replaces it.
    Vault(std::string_view file, std::function<bool(const std::string&)> write);
    ~Vault() { Lock(); }
    Vault(const Vault&) = delete;
    Vault& operator=(const Vault&) = delete;

    State state() const { return state_; }
    bool uses_password() const { return uses_password_; }
    const KeySettings& key_settings() const { return settings_; }

    // Creates the vault, or changes how an open one is locked. Uses a new
    // random key each time. The vault is open afterwards.
    bool LockWithPassword(const Key& derived, const KeySettings& settings);
    bool LockWithWindows(const Protector& protector);

    bool Unlock(const Key& derived);
    bool UnlockWithWindows(const Protector& protector);
    void Lock();

    // Only while open. Nothing changes if the file can't be written.
    const std::vector<Login>& logins() const { return logins_; }
    const Login* Find(uint32_t id) const;
    const Login* Find(std::string_view origin, std::string_view username) const;
    // Replaces the login with this id, or else the one with this origin and
    // user name, or else adds it. Returns its id, or 0.
    uint32_t Save(Login login);
    bool Remove(uint32_t id);

private:
    bool OpenWith(const Key& key);
    bool Commit(std::vector<Login> logins);
    std::string Serialize(const std::vector<Login>& logins) const;

    std::function<bool(const std::string&)> write_;
    State state_ = State::None;
    bool uses_password_ = false;
    KeySettings settings_;
    std::string wrapped_key_, sealed_;
    Key key_;
    std::vector<Login> logins_;
};

}  // namespace ghost
