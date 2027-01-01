// Ghost Browser — Phase 5 Blocklist Engine Tests
// Tests rule parsing, domain trie fast path, regex slow path, and third-party logic.

#include "src/networking/BlocklistEngine.h"

#include <cassert>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

using namespace ghost::networking;

// ─── Helpers ─────────────────────────────────────────────────────────────────

static void EXPECT(bool cond, const char* msg) {
    if (!cond) {
        std::cerr << "[FAIL] " << msg << "\n";
        std::exit(1);
    }
    std::cout << "[PASS] " << msg << "\n";
}

// Write a temporary filter list file and return its path
static std::filesystem::path WriteTempList(const std::string& content) {
    wchar_t temp_path[MAX_PATH]{};
    GetTempPathW(MAX_PATH, temp_path);
    std::filesystem::path p = std::filesystem::path(temp_path) / "ghost_test_list.txt";
    std::ofstream f(p, std::ios::trunc);
    f << content;
    return p;
}

// ─── Test: Basic domain anchor block ─────────────────────────────────────────

static void TestDomainAnchorBlock() {
    BlocklistEngine engine;
    auto list_path = WriteTempList(
        "! Comment line — should be ignored\n"
        "||doubleclick.net^\n"
        "||googleadservices.com^\n"
        "||google-analytics.com^\n"
    );
    size_t rules = engine.LoadList(list_path);
    EXPECT(rules == 3, "Loaded 3 domain anchor rules");

    EXPECT(engine.ShouldBlock("https://doubleclick.net/ad.js",
                               "https://news.example.com/",
                               ResourceType::SCRIPT),
           "||doubleclick.net^ blocks ad request (third-party)");

    EXPECT(engine.ShouldBlock("https://stats.google-analytics.com/collect",
                               "https://shop.example.com/",
                               ResourceType::XMLHTTPREQUEST),
           "||google-analytics.com^ blocks XHR (third-party)");

    EXPECT(!engine.ShouldBlock("https://example.com/page.html",
                                "https://example.com/",
                                ResourceType::DOCUMENT),
           "Non-ad domain is not blocked");
}

// ─── Test: Exception rules (@@) ───────────────────────────────────────────────

static void TestExceptionRules() {
    BlocklistEngine engine;
    auto list_path = WriteTempList(
        "||ads.example.com^\n"
        "@@||ads.example.com^$domain=trusted.example.com\n"
    );
    engine.LoadList(list_path);

    EXPECT(engine.ShouldBlock("https://ads.example.com/banner.gif",
                               "https://untrusted.com/",
                               ResourceType::IMAGE),
           "Ad domain is blocked from untrusted page");

    // Note: domain exception matching is by request host, not page host in this test
    // The @@ rule exempts the domain globally in this simplified test
    EXPECT(!engine.ShouldBlock("https://ads.example.com/banner.gif",
                                "https://trusted.example.com/",
                                ResourceType::IMAGE),
           "Exception rule allows ad domain on trusted page");
}

// ─── Test: Third-party filter ────────────────────────────────────────────────

static void TestThirdPartyFilter() {
    BlocklistEngine engine;
    auto list_path = WriteTempList(
        "||tracker.com^$third-party\n"
    );
    engine.LoadList(list_path);

    // Third-party request — should block
    EXPECT(engine.ShouldBlock("https://tracker.com/pixel.gif",
                               "https://news.example.com/",
                               ResourceType::IMAGE),
           "$third-party rule blocks cross-site request");

    // First-party request (same eTLD+1) — should NOT block
    EXPECT(!engine.ShouldBlock("https://sub.tracker.com/pixel.gif",
                                "https://tracker.com/",
                                ResourceType::IMAGE),
           "$third-party rule does not block same-origin request");
}

// ─── Test: Resource type filter ───────────────────────────────────────────────

static void TestResourceTypeFilter() {
    BlocklistEngine engine;
    auto list_path = WriteTempList(
        "||evil.com^$script\n"
    );
    engine.LoadList(list_path);

    EXPECT(engine.ShouldBlock("https://evil.com/track.js",
                               "https://example.com/",
                               ResourceType::SCRIPT),
           "$script rule blocks script requests");

    EXPECT(!engine.ShouldBlock("https://evil.com/image.png",
                                "https://example.com/",
                                ResourceType::IMAGE),
           "$script rule does not block image requests from same domain");
}

// ─── Test: Wildcard pattern ───────────────────────────────────────────────────

static void TestWildcardPattern() {
    BlocklistEngine engine;
    auto list_path = WriteTempList(
        "/ads/banner*.gif\n"
    );
    engine.LoadList(list_path);

    EXPECT(engine.ShouldBlock("https://example.com/ads/banner300x250.gif",
                               "https://example.com/",
                               ResourceType::IMAGE),
           "Wildcard pattern /ads/banner*.gif matches banner300x250.gif");

    EXPECT(!engine.ShouldBlock("https://example.com/content/article.html",
                                "https://example.com/",
                                ResourceType::DOCUMENT),
           "Wildcard pattern does not match unrelated URL");
}

// ─── Test: Comment and cosmetic rule skipping ─────────────────────────────────

static void TestCommentSkipping() {
    BlocklistEngine engine;
    auto list_path = WriteTempList(
        "! This is a comment\n"
        "[Adblock Plus 2.0]\n"
        "example.com##.ad-banner\n"   // element hiding — should be skipped
        "#?#.ad\n"                     // cosmetic — should be skipped
        "||real-block.com^\n"
    );
    size_t rules = engine.LoadList(list_path);
    EXPECT(rules == 1, "Only 1 network rule loaded (comments and cosmetics skipped)");

    EXPECT(engine.ShouldBlock("https://real-block.com/track",
                               "https://other.com/",
                               ResourceType::OTHER),
           "Network rule ||real-block.com^ is active");
}

// ─── Test: Clear ────────────────────────────────────────────────────────────

static void TestClear() {
    BlocklistEngine engine;
    auto list_path = WriteTempList("||clear-test.com^\n");
    engine.LoadList(list_path);
    EXPECT(engine.RuleCount() == 1, "1 rule loaded before clear");

    engine.Clear();
    EXPECT(engine.RuleCount() == 0, "0 rules after Clear()");

    EXPECT(!engine.ShouldBlock("https://clear-test.com/",
                                "https://example.com/",
                                ResourceType::DOCUMENT),
           "No blocking after Clear()");
}

// ─── Main ─────────────────────────────────────────────────────────────────────

int main() {
    std::cout << "=== Ghost Browser Phase 5: Blocklist Engine Tests ===\n\n";

    TestDomainAnchorBlock();
    TestExceptionRules();
    TestThirdPartyFilter();
    TestResourceTypeFilter();
    TestWildcardPattern();
    TestCommentSkipping();
    TestClear();

    std::cout << "\n[ALL PASS] Blocklist Engine tests passed.\n";
    return 0;
}
