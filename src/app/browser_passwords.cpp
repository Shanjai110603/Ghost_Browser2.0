// The parts of BrowserWindow that deal with saved passwords.
#include <ctime>
#include <utility>

#include "app/browser_window.h"
#include "core/url.h"

namespace ghost::app {
namespace {
constexpr ULONGLONG kPromptMs = 2 * 60 * 1000, kPendingMs = 10 * 60 * 1000;
}

// The origin whose passwords may be used in the tab now, or empty.
std::string BrowserWindow::PasswordOrigin(const TabState* tab) const {
    if (!tab || tab->page != PageKind::Web || tab->mode == SecurityMode::Tor || tab->security == Security::Dangerous) return {};
    return LoginOrigin(tab->url);
}

PasswordState BrowserWindow::PasswordUiState() {
    PasswordState out;
    auto& vault = passwords_->vault();
    const auto origin = PasswordOrigin(model_.Active());
    out.usable = !origin.empty();
    out.busy = passwords_->busy();
    out.uses_password = vault.uses_password();
    out.waiting = pending_login_.has_value();
    switch (vault.state()) {
        case Vault::State::None: out.state = "none"; break;
        case Vault::State::Locked: out.state = "locked"; break;
        case Vault::State::Open: out.state = "open"; break;
        case Vault::State::Damaged: out.state = "damaged"; break;
    }
    for (const auto& l : vault.logins())
        if (out.usable && l.origin == origin) out.matches.push_back({l.id, l.username});
    return out;
}

void BrowserWindow::PasswordsChanged() {
    PageChanged("passwords");
    ScheduleUpdate();
}

void BrowserWindow::TabLogin(TabId id, LoginEvent login) {
    const auto* tab = model_.Find(id);
    if (!tab || tab->mode != SecurityMode::Normal || !store_->settings().save_passwords) return;
    auto& vault = passwords_->vault();
    if (vault.state() == Vault::State::Damaged) return;
    const auto* known = vault.Find(login.origin, login.username);
    if (known && known->password == login.password) return;
    // A new question replaces an older one about the same tab.
    DropPermissions(id, true);
    PermissionRequest ask;
    ask.tab = id;
    ask.prompt.kind = known ? "updatePassword" : "savePassword";
    ask.prompt.origin = login.origin;
    ask.prompt.detail = login.username;
    ask.expires = GetTickCount64() + kPromptMs;
    ask.answer = [this, login = std::move(login)](bool save) mutable {
        if (save) Post([this, login] { KeepLogin(login); });
        Wipe(login.password);
    };
    TabPermission(std::move(ask));
}

// Saves now, or as soon as the vault has been opened.
void BrowserWindow::KeepLogin(LoginEvent login) {
    pending_login_ = std::move(login);
    pending_until_ = GetTickCount64() + kPendingMs;
    auto& vault = passwords_->vault();
    if (vault.state() == Vault::State::None) return OpenPage(PageKind::Passwords);
    if (vault.state() == Vault::State::Locked && vault.uses_password()) return FocusToolbar("openKey");
    if (vault.state() == Vault::State::Locked) return passwords_->Unlock("", [this](bool ok) { Unlocked(ok); });
    SavePending();
}

void BrowserWindow::SavePending() {
    if (!pending_login_ || !passwords_->open()) return;
    auto& vault = passwords_->vault();
    const bool ok = vault.Save({0, pending_login_->origin, pending_login_->username, pending_login_->password, static_cast<int64_t>(std::time(nullptr))}) != 0;
    ForgetPending();
    Notice(ok ? "Password saved." : "The password could not be saved.");
    PasswordsChanged();
}

void BrowserWindow::ForgetPending() {
    if (pending_login_) Wipe(pending_login_->password);
    pending_login_.reset();
}

void BrowserWindow::Unlocked(bool ok) {
    if (ok) return SavePending();
    const bool damaged = passwords_->vault().state() == Vault::State::Damaged;
    SendToToolbar(std::string("{\"type\":\"wrongPassword\",\"text\":\"") +
                  (damaged ? "The password file is damaged." : passwords_->vault().uses_password() ? "That password is not correct." : "Windows could not unlock the passwords.") + "\"}");
}

void BrowserWindow::PasswordTick() {
    const auto now = GetTickCount64();
    passwords_->Tick(store_->settings().vault_lock_minutes);
    if (pending_login_ && now > pending_until_) {
        ForgetPending();
        ScheduleUpdate();
    }
    std::erase_if(permissions_, [&](PermissionRequest& request) {
        if (!request.expires || now < request.expires) return false;
        request.Answer(false);
        ScheduleUpdate();
        return true;
    });
}

void BrowserWindow::FillResult(const std::string& result) {
    if (result == "none") Notice("No sign-in form was found on this page.");
    else if (result != "filled" && result != "username") Notice("This page could not be filled in.");
}

bool BrowserWindow::ExecutePasswordCommand(const UiMessage& m) {
    auto& vault = passwords_->vault();
    const auto* login = m.request ? vault.Find(m.request) : nullptr;
    auto* tab = FindTab(model_.active_id());
    switch (m.command) {
        case Command::LoadPasswords: {
            std::vector<PasswordRow> rows;
            for (const auto& l : vault.logins()) rows.push_back({l.id, l.origin, l.username, l.changed});
            SendToToolbar(PasswordsMessage(rows));
            SendSettings();
            return true;
        }
        case Command::SetVaultLock:
            passwords_->SetLock(m.secret, [this](bool ok) {
                if (!ok) Notice("The passwords could not be locked this way. Nothing was changed.");
                else if (pending_login_) SavePending();
                else Notice("Done. Your passwords are encrypted.");
            });
            return true;
        case Command::UnlockVault: passwords_->Unlock(m.secret, [this](bool ok) { Unlocked(ok); }); return true;
        case Command::LockVault: passwords_->Lock(); return true;
        case Command::DeleteVault:
            if (MessageBoxW(hwnd_, L"This deletes all saved passwords from this PC. It can't be undone.\n\nDelete them?", L"Ghost Browser", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES || closing_) return true;
            if (!passwords_->DeleteAll()) Notice("The passwords could not be deleted.");
            return true;
        case Command::SavePassword: {
            Login next{m.request, LoginOrigin(m.text), m.name, m.secret, static_cast<int64_t>(std::time(nullptr))};
            if (next.password.empty() && login) next.password = login->password;
            if (next.origin.empty()) Notice("Enter a website address that starts with https://");
            else if (!vault.Save(next)) Notice("The password could not be saved.");
            Wipe(next.password);
            PasswordsChanged();
            return true;
        }
        case Command::RemovePassword:
            if (!vault.Remove(m.request)) Notice("The password could not be removed.");
            PasswordsChanged();
            return true;
        case Command::ShowPassword:
            if (login) SendToToolbar(SecretMessage("password", login->id, login->password));
            return true;
        case Command::CopyPassword:
            if (login || !m.secret.empty()) Notice(passwords_->Copy(hwnd_, login ? login->password : m.secret) ? "Copied. The clipboard is cleared after 30 seconds." : "The password could not be copied.");
            return true;
        case Command::FillPassword:
            // Checked here and again inside the page.
            if (login && tab && PasswordOrigin(model_.Active()) == login->origin) {
                tab->RunLogin("fill", login->origin, login->username, login->password, [this](const std::string& result) { FillResult(result); });
                tab->Focus();
            }
            return true;
        case Command::GeneratePassword: SendToToolbar(SecretMessage("generated", 0, GeneratePassword(static_cast<size_t>(m.index), m.allow))); return true;
        case Command::FillNewPassword:
            if (const auto origin = PasswordOrigin(model_.Active()); tab && !origin.empty()) {
                tab->RunLogin("new", origin, "", m.secret, [this](const std::string& result) { FillResult(result); });
                tab->Focus();
            }
            return true;
        default: return false;
    }
}

}  // namespace ghost::app
