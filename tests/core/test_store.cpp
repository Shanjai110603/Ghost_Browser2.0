#include <doctest.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <nlohmann/json.hpp>
#include <string>

#include "core/commands.h"
#include "core/page_data.h"
#include "core/store.h"

using namespace ghost;
namespace fs = std::filesystem;

namespace {
struct TempFolder {
    fs::path path = fs::temp_directory_path() / ("ghost-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    TempFolder() { fs::create_directories(path); }
    ~TempFolder() { std::error_code ec; fs::remove_all(path, ec); }
    fs::path db() const { return path / "ghost.db"; }
    // Searches every file the store leaves behind.
    bool Contains(const std::string& text) const {
        for (const auto& f : fs::directory_iterator(path)) {
            std::ifstream in(f.path(), std::ios::binary);
            if (std::string(std::istreambuf_iterator<char>(in), {}).find(text) != std::string::npos) return true;
        }
        return false;
    }
};
constexpr auto N = SecurityMode::Normal;
Bookmark Mark(std::string url, std::string title = "T", std::string folder = "") { return {0, std::move(url), std::move(title), std::move(folder)}; }
}  // namespace

TEST_CASE("private modes never reach the disk") {
    TempFolder dir;
    {
        auto store = Store::Open(dir.db());
        REQUIRE(!store->in_memory());
        for (const auto mode : {SecurityMode::Stealth, SecurityMode::Isolated, SecurityMode::Tor}) {
            store->RecordVisit(mode, "https://secret-site.test/", "secret-title", 1);
            store->UpdateTitle(mode, "https://secret-site.test/", "secret-title");
            CHECK(store->AddBookmark(mode, Mark("https://secret-site.test/")) == 0);
            Download d;
            d.mode = mode;
            d.url = "https://secret-site.test/f";
            d.path = "secret-title.txt";
            CHECK(store->AddDownload(d) == 0);
        }
        CHECK(store->History("", 0, 10).empty());
        CHECK(store->Bookmarks(10).empty());
        CHECK(store->Downloads(10).empty());
    }
    CHECK(!dir.Contains("secret"));
}

TEST_CASE("history: record, search, delete") {
    TempFolder dir;
    auto store = Store::Open(dir.db());
    store->RecordVisit(N, "https://a.test/", "Alpha page", 100);
    store->RecordVisit(N, "https://b.test/100%25_x", "Beta", 200);
    store->RecordVisit(N, "https://a.test/", "Alpha page", 300);
    auto h = store->History("", 0, 10);
    REQUIRE(h.size() == 2);
    CHECK(h[0].url == "https://a.test/");
    CHECK(h[0].visits == 2);
    CHECK(store->History("ALPHA a.test", 0, 10).size() == 1);
    CHECK(store->History("alpha beta", 0, 10).empty());
    CHECK(store->History("%", 0, 10).size() == 1);  // not a wildcard
    CHECK(store->History("' OR 1=1 --", 0, 10).empty());
    CHECK(store->History("", 1, 10).size() == 1);
    store->UpdateTitle(N, "https://b.test/100%25_x", "New");
    CHECK(store->History("new", 0, 10).size() == 1);
    store->ClearHistory(250);
    CHECK(store->History("", 0, 10).size() == 1);
    store->RemoveHistory("https://b.test/100%25_x");
    CHECK(store->History("", 0, 10).empty());
}

TEST_CASE("history: what is not recorded, and expiry") {
    TempFolder dir;
    auto store = Store::Open(dir.db());
    for (const auto* url : {"about:blank", "file:///c:/x", "https://user:password@a.test/", "data:text/html,x", "https://user@a.test"}) store->RecordVisit(N, url, "x", 1);
    store->RecordVisit(N, "https://a.test/" + std::string(9000, 'x'), "x", 1);
    CHECK(store->History("", 0, 10).empty());
    store->RecordVisit(N, "https://a.test/@handle", "x", 1);
    CHECK(store->History("", 0, 10).size() == 1);

    store->RecordVisit(N, "https://new.test/", "x", 100 * 86400);
    store->ExpireHistory(100 * 86400);
    CHECK(store->History("", 0, 10).size() == 1);
    CHECK(store->SetSetting("historyDays", "0"));
    store->ExpireHistory(int64_t{10000} * 86400);
    CHECK(store->History("", 0, 10).size() == 1);
    CHECK(store->SetSetting("saveHistory", "false"));
    store->RecordVisit(N, "https://off.test/", "x", 1);
    CHECK(store->History("", 0, 10).size() == 1);
}

TEST_CASE("deleted history leaves the files") {
    TempFolder dir;
    auto store = Store::Open(dir.db());
    for (int i = 0; i < 300; ++i) store->RecordVisit(N, "https://deleted-marker.test/" + std::to_string(i), "t", i);
    CHECK(dir.Contains("deleted-marker"));
    store->ClearHistory(0);
    CHECK(!dir.Contains("deleted-marker"));
}

TEST_CASE("damaged database is replaced, not fatal") {
    TempFolder dir;
    std::ofstream(dir.db()) << std::string(8000, 'z');
    auto store = Store::Open(dir.db());
    CHECK(store->was_damaged());
    CHECK(!store->in_memory());
    store->RecordVisit(N, "https://a.test/", "x", 1);
    CHECK(store->History("", 0, 10).size() == 1);
    CHECK(fs::exists(dir.path / "ghost.db.damaged"));
}

TEST_CASE("unusable folder falls back to memory") {
    auto store = Store::Open(fs::path("/no/such/folder/ghost.db"));
    CHECK(store->in_memory());
    store->RecordVisit(N, "https://a.test/", "x", 1);
    CHECK(store->History("", 0, 10).size() == 1);
}

TEST_CASE("bookmarks and suggestions") {
    TempFolder dir;
    auto store = Store::Open(dir.db());
    const auto id = store->AddBookmark(N, Mark("https://news.test/", "News"));
    CHECK(id > 0);
    CHECK(store->AddBookmark(N, Mark("https://news.test/", "Again")) == id);
    CHECK(store->AddBookmark(N, Mark("javascript:alert(1)")) == 0);
    CHECK(store->EditBookmark(id, "Daily news", "Reading"));
    CHECK(!store->EditBookmark(id, "", ""));
    REQUIRE(store->Bookmarks(10).size() == 1);
    CHECK(store->Bookmarks(10)[0].folder == "Reading");

    for (int i = 0; i < 3; ++i) store->RecordVisit(N, "https://news.test/", "News", i);
    for (int i = 0; i < 2; ++i) store->RecordVisit(N, "https://news.test/often", "News", i);
    store->RecordVisit(N, "https://news.test/once", "News", 9);
    const auto s = store->Suggest("news", 5);
    REQUIRE(s.size() == 3);
    CHECK(s[0].bookmarked);
    CHECK(s[1].url == "https://news.test/often");
    CHECK(store->Suggest("  ", 5).empty());
    store->RemoveBookmark(id);
    CHECK(!store->FindBookmark("https://news.test/"));
}

TEST_CASE("bookmark file: import, export, hostile input") {
    const auto b = ParseBookmarksHtml(R"HTML(<!DOCTYPE NETSCAPE-Bookmark-file-1>
<H1>Bookmarks</H1><DL><p>
 <DT><H3 ADD_DATE="1">Work &amp; more</H3>
 <DL><p>
  <DT><A HREF="https://a.test/?x=1&amp;y=2" ICON="data:image/png;base64,AA>BB">A &lt;b&gt; &#39;q&#39; &#x1F47B;</A>
  <DT><H3>Sub</H3><DL><p><DT><a href='http://b.test/'>
      two   words </a></DL><p>
 </DL><p>
 <DT><A HREF="javascript:alert(1)">bad</A><DT><A HREF="file:///c:/x">bad</A><DT><A HREF="place:sort=8">bad</A>
 <DT><A HREF="https://c.test/"></A>
</DL>)HTML");
    REQUIRE(b.size() == 3);
    CHECK(b[0].url == "https://a.test/?x=1&y=2");
    CHECK(b[0].title == "A <b> 'q' \xF0\x9F\x91\xBB");
    CHECK(b[0].folder == "Work & more");
    CHECK(b[1].folder == "Work & more / Sub");
    CHECK(b[1].title == "two words");
    CHECK(b[2].folder.empty());
    CHECK(b[2].title == "https://c.test/");

    TempFolder dir;
    auto store = Store::Open(dir.db());
    CHECK(store->ImportBookmarks(b) == 3);
    CHECK(store->ImportBookmarks(b) == 0);
    const auto again = ParseBookmarksHtml(WriteBookmarksHtml(store->Bookmarks(100)));
    REQUIRE(again.size() == 3);
    for (const auto& x : again) {
        const auto same = std::find_if(b.begin(), b.end(), [&](const auto& y) { return y.url == x.url; });
        REQUIRE(same != b.end());
        CHECK(same->title == x.title);
        CHECK(same->folder == x.folder);
    }

    std::string deep;
    for (int i = 0; i < 20000; ++i) deep += "<DT><H3>x</H3><DL>";
    CHECK(ParseBookmarksHtml(deep + "<A HREF=https://a.test/>t</A>").size() == 1);
    CHECK(ParseBookmarksHtml(std::string(200000, '<')).empty());
    CHECK(ParseBookmarksHtml("<A HREF=\"https://a.test/").size() <= 1);
}

TEST_CASE("downloads: stored, and unfinished ones fail after a restart") {
    TempFolder dir;
    Download d;
    d.url = "https://a.test/f.zip";
    d.path = "C:\\Users\\x\\Downloads\\f.zip";
    {
        auto store = Store::Open(dir.db());
        d.row = store->AddDownload(d);
        CHECK(d.row > 0);
        Download data;
        data.url = "data:text/plain,private-content";
        data.state = DownloadState::Done;
        CHECK(store->AddDownload(data) > 0);
        d.received = 5;
        store->UpdateDownload(d);
    }
    auto store = Store::Open(dir.db());
    const auto all = store->Downloads(10);
    REQUIRE(all.size() == 2);
    CHECK(all[0].url.empty());
    CHECK(all[1].state == DownloadState::Failed);
    CHECK(all[1].received == 5);
    const auto text = DownloadsMessage(all);
    CHECK(text.find("f.zip") != std::string::npos);
    CHECK(text.find("Users") == std::string::npos);  // the page gets no folder names
}

TEST_CASE("risky file types") {
    for (const auto* f : {"a.exe", "C:\\x\\A.EXE", "invoice.pdf.exe", "a.exe. ", "x.lnk", "m.docm", "s.PS1", "d.iso", ".bat"}) CHECK_MESSAGE(IsRiskyFile(f), f);
    for (const auto* f : {"a.pdf", "a.exe.txt", "exe", "photo.jpg", "a.zip", "C:\\x.exe\\readme", ""}) CHECK_MESSAGE(!IsRiskyFile(f), f);
}

TEST_CASE("settings survive a restart and reject nonsense") {
    TempFolder dir;
    {
        auto store = Store::Open(dir.db());
        CHECK(store->settings().search == "duckduckgo");
        CHECK(store->SetSetting("search", "brave"));
        CHECK(store->SetSetting("restoreTabs", "false"));
        CHECK(!store->SetSetting("search", "https://evil.test/?q=%s"));
        CHECK(!store->SetSetting("historyDays", "-1"));
        CHECK(!store->SetSetting("restoreTabs", "maybe"));
        CHECK(!store->SetSetting("nope", "true"));
    }
    auto store = Store::Open(dir.db());
    CHECK(store->settings().SearchUrl().starts_with("https://search.brave.com/"));
    CHECK(!store->settings().restore_tabs);
}

TEST_CASE("page messages are validated") {
    CHECK(ParseUiMessage(R"({"cmd":"openPage","name":"history"})")->page == PageKind::History);
    for (const auto* bad : {R"({"cmd":"openPage","name":"web"})", R"({"cmd":"openUrl","text":"file:///c:/x","background":false})",
                            R"({"cmd":"openUrl","text":"https://a.test/"})", R"({"cmd":"clearData","hours":-1,"history":true,"downloads":true,"siteData":true,"cache":true})",
                            R"({"cmd":"clearData","hours":1,"history":true})", R"({"cmd":"removeBookmark","request":0})", R"({"cmd":"setSetting","name":"search","text":1})",
                            R"({"cmd":"editBookmark","request":1,"text":"x"})"})
        CHECK_MESSAGE(!ParseUiMessage(bad), bad);
    const auto clear = ParseUiMessage(R"({"cmd":"clearData","hours":24,"history":true,"downloads":false,"siteData":true,"cache":false})");
    REQUIRE(clear);
    CHECK(clear->flags == (kClearHistory | kClearSiteData));
    CHECK(ShortcutFor({'H', true, false, false})->page == PageKind::History);
    CHECK(nlohmann::json::accept(HistoryMessage("\xff", 0, {{"https://a.test/", "\xff", 1, 1}}, false)));
    CHECK(nlohmann::json::accept(SettingsMessage({}, {}, "2")));
}

TEST_CASE("protection exceptions are kept for Normal tabs only") {
    TempFolder dir;
    {
        auto store = Store::Open(dir.db());
        CHECK(store->SetProtected(N, "a.test", false));
        CHECK(store->SetProtected(N, "b.test", false));
        CHECK(store->SetProtected(N, "b.test", true));
        CHECK(!store->SetProtected(SecurityMode::Stealth, "private.test", false));
        CHECK(!store->SetProtected(SecurityMode::Isolated, "private.test", false));
        CHECK(store->SetSetting("dns", "cloudflare"));
        CHECK(!store->SetSetting("dns", "evil.test"));
    }
    auto store = Store::Open(dir.db());
    CHECK(store->UnprotectedSites() == std::vector<std::string>{"a.test"});
    CHECK(store->settings().dns == "cloudflare");
    store.reset();
    CHECK(!dir.Contains("private.test"));
}

TEST_CASE("page scripts carry data as data") {
    CHECK(HidingScript("(f)\n", ".a[b=\"\\\"]{}") == R"js((f)(".a[b=\"\\\"]{}");)js");
    CHECK(FingerprintScript("(f)", "k", {"a.test", "b"}) == R"js((f)("k",["a.test","b"]);)js");
    CHECK(ParseUiMessage(R"({"cmd":"setProtection","text":"a.test","allow":false})"));
    CHECK(!ParseUiMessage(R"({"cmd":"setProtection","text":"","allow":false})"));
    CHECK(!ParseUiMessage(R"({"cmd":"setProtection","text":"a.test"})"));
}
