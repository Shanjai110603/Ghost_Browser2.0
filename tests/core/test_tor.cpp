#include <doctest.h>

#include <string>

#include "core/commands.h"
#include "core/settings.h"
#include "core/tor.h"
#include "core/url.h"

using namespace ghost;

TEST_CASE("Tor control lines") {
    const auto a = ParseTorBootstrap(R"(650 STATUS_CLIENT NOTICE BOOTSTRAP PROGRESS=14 TAG=handshake SUMMARY="Handshaking with a \"relay\"")");
    REQUIRE(a);
    CHECK(a->progress == 14);
    CHECK(a->summary == "Handshaking with a \"relay\"");
    CHECK(a->warning.empty());
    const auto b = ParseTorBootstrap(R"(650 STATUS_CLIENT WARN BOOTSTRAP PROGRESS=5 TAG=conn SUMMARY="Connecting" WARNING="Network is unreachable" REASON=NOROUTE)");
    REQUIRE(b);
    CHECK(b->warning == "Network is unreachable");
    CHECK(ParseTorBootstrap(R"(250-status/bootstrap-phase=NOTICE BOOTSTRAP PROGRESS=100 TAG=done SUMMARY="Done")")->progress == 100);
    CHECK(!ParseTorBootstrap("650 STATUS_CLIENT NOTICE BOOTSTRAP PROGRESS=101"));
    CHECK(!ParseTorBootstrap("650 STATUS_CLIENT NOTICE CIRCUIT_ESTABLISHED"));
    CHECK(ParseTorListener("250-net/listeners/socks=\"127.0.0.1:9150\"") == 9150);
    CHECK(!ParseTorListener("250-net/listeners/socks=\"127.0.0.1:99999\""));
    CHECK(!ParseTorListener("250-net/listeners/socks=\"unix:/x\""));
}

TEST_CASE("bridges: accepted and refused") {
    const std::string id(40, 'A');
    const auto good = ParseBridges("Bridge obfs4 1.2.3.4:443 " + id + " cert=a+/b iat-mode=0\r\n\n  5.6.7.8:9001 " + id + "\n9.9.9.9:1\nwebtunnel [2001:db8::1]:443 " + id + " url=https://x.test/y\n");
    REQUIRE(good);
    REQUIRE(good->size() == 4);
    CHECK((*good)[0] == "obfs4 1.2.3.4:443 " + id + " cert=a+/b iat-mode=0");
    CHECK(ParseBridges("")->empty());
    for (const auto& bad : {std::string("hello"), std::string("evil 1.2.3.4:1"), std::string("1.2.3.4"), std::string("1.2.3.4:0"), std::string("1.2.3.4:1 short"), "1.2.3.4:1 " + id + " # x",
                            std::string("1.2.3.4:1\nSocksPort 1"), std::string("obfs4"), std::string("1.2.3.4:1 ") + id + "\tx", std::string("host.test:443")})
        CHECK_MESSAGE(!ParseBridges(bad), bad);
}

TEST_CASE("bridges that come with Tor, and the configuration") {
    const auto text = R"({"bridges":{"snowflake":["snowflake 192.0.2.3:80 2B280B23E1107BB62ABFC40DDCC8824814F80A72 url=https://a.test/ ice=stun:b.test:1", 5, "ControlPort 1"]}})";
    const auto bridges = BuiltInBridges(text, "snowflake");
    REQUIRE(bridges.size() == 1);
    CHECK(BuiltInBridges(text, "obfs4").empty());
    CHECK(BuiltInBridges("nonsense", "obfs4").empty());
    const auto config = TorConfig(bridges, 42);
    CHECK(config.find("UseBridges 1\n") != std::string::npos);
    CHECK(config.find("\nBridge snowflake 192.0.2.3:80 ") != std::string::npos);
    CHECK(config.find("__OwningControllerProcess 42\n") != std::string::npos);
    CHECK(TorConfig({}, 42).find("Bridge") == std::string::npos);
}

TEST_CASE("Tor in settings, commands and addresses") {
    Settings s;
    CHECK(ApplySetting(s, "torBridge", "snowflake"));
    CHECK(!ApplySetting(s, "torBridge", "other"));
    CHECK(s.tor_bridge == "snowflake");
    CHECK(ApplySetting(s, "torBridgeLines", "1.2.3.4:5\n6.7.8.9:10"));
    CHECK(!ApplySetting(s, "torBridgeLines", "1.2.3.4:5\nControlPort 9"));
    CHECK(s.tor_bridge_lines == "1.2.3.4:5\n6.7.8.9:10");
    CHECK(ParseUiMessage(R"({"cmd":"newTab","mode":"tor"})")->mode == SecurityMode::Tor);
    CHECK(ShortcutFor({'U', true, true, false})->command == Command::NewIdentity);

    CHECK(url::IsOnion("abc.Onion."));
    CHECK(!url::IsOnion("onion"));
    CHECK(!url::IsOnion("abc.onion.test"));
    CHECK(url::ResolveInput("abcdef.onion/x", "https://s.test/?q=%s").url == "http://abcdef.onion/x");
    CHECK(url::ResolveInput("https://abcdef.onion/", "https://s.test/?q=%s").url == "https://abcdef.onion/");

    TabModel model;
    const auto id = model.Add(SecurityMode::Tor);
    model.Find(id)->page = PageKind::Tor;
    UiState state;
    state.model = &model;
    state.tor.state = TorStatus::State::Starting;
    state.tor.progress = 30;
    const auto json = SerializeUiState(state);
    CHECK(json.find(R"("page":"tor")") != std::string::npos);
    CHECK(json.find(R"("progress":30)") != std::string::npos);
    CHECK(json.find(R"("state":"starting")") != std::string::npos);
}
