#include <doctest.h>

#include <chrono>
#include <fstream>
#include <iterator>
#include <string>

#include "core/filter.h"

using namespace ghost;

namespace {
std::string Load(const char* name) {
    std::ifstream in(std::string(GHOST_LISTS) + "/" + name, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}
const SuffixList& Suffixes() {
    static const SuffixList list(Load("suffixes.txt"));
    return list;
}
struct Lists {
    FilterEngine e{Suffixes()};
    Lists(std::string_view text) { e.AddList(text); }
    bool Blocks(std::string_view url, std::string_view page = "site.test", uint32_t type = kScript) const { return e.ShouldBlock({url, page, type, 0}); }
};
}  // namespace

TEST_CASE("sites from the public suffix list") {
    const auto& s = Suffixes();
    REQUIRE(s.size() > 5000);
    CHECK(s.SiteOf("a.b.example.com") == "example.com");
    CHECK(s.SiteOf("a.example.co.uk") == "example.co.uk");
    CHECK(s.SiteOf("me.github.io") == "me.github.io");
    CHECK(s.SiteOf("x.y.ck") == "x.y.ck");        // *.ck
    CHECK(s.SiteOf("a.www.ck") == "www.ck");      // !www.ck
    CHECK(s.SiteOf("com") == "com");
    CHECK(s.SiteOf("localhost") == "localhost");
    CHECK(s.SiteOf("192.168.1.2") == "192.168.1.2");
    CHECK(!IsWithin("notexample.com", "example.com"));
    CHECK(IsWithin("a.example.com", "example.com"));
}

TEST_CASE("network rules: patterns") {
    const Lists host("||ads.test^");
    CHECK(host.Blocks("https://ads.test/x.js"));
    CHECK(host.Blocks("https://cdn.ads.test"));
    CHECK(host.Blocks("http://ads.test:8080/"));
    CHECK(!host.Blocks("https://badads.test/"));
    CHECK(!host.Blocks("https://ads.test.evil.test/"));
    CHECK(!host.Blocks("https://ok.test/?u=ads.test/"));
    CHECK(!host.Blocks("https://ads.test@ok.test/"));

    CHECK(Lists("/banner/*/img^").Blocks("https://x.test/banner/foo/img?a"));
    CHECK(!Lists("/banner/*/img^").Blocks("https://x.test/banner/foo/imgraph"));
    CHECK(Lists("|https://a.test/ad.").Blocks("https://a.test/ad.js"));
    CHECK(!Lists("|https://a.test/ad.").Blocks("https://b.test/?https://a.test/ad.js"));
    CHECK(Lists("/pixel.gif|").Blocks("https://a.test/pixel.gif"));
    CHECK(!Lists("/pixel.gif|").Blocks("https://a.test/pixel.gif?x"));
    CHECK(Lists("||a.test^*^track^|").Blocks("https://a.test/x/track/"));
    CHECK(Lists("&AdId=").Blocks("https://a.test/?x=1&adid=3"));
    CHECK(Lists("/AdX$match-case").Blocks("https://a.test/AdX"));
    CHECK(!Lists("/AdX$match-case").Blocks("https://a.test/adx"));
}

TEST_CASE("network rules: options and exceptions") {
    CHECK(!Lists("||a.test^$script").Blocks("https://a.test/", "b.test", kImage));
    CHECK(Lists("||a.test^$~script").Blocks("https://a.test/", "b.test", kImage));
    CHECK(Lists("||a.test^$third-party").Blocks("https://x.a.test/", "b.test"));
    CHECK(!Lists("||a.test^$third-party").Blocks("https://x.a.test/", "www.a.test"));
    CHECK(Lists("||a.co.uk^$3p").Blocks("https://a.co.uk/", "b.co.uk"));
    const Lists domain("/ad.js$domain=news.test|~shop.news.test");
    CHECK(domain.Blocks("https://c.test/ad.js", "www.news.test"));
    CHECK(!domain.Blocks("https://c.test/ad.js", "shop.news.test"));
    CHECK(!domain.Blocks("https://c.test/ad.js", "other.test"));
    CHECK(Lists("*$script,domain=news.test").Blocks("https://c.test/any.js", "news.test"));

    const Lists allow("||a.test^\n@@||a.test/good.js\n||b.test^$important\n@@||b.test^");
    CHECK(!allow.Blocks("https://a.test/good.js"));
    CHECK(allow.Blocks("https://a.test/bad.js"));
    CHECK(allow.Blocks("https://b.test/"));

    FilterEngine page(Suffixes());
    page.AddList("||x.test^\n@@||trusted.test^$document\n@@||shy.test^$generichide\n##.ad");
    CHECK(page.PageFlags("https://trusted.test/a") == kPageAll);
    CHECK(!page.ShouldBlock({"https://x.test/", "trusted.test", kScript, kPageAll}));
    CHECK(page.HidingCss("shy.test", page.PageFlags("https://shy.test/")).empty());
    CHECK(!page.HidingCss("other.test", 0).empty());
}

TEST_CASE("rules that are not understood are dropped") {
    const Lists l("||a.test^$redirect=noop\n||a.test^$csp=script-src\n/ad[0-9]+/\n||a.test^$unknown\n*\n||a.test^$popup\na.test#?#div:-abp-has(x)\na.test#$#abort x");
    CHECK(l.e.rule_count() == 0);
    CHECK(l.e.dropped_count() == 8);
    CHECK(!l.Blocks("https://a.test/ad1"));
}

TEST_CASE("hiding rules") {
    const Lists l("##.ad\n~quiet.test##.promo\nnews.test,blog.test##.box > a[href^=\"//x\"]\nshop.news.test#@#.ad\n##.odd{}\n##a[x=\"\n##.x}body{color:red\n##.y/*");
    CHECK(l.e.HidingCss("any.test", 0) == ".ad{display:none!important}\n.promo{display:none!important}\n");
    CHECK(l.e.HidingCss("quiet.test", 0) == ".ad{display:none!important}\n");
    CHECK(l.e.HidingCss("a.news.test", 0).find(".box > a") != std::string::npos);
    const auto shop = l.e.HidingCss("shop.news.test", 0);
    CHECK(shop.find(".ad{") == std::string::npos);
    CHECK(shop.find(".box") != std::string::npos);
    CHECK(l.e.dropped_count() == 4);
    const Lists w("shop.*##.x\na.test,a.test,b.a.test##.y");
    CHECK(w.e.HidingCss("other.test", 0).empty());  // must not turn into a rule for every site
    CHECK(w.e.HidingCss("b.a.test", 0) == ".y{display:none!important}\n");
}

TEST_CASE("the real lists") {
    const auto easylist = Load("easylist.txt"), easyprivacy = Load("easyprivacy.txt");
    REQUIRE(LooksLikeFilterList(easylist));
    REQUIRE(LooksLikeFilterList(easyprivacy));
    CHECK(!LooksLikeFilterList(easylist.substr(0, 200000)));
    CHECK(!LooksLikeFilterList("<html>" + easylist));
    CHECK(!LooksLikeFilterList("[Adblock Plus 2.0]\n||a.test^\n"));
    const auto start = std::chrono::steady_clock::now();
    FilterEngine e(Suffixes());
    e.AddList(easylist);
    e.AddList(easyprivacy);
    const auto loaded = std::chrono::steady_clock::now();
    MESSAGE("rules " << e.rule_count() << ", dropped " << e.dropped_count() << ", loaded in " << std::chrono::duration_cast<std::chrono::milliseconds>(loaded - start).count() << " ms");
    CHECK(e.rule_count() > 100000);
    CHECK(e.dropped_count() * 20 < e.rule_count());

    const auto blocks = [&](std::string_view url, uint32_t type = kScript, std::string_view page = "news-site.com") { return e.ShouldBlock({url, page, type, 0}); };
    for (const auto* u : {"https://www.google-analytics.com/analytics.js", "https://securepubads.g.doubleclick.net/tag/js/gpt.js", "https://connect.facebook.net/en_US/fbevents.js",
                          "https://static.criteo.net/js/ld/ld.js", "https://cdn.taboola.com/libtrc/x/loader.js", "https://static.hotjar.com/c/hotjar-1.js"})
        CHECK_MESSAGE(blocks(u), u);
    for (const auto* u : {"https://code.jquery.com/jquery-3.7.1.min.js", "https://cdn.jsdelivr.net/npm/vue@3", "https://www.youtube.com/iframe_api", "https://js.stripe.com/v3/",
                          "https://news-site.com/app.js", "https://fonts.gstatic.com/s/a.woff2", "https://challenges.cloudflare.com/turnstile/v0/api.js"})
        CHECK_MESSAGE(!blocks(u), u);

    const auto before = std::chrono::steady_clock::now();
    int n = 0;
    for (int i = 0; i < 2000; ++i) n += blocks("https://cdn.some-site.com/assets/js/vendor/chunk-" + std::to_string(i) + ".min.js?v=12&locale=en_US&theme=dark&user=abc");
    const auto per = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - before).count() / 2000.0;
    MESSAGE("one request: " << per << " us, page style sheet: " << e.HidingCss("news-site.com", 0).size() / 1024 << " KB");
    CHECK(n == 0);
}
