#include "vault/vault.h"

#include <algorithm>
#include <nlohmann/json.hpp>

#include "core/text.h"
#include "core/url.h"

namespace ghost {
namespace {
using nlohmann::json;

constexpr size_t kMaxLogins = 20000, kMaxField = 4096;
constexpr char kData[] = "ghost-vault-1 logins";

std::string Hex(std::string_view data) {
    std::string out;
    out.reserve(data.size() * 2);
    for (const char c : data) {
        out.push_back("0123456789abcdef"[static_cast<unsigned char>(c) >> 4]);
        out.push_back("0123456789abcdef"[static_cast<unsigned char>(c) & 15]);
    }
    return out;
}
std::optional<std::string> Unhex(const json& value) {
    if (!value.is_string()) return std::nullopt;
    const auto& text = value.get_ref<const std::string&>();
    const auto digit = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; };
    if (text.size() % 2) return std::nullopt;
    std::string out;
    out.reserve(text.size() / 2);
    for (size_t i = 0; i < text.size(); i += 2) {
        const int high = digit(text[i]), low = digit(text[i + 1]);
        if (high < 0 || low < 0) return std::nullopt;
        out.push_back(static_cast<char>(high * 16 + low));
    }
    return out;
}

// Ties the encrypted key to its settings, so none of them can be changed.
std::string KeyContext(const KeySettings& s) { return "ghost-vault-1 key " + Hex(s.salt) + " " + std::to_string(s.memory_kib) + " " + std::to_string(s.passes); }
std::string_view View(const Key& key) { return {reinterpret_cast<const char*>(key.data()), key.size()}; }
std::optional<Key> ToKey(std::optional<std::string> bytes) {
    if (!bytes || bytes->size() != Key().size()) return std::nullopt;
    Key out;
    std::copy(bytes->begin(), bytes->end(), reinterpret_cast<char*>(out.data()));
    Wipe(*bytes);
    return out;
}
void Forget(std::vector<Login>& logins) {
    for (auto& l : logins) Wipe(l.password);
    logins.clear();
}
bool Valid(const Login& l) { return !l.origin.empty() && LoginOrigin(l.origin) == l.origin && !l.password.empty() && l.password.size() <= kMaxField && l.username.size() <= kMaxField; }

}  // namespace

std::string LoginOrigin(std::string_view address) {
    if (!url::IsWebUrl(address)) return {};
    const auto host = url::HostOf(address);
    const bool this_pc = host == "localhost" || host == "127.0.0.1";
    return url::SchemeOf(address) == "https" || this_pc ? url::OriginOf(address) : std::string();
}

std::string GeneratePassword(size_t length, bool symbols) {
    // Characters that are easy to confuse are left out.
    constexpr std::string_view kinds[] = {"abcdefghijkmnopqrstuvwxyz", "ABCDEFGHJKLMNPQRSTUVWXYZ", "23456789", "!#$%&*+-=?@^_"};
    const size_t count = symbols ? 4 : 3;
    length = std::clamp<size_t>(length, 8, 128);
    std::string all;
    for (size_t i = 0; i < count; ++i) all += kinds[i];
    // Whole passwords are drawn until every kind is present, which keeps all of
    // the acceptable ones equally likely.
    for (int attempt = 0; attempt < 1000; ++attempt) {
        std::string out;
        while (out.size() < length) {
            uint8_t byte = 0;
            if (!RandomBytes(&byte, 1)) return {};
            if (byte < 256 / all.size() * all.size()) out.push_back(all[byte % all.size()]);
        }
        if (std::all_of(kinds, kinds + count, [&](std::string_view kind) { return out.find_first_of(kind) != out.npos; })) return out;
    }
    return {};
}

Vault::Vault(std::string_view file, std::function<bool(const std::string&)> write) : write_(std::move(write)) {
    if (file.empty()) return;
    state_ = State::Damaged;
    const auto doc = json::parse(file, nullptr, false);
    if (!doc.is_object() || doc.value("version", json()) != 1) return;
    const auto key = Unhex(doc.value("key", json())), data = Unhex(doc.value("data", json()));
    const auto lock = doc.value("lock", json());
    if (!key || !data || (lock != "password" && lock != "windows")) return;
    uses_password_ = lock == "password";
    if (uses_password_) {
        const auto salt = Unhex(doc.value("salt", json()));
        const auto memory = doc.value("memory", json()), passes = doc.value("passes", json());
        if (!salt || salt->size() != 16 || !memory.is_number_unsigned() || !passes.is_number_unsigned() || memory > 1024 * 1024 || passes > 20) return;
        settings_ = {*salt, memory.get<uint32_t>(), passes.get<uint32_t>()};
    }
    wrapped_key_ = *key;
    sealed_ = *data;
    state_ = State::Locked;
}

std::string Vault::Serialize(const std::vector<Login>& logins) const {
    json items = json::array();
    for (const auto& l : logins) items.push_back({{"id", l.id}, {"origin", l.origin}, {"username", l.username}, {"password", l.password}, {"changed", l.changed}});
    return items.dump(-1, ' ', false, json::error_handler_t::replace);
}

bool Vault::Commit(std::vector<Login> logins) {
    auto text = Serialize(logins);
    auto sealed = Seal(key_, text, kData);
    Wipe(text);
    json doc = {{"version", 1}, {"lock", uses_password_ ? "password" : "windows"}, {"key", Hex(wrapped_key_)}, {"data", Hex(sealed.value_or(""))}};
    if (uses_password_) doc.update({{"salt", Hex(settings_.salt)}, {"memory", settings_.memory_kib}, {"passes", settings_.passes}});
    if (!sealed || !write_(doc.dump())) {
        Forget(logins);
        return false;
    }
    sealed_ = std::move(*sealed);
    std::swap(logins_, logins);
    Forget(logins);
    return true;
}

bool Vault::LockWithPassword(const Key& derived, const KeySettings& settings) {
    if (state_ != State::None && state_ != State::Open) return false;
    Key fresh;
    if (!RandomBytes(fresh.data(), fresh.size())) return false;
    auto wrapped = Seal(derived, View(fresh), KeyContext(settings));
    if (!wrapped) return false;
    const auto old = std::tuple(key_, wrapped_key_, settings_, uses_password_);
    key_ = fresh;
    wrapped_key_ = std::move(*wrapped);
    settings_ = settings;
    uses_password_ = true;
    if (Commit(logins_)) {
        state_ = State::Open;
        return true;
    }
    std::tie(key_, wrapped_key_, settings_, uses_password_) = old;
    return false;
}

bool Vault::LockWithWindows(const Protector& protector) {
    if (state_ != State::None && state_ != State::Open) return false;
    Key fresh;
    if (!RandomBytes(fresh.data(), fresh.size())) return false;
    auto wrapped = protector.protect(View(fresh));
    if (!wrapped) return false;
    const auto old = std::tuple(key_, wrapped_key_, uses_password_);
    key_ = fresh;
    wrapped_key_ = std::move(*wrapped);
    uses_password_ = false;
    if (Commit(logins_)) {
        state_ = State::Open;
        return true;
    }
    std::tie(key_, wrapped_key_, uses_password_) = old;
    return false;
}

bool Vault::Unlock(const Key& derived) {
    if (state_ != State::Locked || !uses_password_) return false;
    const auto key = ToKey(ghost::Open(derived, wrapped_key_, KeyContext(settings_)));
    return key && OpenWith(*key);
}

bool Vault::UnlockWithWindows(const Protector& protector) {
    if (state_ != State::Locked || uses_password_) return false;
    const auto key = ToKey(protector.unprotect(wrapped_key_));
    return key && OpenWith(*key);
}

bool Vault::OpenWith(const Key& key) {
    auto text = ghost::Open(key, sealed_, kData);
    const auto doc = text ? json::parse(*text, nullptr, false) : json();
    if (text) Wipe(*text);
    if (!doc.is_array()) {
        state_ = State::Damaged;  // the key was right, so the rest is broken
        return false;
    }
    for (const auto& item : doc) {
        if (!item.is_object()) continue;
        Login l;
        try {
            l = {item.at("id").get<uint32_t>(), item.at("origin").get<std::string>(), item.at("username").get<std::string>(), item.at("password").get<std::string>(), item.at("changed").get<int64_t>()};
        } catch (const json::exception&) { continue; }
        if (Valid(l) && l.id) logins_.push_back(std::move(l));
    }
    key_ = key;
    state_ = State::Open;
    return true;
}

void Vault::Lock() {
    if (state_ != State::Open) return;
    Forget(logins_);
    key_ = Key();
    state_ = State::Locked;
}

const Login* Vault::Find(uint32_t id) const {
    const auto it = std::find_if(logins_.begin(), logins_.end(), [id](const Login& l) { return l.id == id; });
    return it == logins_.end() ? nullptr : &*it;
}
const Login* Vault::Find(std::string_view origin, std::string_view username) const {
    const auto it = std::find_if(logins_.begin(), logins_.end(), [&](const Login& l) { return l.origin == origin && l.username == username; });
    return it == logins_.end() ? nullptr : &*it;
}

uint32_t Vault::Save(Login login) {
    if (state_ != State::Open || !Valid(login)) return 0;
    const auto* same = Find(login.origin, login.username);
    if (login.id && !Find(login.id)) return 0;
    if (!login.id && same) login.id = same->id;
    // An edited login that now equals another one takes its place.
    const uint32_t replaced = same && same->id != login.id ? same->id : 0;
    auto next = logins_;
    std::erase_if(next, [&](const Login& l) { return replaced && l.id == replaced; });
    if (!login.id) {
        if (next.size() >= kMaxLogins) return 0;
        for (const auto& l : next) login.id = std::max(login.id, l.id);
        ++login.id;
        next.push_back(login);
    } else {
        *std::find_if(next.begin(), next.end(), [&](const Login& l) { return l.id == login.id; }) = login;
    }
    return Commit(std::move(next)) ? login.id : 0;
}

bool Vault::Remove(uint32_t id) {
    if (state_ != State::Open || !Find(id)) return false;
    auto next = logins_;
    std::erase_if(next, [id](const Login& l) { return l.id == id; });
    return Commit(std::move(next));
}

}  // namespace ghost
