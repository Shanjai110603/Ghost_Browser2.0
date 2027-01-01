// Random and mutated input for every parser that sees untrusted text.
// Runs for a fixed number of rounds so it can be part of the normal tests.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <string>

#include "vault/page_login.h"
#include "vault/vault.h"
#include "core/bookmarks_html.h"
#include "core/commands.h"
#include "core/download.h"
#include "core/dns.h"
#include "core/filter.h"
#include "core/session.h"
#include "core/tor.h"
#include "core/url.h"

// Reads CSS the way a browser does: every line has to be exactly one rule with
// our own declaration, whatever the filter list tried to put in.
static bool OneRulePerLine(const std::string& css) {
    std::string bare;  // without quoted text and escapes
    char quote = 0;
    for (size_t i = 0; i < css.size(); ++i) {
        const char c = css[i];
        if (c == '\n' && quote) return false;
        if (c == '\\') ++i;
        else if (quote) { if (c == quote) quote = 0; }
        else if (c == '"' || c == '\'') quote = c;
        else bare.push_back(c);
    }
    if (quote || bare.find("/*") != bare.npos) return false;
    const auto count = [&](char c) { return std::count(bare.begin(), bare.end(), c); };
    size_t ours = 0;
    for (size_t at = 0; (at = bare.find("{display:none!important}\n", at)) != bare.npos; ++at) ++ours;
    return count('{') == static_cast<std::ptrdiff_t>(ours) && count('}') == count('{') && count('\n') == count('{');
}

int main(int argc, char** argv) {
    const int rounds = argc > 1 ? std::atoi(argv[1]) : 50000;
    const auto seed = static_cast<unsigned>(argc > 2 ? std::atoi(argv[2]) : 1);
    std::mt19937 rng(seed);
    const std::string seeds[] = {"https://user:pw@example.com:443/a?b#c", "[::1]:80", "file:///c:/x", "192.168.0.1:1",
                                 R"({"cmd":"moveTab","tab":3,"index":2})", R"({"tabs":[{"url":"https://a.test/"}],"active":0})",
                                 "<DL><p><DT><H3>Work</H3><DL><p><DT><A HREF=\"https://a.test/?x=1&amp;y=2\">A &#x41; &lt;</A></DL><p></DL>",
                                 R"({"cmd":"clearData","hours":1,"history":true,"downloads":false,"siteData":true,"cache":false})",
                                 "@@||ads.a.test^*/x|$script,third-party,domain=b.test|~c.b.test", "a.test,~b.a.test##.ad[href*=\"x\"]:not(.y)",
                                 "Bridge obfs4 1.2.3.4:443 0123456789012345678901234567890123456789 cert=ab+/c iat-mode=0\n5.6.7.8:9",
                                 "650 STATUS_CLIENT WARN BOOTSTRAP PROGRESS=14 TAG=x SUMMARY=\"a \\\"b\" WARNING=\"c\"", "250-net/listeners/socks=\"127.0.0.1:9150\"",
                                 R"({"visibleSecurityState":{"securityState":"secure"}})"};
    for (int i = 0; i < rounds; ++i) {
        std::string s = seeds[rng() % std::size(seeds)];
        for (unsigned n = rng() % 6; n > 0 && !s.empty(); --n) {
            const auto at = rng() % s.size();
            switch (rng() % 4) {
                case 0: s[at] = static_cast<char>(rng()); break;
                case 1: s.erase(at, 1 + rng() % 4); break;
                case 2: s.insert(at, 1, "@:/\\[]#?. \"{}%"[rng() % 14]); break;
                case 3: s += s.substr(at); break;
            }
        }
        const auto r = ghost::url::ResolveInput(s);
        if (r.kind == ghost::url::InputKind::Navigate) {
            const auto scheme = ghost::url::SchemeOf(r.url);
            if (scheme != "http" && scheme != "https" && scheme != "file" && r.url != "about:blank") {
                std::printf("unsafe navigation: %s\n", r.url.c_str());
                return 1;
            }
        }
        (void)ghost::url::OriginOf(s);
        (void)ghost::url::IsWebUrl(s);
        (void)ghost::ParseUiMessage(s);
        (void)ghost::ParseSecurityEvent(s);
        for (const auto& tab : ghost::ParseSession(s).tabs)
            if (!ghost::url::IsWebUrl(tab.url)) return 1;
        (void)ghost::IsRiskyFile(s);
        (void)ghost::Vault(s, [](const std::string&) { return true; });
        (void)ghost::IsolatedWorldRequest(s);
        (void)ghost::ParseWorld(s);
        (void)ghost::ParseCallResult(s);
        if (const auto login = ghost::ParseLoginEvent(s, 7); login && !login->done && ghost::LoginOrigin(login->origin) != login->origin) return 1;
        if (const auto origin = ghost::LoginOrigin(s); ghost::LoginOrigin(origin) != origin) return 1;
        (void)ghost::ParseTorBootstrap(s);
        (void)ghost::ParseTorListener(s);
        if (const auto bridges = ghost::ParseBridges(s)) {
            // Each bridge must stay one plain line of Tor's configuration.
            const auto plain = ghost::TorConfig({"1.2.3.4:5"}, 1), config = ghost::TorConfig(*bridges, 1);
            if (!bridges->empty() && std::count(config.begin(), config.end(), '\n') != std::count(plain.begin(), plain.end(), '\n') + static_cast<std::ptrdiff_t>(bridges->size()) - 1) return 1;
            if (config.find('#') != config.npos) return 1;
        }
        ghost::FilterEngine engine{ghost::SuffixList("\"test\"")};
        engine.AddList(s);
        for (const auto* target : {"https://ads.a.test/y/x", "https://user:pw@example.com:443/a?b#c"})
            (void)engine.ShouldBlock({target, "b.test", ghost::kScript, engine.PageFlags(target)});
        (void)engine.ShouldBlock({s, s, ghost::kImage, 0});
        const auto css = engine.HidingCss("a.test", 0);
        if (css.size() > s.size() + 32 * static_cast<size_t>(std::count(s.begin(), s.end(), '\n') + 1) || !OneRulePerLine(css)) {
            std::printf("unsafe style sheet: %s\nfrom: %s\n", css.c_str(), s.c_str());
            return 1;
        }
        std::string wire("\0\0\x81\x80\0\1\0\1\0\0\0\0\1a\4test\0\0\1\0\1\xc0\x0c\0\1\0\1\0\0\0\x3c\0\4\1\2\3\4", 40);
        for (unsigned n = rng() % 4; n > 0; --n) wire[rng() % wire.size()] = static_cast<char>(rng());
        if (rng() % 3 == 0) wire.resize(rng() % wire.size());
        (void)ghost::dns::ParseResponse(wire, ghost::dns::Type::A);
        (void)ghost::dns::BuildQuery(s, ghost::dns::Type::AAAA);
        const auto bookmarks = ghost::ParseBookmarksHtml(s);
        for (const auto& b : bookmarks)
            if (!ghost::url::IsWebUrl(b.url)) return 1;
        if (ghost::ParseBookmarksHtml(ghost::WriteBookmarksHtml(bookmarks)).size() != bookmarks.size()) return 1;
    }
    std::printf("seed %u: %d rounds ok\n", seed, rounds);
}
