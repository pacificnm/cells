#include "storage.h"

#include "arrange.h"
#include "json.h"

#include <sqlite3.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <sstream>

namespace cells {

static constexpr int kAppId = 0x43454C4C;  // "CELL"
static constexpr int kVersion = 2;  // 2: some column is encrypted. Before that Cells would lose its lock, and with it what the cells say

static const char* const kSchema = R"(
CREATE TABLE meta (key TEXT PRIMARY KEY, value TEXT) STRICT;
CREATE TABLE tab (
  id INTEGER PRIMARY KEY, kind TEXT NOT NULL CHECK (kind IN ('sheet', 'table')),
  name TEXT NOT NULL, position REAL NOT NULL,
  freeze_rows INTEGER NOT NULL DEFAULT 0, freeze_cols INTEGER NOT NULL DEFAULT 0) STRICT;
CREATE TABLE style (id INTEGER PRIMARY KEY, json TEXT NOT NULL) STRICT;
CREATE TABLE cell (
  sheet_id INTEGER NOT NULL REFERENCES tab(id) ON DELETE CASCADE,
  row INTEGER NOT NULL, col INTEGER NOT NULL,
  type TEXT NOT NULL CHECK (type IN ('blank', 'number', 'text', 'bool', 'error')),
  value ANY, formula TEXT, style_id INTEGER REFERENCES style(id),
  PRIMARY KEY (sheet_id, row, col)) STRICT, WITHOUT ROWID;
CREATE TABLE axis (
  sheet_id INTEGER NOT NULL REFERENCES tab(id) ON DELETE CASCADE,
  axis TEXT NOT NULL CHECK (axis IN ('row', 'col')), idx INTEGER NOT NULL,
  size INTEGER, style_id INTEGER REFERENCES style(id), title TEXT,
  PRIMARY KEY (sheet_id, axis, idx)) STRICT, WITHOUT ROWID;
CREATE TABLE script (id INTEGER PRIMARY KEY, name TEXT NOT NULL, source TEXT NOT NULL) STRICT;
)";

namespace {
struct Stmt {
    sqlite3_stmt* s = nullptr;
    Stmt(sqlite3* db, const char* sql) { sqlite3_prepare_v2(db, sql, -1, &s, nullptr); }
    ~Stmt() { sqlite3_finalize(s); }
    Stmt(const Stmt&) = delete;
    bool step() { return s && sqlite3_step(s) == SQLITE_ROW; }
    bool exec() { const bool ok = s && sqlite3_step(s) == SQLITE_DONE; sqlite3_reset(s); sqlite3_clear_bindings(s); return ok; }
    void bind(int i, int64_t v) { sqlite3_bind_int64(s, i, v); }
    void bind(int i, const std::string& v) { sqlite3_bind_text(s, i, v.data(), int(v.size()), SQLITE_TRANSIENT); }
    int64_t num(int i) { return sqlite3_column_int64(s, i); }
    std::string text(int i) {
        const auto* p = reinterpret_cast<const char*>(sqlite3_column_text(s, i));
        return p ? std::string(p, sqlite3_column_bytes(s, i)) : std::string();
    }
    bool null(int i) { return sqlite3_column_type(s, i) == SQLITE_NULL; }
};
bool sql(sqlite3* db, const char* sql) { return sqlite3_exec(db, sql, nullptr, nullptr, nullptr) == SQLITE_OK; }
// Files from before 0.4 have no column titles.
bool hasTitles(sqlite3* db) { Stmt s(db, "SELECT title FROM axis LIMIT 0"); return s.s; }
// Files from before 0.18 have no column descriptions. The place for them comes with the first one.
bool hasAbouts(sqlite3* db) { Stmt s(db, "SELECT about FROM axis LIMIT 0"); return s.s; }
// Files from before 0.5 have no filters or groups. The tables come with the first one.
bool hasViews(sqlite3* db) { Stmt s(db, "SELECT sheet_id FROM view LIMIT 0"), r(db, "SELECT sheet_id FROM view_rule LIMIT 0"); return s.s && r.s; }
const char* const kViews = R"(
CREATE TABLE IF NOT EXISTS view (
  sheet_id INTEGER PRIMARY KEY REFERENCES tab(id) ON DELETE CASCADE,
  header_rows INTEGER NOT NULL, match TEXT NOT NULL) STRICT;
CREATE TABLE IF NOT EXISTS view_rule (
  sheet_id INTEGER NOT NULL REFERENCES tab(id) ON DELETE CASCADE, seq INTEGER NOT NULL,
  kind TEXT NOT NULL, parent INTEGER, col INTEGER, op TEXT NOT NULL, value TEXT,
  PRIMARY KEY (sheet_id, seq)) STRICT, WITHOUT ROWID;
)";
// Files from before 0.8 have no column types or formatted text.
bool hasTypes(sqlite3* db) { Stmt s(db, "SELECT sheet_id FROM column_type LIMIT 0"), o(db, "SELECT sheet_id FROM column_option LIMIT 0"); return s.s && o.s; }
bool hasRich(sqlite3* db) { Stmt s(db, "SELECT rich FROM cell LIMIT 0"); return s.s; }
const char* const kTypes = R"(
CREATE TABLE IF NOT EXISTS column_type (
  sheet_id INTEGER NOT NULL REFERENCES tab(id) ON DELETE CASCADE, col INTEGER NOT NULL,
  kind TEXT NOT NULL, header_rows INTEGER NOT NULL, format TEXT,
  PRIMARY KEY (sheet_id, col)) STRICT, WITHOUT ROWID;
CREATE TABLE IF NOT EXISTS column_option (
  sheet_id INTEGER NOT NULL REFERENCES tab(id) ON DELETE CASCADE, col INTEGER NOT NULL, seq INTEGER NOT NULL,
  name TEXT NOT NULL, color INTEGER NOT NULL,
  PRIMARY KEY (sheet_id, col, seq)) STRICT, WITHOUT ROWID;
)";
// Files from before 0.15 have no rules for columns. Forms had their own, in the json of a question.
bool hasRules(sqlite3* db) { Stmt s(db, "SELECT rules FROM column_type LIMIT 0"); return s.s; }
// Files from before 0.20 don't say who added a row, or when.
bool hasLogs(sqlite3* db) { Stmt s(db, "SELECT changed_by FROM row_log LIMIT 0"); return s.s; }
const char* const kLogs = R"(
CREATE TABLE IF NOT EXISTS row_log (
  sheet_id INTEGER NOT NULL REFERENCES tab(id) ON DELETE CASCADE, row INTEGER NOT NULL,
  created INTEGER, created_by TEXT, changed INTEGER, changed_by TEXT,
  PRIMARY KEY (sheet_id, row)) STRICT, WITHOUT ROWID;
)";
// Files from before 0.10 have no primary columns: it is the first one.
bool hasPrimary(sqlite3* db) { Stmt s(db, "SELECT primary_col FROM tab LIMIT 0"); return s.s; }
// Files from before 0.14 have no forms.
bool hasForms(sqlite3* db) { Stmt f(db, "SELECT cover FROM form LIMIT 0"), i(db, "SELECT json FROM form_item LIMIT 0"), r(db, "SELECT item FROM form_rule LIMIT 0"); return f.s && i.s && r.s; }
const char* const kForms = R"(
CREATE TABLE IF NOT EXISTS form (
  sheet_id INTEGER NOT NULL REFERENCES tab(id) ON DELETE CASCADE, seq INTEGER NOT NULL,
  json TEXT NOT NULL, cover BLOB, logo BLOB,
  PRIMARY KEY (sheet_id, seq)) STRICT;
CREATE TABLE IF NOT EXISTS form_item (
  sheet_id INTEGER NOT NULL REFERENCES tab(id) ON DELETE CASCADE, form INTEGER NOT NULL, seq INTEGER NOT NULL,
  kind TEXT NOT NULL, col INTEGER, json TEXT NOT NULL,
  PRIMARY KEY (sheet_id, form, seq)) STRICT, WITHOUT ROWID;
CREATE TABLE IF NOT EXISTS form_rule (
  sheet_id INTEGER NOT NULL REFERENCES tab(id) ON DELETE CASCADE, form INTEGER NOT NULL, item INTEGER NOT NULL, seq INTEGER NOT NULL,
  kind TEXT NOT NULL, parent INTEGER, col INTEGER, op TEXT, value TEXT,
  PRIMARY KEY (sheet_id, form, item, seq)) STRICT, WITHOUT ROWID;
)";
// Files from before 0.16 have no interfaces.
bool hasFaces(sqlite3* db) { Stmt f(db, "SELECT name FROM interface LIMIT 0"), p(db, "SELECT cover FROM interface_page LIMIT 0"), i(db, "SELECT json FROM interface_item LIMIT 0"), r(db, "SELECT op FROM interface_rule LIMIT 0"); return f.s && p.s && i.s && r.s; }
const char* const kFaces = R"(
CREATE TABLE IF NOT EXISTS interface (id INTEGER PRIMARY KEY, seq INTEGER NOT NULL, name TEXT NOT NULL) STRICT;
CREATE TABLE IF NOT EXISTS interface_page (
  id INTEGER PRIMARY KEY, interface_id INTEGER NOT NULL, seq INTEGER NOT NULL,
  kind TEXT NOT NULL, sheet_id INTEGER, json TEXT NOT NULL, cover BLOB, logo BLOB) STRICT;
CREATE TABLE IF NOT EXISTS interface_item (
  page_id INTEGER NOT NULL REFERENCES interface_page(id) ON DELETE CASCADE, seq INTEGER NOT NULL,
  kind TEXT NOT NULL, col INTEGER, link INTEGER, json TEXT NOT NULL,
  PRIMARY KEY (page_id, seq)) STRICT, WITHOUT ROWID;
CREATE TABLE IF NOT EXISTS interface_rule (
  page_id INTEGER NOT NULL REFERENCES interface_page(id) ON DELETE CASCADE, seq INTEGER NOT NULL,
  kind TEXT NOT NULL, parent INTEGER, col INTEGER, op TEXT, value TEXT,
  PRIMARY KEY (page_id, seq)) STRICT, WITHOUT ROWID;
CREATE TABLE IF NOT EXISTS interface_item_rule (
  page_id INTEGER NOT NULL REFERENCES interface_page(id) ON DELETE CASCADE, item INTEGER NOT NULL, seq INTEGER NOT NULL,
  kind TEXT NOT NULL, parent INTEGER, col INTEGER, op TEXT, value TEXT,
  PRIMARY KEY (page_id, item, seq)) STRICT, WITHOUT ROWID;
)";
// Files from before 0.17 have no charts, and so no filters for them.
bool hasChartRules(sqlite3* db) { Stmt r(db, "SELECT op FROM interface_item_rule LIMIT 0"); return r.s; }
const char* const kItemNames[kItemTypes] = {"field", "section", "group", "text", "page", "link", "chart", "report"};
const char* const kReports = R"(
CREATE TABLE IF NOT EXISTS report_field (id INTEGER PRIMARY KEY, seq INTEGER NOT NULL, sheet_id INTEGER NOT NULL, name TEXT NOT NULL, formula TEXT NOT NULL, format TEXT NOT NULL) STRICT;
CREATE TABLE IF NOT EXISTS report (id INTEGER PRIMARY KEY, seq INTEGER NOT NULL, sheet_id INTEGER NOT NULL, json TEXT NOT NULL) STRICT;
CREATE TABLE IF NOT EXISTS report_pill (
  report_id INTEGER NOT NULL REFERENCES report(id) ON DELETE CASCADE, shelf TEXT NOT NULL, seq INTEGER NOT NULL,
  col INTEGER, field INTEGER, json TEXT NOT NULL,
  PRIMARY KEY (report_id, shelf, seq)) STRICT, WITHOUT ROWID;
)";
// Files from before 0.26 have no reports.
bool hasReports(sqlite3* db) { Stmt f(db, "SELECT formula FROM report_field LIMIT 0"), r(db, "SELECT json FROM report LIMIT 0"), p(db, "SELECT json FROM report_pill LIMIT 0"); return f.s && r.s && p.s; }
std::string reportJson(const Report& r) {
    return "{\"name\":" + jsonString(r.name) + ",\"about\":" + jsonString(r.about) + ",\"mark\":\"" + markName(r.mark) + "\",\"stack\":" + std::to_string(int(r.stack)) + ",\"numbers\":" + (r.numbers ? "true" : "false") + ",\"tone\":" + std::to_string(r.tone) + ",\"target\":" + jsonString(r.target) + "}";
}
std::string pillJson(const Pill& p, const ReportFilter* f) {
    std::string o = std::string("{\"total\":") + (p.total ? "true" : "false") + ",\"calc\":\"" + calcName(p.calc) + "\",\"step\":" + std::to_string(int(p.step)) + ",\"ranges\":" + (p.ranges ? "true" : "false") + ",\"order\":" + std::to_string(int(p.order)) + ",\"most\":" + std::to_string(p.most);
    if (f) {
        std::string v;
        for (auto& x : f->values) v += x + "\n";
        o += ",\"values\":" + jsonString(v) + ",\"exclude\":" + (f->exclude ? "true" : "false") + ",\"least\":" + jsonString(f->least) + ",\"largest\":" + jsonString(f->most) + ",\"shown\":" + (f->shown ? "true" : "false");
    }
    return o + "}";
}
std::string itemJson(const PageItem& x) {
    std::string o = "{\"title\":" + jsonString(x.title) + ",\"text\":" + jsonString(x.text);
    auto n = [&](const char* k, int v) { o += ",\"" + std::string(k) + "\":" + std::to_string(v); };
    auto b = [&](const char* k, bool v) { o += ",\"" + std::string(k) + "\":" + (v ? "true" : "false"); };
    if (x.type == PageItem::Show) { n("wide", x.wide); n("tall", x.tall); return o + "}"; }
    if (x.type != PageItem::Plot) { o += ",\"url\":" + jsonString(x.url); b("side", x.side); if (x.color >= 0) n("color", x.color); if (x.beside) b("beside", true); if (x.size != 1) n("size", x.size); if (x.locked) b("locked", true); return o + "}"; }
    const Chart& c = x.chart;
    o += ",\"chart\":" + jsonString(chartKindName(c.kind)) + ",\"show\":" + jsonString(measuresText(c.measures)) + ",\"target\":" + jsonString(c.target);
    n("by", c.by); n("step", int(c.step)); n("split", c.split); n("stack", int(c.stack)); n("order", int(c.order)); n("most", c.most); b("tint", c.tint); b("numbers", c.numbers); n("color", c.color); n("wide", c.wide); n("tall", c.tall);
    return o + "}";
}
void readChart(std::map<std::string, std::string>& m, Chart& c) {
    auto num = [&](const char* k, int v, int lo, int hi) { const auto x = m.find(k); return x == m.end() ? v : std::clamp(std::atoi(x->second.c_str()), lo, hi); };
    chartKindFromName(m["chart"], c.kind);
    c.measures = measuresFrom(m["show"]); c.target = m["target"].substr(0, 100);
    c.by = num("by", -1, -1, kMaxCols); c.step = DateStep(num("step", 0, 0, kDateSteps - 1)); c.split = num("split", -1, -1, kMaxCols); c.stack = Stack(num("stack", 1, 0, kStacks - 1)); c.order = ChartOrder(num("order", 0, 0, kChartOrders - 1));
    c.most = num("most", c.most, 0, kMaxCategories); c.tint = m["tint"] == "true"; c.numbers = m["numbers"] != "false"; c.color = num("color", 0, 0, kSeriesColors - 1); c.wide = num("wide", c.wide, 3, 12); c.tall = num("tall", c.tall, 0, 2);
}
std::string boardFilterJson(const BoardFilter& f) {
    std::string uses, skips, values;
    for (auto& u : f.uses) uses += std::to_string(u.sheet) + " " + std::to_string(u.col) + " " + std::to_string(u.field) + " ";
    for (int id : f.skips) skips += std::to_string(id) + " ";
    for (auto& v : f.values) values += v + "\n";
    return "{\"id\":" + std::to_string(f.id) + ",\"name\":" + jsonString(f.name) + ",\"uses\":" + jsonString(uses) + ",\"skips\":" + jsonString(skips) + ",\"values\":" + jsonString(values) +
           ",\"exclude\":" + (f.exclude ? "true" : "false") + ",\"least\":" + jsonString(f.least) + ",\"largest\":" + jsonString(f.most) + "}";
}
BoardFilter readBoardFilter(const std::string& json) {
    auto m = parseFlatJson(json);
    BoardFilter f;
    f.id = std::clamp(std::atoi(m["id"].c_str()), 0, 999999999);
    f.name = m["name"]; f.exclude = m["exclude"] == "true"; f.least = m["least"]; f.most = m["largest"];
    std::istringstream u(m["uses"]), s(m["skips"]);
    for (BoardFilter::Use x; f.uses.size() < 1000 && u >> x.sheet >> x.col >> x.field;) f.uses.push_back(x);
    for (int id; f.skips.size() < size_t(kMaxReports) && s >> id;) f.skips.push_back(id);
    const std::string v = m["values"];
    for (size_t a = 0, e; (e = v.find('\n', a)) != v.npos; a = e + 1) f.values.push_back(v.substr(a, e - a));
    return f;
}
std::string pageJson(const Page& p) {
    std::string o = "{\"name\":" + jsonString(p.name) + ",\"about\":" + jsonString(p.about);
    auto n = [&](const char* k, int v) { o += ",\"" + std::string(k) + "\":" + std::to_string(v); };
    auto b = [&](const char* k, bool v) { o += ",\"" + std::string(k) + "\":" + (v ? "true" : "false"); };
    b("hidden", p.hidden); n("sort", p.sortCol); b("descending", p.descending); n("date", p.dateCol); n("end", p.endCol); n("span", int(p.span)); n("color", p.colorCol); n("size", p.size);
    b("lines", true); n("under", p.underCol); b("opens", p.opens); n("details", p.details); b("edits", p.edits); b("adds", p.adds); b("searches", p.searches);
    if (!p.filters.empty()) {  // one on each line
        std::string l;
        for (auto& f : p.filters) l += boardFilterJson(f) + "\n";
        o += ",\"filters\":" + jsonString(l);
    }
    return o + "}";
}
std::string formJson(const Form& f) {
    auto s = [](const char* k, const std::string& v) { return "\"" + std::string(k) + "\":" + jsonString(v) + ","; };
    std::string o = "{" + s("name", f.name) + s("title", f.title) + s("about", f.about) + s("button", f.button) + s("thanks", f.thanks);
    o.back() = '}';
    return o;
}
std::string itemJson(const FormItem& q) {
    std::string o = "{";
    const FormItem usual;
    auto s = [&](const char* k, const std::string& v) { if (!v.empty()) o += "\"" + std::string(k) + "\":" + jsonString(v) + ","; };
    auto b = [&](const char* k, bool v, bool was) { if (v != was) o += "\"" + std::string(k) + "\":" + (v ? "true" : "false") + ","; };
    s("title", q.title); s("help", q.help); s("start", q.start);
    b("beside", q.beside, usual.beside); b("list", q.list, usual.list); b("locked", q.locked, usual.locked);
    b("adding", q.adding, usual.adding); b("side", q.side, usual.side);
    o += "\"size\":" + std::to_string(q.size) + ",\"color\":" + std::to_string(q.color) + "}";
    return o;
}
// Files from before 0.29 have no sheets that follow a file.
bool hasSyncs(sqlite3* db) { Stmt s(db, "SELECT json FROM sheet_source LIMIT 0"), c(db, "SELECT name FROM source_column LIMIT 0"); return s.s && c.s; }
const char* const kSyncs = R"(
CREATE TABLE IF NOT EXISTS sheet_source (
  sheet_id INTEGER PRIMARY KEY REFERENCES tab(id) ON DELETE CASCADE, kind TEXT NOT NULL, json TEXT NOT NULL) STRICT;
CREATE TABLE IF NOT EXISTS source_column (
  sheet_id INTEGER NOT NULL REFERENCES tab(id) ON DELETE CASCADE, col INTEGER NOT NULL, name TEXT NOT NULL,
  PRIMARY KEY (sheet_id, col)) STRICT, WITHOUT ROWID;
)";
int pragma(sqlite3* db, const char* sql) { Stmt s(db, sql); return s.step() ? int(s.num(0)) : 0; }
}  // namespace

std::unique_ptr<Storage> Storage::open(const std::string& path, bool create, std::string* error) { return open(path, create, nullptr, error); }
std::unique_ptr<Storage> Storage::fromBytes(const std::string& bytes, std::string* error) { return open(":memory:", false, &bytes, error); }
std::string Storage::bytes() {
    if (!flush(nullptr)) return {};
    std::lock_guard g(mu_);
    sqlite3_int64 n = 0;
    unsigned char* p = sqlite3_serialize(db_, "main", &n, 0);
    std::string o = p ? std::string(reinterpret_cast<const char*>(p), size_t(n)) : std::string();
    sqlite3_free(p);
    return o;
}
uint64_t Storage::hash() {
    flush(nullptr);
    std::lock_guard g(mu_);
    uint64_t h = 1469598103934665603ull;
    auto add = [&](const void* d, size_t n) { const auto* p = static_cast<const unsigned char*>(d); for (size_t i = 0; i < n; ++i) h = (h ^ p[i]) * 1099511628211ull; h = (h ^ n) * 1099511628211ull; };
    std::vector<std::string> tables;
    { Stmt t(db_, "SELECT name FROM sqlite_schema WHERE type='table' ORDER BY name"); while (t.step()) tables.push_back(t.text(0)); }
    for (auto& t : tables) {
        Stmt s(db_, ("SELECT * FROM " + t).c_str());  // the names are ours
        for (bool first = true; s.step(); first = false) {
            if (first) add(t.data(), t.size());
            for (int c = 0; c < sqlite3_column_count(s.s); ++c) {
                const int type = sqlite3_column_type(s.s, c);
                if (type == SQLITE_BLOB) add(sqlite3_column_blob(s.s, c), sqlite3_column_bytes(s.s, c));
                else { const std::string x = type == SQLITE_NULL ? "" : s.text(c); add(x.data(), x.size()); }
            }
        }
    }
    return h;
}
std::unique_ptr<Storage> Storage::open(const std::string& path, bool create, const std::string* bytes, std::string* error) {
    if (error) error->clear();
    auto fail = [&](const std::string& m) { if (error) *error = m; return nullptr; };
    auto st = std::make_unique<Storage>();
    const int flags = create ? SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE : SQLITE_OPEN_READWRITE;
    if (sqlite3_open_v2(path.c_str(), &st->db_, flags | SQLITE_OPEN_FULLMUTEX, nullptr) != SQLITE_OK)
        return fail(std::string("Cells couldn't open this file: ") + (st->db_ ? sqlite3_errmsg(st->db_) : "out of memory"));
    sqlite3* db = st->db_;
    if (bytes) {
        auto* p = static_cast<unsigned char*>(sqlite3_malloc64(bytes->size()));
        if (!p) return fail("out of memory");
        std::copy(bytes->begin(), bytes->end(), p);
        if (sqlite3_deserialize(db, "main", p, sqlite3_int64(bytes->size()), sqlite3_int64(bytes->size()), SQLITE_DESERIALIZE_FREEONCLOSE | SQLITE_DESERIALIZE_RESIZEABLE) != SQLITE_OK) return fail("This isn't a Cells workbook.");
    } else if (path == ":memory:") sql(db, "PRAGMA page_size=512");
    // Files can come from anyone, so nothing stored in the database's structure gets to run.
    sqlite3_db_config(db, SQLITE_DBCONFIG_DEFENSIVE, 1, nullptr);
    sqlite3_db_config(db, SQLITE_DBCONFIG_TRUSTED_SCHEMA, 0, nullptr);
    sqlite3_db_config(db, SQLITE_DBCONFIG_ENABLE_TRIGGER, 0, nullptr);
    sqlite3_db_config(db, SQLITE_DBCONFIG_ENABLE_VIEW, 0, nullptr);
    sql(db, "PRAGMA locking_mode=EXCLUSIVE; PRAGMA journal_mode=TRUNCATE; PRAGMA secure_delete=ON; PRAGMA foreign_keys=ON;");
    if (create) {
        const std::string head = "BEGIN EXCLUSIVE; PRAGMA application_id=" + std::to_string(kAppId) + "; PRAGMA user_version=1;";
        if (!sql(db, head.c_str()) || !sql(db, kSchema) || !sql(db, "COMMIT")) return fail(std::string("Cells couldn't create this file: ") + sqlite3_errmsg(db));
    } else {
        if (!sql(db, "BEGIN IMMEDIATE; COMMIT")) {
            const int rc = sqlite3_errcode(db) & 0xFF;
            if (rc == SQLITE_BUSY) return fail("This workbook is already open in another window.");
            if (rc == SQLITE_READONLY) return fail("This file is read-only. Make a copy you can change, then open that.");
            if (rc == SQLITE_NOTADB) return fail("This isn't a Cells workbook.");
            return fail(std::string("Cells couldn't open this file: ") + sqlite3_errmsg(db));
        }
        if (pragma(db, "PRAGMA application_id") != kAppId) return fail("This isn't a Cells workbook.");
        if (pragma(db, "PRAGMA user_version") > kVersion) return fail("This workbook was made with a newer version of Cells. Update Cells to open it.");
    }
    st->thread_ = std::thread([p = st.get()] { p->run(); });
    return st;
}
Storage::~Storage() {
    if (thread_.joinable()) {
        { std::lock_guard g(mu_); stop_ = true; }
        wake_.notify_all();
        thread_.join();
    }
    sqlite3_close(db_);
}

bool Storage::load(Workbook& wb, std::vector<std::pair<CellKey, CellKey>>& spilled, std::string* error) {
    wb.nextSheet_ = 1;
    std::vector<int> styleOf(1, 0);  // file style id -> our id
    {
        Stmt s(db_, "SELECT id, json FROM style ORDER BY id");
        while (s.step()) {
            const int64_t id = s.num(0);
            if (id < 1 || id > 1000000) continue;
            if (int64_t(styleOf.size()) <= id) styleOf.resize(id + 1, 0);
            styleOf[id] = wb.internStyle(styleFromJson(s.text(1)));
        }
    }
    auto style = [&](Stmt& s, int col) { const int64_t i = s.null(col) ? 0 : s.num(col); return i > 0 && i < int64_t(styleOf.size()) ? styleOf[i] : 0; };
    {
        Stmt s(db_, "SELECT id, name, freeze_rows, freeze_cols FROM tab WHERE kind='sheet' ORDER BY position, id");
        while (s.step()) {
            const int64_t id = s.num(0);
            if (id < 1 || id > 1000000) continue;
            auto sh = std::make_shared<Sheet>();
            sh->id = int(id);
            sh->name = s.text(1);
            if (!validSheetName(sh->name) || wb.sheetByName(sh->name)) sh->name = wb.uniqueName("Sheet");
            sh->freezeRows = int(std::clamp<int64_t>(s.num(2), 0, 100));
            sh->freezeCols = int(std::clamp<int64_t>(s.num(3), 0, 100));
            wb.sheets_[sh->id] = sh;
            wb.order_.push_back(sh->id);
            wb.nextSheet_ = std::max(wb.nextSheet_, sh->id + 1);
        }
    }
    {
        Stmt s(db_, "SELECT value FROM meta WHERE key='next_sheet'");
        if (s.step()) wb.nextSheet_ = std::max(wb.nextSheet_, std::clamp(std::atoi(s.text(0).c_str()), 1, 1000001));
    }
    {
        Stmt s(db_, (std::string("SELECT sheet_id, axis, idx, size, style_id, ") + (hasTitles(db_) ? "title" : "NULL") + ", " + (hasAbouts(db_) ? "about" : "NULL") + " FROM axis").c_str());
        while (s.step()) {
            const auto i = wb.sheets_.find(int(s.num(0)));
            const bool row = s.text(1) == "row";
            const int64_t k = s.num(2);
            if (i == wb.sheets_.end() || k < 0 || k >= (row ? kMaxRows : kMaxCols)) continue;
            Sheet& sh = *i->second;
            if (!s.null(3)) (row ? sh.rowSize : sh.colSize)[int(k)] = int(std::clamp<int64_t>(s.num(3), 0, 2000));
            if (const int st = style(s, 4)) (row ? sh.rowStyle : sh.colStyle)[int(k)] = st;
            if (!row && !s.null(5)) if (const std::string t = s.text(5); !t.empty()) sh.colTitle[int(k)] = t.substr(0, 1000);
            if (!row && !s.null(6)) if (const std::string t = cleanAbout(s.text(6)); !t.empty()) sh.colAbout[int(k)] = t;
        }
    }
    std::map<int, int> old;  // rows of names on top, in files from before 0.11
    if (hasViews(db_)) {
        Stmt s(db_, "SELECT sheet_id, header_rows, match FROM view");
        while (s.step()) if (const auto i = wb.sheets_.find(int(s.num(0))); i != wb.sheets_.end()) {
            old[i->first] = int(std::clamp<int64_t>(s.num(1), 0, 100));
            i->second->view.all = s.text(2) != "any";
        }
        std::map<std::pair<int, int64_t>, size_t> sets;  // sheet and seq of a set of conditions -> its place
        Stmt q(db_, "SELECT sheet_id, seq, kind, parent, col, op, value FROM view_rule ORDER BY sheet_id, seq");
        while (q.step()) {
            const auto i = wb.sheets_.find(int(q.num(0)));
            if (i == wb.sheets_.end()) continue;
            View& v = i->second->view;
            const std::string kind = q.text(2), op = q.text(5);
            const int64_t col = q.num(4);
            if (kind == "set") { sets[{i->first, q.num(1)}] = v.sets.size(); v.sets.push_back({op != "any", {}}); continue; }
            if (col < 0 || col >= kMaxCols) continue;
            if (kind == "group") { if (v.groupBy.size() < kMaxGroupBy) v.groupBy.push_back({int(col), op == "desc"}); continue; }
            if (kind == "sort") { if (v.sortBy.size() < kMaxSortBy) v.sortBy.push_back({int(col), op == "desc"}); continue; }
            if (kind == "color") {
                if (op.size() == 7 && op[0] == '#' && op.find_first_not_of("0123456789abcdef", 1) == op.npos) v.setColor(int(col), q.text(6), int(std::strtol(op.c_str() + 1, nullptr, 16)));
                continue;
            }
            if (kind == "summary") { if (Calc c; calcFromName(op, c)) v.setSummary(int(col), c); continue; }
            if (kind == "summary_row") { v.summaryRow = op != "off"; continue; }
            Condition c{int(col), Match::Is, q.text(6)};
            if (kind != "condition" || !matchFromName(op, c.op)) continue;
            if (q.null(3)) v.conditions.push_back(c);
            else if (const auto p = sets.find({i->first, q.num(3)}); p != sets.end()) v.sets[p->second].conditions.push_back(c);
        }
        for (auto& [id, sh] : wb.sheets_) if (sh->view.empty()) sh->view.all = true;
    }
    if (hasSyncs(db_)) {
        Stmt s(db_, "SELECT sheet_id, json FROM sheet_source WHERE kind='excel'"), c(db_, "SELECT sheet_id, col, name FROM source_column");
        while (s.step()) if (const auto i = wb.sheets_.find(int(s.num(0))); i != wb.sheets_.end()) i->second->sync.setSettings(s.text(1));
        while (c.step()) if (const auto i = wb.sheets_.find(int(c.num(0))); i != wb.sheets_.end() && i->second->sync.on() && c.num(1) >= 0 && c.num(1) < kMaxCols) i->second->sync.cols[int(c.num(1))] = c.text(2);
    }
    std::map<std::pair<int, int>, Rules> formRules;  // by sheet and column
    if (hasForms(db_)) {
        auto flag = [](std::map<std::string, std::string>& m, const char* k, bool& v) { if (const auto i = m.find(k); i != m.end()) v = i->second == "true"; };
        std::map<std::pair<int, int64_t>, size_t> at;  // sheet and seq of a form -> its place
        Stmt s(db_, "SELECT sheet_id, seq, json, cover, logo FROM form ORDER BY sheet_id, seq");
        while (s.step()) {
            const auto i = wb.sheets_.find(int(s.num(0)));
            if (i == wb.sheets_.end() || i->second->forms.size() >= size_t(kMaxForms)) continue;
            auto m = parseFlatJson(s.text(2));
            Form f;
            if (!m["name"].empty()) f.name = m["name"].substr(0, 200);
            f.title = m["title"]; f.about = m["about"]; f.button = m["button"]; f.thanks = m["thanks"];  // files from before 0.23 can hold more settings, which are gone
            auto picture = [&](int c) -> Picture {
                const int n = sqlite3_column_bytes(s.s, c);
                const void* p = sqlite3_column_blob(s.s, c);
                return p && n > 0 && size_t(n) <= kMaxPicture ? std::make_shared<const std::string>(static_cast<const char*>(p), n) : nullptr;
            };
            f.cover = picture(3); f.logo = picture(4);
            at[{i->first, s.num(1)}] = i->second->forms.size();
            i->second->forms.push_back(std::move(f));
        }
        auto formAt = [&](int64_t sheet, int64_t seq) -> Form* { const auto i = at.find({int(sheet), seq}); return i == at.end() ? nullptr : &wb.sheets_.at(int(sheet))->forms[i->second]; };
        std::map<std::tuple<int, int64_t, int64_t>, size_t> places;
        Stmt q(db_, "SELECT sheet_id, form, seq, kind, col, json FROM form_item ORDER BY sheet_id, form, seq");
        while (q.step()) {
            Form* f = formAt(q.num(0), q.num(1));
            FormItem x;
            x.section = q.text(3) == "section";
            if (!f || f->items.size() >= size_t(kMaxFormItems) || (!x.section && (q.text(3) != "question" || q.null(4) || q.num(4) < 0 || q.num(4) >= kMaxCols))) continue;
            if (!x.section) x.col = int(q.num(4));
            auto m = parseFlatJson(q.text(5));
            x.title = m["title"]; x.help = m["help"]; x.start = m["start"];
            flag(m, "beside", x.beside); flag(m, "list", x.list); flag(m, "locked", x.locked);
            flag(m, "adding", x.adding); flag(m, "side", x.side);
            if (m.count("size")) x.size = std::clamp(std::atoi(m["size"].c_str()), 0, 2);
            if (m.count("color")) x.color = std::clamp(std::atoi(m["color"].c_str()), -1, 0xFFFFFF);
            if (!x.section && !hasRules(db_) && (m.count("required") || m.count("check") || !m["least"].empty() || !m["most"].empty())) {
                Rules& r = formRules.try_emplace({int(q.num(0)), x.col}, Rules{false, true, {}, {}, {}}).first->second;
                r.required = r.required || m["required"] == "true";
                r.loose = r.loose && m["check"] == "false";
                if (r.least.empty()) r.least = m["least"];
                if (r.most.empty()) r.most = m["most"];
            }
            places[{int(q.num(0)), q.num(1), q.num(2)}] = f->items.size();
            f->items.push_back(std::move(x));
        }
        std::map<std::tuple<int, int64_t, int64_t, int64_t>, size_t> sets;
        Stmt r(db_, "SELECT sheet_id, form, item, seq, kind, parent, col, op, value FROM form_rule ORDER BY sheet_id, form, item, seq");
        while (r.step()) {
            Form* f = formAt(r.num(0), r.num(1));
            const auto p = places.find({int(r.num(0)), r.num(1), r.num(2)});
            if (!f || p == places.end()) continue;
            FormItem& x = f->items[p->second];
            const std::string kind = r.text(4), op = r.text(7);
            if (kind == "option") { if (x.only.size() < 1000) x.only.push_back(r.text(8)); continue; }
            if (kind == "any") { x.when.all = false; continue; }
            if (kind == "set") { sets[{int(r.num(0)), r.num(1), r.num(2), r.num(3)}] = x.when.sets.size(); x.when.sets.push_back({op != "any", {}}); continue; }
            Condition c{int(r.num(6)), Match::Is, r.text(8)};
            if (kind != "condition" || r.num(6) < 0 || r.num(6) >= kMaxCols || !matchFromName(op, c.op)) continue;
            if (r.null(5)) x.when.conditions.push_back(c);
            else if (const auto g = sets.find({int(r.num(0)), r.num(1), r.num(2), r.num(5)}); g != sets.end()) x.when.sets[g->second].conditions.push_back(c);
        }
    }
    if (hasReports(db_)) {
        Reports& all = wb.reports_;
        auto id = [](int64_t n) { return n > 0 && n < 1000000000; };
        Stmt f(db_, "SELECT id, sheet_id, name, formula, format FROM report_field ORDER BY seq, id");
        while (f.step()) if (id(f.num(0)) && id(f.num(1)) && all.fields.size() < size_t(kMaxCalcFields)) all.fields.push_back({int(f.num(0)), int(f.num(1)), f.text(2).substr(0, 1000), f.text(3).substr(0, 20000), f.text(4).substr(0, 255)});
        Stmt r(db_, "SELECT id, sheet_id, json FROM report ORDER BY seq, id");
        std::map<int64_t, size_t> at;
        while (r.step()) if (id(r.num(0)) && all.sheets.size() < size_t(kMaxReports)) {
            auto m = parseFlatJson(r.text(2));
            Report x;
            x.id = int(r.num(0)); x.sheet = int(std::clamp<int64_t>(r.num(1), 0, 1000000000)); x.name = m["name"]; x.about = m["about"]; x.target = m["target"];
            markFromName(m["mark"], x.mark);
            x.stack = Stack(std::clamp(std::atoi(m["stack"].c_str()), 0, kStacks - 1));
            x.numbers = m["numbers"] != "false"; x.tone = std::atoi(m["tone"].c_str());
            at[r.num(0)] = all.sheets.size();
            all.sheets.push_back(std::move(x));
        }
        Stmt p(db_, "SELECT report_id, shelf, col, field, json FROM report_pill ORDER BY report_id, shelf, seq");
        while (p.step()) {
            const auto i = at.find(p.num(0));
            if (i == at.end()) continue;
            Report& to = all.sheets[i->second];
            auto m = parseFlatJson(p.text(4));
            auto num = [&](const char* k, int most) { return std::clamp(std::atoi(m[k].c_str()), 0, most); };
            Pill x;
            x.col = p.null(2) ? -1 : int(std::clamp<int64_t>(p.num(2), -1, kMaxCols));
            x.field = p.null(3) ? 0 : int(std::clamp<int64_t>(p.num(3), 0, 1000000000));
            x.total = m["total"] == "true"; x.ranges = m["ranges"] == "true";
            calcFromName(m["calc"], x.calc);
            x.step = DateStep(num("step", kDateSteps - 1)); x.order = ChartOrder(num("order", kChartOrders - 1)); x.most = num("most", 1000);
            for (int s = 0; s < kShelves; ++s) if (p.text(1) == shelfName(Shelf(s))) {
                if (auto* l = to.pills(Shelf(s))) { l->push_back(x); break; }
                ReportFilter f;
                f.field = x; f.exclude = m["exclude"] == "true"; f.shown = m["shown"] == "true"; f.least = m["least"]; f.most = m["largest"];
                const std::string v = m["values"];
                for (size_t a = 0, e; (e = v.find('\n', a)) != v.npos; a = e + 1) f.values.push_back(v.substr(a, e - a));
                to.filters.push_back(std::move(f));
            }
        }
        all.tidy();
    }
    std::map<int, int> columns;  // of fields, on pages that don't have lines yet
    if (hasFaces(db_)) {
        std::map<int64_t, size_t> places;
        Stmt s(db_, "SELECT id, name FROM interface ORDER BY seq, id");
        while (s.step()) if (s.num(0) > 0 && s.num(0) < 1000000000 && wb.faces_.size() < size_t(kMaxInterfaces)) { places[s.num(0)] = wb.faces_.size(); wb.faces_.push_back({int(s.num(0)), s.text(1), {}}); }
        std::map<int64_t, std::pair<size_t, size_t>> at;
        Stmt q(db_, "SELECT id, interface_id, kind, sheet_id, json, cover, logo FROM interface_page ORDER BY interface_id, seq, id");
        while (q.step()) {
            const auto i = places.find(q.num(1));
            Page p;
            if (i == places.end() || q.num(0) < 1 || q.num(0) >= 1000000000 || !pageKindFromName(q.text(2), p.kind)) continue;
            auto& to = wb.faces_[i->second].pages;
            if (to.size() >= size_t(kMaxPages)) continue;
            p.id = int(q.num(0));
            p.sheet = int(std::clamp<int64_t>(q.num(3), 0, 1000001));
            auto m = parseFlatJson(q.text(4));
            auto num = [&](const char* k, int& v) { if (const auto x = m.find(k); x != m.end()) v = std::atoi(x->second.c_str()); };
            auto flag = [&](const char* k, bool& v) { if (const auto x = m.find(k); x != m.end()) v = x->second == "true"; };
            p.name = m["name"].substr(0, 1000); p.about = m["about"];
            int span = 0;
            flag("hidden", p.hidden); num("sort", p.sortCol); flag("descending", p.descending); num("date", p.dateCol); num("end", p.endCol); num("span", span); num("color", p.colorCol); num("size", p.size);
            if (int n = 1; !m.count("lines")) { num("columns", n); if (n > 1 && p.kind == PageKind::Details) columns[p.id] = std::min(n, 3); }  // from before 0.25
            num("under", p.underCol); flag("opens", p.opens); num("details", p.details); flag("edits", p.edits); flag("adds", p.adds); flag("searches", p.searches);
            p.span = Span(std::clamp(span, 0, kSpans - 1));
            const std::string filters = m["filters"];
            for (size_t a = 0, e; (e = filters.find('\n', a)) != filters.npos && p.filters.size() < size_t(kMaxBoardFilters); a = e + 1) p.filters.push_back(readBoardFilter(filters.substr(a, e - a)));
            auto picture = [&](int c) -> Picture {
                const int n = sqlite3_column_bytes(q.s, c);
                const void* d = sqlite3_column_blob(q.s, c);
                return d && n > 0 && size_t(n) <= kMaxPicture ? std::make_shared<const std::string>(static_cast<const char*>(d), n) : nullptr;
            };
            p.cover = picture(5); p.logo = picture(6);
            at[q.num(0)] = {i->second, to.size()};
            to.push_back(std::move(p));
        }
        auto pageAt = [&](int64_t id) -> Page* { const auto i = at.find(id); return i == at.end() ? nullptr : &wb.faces_[i->second.first].pages[i->second.second]; };
        std::map<std::pair<int64_t, int64_t>, size_t> plots;  // items with conditions, by page and seq
        Stmt x(db_, "SELECT page_id, kind, col, link, json, seq FROM interface_item ORDER BY page_id, seq");
        while (x.step()) {
            Page* p = pageAt(x.num(0));
            const auto kind = std::find(kItemNames, kItemNames + kItemTypes, x.text(1));
            if (!p || kind == kItemNames + kItemTypes || p->items.size() >= size_t(kMaxPageItems)) continue;
            PageItem i;
            i.type = PageItem::Type(kind - kItemNames);
            i.col = int(std::clamp<int64_t>(x.num(2), -1, kMaxCols));
            i.page = i.type == PageItem::PageLink ? int(std::clamp<int64_t>(x.num(3), 0, 1000000000)) : 0;
            auto m = parseFlatJson(x.text(4));
            if (i.type == PageItem::Plot) { i.chart.sheet = int(std::clamp<int64_t>(x.num(3), 0, 1000001)); readChart(m, i.chart); plots[{x.num(0), x.num(5)}] = p->items.size(); }
            if (i.type == PageItem::Show) { i.report = int(std::clamp<int64_t>(x.num(3), 0, 1000000000)); i.wide = std::atoi(m["wide"].c_str()); i.tall = std::atoi(m["tall"].c_str()); }
            i.title = m["title"]; i.text = m["text"]; i.url = m["url"]; i.side = m["side"] == "true";
            if (i.heads() && m.count("color")) i.color = std::clamp(std::atoi(m["color"].c_str()), -1, 0xFFFFFF);
            i.beside = m["beside"] == "true"; i.locked = m["locked"] == "true";
            if (m.count("size")) i.size = std::atoi(m["size"].c_str());
            if (i.type == PageItem::Field || i.type == PageItem::Section) plots[{x.num(0), x.num(5)}] = p->items.size();
            p->items.push_back(std::move(i));
        }
        std::map<std::pair<View*, int64_t>, size_t> sets;
        auto rule = [&](View& v, Stmt& r) {  // page, item, seq, kind, parent, col, op, value
            const std::string kind = r.text(3), op = r.text(6);
            if (kind == "any") { v.all = false; return; }
            if (kind == "set") { sets[{&v, r.num(2)}] = v.sets.size(); v.sets.push_back({op != "any", {}}); return; }
            Condition c{int(r.num(5)), Match::Is, r.text(7)};
            if (kind != "condition" || r.num(5) < 0 || r.num(5) >= kMaxCols || !matchFromName(op, c.op)) return;
            if (r.null(4)) v.conditions.push_back(c);
            else if (const auto g = sets.find({&v, r.num(4)}); g != sets.end()) v.sets[g->second].conditions.push_back(c);
        };
        Stmt r(db_, "SELECT page_id, 0, seq, kind, parent, col, op, value FROM interface_rule ORDER BY page_id, seq");
        while (r.step()) if (Page* p = pageAt(r.num(0))) rule(p->filter, r);
        if (hasChartRules(db_)) {
            Stmt q2(db_, "SELECT page_id, item, seq, kind, parent, col, op, value FROM interface_item_rule ORDER BY page_id, item, seq");
            while (q2.step()) if (const auto i = plots.find({q2.num(0), q2.num(1)}); i != plots.end()) { PageItem& x = pageAt(q2.num(0))->items[i->second]; rule(x.type == PageItem::Plot ? x.chart.filter : x.when, q2); }
        }
        tidyInterfaces(wb.faces_);
    }
    if (hasPrimary(db_)) {
        Stmt s(db_, "SELECT id, primary_col FROM tab WHERE primary_col IS NOT NULL");
        while (s.step()) if (const auto i = wb.sheets_.find(int(s.num(0))); i != wb.sheets_.end()) i->second->primary = int(std::clamp<int64_t>(s.num(1), 0, kMaxCols - 1));
    }
    if (hasTypes(db_)) {
        Stmt s(db_, hasRules(db_) ? "SELECT sheet_id, col, kind, header_rows, format, rules FROM column_type" : "SELECT sheet_id, col, kind, header_rows, format, NULL FROM column_type");
        while (s.step()) {
            const auto i = wb.sheets_.find(int(s.num(0)));
            const int64_t c = s.num(1);
            ColumnType t;
            if (i == wb.sheets_.end() || c < 0 || c >= kMaxCols || !kindFromName(s.text(2), t.kind)) continue;
            if (!s.null(5)) t.setRules(parseFlatJson(s.text(5)));
            if (t.kind == Kind::Any && t.rules.empty()) continue;
            { int& n = old[i->first]; n = std::max(n, int(std::clamp<int64_t>(s.num(3), 0, 100))); }
            t.setSettings(s.text(4).substr(0, 255));
            i->second->colType[int(c)] = t;
        }
        Stmt o(db_, "SELECT sheet_id, col, name, color FROM column_option ORDER BY sheet_id, col, seq");
        while (o.step()) if (const auto i = wb.sheets_.find(int(o.num(0))); i != wb.sheets_.end())
            if (const auto t = i->second->colType.find(int(o.num(1))); t != i->second->colType.end() && t->second.options.size() < 1000) t->second.options.push_back({o.text(2), int(o.num(3) & 0xFFFFFF)});
        for (auto& [id, sh] : wb.sheets_) for (auto& [c, t] : sh->colType) t.tidy();
    }
    for (auto& f : wb.faces_) for (auto& p : f.pages) if (const auto n = columns.find(p.id); n != columns.end()) pairFields(wb, p, n->second);
    {
        Stmt s(db_, hasRich(db_) ? "SELECT sheet_id, row, col, type, value, formula, style_id, rich FROM cell ORDER BY sheet_id, row, col"
                                 : "SELECT sheet_id, row, col, type, value, formula, style_id, NULL FROM cell ORDER BY sheet_id, row, col");
        Sheet* sh = nullptr;
        int64_t cur = -1;
        while (s.step()) {
            if (s.num(0) != cur) {
                cur = s.num(0);
                const auto i = wb.sheets_.find(int(cur));
                sh = i == wb.sheets_.end() ? nullptr : i->second.get();
            }
            const int64_t r = s.num(1), c = s.num(2);
            if (!sh || r < 0 || r >= kMaxRows || c < 0 || c >= kMaxCols) continue;
            Cell x;
            const std::string t = s.text(3);
            if (t == "number") x.value = Value::number(sqlite3_column_double(s.s, 4));
            else if (t == "text") x.value = Value::text(s.text(4));
            else if (t == "bool") x.value = Value::boolean(s.num(4) != 0);
            else if (t == "error") {
                const std::string e = s.text(4);
                const size_t nl = e.find('\n');
                Err k = Err::Value;
                errFromText(e.substr(0, nl), k);
                x.value = Value::error(k, nl == e.npos ? "" : e.substr(nl + 1));
            }
            if (const std::string f = s.text(5); !f.empty() && f[0] == '^') {  // "^row,column" of the formula that fills it
                int br = -1, bc = -1;
                x.spilled = std::sscanf(f.c_str(), "^%d,%d", &br, &bc) == 2 && br >= 0 && br < kMaxRows && bc >= 0 && bc < kMaxCols;
                if (x.spilled) spilled.emplace_back(key(int(cur), int(r), int(c)), key(int(cur), br, bc));
            } else if (!s.null(5)) {
                x.formula = parseFormula(s.text(5), {}, true).expr;
                if (!x.formula) { x.value = Value::error(Err::Name, "Cells couldn't read this formula"); x.formula = refError(); }
            }
            x.style = style(s, 6);
            if (!s.null(7) && x.value.isText()) if (std::string t = s.text(7); richToPlain(t) == x.value.str()) x.rich = std::make_shared<const std::string>(std::move(t));
            sh->set(int(r), int(c), std::move(x));
        }
    }
    {
        Stmt s(db_, "SELECT id, name, source FROM script ORDER BY id");
        while (s.step()) {
            wb.scripts_.push_back({int(s.num(0)), s.text(1), s.text(2)});
            wb.nextScript_ = std::max(wb.nextScript_, int(s.num(0)) + 1);
        }
    }
    if (const int rc = sqlite3_errcode(db_); rc != SQLITE_OK && rc != SQLITE_DONE && rc != SQLITE_ROW) {
        if (error) *error = std::string("This workbook is damaged: ") + sqlite3_errmsg(db_);
        return false;
    }
    if (wb.order_.empty()) { if (error) *error = "This workbook has no sheets."; return false; }
    {
        Stmt s(db_, "SELECT value FROM meta WHERE key='name_rows'");
        savedNames_.reset();
        if (s.step()) {
            savedNames_ = s.text(0);
            const char* p = savedNames_->c_str();
            for (int id = 0, n = 0, len = 0; std::sscanf(p, "%d:%d%n", &id, &n, &len) == 2; p += len) if (const auto i = wb.sheets_.find(id); i != wb.sheets_.end()) i->second->nameRows = std::clamp(n, 0, 100);
        } else for (auto& [id, sh] : wb.sheets_) sh->nameRows = sh->view.empty() && sh->colType.empty() ? guessNames(wb, id).rows : old[id];
    }
    wb.noLogs_ = !hasLogs(db_);
    if (!wb.noLogs_) {
        std::unordered_map<std::string, RowLog::Name> names;
        auto name = [&](const std::string& n) -> RowLog::Name { if (n.empty()) return nullptr; auto& p = names[n]; if (!p) p = std::make_shared<const std::string>(n); return p; };
        Stmt s(db_, "SELECT sheet_id, row, created, created_by, changed, changed_by FROM row_log");
        while (s.step()) if (const auto i = wb.sheets_.find(int(s.num(0))); i != wb.sheets_.end() && s.num(1) >= 0 && s.num(1) < kMaxRows) i->second->setLog(int(s.num(1)), {s.num(2), s.num(4), name(s.text(3)), name(s.text(5))});
    }
    // Style ids in memory follow their order in the file. If they don't match, write them again.
    bool same = true;
    for (size_t i = 0; i < styleOf.size(); ++i) same = same && styleOf[i] == int(i);
    // Rules that questions of forms had belong to the columns now
    std::vector<int> moved;
    for (auto& [at, r] : formRules) {
        Sheet& s = *wb.sheets_.at(at.first);
        const auto i = s.colType.find(at.second);
        ColumnType t = i == s.colType.end() ? ColumnType() : i->second;
        if (t.kind == Kind::Any && !(r.least.empty() && r.most.empty())) {
            const ColumnKind k = columnKind(wb, at.first, at.second);
            if (k == ColumnKind::Date || k == ColumnKind::Text) t = wb.suggestType(at.first, at.second, k == ColumnKind::Date ? Kind::Date : Kind::Text);
        }
        t.rules = r;
        t.tidy();
        for (auto* l : {&t.rules.least, &t.rules.most}) if (!t.limit(*l)) l->clear();
        if (t == ColumnType()) continue;
        s.colType[at.second] = t;
        moved.push_back(at.first);
    }
    remember(wb);
    for (int id : moved) { auto e = std::make_shared<Sheet>(*saved_.at(id)); e->primary = -1; saved_[id] = e; }  // so that the next save writes them
    if (!same) {
        savedStyles_ = 1;
        for (auto& [id, sh] : saved_) { auto e = std::make_shared<Sheet>(); e->id = id; e->name = sh->name; sh = e; }
    }
    return true;
}

void Storage::remember(const Workbook& wb) {
    saved_.clear();
    for (auto& [id, s] : wb.sheets_) saved_[id] = std::make_shared<Sheet>(*s);
    savedOrder_ = wb.order_;
    savedScripts_ = wb.scripts_;
    savedFaces_ = wb.faces_;
    savedReports_ = wb.reports_;
    savedStyles_ = wb.styles_.size();
}

// "sheet:rows" for each sheet that has some
std::string Storage::nameRows(const Workbook& wb) {
    std::string o;
    for (int id : wb.order_) if (const int n = wb.sheets_.at(id)->nameRows) o += (o.empty() ? "" : " ") + std::to_string(id) + ":" + std::to_string(n);
    return o;
}
void Storage::save(const Workbook& wb) {
    Job j;
    for (size_t i = savedStyles_; i < wb.styles_.size(); ++i) j.styles.emplace_back(int(i), styleToJson(wb.styles_[i]));
    for (auto& [id, s] : saved_) if (!wb.sheets_.count(id)) j.removed.push_back(id);
    static const Sheet none;
    for (auto& [id, s] : wb.sheets_) {
        const auto old = saved_.find(id);
        const Sheet& before = old == saved_.end() ? none : *old->second;
        Sheet::diff(before, *s, [&, id = id](int r, int c, const Cell&, const Cell& now) { j.cells.push_back({id, r, c, now, now.spilled ? wb.filledBy(id, r, c).value_or(0) : 0}); });
        Sheet::diffLogs(before, *s, [&, id = id](int r, const RowLog& l) { j.logs.emplace_back(id, r, l); });
        if (s->newLocks(before)) j.scrub = true;
        if (!before.sameLayout(*s)) j.layouts.push_back(std::make_shared<Sheet>(*s));
        if (!(before.forms == s->forms)) j.forms.push_back(std::make_shared<Sheet>(*s));
    }
    bool tabs = wb.order_ != savedOrder_;
    for (int id : wb.order_) {
        const auto old = saved_.find(id);
        const Sheet& s = *wb.sheets_.at(id);
        tabs = tabs || old == saved_.end() || old->second->name != s.name || old->second->freezeRows != s.freezeRows || old->second->freezeCols != s.freezeCols;
    }
    if (tabs) {
        int pos = 0;
        for (int id : wb.order_) { const Sheet& s = *wb.sheets_.at(id); j.tabs.emplace_back(id, s.name, pos++, s.freezeRows, s.freezeCols); }
    }
    if (wb.scripts_ != savedScripts_) { j.scripts = true; j.scriptRows = wb.scripts_; }
    if (const std::string n = nameRows(wb); savedNames_ != n) j.names = n;
    if (!(wb.faces_ == savedFaces_)) {
        j.faces = wb.faces_;
        for (auto& f : wb.faces_) for (auto& p : f.pages) if (const Page* was = findPage(savedFaces_, p.id); !was || !(*was == p)) j.pages.push_back(p.id);
    }
    if (!(wb.reports_ == savedReports_)) j.reports = wb.reports_;
    if (!j.faces && !j.reports && j.cells.empty() && j.layouts.empty() && !tabs && j.removed.empty() && j.styles.empty() && !j.scripts && j.logs.empty()) return;
    remember(wb);
    { std::lock_guard g(mu_); jobs_.push_back(std::move(j)); }
    wake_.notify_all();
}

void Storage::run() {
    std::unique_lock l(mu_);
    for (;;) {
        wake_.wait(l, [&] { return stop_ || !jobs_.empty(); });
        if (jobs_.empty()) return;
        working_ = true;
        const Job& j = jobs_.front();  // stays queued until it is safely written
        l.unlock();
        std::string e;
        const bool ok = write(j, e);
        l.lock();
        error_ = e;
        working_ = false;
        if (ok) { jobs_.pop_front(); if (jobs_.empty()) idle_.notify_all(); }
        else {
            idle_.notify_all();
            if (stop_) return;
            wake_.wait_for(l, std::chrono::seconds(3), [&] { return stop_; });  // a full disk, perhaps: try again
        }
    }
}

bool Storage::write(const Job& j, std::string& error) {
    auto fail = [&] { error = sqlite3_errmsg(db_); if (error == "not an error") error = "couldn't write to the file"; sql(db_, "ROLLBACK"); return false; };
    if (!sql(db_, "BEGIN IMMEDIATE")) return fail();
    if (!j.styles.empty()) {
        Stmt s(db_, "INSERT OR REPLACE INTO style (id, json) VALUES (?, ?)");
        for (auto& [id, js] : j.styles) { s.bind(1, id); s.bind(2, js); if (!s.exec()) return fail(); }
    }
    for (int id : j.removed) { Stmt s(db_, "DELETE FROM tab WHERE id=?"); s.bind(1, id); if (!s.exec()) return fail(); }
    if (!j.tabs.empty()) {
        Stmt s(db_, "INSERT INTO tab (id, kind, name, position, freeze_rows, freeze_cols) VALUES (?, 'sheet', ?, ?, ?, ?) "
                    "ON CONFLICT (id) DO UPDATE SET name=excluded.name, position=excluded.position, freeze_rows=excluded.freeze_rows, freeze_cols=excluded.freeze_cols");
        int next = 0;
        for (auto& [id, name, pos, fr, fc] : j.tabs) {
            s.bind(1, id); s.bind(2, name); sqlite3_bind_double(s.s, 3, pos); s.bind(4, fr); s.bind(5, fc);
            if (!s.exec()) return fail();
            next = std::max(next, id + 1);
        }
        // Ids of deleted sheets are never used again, so old references can't point at a new sheet.
        Stmt m(db_, "INSERT INTO meta VALUES ('next_sheet', ?1) ON CONFLICT (key) DO UPDATE SET value=max(CAST(value AS INTEGER), CAST(?1 AS INTEGER)) || ''");
        m.bind(1, std::to_string(next));
        if (!m.exec()) return fail();
    }
    {
        Stmt del(db_, "DELETE FROM cell WHERE sheet_id=? AND row=? AND col=?");
        bool rich = hasRich(db_);
        if (!rich && std::any_of(j.cells.begin(), j.cells.end(), [](auto& c) { return bool(c.cell.rich); })) { if (!sql(db_, "ALTER TABLE cell ADD COLUMN rich TEXT")) return fail(); rich = true; }
        Stmt ins(db_, rich ? "INSERT OR REPLACE INTO cell (sheet_id, row, col, type, value, formula, style_id, rich) VALUES (?, ?, ?, ?, ?, ?, ?, ?)"
                           : "INSERT OR REPLACE INTO cell (sheet_id, row, col, type, value, formula, style_id) VALUES (?, ?, ?, ?, ?, ?, ?)");
        for (auto& c : j.cells) {
            Stmt& s = c.cell.empty() ? del : ins;
            s.bind(1, c.sheet); s.bind(2, c.row); s.bind(3, c.col);
            if (!c.cell.empty()) {
                static const char* const names[] = {"blank", "number", "text", "bool", "error"};
                const Value& v = c.cell.value;
                sqlite3_bind_text(s.s, 4, names[int(v.type())], -1, SQLITE_STATIC);
                if (v.isNumber()) sqlite3_bind_double(s.s, 5, v.num());
                else if (v.isText()) s.bind(5, v.str());
                else if (v.isBool()) s.bind(5, int64_t(v.boolean()));
                else if (v.isError()) s.bind(5, std::string(errText(v.err())) + (v.str().empty() ? "" : "\n" + v.str()));
                if (c.by) s.bind(6, "^" + std::to_string(keyRow(c.by)) + "," + std::to_string(keyCol(c.by)));
                if (c.cell.formula) s.bind(6, printFormula(c.cell.formula, {}, true));
                if (c.cell.style) s.bind(7, c.cell.style);
                if (c.cell.rich) s.bind(8, *c.cell.rich);
            }
            if (!s.exec()) return fail();
        }
    }
    if (!sql(db_, kLogs)) return fail();
    {
        Stmt del(db_, "DELETE FROM row_log WHERE sheet_id=? AND row=?"), ins(db_, "INSERT OR REPLACE INTO row_log (sheet_id, row, created, created_by, changed, changed_by) VALUES (?, ?, ?, ?, ?, ?)");
        for (auto& [sheet, row, l] : j.logs) {
            Stmt& s = l.empty() ? del : ins;
            s.bind(1, sheet); s.bind(2, row);
            if (!l.empty()) { if (l.made) s.bind(3, l.made); if (l.by) s.bind(4, *l.by); if (l.changed) s.bind(5, l.changed); if (l.changedBy) s.bind(6, *l.changedBy); }
            if (!s.exec()) return fail();
        }
    }
    if (!j.layouts.empty() && !hasTitles(db_) && !sql(db_, "ALTER TABLE axis ADD COLUMN title TEXT")) return fail();
    bool abouts = hasAbouts(db_);
    if (!abouts && std::any_of(j.layouts.begin(), j.layouts.end(), [](auto& sh) { return !sh->colAbout.empty(); })) { if (!sql(db_, "ALTER TABLE axis ADD COLUMN about TEXT")) return fail(); abouts = true; }
    for (auto& sh : j.layouts) {
        Stmt d(db_, "DELETE FROM axis WHERE sheet_id=?");
        d.bind(1, sh->id);
        if (!d.exec()) return fail();
        Stmt s(db_, abouts ? "INSERT INTO axis (sheet_id, axis, idx, size, style_id, title, about) VALUES (?, ?, ?, ?, ?, ?, ?)" : "INSERT INTO axis (sheet_id, axis, idx, size, style_id, title) VALUES (?, ?, ?, ?, ?, ?)");
        for (int k = 0; k < 2; ++k) {
            const auto &sizes = k ? sh->colSize : sh->rowSize, &styles = k ? sh->colStyle : sh->rowStyle;
            std::map<int, std::pair<int, int>> m;
            for (auto [i, v] : sizes) m[i] = {v, 0};
            for (auto [i, v] : styles) { auto [it, fresh] = m.try_emplace(i, -1, 0); it->second.second = v; }
            if (k) for (auto& [i, t] : sh->colTitle) m.try_emplace(i, -1, 0);
            if (k) for (auto& [i, t] : sh->colAbout) m.try_emplace(i, -1, 0);
            for (auto& [i, v] : m) {
                s.bind(1, sh->id); s.bind(2, std::string(k ? "col" : "row")); s.bind(3, i);
                if (v.first >= 0) s.bind(4, v.first);
                if (v.second) s.bind(5, v.second);
                if (k) if (const auto t = sh->colTitle.find(i); t != sh->colTitle.end()) s.bind(6, t->second);
                if (k && abouts) if (const auto t = sh->colAbout.find(i); t != sh->colAbout.end()) s.bind(7, t->second);
                if (!s.exec()) return fail();
            }
        }
    }
    bool syncs = hasSyncs(db_);
    for (auto& sh : j.layouts) {
        if (!syncs) { if (!sh->sync.on()) continue; if (!sql(db_, kSyncs)) return fail(); syncs = true; }
        for (const char* t : {"DELETE FROM sheet_source WHERE sheet_id=?", "DELETE FROM source_column WHERE sheet_id=?"}) { Stmt d(db_, t); d.bind(1, sh->id); if (!d.exec()) return fail(); }
        if (!sh->sync.on()) continue;
        Stmt s(db_, "INSERT INTO sheet_source (sheet_id, kind, json) VALUES (?, 'excel', ?)"), c(db_, "INSERT INTO source_column (sheet_id, col, name) VALUES (?, ?, ?)");
        s.bind(1, sh->id); s.bind(2, sh->sync.settings());
        if (!s.exec()) return fail();
        for (auto& [col, name] : sh->sync.cols) { c.bind(1, sh->id); c.bind(2, col); c.bind(3, name); if (!c.exec()) return fail(); }
    }
    bool primary = hasPrimary(db_);
    for (auto& sh : j.layouts) {
        if (!primary) { if (!sh->primary) continue; if (!sql(db_, "ALTER TABLE tab ADD COLUMN primary_col INTEGER")) return fail(); primary = true; }
        Stmt s(db_, "UPDATE tab SET primary_col=? WHERE id=?");
        s.bind(1, sh->primary); s.bind(2, sh->id);
        if (!s.exec()) return fail();
    }
    bool types = hasTypes(db_), rules = hasRules(db_);
    for (auto& sh : j.layouts) {
        if (!types) { if (sh->colType.empty() && !hasForms(db_)) continue; if (!sql(db_, kTypes)) return fail(); types = true; }
        // From here on the rules that forms had don't count, so a file with forms gets the column even without rules
        if (!rules && (std::any_of(sh->colType.begin(), sh->colType.end(), [](auto& t) { return !t.second.rules.empty(); }) || hasForms(db_))) { if (!sql(db_, "ALTER TABLE column_type ADD COLUMN rules TEXT")) return fail(); rules = true; }
        for (const char* t : {"DELETE FROM column_type WHERE sheet_id=?", "DELETE FROM column_option WHERE sheet_id=?"}) { Stmt d(db_, t); d.bind(1, sh->id); if (!d.exec()) return fail(); }
        Stmt s(db_, rules ? "INSERT INTO column_type (sheet_id, col, kind, header_rows, format, rules) VALUES (?, ?, ?, ?, ?, ?)" : "INSERT INTO column_type (sheet_id, col, kind, header_rows, format) VALUES (?, ?, ?, ?, ?)");
        Stmt o(db_, "INSERT INTO column_option (sheet_id, col, seq, name, color) VALUES (?, ?, ?, ?, ?)");
        for (auto& [c, t] : sh->colType) {
            s.bind(1, sh->id); s.bind(2, c); s.bind(3, std::string(kindName(t.kind))); s.bind(4, sh->nameRows); s.bind(5, t.settings());
            if (rules) if (const std::string r = t.ruleSettings(); !r.empty()) s.bind(6, r);
            if (!s.exec()) return fail();
            for (size_t k = 0; k < t.options.size(); ++k) {
                o.bind(1, sh->id); o.bind(2, c); o.bind(3, int64_t(k)); o.bind(4, t.options[k].name); o.bind(5, t.options[k].color);
                if (!o.exec()) return fail();
            }
        }
    }
    bool views = hasViews(db_);
    for (auto& sh : j.layouts) {
        const View& v = sh->view;
        const bool nothing = v == View();
        if (!views) { if (nothing) continue; if (!sql(db_, kViews)) return fail(); views = true; }
        for (const char* t : {"DELETE FROM view WHERE sheet_id=?", "DELETE FROM view_rule WHERE sheet_id=?"}) { Stmt d(db_, t); d.bind(1, sh->id); if (!d.exec()) return fail(); }
        if (nothing) continue;
        Stmt s(db_, "INSERT INTO view (sheet_id, header_rows, match) VALUES (?, ?, ?)");
        s.bind(1, sh->id); s.bind(2, sh->nameRows); s.bind(3, std::string(v.all ? "all" : "any"));
        if (!s.exec()) return fail();
        Stmt q(db_, "INSERT INTO view_rule (sheet_id, seq, kind, parent, col, op, value) VALUES (?, ?, ?, ?, ?, ?, ?)");
        int seq = 0;
        auto put = [&](const char* kind, int parent, int col, const std::string& op, const std::string& value) {
            q.bind(1, sh->id); q.bind(2, seq++); q.bind(3, std::string(kind));
            if (parent >= 0) q.bind(4, parent);
            if (col >= 0) q.bind(5, col);
            q.bind(6, op); q.bind(7, value);
            return q.exec();
        };
        for (auto& c : v.conditions) if (!put("condition", -1, c.col, matchName(c.op), c.value)) return fail();
        for (auto& g : v.sets) {
            const int at = seq;
            if (!put("set", -1, -1, g.all ? "all" : "any", {})) return fail();
            for (auto& c : g.conditions) if (!put("condition", at, c.col, matchName(c.op), c.value)) return fail();
        }
        for (auto& g : v.groupBy) if (!put("group", -1, g.col, g.descending ? "desc" : "asc", {})) return fail();
        for (auto& g : v.sortBy) if (!put("sort", -1, g.col, g.descending ? "desc" : "asc", {})) return fail();
        for (auto& g : v.colors) { char hex[8]; std::snprintf(hex, sizeof hex, "#%06x", unsigned(g.color) & 0xFFFFFF); if (!put("color", -1, g.col, hex, g.value)) return fail(); }
        for (auto& g : v.summaries) if (!put("summary", -1, g.col, calcName(g.calc), {})) return fail();
        if (!v.summaryRow && !put("summary_row", -1, -1, "off", {})) return fail();
    }
    if (!j.forms.empty() && !hasForms(db_) && !sql(db_, kForms)) return fail();
    for (auto& sh : j.forms) {
        for (const char* t : {"DELETE FROM form WHERE sheet_id=?", "DELETE FROM form_item WHERE sheet_id=?", "DELETE FROM form_rule WHERE sheet_id=?"}) { Stmt d(db_, t); d.bind(1, sh->id); if (!d.exec()) return fail(); }
        Stmt s(db_, "INSERT INTO form (sheet_id, seq, json, cover, logo) VALUES (?, ?, ?, ?, ?)");
        Stmt q(db_, "INSERT INTO form_item (sheet_id, form, seq, kind, col, json) VALUES (?, ?, ?, ?, ?, ?)");
        Stmt r(db_, "INSERT INTO form_rule (sheet_id, form, item, seq, kind, parent, col, op, value) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)");
        for (int k = 0; k < int(sh->forms.size()); ++k) {
            const Form& f = sh->forms[k];
            s.bind(1, sh->id); s.bind(2, k); s.bind(3, formJson(f));
            if (f.cover) sqlite3_bind_blob(s.s, 4, f.cover->data(), int(f.cover->size()), SQLITE_TRANSIENT);
            if (f.logo) sqlite3_bind_blob(s.s, 5, f.logo->data(), int(f.logo->size()), SQLITE_TRANSIENT);
            if (!s.exec()) return fail();
            for (int i = 0; i < int(f.items.size()); ++i) {
                const FormItem& x = f.items[i];
                q.bind(1, sh->id); q.bind(2, k); q.bind(3, i); q.bind(4, std::string(x.section ? "section" : "question"));
                if (!x.section) q.bind(5, x.col);
                q.bind(6, itemJson(x));
                if (!q.exec()) return fail();
                int seq = 0;
                auto put = [&](const char* kind, int parent, int col, const std::string& op, const std::string& value) {
                    r.bind(1, sh->id); r.bind(2, k); r.bind(3, i); r.bind(4, seq++); r.bind(5, std::string(kind));
                    if (parent >= 0) r.bind(6, parent);
                    if (col >= 0) r.bind(7, col);
                    r.bind(8, op); r.bind(9, value);
                    return r.exec();
                };
                if (!x.when.all && !put("any", -1, -1, {}, {})) return fail();
                for (auto& o : x.only) if (!put("option", -1, -1, {}, o)) return fail();
                for (auto& c : x.when.conditions) if (!put("condition", -1, c.col, matchName(c.op), c.value)) return fail();
                for (auto& g : x.when.sets) {
                    const int parent = seq;
                    if (!put("set", -1, -1, g.all ? "all" : "any", {})) return fail();
                    for (auto& c : g.conditions) if (!put("condition", parent, c.col, matchName(c.op), c.value)) return fail();
                }
            }
        }
    }
    if (j.faces) {
        if ((!hasFaces(db_) || !hasChartRules(db_)) && !sql(db_, kFaces)) return fail();
        if (!sql(db_, "DELETE FROM interface")) return fail();
        Stmt f(db_, "INSERT INTO interface (id, seq, name) VALUES (?, ?, ?)");
        Stmt place(db_, "UPDATE interface_page SET interface_id=?, seq=? WHERE id=?");
        Stmt gone(db_, "DELETE FROM interface_page WHERE id=?");
        Stmt s(db_, "INSERT INTO interface_page (id, interface_id, seq, kind, sheet_id, json, cover, logo) VALUES (?, ?, ?, ?, ?, ?, ?, ?)");
        Stmt q(db_, "INSERT INTO interface_item (page_id, seq, kind, col, link, json) VALUES (?, ?, ?, ?, ?, ?)");
        Stmt r(db_, "INSERT INTO interface_rule (page_id, seq, kind, parent, col, op, value) VALUES (?, ?, ?, ?, ?, ?, ?)");
        Stmt h(db_, "INSERT INTO interface_item_rule (page_id, seq, kind, parent, col, op, value, item) VALUES (?, ?, ?, ?, ?, ?, ?, ?)");
        std::vector<int> old;
        { Stmt l(db_, "SELECT id FROM interface_page"); while (l.step()) old.push_back(int(l.num(0))); }
        for (int id : old) if (!findPage(*j.faces, id)) { gone.bind(1, id); if (!gone.exec()) return fail(); }
        int n = 0;
        for (auto& i : *j.faces) {
            f.bind(1, i.id); f.bind(2, n++); f.bind(3, i.name);
            if (!f.exec()) return fail();
            for (int k = 0; k < int(i.pages.size()); ++k) {
                const Page& p = i.pages[k];
                if (std::find(j.pages.begin(), j.pages.end(), p.id) == j.pages.end()) { place.bind(1, i.id); place.bind(2, k); place.bind(3, p.id); if (!place.exec()) return fail(); continue; }
                gone.bind(1, p.id);
                if (!gone.exec()) return fail();
                s.bind(1, p.id); s.bind(2, i.id); s.bind(3, k); s.bind(4, std::string(pageKindName(p.kind)));
                if (p.sheet) s.bind(5, p.sheet);
                s.bind(6, pageJson(p));
                if (p.cover) sqlite3_bind_blob(s.s, 7, p.cover->data(), int(p.cover->size()), SQLITE_TRANSIENT);
                if (p.logo) sqlite3_bind_blob(s.s, 8, p.logo->data(), int(p.logo->size()), SQLITE_TRANSIENT);
                if (!s.exec()) return fail();
                for (int m = 0; m < int(p.items.size()); ++m) {
                    const PageItem& x = p.items[m];
                    q.bind(1, p.id); q.bind(2, m); q.bind(3, std::string(kItemNames[x.type]));
                    if (x.type == PageItem::Field) q.bind(4, x.col);
                    if (x.type == PageItem::PageLink) q.bind(5, x.page);
                    if (x.type == PageItem::Plot) q.bind(5, x.chart.sheet);
                    if (x.type == PageItem::Show) q.bind(5, x.report);
                    q.bind(6, itemJson(x));
                    if (!q.exec()) return fail();
                }
                auto rules = [&](const View& v, Stmt& to, int item) {
                    int seq = 0;
                    auto put = [&](const char* kind, int parent, int col, const std::string& op, const std::string& value) {
                        to.bind(1, p.id); to.bind(2, seq++); to.bind(3, std::string(kind));
                        if (parent >= 0) to.bind(4, parent);
                        if (col >= 0) to.bind(5, col);
                        to.bind(6, op); to.bind(7, value);
                        if (item >= 0) to.bind(8, item);
                        return to.exec();
                    };
                    if (!v.all && !put("any", -1, -1, {}, {})) return false;
                    for (auto& c : v.conditions) if (!put("condition", -1, c.col, matchName(c.op), c.value)) return false;
                    for (auto& g : v.sets) {
                        const int parent = seq;
                        if (!put("set", -1, -1, g.all ? "all" : "any", {})) return false;
                        for (auto& c : g.conditions) if (!put("condition", parent, c.col, matchName(c.op), c.value)) return false;
                    }
                    return true;
                };
                if (!rules(p.filter, r, -1)) return fail();
                for (int m = 0; m < int(p.items.size()); ++m) if (const PageItem& x = p.items[m]; !rules(x.type == PageItem::Plot ? x.chart.filter : x.when, h, m)) return fail();
            }
        }
    }
    if (j.reports) {
        if (!hasReports(db_) && !sql(db_, kReports)) return fail();
        if (!sql(db_, "DELETE FROM report_field") || !sql(db_, "DELETE FROM report_pill") || !sql(db_, "DELETE FROM report")) return fail();
        Stmt f(db_, "INSERT INTO report_field (id, seq, sheet_id, name, formula, format) VALUES (?, ?, ?, ?, ?, ?)");
        Stmt r(db_, "INSERT INTO report (id, seq, sheet_id, json) VALUES (?, ?, ?, ?)");
        Stmt p(db_, "INSERT INTO report_pill (report_id, shelf, seq, col, field, json) VALUES (?, ?, ?, ?, ?, ?)");
        int n = 0;
        for (auto& x : j.reports->fields) { f.bind(1, x.id); f.bind(2, n++); f.bind(3, x.sheet); f.bind(4, x.name); f.bind(5, x.formula); f.bind(6, x.format); if (!f.exec()) return fail(); }
        for (auto& x : j.reports->sheets) {
            r.bind(1, x.id); r.bind(2, n++); r.bind(3, x.sheet); r.bind(4, reportJson(x));
            if (!r.exec()) return fail();
            auto put = [&](Shelf s, int seq, const Pill& q, const ReportFilter* of) {
                p.bind(1, x.id); p.bind(2, std::string(shelfName(s))); p.bind(3, seq);
                if (q.col >= 0) p.bind(4, q.col);
                if (q.field) p.bind(5, q.field);
                p.bind(6, pillJson(q, of));
                return p.exec();
            };
            for (int s = 0; s < int(Shelf::Filters); ++s) { const auto& l = *x.pills(Shelf(s)); for (size_t i = 0; i < l.size(); ++i) if (!put(Shelf(s), int(i), l[i], nullptr)) return fail(); }
            for (size_t i = 0; i < x.filters.size(); ++i) if (!put(Shelf::Filters, int(i), x.filters[i].field, &x.filters[i])) return fail();
        }
    }
    if (j.names) {
        Stmt s(db_, "INSERT OR REPLACE INTO meta VALUES ('name_rows', ?)");
        s.bind(1, *j.names);
        if (!s.exec()) return fail();
    }
    if (j.scripts) {
        if (!sql(db_, "DELETE FROM script")) return fail();
        Stmt s(db_, "INSERT INTO script (id, name, source) VALUES (?, ?, ?)");
        for (auto& x : j.scriptRows) { s.bind(1, x.id); s.bind(2, x.name); s.bind(3, x.source); if (!s.exec()) return fail(); }
    }
    if (j.scrub && !sql(db_, "PRAGMA user_version=2")) return fail();
    if (!sql(db_, "COMMIT")) return fail();
    // Pages that aren't used any more can still hold old cells. Nothing is lost if it can't be done now, so it isn't a failure to save
    scrub_ = scrub_ || j.scrub;
    if (scrub_ && sql(db_, "VACUUM")) scrub_ = false;
    return true;
}

bool Storage::flush(std::string* error) {
    std::unique_lock l(mu_);
    if (jobs_.empty()) return true;
    error_.clear();
    wake_.notify_all();
    idle_.wait(l, [&] { return jobs_.empty() || !error_.empty(); });
    if (error) *error = error_;
    return jobs_.empty();
}
std::string Storage::error() const { std::lock_guard g(mu_); return error_; }
bool Storage::busy() const { std::lock_guard g(mu_); return !jobs_.empty(); }

bool Storage::copyTo(const std::string& path, std::string* error) {
    if (!flush(error)) return false;
    // Write next to the destination first, so a failure can't damage a file that is already there.
    const std::string tmp = path + ".saving";
    std::error_code ec;
    std::filesystem::remove(toPath(tmp), ec);
    sqlite3* out = nullptr;
    bool ok = sqlite3_open_v2(tmp.c_str(), &out, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr) == SQLITE_OK;
    if (ok) {
        std::lock_guard g(mu_);
        sqlite3_backup* b = sqlite3_backup_init(out, "main", db_, "main");
        ok = b && sqlite3_backup_step(b, -1) == SQLITE_DONE;
        if (b) ok = sqlite3_backup_finish(b) == SQLITE_OK && ok;
    }
    std::string e = ok ? "" : out ? sqlite3_errmsg(out) : "out of memory";
    sqlite3_close(out);
    if (ok) {
        std::filesystem::rename(toPath(tmp), toPath(path), ec);
        if (ec) { ok = false; e = ec.message(); }
    }
    if (!ok) { std::filesystem::remove(toPath(tmp), ec); if (error) *error = "Cells couldn't save there: " + e; }
    return ok;
}

}  // namespace cells
