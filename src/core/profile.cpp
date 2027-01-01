#include "profile.h"

#include <sqlite3.h>

#include <filesystem>

#include "value.h"

namespace cells {

static constexpr int kProfileId = 0x43505246;  // "CPRF"
static const char* const kProfileSchema = R"(
CREATE TABLE IF NOT EXISTS profile (id INTEGER PRIMARY KEY CHECK (id = 1), name TEXT NOT NULL, email TEXT NOT NULL, avatar BLOB) STRICT;
CREATE TABLE IF NOT EXISTS setting (key TEXT PRIMARY KEY, value TEXT NOT NULL) STRICT, WITHOUT ROWID;
)";

namespace {
struct Db {  // open only for as long as it takes, so that the folder can be moved or copied at any time
    sqlite3* db = nullptr;
    ~Db() { sqlite3_close(db); }
    bool open(const std::string& path, int flags) {
        const bool ok = sqlite3_open_v2(path.c_str(), &db, flags, nullptr) == SQLITE_OK;
        sqlite3_busy_timeout(db, 2000);  // another Cells may be writing
        return ok;
    }
    bool run(const char* sql) { return sqlite3_exec(db, sql, nullptr, nullptr, nullptr) == SQLITE_OK; }
    std::string why() const { return sqlite3_errmsg(db); }
};
struct Query {
    sqlite3_stmt* s = nullptr;
    Query(Db& d, const char* sql) { sqlite3_prepare_v2(d.db, sql, -1, &s, nullptr); }
    ~Query() { sqlite3_finalize(s); }
    Query(const Query&) = delete;
    int step() { return s ? sqlite3_step(s) : SQLITE_ERROR; }
    void bind(int i, const std::string& t) { sqlite3_bind_text(s, i, t.data(), int(t.size()), SQLITE_TRANSIENT); }
    std::string bytes(int i) { const auto* p = static_cast<const char*>(sqlite3_column_blob(s, i)); return p ? std::string(p, sqlite3_column_bytes(s, i)) : std::string(); }
};
// 1: a profile, 0: an empty file, -1: something else or damaged
int kindOf(Db& d, std::string* error) {
    int id = 0, tables = 0;
    bool ok = false;
    { Query q(d, "PRAGMA application_id"); if (q.step() == SQLITE_ROW) id = sqlite3_column_int(q.s, 0); }
    { Query q(d, "SELECT count(*) FROM sqlite_master"); if (q.step() == SQLITE_ROW) { ok = true; tables = sqlite3_column_int(q.s, 0); } }
    const int code = sqlite3_errcode(d.db);
    if (ok && id == kProfileId) return 1;
    if (ok && !id && !tables) return 0;
    if (error) *error = ok || code == SQLITE_NOTADB ? "The file profile.db in that folder isn't a Cells profile." : "The profile couldn't be read: " + d.why();
    return -1;
}
}  // namespace

bool readProfile(const std::string& path, Profile& who, Settings& settings, std::string* error) {
    who = {};
    settings.clear();
    std::error_code ec;
    if (!std::filesystem::exists(toPath(path), ec)) return true;
    Db d;
    auto fail = [&] { if (error) *error = "The profile couldn't be read: " + d.why(); return false; };
    if (!d.open(path, SQLITE_OPEN_READWRITE)) return fail();
    const int kind = kindOf(d, error);
    if (kind <= 0) return kind == 0;
    Profile p;
    Settings all;
    {
        Query q(d, "SELECT name, email, avatar FROM profile WHERE id = 1");
        const int r = q.step();
        if (r == SQLITE_ROW) {
            p.name = q.bytes(0);
            p.email = q.bytes(1);
            if (std::string a = q.bytes(2); !a.empty() && a.size() <= kMaxPicture) p.avatar = std::make_shared<const std::string>(std::move(a));
        } else if (r != SQLITE_DONE) return fail();
    }
    Query q(d, "SELECT key, value FROM setting");
    int r;
    while ((r = q.step()) == SQLITE_ROW) { std::string k = q.bytes(0); all[std::move(k)] = q.bytes(1); }
    if (r != SQLITE_DONE) return fail();
    who = std::move(p);
    settings = std::move(all);
    return true;
}

bool saveProfile(const std::string& path, const Profile* who, const Settings& settings, std::string* error) {
    Db d;
    auto fail = [&] { if (error) *error = "Cells couldn't save to " + path + ": " + d.why(); return false; };
    if (!d.open(path, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE) || !d.run("BEGIN IMMEDIATE")) {
        if (d.db && sqlite3_errcode(d.db) == SQLITE_NOTADB) { kindOf(d, error); return false; }
        return fail();
    }
    const int kind = kindOf(d, error);
    if (kind < 0) return false;
    if (kind == 0) {
        std::error_code ec;  // nobody else on this computer needs to read it
        std::filesystem::permissions(toPath(path), std::filesystem::perms::owner_read | std::filesystem::perms::owner_write, ec);
        if (!d.run(("PRAGMA application_id=" + std::to_string(kProfileId) + "; PRAGMA user_version=1").c_str()) || !d.run(kProfileSchema)) return fail();
    }
    if (who) {
        Query q(d, "INSERT OR REPLACE INTO profile (id, name, email, avatar) VALUES (1, ?, ?, ?)");
        if (!q.s) return fail();
        q.bind(1, who->name);
        q.bind(2, who->email);
        if (who->avatar) sqlite3_bind_blob(q.s, 3, who->avatar->data(), int(who->avatar->size()), SQLITE_TRANSIENT);
        if (q.step() != SQLITE_DONE) return fail();
    }
    for (auto& [k, v] : settings) {
        Query q(d, "INSERT OR REPLACE INTO setting (key, value) VALUES (?, ?)");
        if (!q.s) return fail();
        q.bind(1, k);
        q.bind(2, v);
        if (q.step() != SQLITE_DONE) return fail();
    }
    return d.run("COMMIT") || fail();
}

}  // namespace cells
