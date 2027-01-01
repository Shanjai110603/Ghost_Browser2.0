#include <doctest.h>

#include <algorithm>
#include <set>

#include "core/commands.h"
#include "core/page_data.h"
#include "core/settings.h"
#include "vault/page_login.h"
#include "vault/vault.h"

using namespace ghost;

namespace {
std::string Bytes(std::string_view hex) {
    std::string out;
    for (size_t i = 0; i < hex.size(); i += 2) out.push_back(static_cast<char>(std::stoi(std::string(hex.substr(i, 2)), nullptr, 16)));
    return out;
}
std::string Hex(std::string_view s) {
    std::string out;
    for (const unsigned char c : s) { out += "0123456789abcdef"[c >> 4]; out += "0123456789abcdef"[c & 15]; }
    return out;
}
KeySettings Fast() { return {std::string(16, 's'), 64, 1}; }
Key Derived(std::string_view password) { return *DeriveKey(password, Fast()); }
const Vault::Protector kFake{[](std::string_view s) { return std::optional(std::string(s.rbegin(), s.rend())); }, [](std::string_view s) { return std::optional(std::string(s.rbegin(), s.rend())); }};
struct Disk {
    std::string file;
    bool full = false;
    std::function<bool(const std::string&)> Write() {
        return [this](const std::string& text) { if (full) return false; file = text; return true; };
    }
};
}  // namespace

TEST_CASE("AES-256-GCM gives the published result") {
    // McGrew and Viega, test case 16.
    Key key;
    const auto k = Bytes("feffe9928665731c6d6a8f9467308308feffe9928665731c6d6a8f9467308308"), nonce = Bytes("cafebabefacedbaddecaf888"), extra = Bytes("feedfacedeadbeeffeedfacedeadbeefabaddad2");
    const auto text = Bytes("d9313225f88406e5a55909c5aff5269a86a7a9531534f7da2e4c303d8a318a721c3c0c95956809532fcf0e2449a6b525b16aedf5aa0de657ba637b39");
    std::copy(k.begin(), k.end(), reinterpret_cast<char*>(key.data()));
    std::string out(text.size(), '\0'), tag(16, '\0');
    REQUIRE(detail::Encrypt(key, reinterpret_cast<const uint8_t*>(nonce.data()), extra, text, reinterpret_cast<uint8_t*>(out.data()), reinterpret_cast<uint8_t*>(tag.data())));
    CHECK(Hex(out) == "522dc1f099567d07f47f37a32a84427d643a8cdcbfe5c0c97598a2bd2555d1aa8cb08e48590dbb3da7b08b1056828838c5f61e6393ba7a0abcc9f662");
    CHECK(Hex(tag) == "76fc6ece0f4e1768cddf8853bb2d551b");
    CHECK(Open(key, nonce + out + tag, extra) == text);
    for (size_t i = 0; i < 12 + out.size() + 16; i += 7) {
        auto bad = nonce + out + tag;
        bad[i] ^= 1;
        CHECK(!Open(key, bad, extra));
    }
    CHECK(!Open(key, nonce + out + tag, "other"));
    CHECK(!Open(key, "short", ""));
    CHECK(Open(key, *Seal(key, "", "x"), "x") == "");
    CHECK(*Seal(key, "a", "") != *Seal(key, "a", ""));
}

TEST_CASE("Argon2id gives the same result as the reference program") {
    // echo -n password | argon2 somesalt12345678 -id -m 16 -t 3 -p 1 -l 32
    const auto key = DeriveKey("password", {"somesalt12345678", 65536, 3});
    REQUIRE(key);
    CHECK(Hex({reinterpret_cast<const char*>(key->data()), key->size()}) == "546b74c705111461412224204164aa4d03739825f3d0b90a9061bbcc3af04ff9");
    CHECK(!DeriveKey("", Fast()));
    CHECK(!DeriveKey("x", {"short", 64, 1}));
    CHECK(!DeriveKey("x", {std::string(16, 's'), 4u << 20, 1}));
}

TEST_CASE("vault: create, lock, unlock") {
    Disk disk;
    {
        Vault v("", disk.Write());
        CHECK(v.state() == Vault::State::None);
        CHECK(v.Save({0, "https://a.test", "me", "pw", 1}) == 0);
        REQUIRE(v.LockWithPassword(Derived("master"), Fast()));
        CHECK(v.Save({0, "https://a.test", "me", "hunter2-secret", 1}) == 1);
        v.Lock();
        CHECK(v.logins().empty());
        CHECK(!v.Unlock(Derived("wrong")));
        CHECK(v.state() == Vault::State::Locked);
        CHECK(v.Unlock(Derived("master")));
        CHECK(v.Find(1)->password == "hunter2-secret");
    }
    for (const char* secret : {"hunter2", "a.test", "\"me\""}) CHECK(disk.file.find(secret) == std::string::npos);
    Vault again(disk.file, disk.Write());
    CHECK(again.state() == Vault::State::Locked);
    CHECK(again.uses_password());
    CHECK(!again.UnlockWithWindows(kFake));
    REQUIRE(again.Unlock(DeriveKey("master", again.key_settings()).value()));
    CHECK(again.Find("https://a.test", "me")->password == "hunter2-secret");

    // Changing the lock makes the old password useless.
    const auto old_key = disk.file.substr(disk.file.find("\"key\""), 60);
    REQUIRE(again.LockWithWindows(kFake));
    CHECK(disk.file.find(old_key) == std::string::npos);
    Vault windows(disk.file, disk.Write());
    CHECK(!windows.uses_password());
    CHECK(!windows.Unlock(Derived("master")));
    REQUIRE(windows.UnlockWithWindows(kFake));
    CHECK(windows.logins().size() == 1);
}

TEST_CASE("vault: changes, and a full disk") {
    Disk disk;
    Vault v("", disk.Write());
    REQUIRE(v.LockWithPassword(Derived("m"), Fast()));
    const auto a = v.Save({0, "https://a.test", "one", "1", 1}), b = v.Save({0, "https://a.test", "two", "2", 1});
    CHECK(a != b);
    CHECK(v.Save({0, "https://a.test", "one", "new", 2}) == a);  // same login, new password
    CHECK(v.logins().size() == 2);
    CHECK(v.Save({b, "https://a.test", "one", "merged", 3}) == b);  // renamed onto another
    CHECK(v.logins().size() == 1);
    CHECK(v.Find(b)->password == "merged");
    CHECK(v.Save({77, "https://a.test", "x", "y", 3}) == 0);
    CHECK(v.Save({0, "http://a.test", "x", "y", 3}) == 0);
    CHECK(v.Save({0, "https://a.test/path", "x", "y", 3}) == 0);
    CHECK(v.Save({0, "https://a.test", "x", "", 3}) == 0);

    disk.full = true;
    const auto before = disk.file;
    CHECK(v.Save({0, "https://b.test", "x", "y", 3}) == 0);
    CHECK(!v.Remove(b));
    CHECK(!v.LockWithPassword(Derived("other"), Fast()));
    CHECK(v.logins().size() == 1);
    disk.full = false;
    CHECK(disk.file == before);
    CHECK(v.Save({0, "https://b.test", "x", "y", 3}) != 0);
    CHECK(Vault(disk.file, disk.Write()).Unlock(Derived("m")));
    CHECK(v.Remove(b));
}

TEST_CASE("vault: damaged and changed files") {
    Disk disk;
    Vault v("", disk.Write());
    REQUIRE(v.LockWithPassword(Derived("m"), Fast()));
    v.Save({0, "https://a.test", "one", "1", 1});
    CHECK(Vault("nonsense", disk.Write()).state() == Vault::State::Damaged);
    CHECK(Vault(disk.file.substr(0, disk.file.size() / 2), disk.Write()).state() == Vault::State::Damaged);
    const auto file = disk.file;
    int opened = 0;
    for (size_t i = 0; i < file.size(); ++i) {
        auto bad = file;
        bad[i] = bad[i] == '1' ? '2' : '1';
        if (bad == file) continue;
        Vault d(bad, disk.Write());
        if (d.state() == Vault::State::Locked && d.key_settings().memory_kib < 1000 && d.Unlock(DeriveKey("m", d.key_settings()).value_or(Key()))) ++opened;
        // Never overwrites something it can't read.
        if (d.state() == Vault::State::Damaged) CHECK(!d.LockWithPassword(Derived("m"), Fast()));
    }
    CHECK(opened == 0);
    CHECK(disk.file == file);
}

TEST_CASE("which pages passwords belong to") {
    CHECK(LoginOrigin("https://www.a.test/login?x#y") == "https://www.a.test");
    CHECK(LoginOrigin("https://a.test:8443/") == "https://a.test:8443");
    CHECK(LoginOrigin("http://localhost:3000/") == "http://localhost:3000");
    for (const char* bad : {"http://a.test/", "http://localhost.a.test/", "about:blank", "file:///c:/x", "data:text/html,x", ""}) CHECK(LoginOrigin(bad).empty());
}

TEST_CASE("generated passwords") {
    std::set<std::string> seen;
    for (int i = 0; i < 300; ++i) {
        const auto p = GeneratePassword(20, i % 2 == 0);
        CHECK(p.size() == 20);
        CHECK(p.find_first_of("0123456789") != p.npos);
        CHECK((p.find_first_of("!#$%&*+-=?@^_") != p.npos) == (i % 2 == 0));
        CHECK(p.find_first_of("l1IO0 \"'<") == p.npos);
        seen.insert(p);
    }
    CHECK(seen.size() == 300);
    CHECK(GeneratePassword(1, true).size() == 8);
}

TEST_CASE("messages from the sign-in script") {
    const auto event = [](const char* payload, int world = 7, const char* name = "ghostLogin") {
        return std::string("{\"name\":\"") + name + "\",\"executionContextId\":" + std::to_string(world) + ",\"payload\":\"" + payload + "\"}";
    };
    const char* good = R"({\"step\":\"attempt\",\"origin\":\"https://a.test\",\"username\":\"me\",\"password\":\"pw\"})";
    const auto login = ParseLoginEvent(event(good), 7);
    REQUIRE(login);
    CHECK(login->origin == "https://a.test");
    CHECK(login->username == "me");
    CHECK(login->password == "pw");
    CHECK(ParseLoginEvent(event(R"({\"step\":\"done\"})"), 7)->done);
    CHECK(!ParseLoginEvent(event(good, 8), 7));
    CHECK(!ParseLoginEvent(event(good, 7, "other"), 7));
    CHECK(!ParseLoginEvent(event(R"({\"step\":\"attempt\",\"origin\":\"http://a.test\",\"username\":\"\",\"password\":\"x\"})"), 7));
    CHECK(!ParseLoginEvent(event(R"({\"step\":\"attempt\",\"origin\":\"https://a.test\",\"username\":\"\",\"password\":\"\"})"), 7));
    CHECK(!ParseLoginEvent("[]", 7));
    CHECK(IsolatedWorldRequest(R"({"frameTree":{"frame":{"id":"F1"}}})") == R"({"frameId":"F1","worldName":"ghost"})");
    CHECK(IsolatedWorldRequest("{}").empty());
    CHECK(ParseWorld(R"({"executionContextId":12})") == 12);
    CHECK(!ParseWorld(R"({"executionContextId":"12"})"));
    // Passwords travel as values, never as code.
    CHECK(CallRequest(3, "(f)", {"\"); alert(1); (\""}) == R"js({"arguments":[{"value":"\"); alert(1); (\""}],"executionContextId":3,"functionDeclaration":"(f)","returnByValue":true})js");
}

TEST_CASE("password commands and settings") {
    const auto save = ParseUiMessage(R"({"cmd":"savePassword","request":0,"text":"https://a.test","name":"me","secret":"pw"})");
    REQUIRE(save);
    CHECK(save->secret == "pw");
    CHECK(ParseUiMessage(R"({"cmd":"setVaultLock","secret":""})"));
    CHECK(!ParseUiMessage(R"({"cmd":"setVaultLock"})"));
    CHECK(!ParseUiMessage(R"({"cmd":"fillPassword"})"));
    CHECK(!ParseUiMessage(R"({"cmd":"fillNewPassword","secret":""})"));
    CHECK(!ParseUiMessage(R"({"cmd":"generatePassword","index":4,"allow":true})"));
    CHECK(PasswordsMessage({{1, "https://a.test", "me", 5}}).find("secret") == std::string::npos);
    Settings s;
    CHECK(ApplySetting(s, "vaultLockMinutes", "5"));
    CHECK(s.vault_lock_minutes == 5);
    CHECK(!ApplySetting(s, "vaultLockMinutes", "7"));
    CHECK(s.save_passwords);
}
