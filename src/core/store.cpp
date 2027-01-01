#include "core/store.h"

#include <sqlite3.h>

#include <system_error>
#include <utility>

#include "core/text.h"
#include "core/url.h"

namespace ghost {
namespace {

constexpr size_t kMaxUrl = 8192, kMaxTitle = 512;

constexpr char kSchema[] = R"(
CREATE TABLE IF NOT EXISTS history(url TEXT PRIMARY KEY, title TEXT NOT NULL, last_visit INTEGER NOT NULL, visits INTEGER NOT NULL);
CREATE INDEX IF NOT EXISTS history_by_time ON history(last_visit);
CREATE TABLE IF NOT EXISTS bookmarks(id INTEGER PRIMARY KEY AUTOINCREMENT, url TEXT NOT NULL UNIQUE, title TEXT NOT NULL, folder TEXT NOT NULL);
CREATE TABLE IF NOT EXISTS downloads(id INTEGER PRIMARY KEY AUTOINCREMENT, url TEXT NOT NULL, path TEXT NOT NULL, state INTEGER NOT NULL,
    received INTEGER NOT NULL, total INTEGER NOT NULL, started INTEGER NOT NULL);
CREATE TABLE IF NOT EXISTS settings(name TEXT PRIMARY KEY, value TEXT NOT NULL);
CREATE TABLE IF NOT EXISTS unprotected(site TEXT PRIMARY KEY);
PRAGMA user_version = 1;
)";

class Statement {
public:
    Statement(sqlite3* db, const char* sql) { sqlite3_prepare_v2(db, sql, -1, &s_, nullptr); }
    ~Statement() { sqlite3_finalize(s_); }
    Statement(const Statement&) = delete;
    Statement& operator=(const Statement&) = delete;

    Statement& Bind(std::string_view v) { sqlite3_bind_text(s_, ++at_, v.data() ? v.data() : "", static_cast<int>(v.size()), SQLITE_TRANSIENT); return *this; }
    Statement& Bind(int64_t v) { sqlite3_bind_int64(s_, ++at_, v); return *this; }
    bool Row() { return s_ && sqlite3_step(s_) == SQLITE_ROW; }
    bool Run() { return s_ && sqlite3_step(s_) == SQLITE_DONE; }
    std::string Text(int c) const {
        const auto* p = reinterpret_cast<const char*>(sqlite3_column_text(s_, c));
        return p ? std::string(p, static_cast<size_t>(sqlite3_column_bytes(s_, c))) : std::string();
    }
    int64_t Int(int c) const { return sqlite3_column_int64(s_, c); }

private:
    sqlite3_stmt* s_ = nullptr;
    int at_ = 0;
};

// Every word has to appear in the address or the title.
std::vector<std::string> Words(std::string_view query) {
    std::vector<std::string> out;
    std::string word;
    for (const char c : query.substr(0, 512)) {
        if (c != ' ') word.push_back(c);
        else if (!word.empty()) out.push_back(std::exchange(word, {}));
    }
    if (!word.empty()) out.push_back(word);
    if (out.size() > 8) out.resize(8);
    return out;
}
std::string MatchSql(size_t words) {
    std::string sql = "1";
    for (size_t i = 0; i < words; ++i) sql += " AND instr(lower(url || ' ' || title), lower(?)) > 0";
    return sql;
}

bool HasCredentials(std::string_view url) {
    const auto start = url.find("//");
    if (start == url.npos) return false;
    const auto end = url.find_first_of("/?#\\", start + 2);
    return url.substr(start + 2, end == url.npos ? url.npos : end - start - 2).find('@') != url.npos;
}
// Addresses with a password in them are never written down.
bool MayStore(const std::string& url) { return url.size() <= kMaxUrl && url::IsWebUrl(url) && !HasCredentials(url); }

}  // namespace

bool Store::OpenFile(const std::string& path) {
    const bool ok = sqlite3_open_v2(path.c_str(), &db_, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr) == SQLITE_OK &&
                    // secure_delete overwrites deleted rows instead of leaving them in the file.
                    sqlite3_exec(db_, "PRAGMA secure_delete = ON; PRAGMA journal_mode = WAL; PRAGMA synchronous = NORMAL; PRAGMA trusted_schema = OFF;", nullptr, nullptr, nullptr) == SQLITE_OK &&
                    sqlite3_exec(db_, kSchema, nullptr, nullptr, nullptr) == SQLITE_OK;
    if (!ok) {
        const int error = sqlite3_errcode(db_) & 0xFF;
        damaged_ = damaged_ || error == SQLITE_CORRUPT || error == SQLITE_NOTADB;
        sqlite3_close(db_);
        db_ = nullptr;
    }
    return ok;
}

std::unique_ptr<Store> Store::Open(const std::filesystem::path& file) {
    std::unique_ptr<Store> store(new Store());
    const auto u8 = file.u8string();
    const std::string path(u8.begin(), u8.end());
    bool ok = store->OpenFile(path);
    if (!ok && store->damaged_) {
        // Only a damaged file is replaced. A locked one is left alone.
        std::error_code ec;
        for (const char* suffix : {"", "-wal", "-shm"}) {
            auto from = file, to = file;
            from += suffix;
            to += std::string(".damaged") + suffix;
            std::filesystem::rename(from, to, ec);
        }
        ok = store->OpenFile(path);
    }
    if (!ok) {
        store->in_memory_ = true;
        store->OpenFile(":memory:");
    }
    store->LoadSettings();
    // Downloads that were running when the browser last stopped.
    Statement(store->db_, "UPDATE downloads SET state = ? WHERE state IN (?, ?)")
        .Bind(static_cast<int64_t>(DownloadState::Failed)).Bind(static_cast<int64_t>(DownloadState::Active)).Bind(static_cast<int64_t>(DownloadState::Paused)).Run();
    return store;
}

Store::~Store() { sqlite3_close(db_); }

void Store::Forget() { sqlite3_wal_checkpoint_v2(db_, nullptr, SQLITE_CHECKPOINT_TRUNCATE, nullptr, nullptr); }

// ── History ──────────────────────────────────────────────────

void Store::RecordVisit(SecurityMode mode, const std::string& url, const std::string& title, int64_t now) {
    if (!ModePersists(mode) || !settings_.save_history || !MayStore(url)) return;
    Statement(db_, "INSERT INTO history VALUES(?, ?, ?, 1) ON CONFLICT(url) DO UPDATE SET title = excluded.title, last_visit = excluded.last_visit, visits = visits + 1")
        .Bind(url).Bind(CutUtf8(title, kMaxTitle)).Bind(now).Run();
}

void Store::UpdateTitle(SecurityMode mode, const std::string& url, const std::string& title) {
    if (!ModePersists(mode) || !settings_.save_history) return;
    Statement(db_, "UPDATE history SET title = ? WHERE url = ?").Bind(CutUtf8(title, kMaxTitle)).Bind(url).Run();
}

std::vector<HistoryEntry> Store::History(std::string_view query, size_t offset, size_t limit) {
    const auto words = Words(query);
    Statement s(db_, ("SELECT url, title, last_visit, visits FROM history WHERE " + MatchSql(words.size()) + " ORDER BY last_visit DESC, rowid DESC LIMIT ? OFFSET ?").c_str());
    for (const auto& w : words) s.Bind(w);
    s.Bind(static_cast<int64_t>(limit)).Bind(static_cast<int64_t>(offset));
    std::vector<HistoryEntry> out;
    while (s.Row()) out.push_back({s.Text(0), s.Text(1), s.Int(2), s.Int(3)});
    return out;
}

void Store::RemoveHistory(const std::string& url) {
    Statement(db_, "DELETE FROM history WHERE url = ?").Bind(url).Run();
    Forget();
}

void Store::ClearHistory(int64_t since) {
    Statement(db_, "DELETE FROM history WHERE last_visit >= ?").Bind(since).Run();
    Forget();
}

void Store::ExpireHistory(int64_t now) {
    if (settings_.history_days <= 0) return;
    Statement(db_, "DELETE FROM history WHERE last_visit < ?").Bind(now - int64_t{86400} * settings_.history_days).Run();
    Forget();
}

std::vector<Suggestion> Store::Suggest(std::string_view query, size_t limit) {
    const auto words = Words(query);
    std::vector<Suggestion> out;
    if (words.empty()) return out;
    // Bookmarks first, then pages visited most often.
    const auto match = MatchSql(words.size());
    Statement s(db_, ("SELECT url, title, 1, 0, 0 FROM bookmarks WHERE " + match +
                      " UNION ALL SELECT url, title, 0, visits, last_visit FROM history WHERE " + match +
                      " AND url NOT IN (SELECT url FROM bookmarks) ORDER BY 3 DESC, 4 DESC, 5 DESC LIMIT ?").c_str());
    for (int i = 0; i < 2; ++i)
        for (const auto& w : words) s.Bind(w);
    s.Bind(static_cast<int64_t>(limit));
    while (s.Row()) out.push_back({s.Text(0), s.Text(1), s.Int(2) != 0});
    return out;
}

// ── Bookmarks ────────────────────────────────────────────────

int64_t Store::AddBookmark(SecurityMode mode, const Bookmark& b) {
    if (!ModePersists(mode) || !MayStore(b.url)) return 0;
    Statement(db_, "INSERT OR IGNORE INTO bookmarks(url, title, folder) VALUES(?, ?, ?)")
        .Bind(b.url).Bind(CutUtf8(b.title.empty() ? b.url : b.title, kMaxTitle)).Bind(CutUtf8(b.folder, 2048)).Run();
    return FindBookmark(b.url).value_or(0);
}

size_t Store::ImportBookmarks(const std::vector<Bookmark>& bookmarks) {
    size_t added = 0;
    sqlite3_exec(db_, "BEGIN", nullptr, nullptr, nullptr);
    for (const auto& b : bookmarks) {
        const int before = sqlite3_total_changes(db_);
        AddBookmark(SecurityMode::Normal, b);
        added += static_cast<size_t>(sqlite3_total_changes(db_) - before);
    }
    if (sqlite3_exec(db_, "COMMIT", nullptr, nullptr, nullptr) != SQLITE_OK) {
        sqlite3_exec(db_, "ROLLBACK", nullptr, nullptr, nullptr);
        return 0;
    }
    return added;
}

bool Store::EditBookmark(int64_t id, const std::string& title, const std::string& folder) {
    if (title.empty()) return false;
    return Statement(db_, "UPDATE bookmarks SET title = ?, folder = ? WHERE id = ?").Bind(CutUtf8(title, kMaxTitle)).Bind(CutUtf8(folder, 2048)).Bind(id).Run();
}

void Store::RemoveBookmark(int64_t id) { Statement(db_, "DELETE FROM bookmarks WHERE id = ?").Bind(id).Run(); }

std::optional<int64_t> Store::FindBookmark(const std::string& url) {
    Statement s(db_, "SELECT id FROM bookmarks WHERE url = ?");
    s.Bind(url);
    return s.Row() ? std::optional(s.Int(0)) : std::nullopt;
}

std::vector<Bookmark> Store::Bookmarks(size_t limit) {
    Statement s(db_, "SELECT id, url, title, folder FROM bookmarks ORDER BY folder COLLATE NOCASE, id LIMIT ?");
    s.Bind(static_cast<int64_t>(limit));
    std::vector<Bookmark> out;
    while (s.Row()) out.push_back({s.Int(0), s.Text(1), s.Text(2), s.Text(3)});
    return out;
}

// ── Downloads ────────────────────────────────────────────────

int64_t Store::AddDownload(const Download& d) {
    if (!ModePersists(d.mode)) return 0;
    // A data: address can hold the whole file, so only web addresses are kept.
    const bool ok = Statement(db_, "INSERT INTO downloads(url, path, state, received, total, started) VALUES(?, ?, ?, ?, ?, ?)")
                        .Bind(MayStore(d.url) ? std::string_view(d.url) : std::string_view()).Bind(d.path).Bind(static_cast<int64_t>(d.state))
                        .Bind(d.received).Bind(d.total).Bind(d.started).Run();
    return ok ? sqlite3_last_insert_rowid(db_) : 0;
}

void Store::UpdateDownload(const Download& d) {
    if (!ModePersists(d.mode) || d.row == 0) return;
    Statement(db_, "UPDATE downloads SET path = ?, state = ?, received = ?, total = ? WHERE id = ?")
        .Bind(d.path).Bind(static_cast<int64_t>(d.state)).Bind(d.received).Bind(d.total).Bind(d.row).Run();
}

void Store::RemoveDownload(int64_t row) {
    Statement(db_, "DELETE FROM downloads WHERE id = ?").Bind(row).Run();
    Forget();
}

std::vector<Download> Store::Downloads(size_t limit) {
    Statement s(db_, "SELECT id, url, path, state, received, total, started FROM downloads ORDER BY id DESC LIMIT ?");
    s.Bind(static_cast<int64_t>(limit));
    std::vector<Download> out;
    while (s.Row()) {
        Download d;
        d.row = s.Int(0);
        d.url = s.Text(1);
        d.path = s.Text(2);
        const auto state = s.Int(3);
        d.state = state >= 0 && state <= static_cast<int64_t>(DownloadState::Failed) ? static_cast<DownloadState>(state) : DownloadState::Failed;
        d.received = s.Int(4);
        d.total = s.Int(5);
        d.started = s.Int(6);
        out.push_back(std::move(d));
    }
    return out;
}

// ── Protection ───────────────────────────────────────────────

bool Store::SetProtected(SecurityMode mode, const std::string& site, bool on) {
    if (!ModePersists(mode) || site.empty() || site.size() > 255) return false;
    return Statement(db_, on ? "DELETE FROM unprotected WHERE site = ?" : "INSERT OR IGNORE INTO unprotected VALUES(?)").Bind(site).Run();
}

std::vector<std::string> Store::UnprotectedSites() {
    Statement s(db_, "SELECT site FROM unprotected");
    std::vector<std::string> out;
    while (s.Row()) out.push_back(s.Text(0));
    return out;
}

// ── Settings ─────────────────────────────────────────────────

void Store::LoadSettings() {
    Statement s(db_, "SELECT name, value FROM settings");
    while (s.Row()) ApplySetting(settings_, s.Text(0), s.Text(1));
}

bool Store::SetSetting(std::string_view name, std::string_view value) {
    if (!ApplySetting(settings_, name, value)) return false;
    return Statement(db_, "INSERT INTO settings VALUES(?, ?) ON CONFLICT(name) DO UPDATE SET value = excluded.value").Bind(name).Bind(value).Run();
}

}  // namespace ghost
