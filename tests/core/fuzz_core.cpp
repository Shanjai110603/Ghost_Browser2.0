// Random and mutated input for every parser that sees untrusted text.
// Runs for a fixed number of rounds so it can be part of the normal tests.
#include <cstdio>
#include <cstdlib>
#include <random>
#include <string>

#include "core/bookmarks_html.h"
#include "core/commands.h"
#include "core/download.h"
#include "core/session.h"
#include "core/url.h"

int main(int argc, char** argv) {
    const int rounds = argc > 1 ? std::atoi(argv[1]) : 50000;
    const auto seed = static_cast<unsigned>(argc > 2 ? std::atoi(argv[2]) : 1);
    std::mt19937 rng(seed);
    const std::string seeds[] = {"https://user:pw@example.com:443/a?b#c", "[::1]:80", "file:///c:/x", "192.168.0.1:1",
                                 R"({"cmd":"moveTab","tab":3,"index":2})", R"({"tabs":[{"url":"https://a.test/"}],"active":0})",
                                 "<DL><p><DT><H3>Work</H3><DL><p><DT><A HREF=\"https://a.test/?x=1&amp;y=2\">A &#x41; &lt;</A></DL><p></DL>",
                                 R"({"cmd":"clearData","hours":1,"history":true,"downloads":false,"siteData":true,"cache":false})",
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
        const auto bookmarks = ghost::ParseBookmarksHtml(s);
        for (const auto& b : bookmarks)
            if (!ghost::url::IsWebUrl(b.url)) return 1;
        if (ghost::ParseBookmarksHtml(ghost::WriteBookmarksHtml(bookmarks)).size() != bookmarks.size()) return 1;
    }
    std::printf("seed %u: %d rounds ok\n", seed, rounds);
}
