#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <nlohmann/json.hpp>

#include "core/commands.h"
#include "core/session.h"
#include "core/tab_model.h"
#include "core/url.h"

using namespace ghost;
using url::InputKind;
using url::ResolveInput;

TEST_CASE("address bar: things that load") {
    const std::pair<const char*, const char*> cases[] = {
        {"example.com", "https://example.com"},
        {"  example.com/path?q=1#x  ", "https://example.com/path?q=1#x"},
        {"example.com:8443/a b", "https://example.com:8443/a%20b"},
        {"http://example.com", "http://example.com"},
        {"HTTPS://Example.com/", "HTTPS://Example.com/"},
        {"localhost:3000", "http://localhost:3000"},
        {"app.localhost", "http://app.localhost"},
        {"192.168.1.1/admin", "http://192.168.1.1/admin"},
        {"[::1]:8080", "http://[::1]:8080"},
        {"xn--e1afmkfd.xn--p1ai", "https://xn--e1afmkfd.xn--p1ai"},
        {"пример.рф", "https://пример.рф"},
        {"about:blank", "about:blank"},
        {"exam\nple.com", "https://example.com"},
        {"file:///C:/a b.html", "file:///C:/a%20b.html"},
    };
    for (const auto& [in, out] : cases) {
        CAPTURE(in);
        const auto r = ResolveInput(in);
        CHECK(r.kind == InputKind::Navigate);
        CHECK(r.url == out);
    }
}

TEST_CASE("address bar: things that search") {
    for (const char* in : {"hello", "hello world", "what is example.com", "3.14", "1.2.3.4.5", "999.1.1.1", "c++: templates",
                           "me@example.com", "https://", "https://bad host/", "example.com:99999", "-bad-.com", "a..b",
                           "?example.com", "user:pass@example.com", "mailto:x@example.com"}) {
        CAPTURE(in);
        CHECK(ResolveInput(in).kind == InputKind::Search);
    }
    CHECK(ResolveInput("a&b c").url == "https://duckduckgo.com/?q=a%26b%20c");
    CHECK(ResolveInput("x", "https://s.test/").url == "https://s.test/x");
    CHECK(ResolveInput("100%s").url == "https://duckduckgo.com/?q=100%25s");
}

TEST_CASE("address bar: empty and blocked") {
    for (const char* in : {"", "   ", "\n\t", "?", "? "}) CHECK(ResolveInput(in).kind == InputKind::Empty);
    for (const char* in : {"javascript:alert(1)", "JavaScript:alert(1)", " java\nscript:alert(1)", "data:text/html,x", "vbscript:x"}) {
        CAPTURE(in);
        CHECK(ResolveInput(in).kind == InputKind::Blocked);
    }
}

TEST_CASE("host and origin cannot be spoofed") {
    CHECK(url::HostOf("https://good.com@evil.com/") == "evil.com");
    CHECK(url::HostOf("https://evil.com\\@good.com/") == "evil.com");
    CHECK(url::HostOf("https://evil.com#@good.com/") == "evil.com");
    CHECK(url::HostOf("https://EXAMPLE.com:443/x") == "example.com");
    CHECK(url::HostOf("https://[::1]:80/") == "[::1]");
    CHECK(url::HostOf("about:blank").empty());
    CHECK(url::OriginOf("https://u:p@a.com:443/x") == "https://a.com");
    CHECK(url::OriginOf("http://a.com:8080/x") == "http://a.com:8080");
    CHECK(url::OriginOf("data:text/html,https://a.com").empty());
}

TEST_CASE("only real web URLs are accepted from outside") {
    CHECK(url::IsWebUrl("https://example.com/a?b"));
    CHECK(url::IsWebUrl("http://localhost:8080"));
    for (const char* bad : {"", "https:", "https://", "https:///x", "file:///etc", "javascript:x", "https://a b/", "https://a.com:0/",
                            "https://a.com:/", "--flag", "https://[zz]/", "https://.com/"}) {
        CAPTURE(bad);
        CHECK_FALSE(url::IsWebUrl(bad));
    }
}

TEST_CASE("tab model: open, close, order") {
    TabModel m;
    const auto a = m.Add(SecurityMode::Normal), b = m.Add(SecurityMode::Normal), c = m.Add(SecurityMode::Normal);
    CHECK(m.active_id() == a);
    const auto child = m.Add(SecurityMode::Normal, a);
    CHECK(m.tabs()[1].id == child);
    CHECK(m.Activate(b));
    CHECK(m.Close(b));
    CHECK(m.active_id() == c);
    CHECK(m.Close(c));
    CHECK(m.active_id() == child);
    CHECK_FALSE(m.Close(b));
    CHECK_FALSE(m.Activate(999));
    CHECK(m.Move(child, 0));
    CHECK(m.tabs()[0].id == child);
    CHECK(m.Move(child, 500));
    CHECK(m.tabs()[1].id == child);
    m.ActivateRelative(1);
    CHECK(m.active_id() == a);
    m.ActivateRelative(-1);
    CHECK(m.active_id() == child);
    m.Close(a);
    m.Close(child);
    CHECK(m.empty());
    CHECK(m.active_id() == 0);
    m.ActivateRelative(1);
    CHECK(m.Active() == nullptr);
}

TEST_CASE("tab model: limit") {
    TabModel m;
    for (size_t i = 0; i < kMaxTabs; ++i) CHECK(m.Add(SecurityMode::Normal) != 0);
    CHECK(m.Add(SecurityMode::Normal) == 0);
}

TEST_CASE("private tabs leave nothing behind") {
    TabModel m;
    const auto n = m.Add(SecurityMode::Normal), s = m.Add(SecurityMode::Stealth), i = m.Add(SecurityMode::Isolated);
    m.Find(n)->url = "https://normal.test/";
    m.Find(s)->url = "https://stealth.test/";
    m.Find(i)->url = "https://isolated.test/";
    m.Activate(s);
    const auto text = SerializeSession(m);
    CHECK(text.find("normal.test") != std::string::npos);
    CHECK(text.find("stealth.test") == std::string::npos);
    CHECK(text.find("isolated.test") == std::string::npos);
    m.Close(s);
    m.Close(i);
    CHECK_FALSE(m.PopClosed());
    m.Close(n);
    CHECK(m.PopClosed() == "https://normal.test/");
}

TEST_CASE("session: round trip and hostile files") {
    TabModel m;
    const auto a = m.Add(SecurityMode::Normal), b = m.Add(SecurityMode::Normal);
    m.Find(a)->url = "https://a.test/";
    m.Find(b)->url = "https://b.test/";
    m.Find(b)->title = "bad utf8 \xff";
    m.Activate(b);
    const auto s = ParseSession(SerializeSession(m));
    REQUIRE(s.tabs.size() == 2);
    CHECK(s.active == 1);
    for (const char* bad : {"", "[]", "{", "{\"tabs\":5}", "{\"tabs\":[1,null,{}]}", "{\"tabs\":[{\"url\":\"javascript:x\"}]}",
                            "{\"tabs\":[{\"url\":\"file:///c:/x\"}],\"active\":-4}"})
        CHECK(ParseSession(bad).tabs.empty());
    CHECK(ParseSession("{\"tabs\":[{\"url\":\"https://a.test/\"}],\"active\":99}").active == 0);
}

TEST_CASE("toolbar messages are validated") {
    CHECK(ParseUiMessage(R"({"cmd":"newTab","mode":"isolated"})")->mode == SecurityMode::Isolated);
    CHECK(ParseUiMessage(R"({"cmd":"navigate","text":"a"})")->text == "a");
    CHECK(ParseUiMessage(R"({"cmd":"moveTab","tab":3,"index":2})")->index == 2);
    for (const char* bad : {"", "null", "[]", R"({"cmd":1})", R"({"cmd":"quit"})", R"({"cmd":"newTab"})", R"({"cmd":"newTab","mode":"onion"})",
                            R"({"cmd":"closeTab"})", R"({"cmd":"closeTab","tab":-1})", R"({"cmd":"closeTab","tab":0})",
                            R"({"cmd":"closeTab","tab":1.5})", R"({"cmd":"closeTab","tab":18446744073709551615})",
                            R"({"cmd":"closeTab","tab":"1"})", R"({"cmd":"layout","height":99999})", R"({"cmd":"navigate","text":{}})",
                            R"({"cmd":"answerPermission","request":1,"allow":"yes"})"}) {
        CAPTURE(bad);
        CHECK_FALSE(ParseUiMessage(bad));
    }
    CHECK_FALSE(ParseUiMessage(R"({"cmd":"navigate","text":")" + std::string(100000, 'a') + "\"}"));
}

TEST_CASE("shortcuts") {
    CHECK(ShortcutFor({'T', true})->command == Command::NewTab);
    CHECK(ShortcutFor({'T', true, true})->command == Command::ReopenTab);
    CHECK(ShortcutFor({'N', true, true})->mode == SecurityMode::Stealth);
    CHECK(ShortcutFor({'3', true})->index == 2);
    CHECK(ShortcutFor({0x25, false, false, true})->command == Command::Back);
    CHECK_FALSE(ShortcutFor({'E', true, false, true}));  // AltGr
    CHECK_FALSE(ShortcutFor({'T'}));
    CHECK_FALSE(ShortcutFor({'C', true}));
}

TEST_CASE("security state comes only from Chromium") {
    auto parse = [](const char* s) {
        return ParseSecurityEvent(std::string(R"({"visibleSecurityState":{"securityState":")") + s + "\"}}");
    };
    CHECK(parse("secure") == Security::Secure);
    CHECK(parse("neutral") == Security::NotSecure);
    CHECK(parse("insecure") == Security::NotSecure);
    CHECK(parse("insecure-broken") == Security::Dangerous);
    CHECK(parse("whatever") == Security::Unknown);
    CHECK(ParseSecurityEvent("{") == Security::Unknown);
}

TEST_CASE("state message is valid JSON even with bad page titles") {
    TabModel m;
    m.Find(m.Add(SecurityMode::Normal))->title = "\xc3\x28</script>";
    const auto doc = nlohmann::json::parse(SerializeUiState({&m, PermissionPrompt{7, "https://a.test", "camera"}}));
    CHECK(doc["tabs"].size() == 1);
    CHECK(doc["permission"]["request"] == 7);
}
