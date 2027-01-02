#include "sync.h"

#include <algorithm>
#include <cmath>
#include <ctime>
#include <functional>
#include <unordered_map>

#include "form.h"
#include "format.h"
#include "json.h"
#include "workbook.h"
#include "xlsx.h"

namespace cells {

// One line, without spaces around it
static std::string tidy(const std::string& s) {
    std::string o;
    for (unsigned char c : s) if (c <= ' ') { if (!o.empty() && o.back() != ' ') o += ' '; } else o += char(c);
    while (!o.empty() && o.back() == ' ') o.pop_back();
    return o;
}
static std::string plural(int n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }
static std::string listed(const std::vector<std::string>& l) {
    std::string o;
    for (size_t i = 0; i < l.size() && i < 3; ++i) o += (i ? ", " : "") + l[i];
    return l.size() > 3 ? o + " and " + std::to_string(l.size() - 3) + " more" : o;
}

// ---- settings ----

void Sync::remap(const std::function<int(int)>& fn) {
    std::map<int, std::string> n;
    for (auto& [c, name] : cols) if (const int to = fn(c); to >= 0) n[to] = name; else skipped.insert(name);
    cols = std::move(n);
}
std::string Sync::settings() const {
    auto lines = [](const std::set<std::string>& l) { std::string o; for (auto& x : l) o += x + "\n"; return jsonString(o); };
    auto flag = [](bool b) { return b ? "true" : "false"; };
    return "{\"path\":" + jsonString(path) + ",\"pattern\":" + jsonString(pattern) + ",\"tab\":" + jsonString(tab) + ",\"head\":" + std::to_string(head) + ",\"keys\":" + lines(keys) + ",\"skipped\":" + lines(skipped) +
           ",\"removes\":" + flag(removes) + ",\"grows\":" + flag(grows) + ",\"automatic\":" + flag(automatic) + ",\"stamp\":" + jsonString(stamp) + ",\"when\":" + std::to_string(when) + ",\"note\":" + jsonString(note) + "}";
}
void Sync::setSettings(const std::string& s) {
    auto m = parseFlatJson(s);
    auto lines = [&](const char* k) { std::set<std::string> o; const std::string& t = m[k]; for (size_t p = 0, e; p < t.size(); p = e + 1) { e = std::min(t.find('\n', p), t.size()); if (e > p) o.insert(t.substr(p, e - p)); } return o; };
    path = m["path"]; pattern = m["pattern"]; tab = m["tab"];
    head = std::clamp(std::atoi(m["head"].c_str()), 0, kMaxRows - 1);
    keys = lines("keys"); skipped = lines("skipped");
    removes = m["removes"] == "true"; grows = m["grows"] != "false"; automatic = m["automatic"] != "false";
    stamp = m["stamp"]; when = std::strtoll(m["when"].c_str(), nullptr, 10); note = m["note"].substr(0, 1000);
}
std::string Sync::place() const { return path + "\n" + pattern; }

// ---- the file ----

bool readSource(const std::string& path, Workbook& book, std::string* why) {
    book.rowColumns = false;
    book.signer = std::string();
    ImportReport report;
    try { return importExcel(path, book, report, why, false, true); }
    catch (const std::bad_alloc&) { if (why) *why = "There isn't enough memory to read this file."; return false; }
}
int guessHead(const Workbook& book, int id) {
    const Sheet* s = book.sheet(id);
    if (!s) return 0;
    const int top = s->used().r0;
    std::vector<int> words(20);
    s->each({top, 0, top + 19, kMaxCols - 1}, [&](int r, int, const Cell& x) { words[r - top] += x.value.isText() && !tidy(x.value.str()).empty(); });
    const int most = *std::max_element(words.begin(), words.end());
    for (int i = 0; i < 20; ++i) if (most && words[i] * 10 >= most * 6) return top + i;
    return top;
}
SourceTable sourceTable(const Workbook& book, int id, int head) {
    SourceTable t;
    const Sheet* s = book.sheet(id);
    if (!s) return t;
    const Range used = s->used();
    if (used.r1 < head) return t;
    std::vector<int> at;  // by column of the file: its place in the table, or -1 if nothing is there
    std::set<std::string> taken;
    for (int c = 0; c <= used.c1; ++c) {
        std::string n = tidy(book.display(id, head, c));
        bool any = !n.empty();
        if (!any) s->each({head + 1, c, used.r1, c}, [&](int, int, const Cell& x) { any = any || !x.value.isBlank(); });
        at.push_back(any ? int(t.names.size()) : -1);
        if (!any) continue;
        if (n.empty()) n = "Column " + colName(c);
        if (n.size() > 300) n = toU8(toU32(n).substr(0, 75));
        std::string one = n;
        for (int k = 2; !taken.insert(lower(one)).second; ++k) one = n + " (" + std::to_string(k) + ")";
        t.names.push_back(one);
    }
    std::vector<int> row(std::max(0, used.r1 - head), -1);
    for (int c = 0; c <= used.c1; ++c) if (at[c] >= 0) s->each({head + 1, c, used.r1, c}, [&](int r, int, const Cell& x) { if (!x.value.isBlank() && !(x.value.isText() && x.value.str().empty())) row[r - head - 1] = 0; });
    int n = 0;
    for (int& r : row) if (!r) r = n++;
    t.rows.assign(n, std::vector<SourceTable::Item>(t.names.size()));
    for (int c = 0; c <= used.c1; ++c) if (at[c] >= 0) s->each({head + 1, c, used.r1, c}, [&](int r, int, const Cell& x) {
        if (row[r - head - 1] < 0 || x.value.isBlank() || (x.value.isText() && x.value.str().empty())) return;
        auto& i = t.rows[row[r - head - 1]][at[c]];
        i.value = x.value;
        if (x.value.isNumber()) i.format = book.styleAt(id, r, c).format;
    });
    return t;
}
static int placeOf(const SourceTable& t, const std::string& name) {
    const std::string n = lower(name);
    for (size_t i = 0; i < t.names.size(); ++i) if (lower(t.names[i]) == n) return int(i);
    return -1;
}
bool findTable(const Workbook& book, const Sync& s, SourceTable& out, std::string* why) {
    auto fail = [&](const std::string& m) { if (why) *why = m; return false; };
    const int id = s.tab.empty() ? book.order().front() : book.sheetByName(s.tab);
    if (!id) return fail("It has no sheet called " + s.tab + " any more.");
    auto known = [&](const SourceTable& t) { int n = 0; for (auto& [c, name] : s.cols) n += placeOf(t, name) >= 0; return n; };
    out = sourceTable(book, id, s.head);
    if (known(out) < int(s.cols.size())) if (const int g = guessHead(book, id); g != s.head)  // a line more or less above the names
        if (SourceTable t = sourceTable(book, id, g); known(t) > known(out)) out = std::move(t);
    for (auto& k : s.keys) if (placeOf(out, k) < 0) return fail("It has no column called " + k + " any more, which tells the rows apart.");
    if (!s.cols.empty() && !known(out)) return fail("It has none of the columns that this sheet gets from it.");
    if (out.rows.empty()) return fail("It has no rows, so nothing was changed.");
    return true;
}

// ---- telling rows apart ----

static std::string keyText(const Value& v) { return tidy(valueToText(v)); }  // 7 and "7" are the same
KeyCheck checkKeys(const SourceTable& t, const std::set<std::string>& keys) {
    KeyCheck k;
    std::vector<int> at;
    for (auto& n : keys) if (const int i = placeOf(t, n); i >= 0) at.push_back(i);
    if (at.empty()) return k;
    std::set<std::string> seen;
    for (auto& r : t.rows) {
        std::string s;
        bool any = false;
        for (int i : at) { const std::string x = keyText(r[i].value); any = any || !x.empty(); s += x + '\n'; }
        if (!any) ++k.blank; else if (!seen.insert(s).second) ++k.repeated;
    }
    return k;
}
std::string guessKey(const SourceTable& t) {
    std::string best;
    int most = 0;
    for (size_t i = 0; i < t.names.size(); ++i) {
        const KeyCheck k = checkKeys(t, {t.names[i]});
        if (k.repeated || k.blank) continue;
        bool date = false, part = false;
        for (auto& r : t.rows) { date = date || isDateFormat(r[i].format); part = part || (r[i].value.isNumber() && r[i].value.num() != std::floor(r[i].value.num())); }
        const std::string n = " " + lower(t.names[i]) + " ";
        int score = date || part ? 1 : 3;
        for (const char* w : {" id ", "_id ", "number", " no ", " no. ", " nr ", "#", "code", "key", "sku"}) if (n.find(w) != n.npos) { score += 4; break; }
        if (score > most) { most = score; best = t.names[i]; }
    }
    return most > 1 ? best : std::string();  // amounts and times are different by chance
}

// ---- into the sheet ----

void Workbook::setSync(int id, Sync s) {
    std::erase_if(s.cols, [](auto& x) { return x.first < 0 || x.first >= kMaxCols; });
    begin();
    if (Sheet* e = touch(id)) e->sync = s.on() ? std::move(s) : Sync();
    commit();
}
int Workbook::freeColumn(int id) {
    const Sheet& s = *sheet(id);
    int own = rowColumnsAt(id), last = -1;
    auto past = [&](const auto& m) { for (auto& [c, x] : m) if (own < 0 || c < own) last = std::max(last, c); };
    past(s.colTitle); past(s.colAbout); past(s.colType); past(s.sync.cols);
    s.each({0, 0, kMaxRows - 1, own < 0 ? kMaxCols - 1 : own - 1}, [&](int, int c, const Cell& x) { if (!x.value.isBlank() || x.formula) last = std::max(last, c); });
    if (last + 1 >= kMaxCols) return -1;
    if (last + 1 == own) {
        if (s.colType.rbegin()->first + 1 >= kMaxCols) return -1;
        insertLines(id, false, own, 1);
    }
    return last + 1;
}
bool Workbook::syncRows(int id, const SourceTable& t, const std::string& from, const std::string& stamp, SyncResult& out, std::string* why) {
    out = {};
    auto fail = [&](const char* m) { if (why) *why = m; return false; };
    if (!sheet(id) || t.rows.empty()) return fail("It has no rows, so nothing was changed.");
    for (auto& k : sheet(id)->sync.keys) if (std::none_of(sheet(id)->sync.cols.begin(), sheet(id)->sync.cols.end(), [&](auto& x) { return lower(x.second) == lower(k) && !sheet(id)->filledCol(x.first); }))
        return fail("The columns that tell the rows apart aren't all in this sheet any more. Choose them again in the settings.");
    for (auto& k : sheet(id)->sync.keys) if (placeOf(t, k) < 0) return fail("It doesn't have the columns that tell the rows apart.");
    if (checkKeys(t, sheet(id)->sync.keys).blank == int(t.rows.size())) return fail("None of its rows has anything in the columns that tell them apart, so nothing was changed.");
    for (auto& [c, n] : sheet(id)->sync.cols) if (placeOf(t, n) >= 0 && !canOpen(id, c)) return fail("One of its columns is encrypted. Enter the password first, then sync again.");
    if (nextRow(*sheet(id)) + int64_t(t.rows.size()) > kMaxRows) return fail("The sheet has no room for all of its rows, so nothing was changed.");
    const auto signedBy = signer;
    signer = from;  // whose name goes on the rows
    begin();

    // Columns
    if (sheet(id)->sync.grows) for (auto& n : t.names) {
        const Sync& s = sheet(id)->sync;
        auto is = [&](const std::string& x) { return lower(x) == lower(n); };
        if (std::any_of(s.cols.begin(), s.cols.end(), [&](auto& x) { return is(x.second); }) || std::any_of(s.skipped.begin(), s.skipped.end(), is)) continue;
        const int c = freeColumn(id);
        if (c < 0) break;
        setColumnTitle(id, c, n);
        touch(id)->sync.cols[c] = n;
        out.fresh.push_back(n);
    }
    struct Col { int at, from; bool key; };
    std::vector<Col> cols, keys;
    const Sync sync = sheet(id)->sync;
    for (auto& [c, n] : sync.cols) {
        const int i = placeOf(t, n);
        if (i < 0) { out.missing.push_back(n); continue; }
        if (sheet(id)->filledCol(c)) continue;  // Cells fills it in since somebody gave it such a type
        cols.push_back({c, i, std::any_of(sync.keys.begin(), sync.keys.end(), [&](auto& k) { return lower(k) == lower(n); })});
        if (cols.back().key) keys.push_back(cols.back());
    }

    // What the file says, as each column holds it
    const int count = int(t.rows.size());
    std::vector<std::vector<Value>> want(cols.size());
    for (size_t k = 0; k < cols.size(); ++k) {
        const auto type = sheet(id)->colType.find(cols[k].at);
        const ColumnType* ty = type == sheet(id)->colType.end() || type->second.kind == Kind::Any ? nullptr : &type->second;
        std::unordered_map<std::string, Value> known;  // long columns repeat a few words
        want[k].reserve(count);
        for (auto& r : t.rows) {
            const auto& i = r[cols[k].from];
            if (!ty || i.value.isBlank() || i.value.isError()) { want[k].push_back(i.value); continue; }
            const std::string shown = i.value.isText() ? i.value.str() : formatValue(i.value, i.format);
            if (!i.value.isText()) { want[k].push_back(ty->kind == Kind::Link ? linkValue(*ty, i.value, shown) : ty->convert(i.value, shown)); continue; }
            const auto [x, fresh] = known.try_emplace(shown);
            if (fresh) x->second = ty->kind == Kind::Link ? linkValue(*ty, i.value, shown) : ty->convert(i.value, shown);
            want[k].push_back(x->second);
        }
    }

    // Which row of the sheet is which row of the file
    const int top = sheet(id)->nameRows;
    std::vector<int> row(count, -1);  // -1: new, -2: left out
    std::vector<int> gone;            // in the sheet but not in the file
    if (keys.empty()) {
        std::set<int> held;
        for (auto& c : cols) sheet(id)->each({top, c.at, kMaxRows - 1, c.at}, [&](int r, int, const Cell& x) { if (!x.value.isBlank() || x.formula) held.insert(r); });
        int i = 0;
        for (int r : held) if (i < count) row[i++] = r; else gone.push_back(r);
    } else {
        struct Rows { std::vector<int> at; size_t next = 0; };
        std::unordered_map<std::string, Rows> here;
        std::set<int> held;
        for (auto& c : keys) sheet(id)->each({top, c.at, kMaxRows - 1, c.at}, [&](int r, int, const Cell& x) { if (!x.value.isBlank()) held.insert(held.end(), r); });
        for (int r : held) {
            std::string s;
            bool any = false;
            for (auto& c : keys) { const std::string x = keyText(sheet(id)->at(r, c.at).value); any = any || !x.empty(); s += x + '\n'; }
            if (any) here[s].at.push_back(r);
        }
        std::set<std::string> seen;
        for (int i = 0; i < count; ++i) {
            std::string s;
            bool any = false;
            for (size_t k = 0; k < cols.size(); ++k) if (cols[k].key) { const std::string x = keyText(want[k][i]); any = any || !x.empty(); s += x + '\n'; }
            if (!any) { row[i] = -2; ++out.blank; continue; }
            out.repeated += !seen.insert(s).second;
            if (const auto h = here.find(s); h != here.end() && h->second.next < h->second.at.size()) row[i] = h->second.at[h->second.next++];
        }
        for (auto& [s, h] : here) gone.insert(gone.end(), h.at.begin() + h.next, h.at.end());
        std::sort(gone.begin(), gone.end());
    }

    // Rows that left
    if (sync.keys.empty() || sync.removes) {
        out.removed = int(gone.size());
        std::vector<std::pair<int, int>> blocks;
        for (size_t e = gone.size(); e > 0;) {
            size_t b = e - 1;
            while (b > 0 && gone[b - 1] == gone[b] - 1) --b;
            blocks.insert(blocks.begin(), {gone[b], int(e - b)});
            e = b;
        }
        deleteRows(id, blocks);
        for (int& r : row) if (r >= 0) r -= int(std::lower_bound(gone.begin(), gone.end(), r) - gone.begin());
    } else out.kept = int(gone.size());

    // New rows go below the others. Formulas that somebody filled down further than the rows wait for them
    const Sheet* s = sheet(id);
    int next = top;
    std::set<int> ours;
    for (auto& c : cols) ours.insert(c.at);
    s->each({top, 0, kMaxRows - 1, kMaxCols - 1}, [&](int r, int c, const Cell& x) { if (r >= next && !s->filledCol(c) && (ours.count(c) ? x.formula || !x.value.isBlank() : !x.formula && !x.spilled && !x.value.isBlank())) next = r + 1; });
    const int first = next;
    for (int& r : row) if (r == -1) { r = next++; ++out.added; }
    std::vector<std::pair<int, ExprPtr>> formulas;  // those of the row above go on
    if (next > first && first > top) for (int c = 0; c < s->colCount(); ++c) if (!ours.count(c) && !s->filledCol(c)) if (ExprPtr e = continuedFormula(*this, *s, c, first)) formulas.emplace_back(c, std::move(e));

    std::vector<char> hit(count);
    std::map<std::pair<int, std::string>, int> looks;
    for (size_t k = 0; k < cols.size(); ++k) {
        const int c = cols[k].at;
        const std::string above = first > top ? styleAt(id, first - 1, c).format : std::string();
        Sheet* e = nullptr;
        for (int i = 0; i < count; ++i) {
            const int r = row[i];
            if (r < 0) continue;
            const Value& v = want[k][i];
            const Cell& now = s->at(r, c);
            if (now.formula || !(now.value == v || (isSealed(now.value) && !v.isBlank() && vault_.reveal(now.value.str()) == valueToText(v)))) {
                if (!e) s = e = touch(id);
                Cell& x = e->edit(r, c);
                x.value = v; x.formula = nullptr; x.rich = nullptr; x.spilled = false;
                hit[i] = 1;
            } else if (r < first) continue;
            // A date looks like one, unless the column has a look of its own
            const std::string& look = r >= first && !above.empty() ? above : t.rows[i][cols[k].from].format;
            if (!v.isNumber() || look.empty() || look == "@" || !formatAt(*s, r, c).empty()) continue;
            const int was = s->styleAt(r, c);
            const auto [x, fresh] = looks.try_emplace({was, look});
            if (fresh) { Style n = style(was); n.format = look; x->second = internStyle(n); }
            if (!e) s = e = touch(id);
            e->edit(r, c).style = x->second;
        }
    }
    if (!formulas.empty()) {
        Sheet* e = touch(id);
        for (auto& [c, f] : formulas) for (int r = first; r < next; ++r) if (e->at(r, c).value.isBlank() && !e->at(r, c).formula) { Cell& x = e->edit(r, c); x.formula = r == first ? f : offsetRefs(f, r - first, 0); x.value = {}; }
    }
    for (int i = 0; i < count; ++i) out.updated += hit[i] && row[i] < first;
    if (out.changed()) {
        Sync& x = touch(id)->sync;
        x.stamp = stamp;
        x.when = (clock ? clock() : int64_t(std::time(nullptr)));
        x.note = out.text();
    }
    noteRows();
    signer = signedBy;
    commit();
    return true;
}

std::string SyncResult::text() const {
    std::vector<std::string> l;
    if (added) l.push_back(plural(added, "row added", "rows added"));
    if (updated) l.push_back(added ? std::to_string(updated) + " changed" : plural(updated, "row changed", "rows changed"));
    if (removed) l.push_back(l.empty() ? plural(removed, "row removed", "rows removed") : std::to_string(removed) + " removed");
    std::string o;
    for (auto& x : l) o += (o.empty() ? "" : ", ") + x;
    if (o.empty()) o = fresh.empty() ? "nothing new" : plural(int(fresh.size()), "column added", "columns added") + " (" + listed(fresh) + ")";
    else if (!fresh.empty()) o += ", new " + std::string(fresh.size() == 1 ? "column " : "columns ") + listed(fresh);
    if (kept) o += ". " + plural(kept, "row isn't", "rows aren't") + " in the file and stayed";
    if (blank) o += ". " + plural(blank, "row of the file has nothing to tell it by and was", "rows of the file have nothing to tell them by and were") + " left out";
    if (repeated) o += ". " + plural(repeated, "row of the file repeats", "rows of the file repeat") + " an earlier one's key";
    if (!missing.empty()) o += ". Not in the file any more: " + listed(missing);
    return o;
}

// ---- names of files ----

std::string patternOf(const std::string& file) {
    const size_t dot = std::min(file.rfind('.'), file.size());
    const std::string base = file.substr(0, dot);
    auto digit = [](char c) { return c >= '0' && c <= '9'; };
    size_t a = base.size(), b = 0;  // from the first long number to the last number: 2027-01-14, 20270114_0600
    for (size_t i = 0; i < base.size();) {
        if (!digit(base[i])) { ++i; continue; }
        size_t e = i;
        while (e < base.size() && digit(base[e])) ++e;
        const bool date = e - i >= 4 || (e - i <= 2 && e + 1 < base.size() && (base[e] == '-' || base[e] == '.' || base[e] == '_') && digit(base[e + 1]));
        if (a == base.size() && date) a = i;
        if (a < base.size()) b = e;
        i = e;
    }
    return a == base.size() ? std::string() : base.substr(0, a) + "*" + base.substr(b) + file.substr(dot);
}
bool matchesPattern(const std::string& file, const std::string& pattern) {
    const std::u32string f = toU32(lower(file)), p = toU32(lower(pattern));
    size_t i = 0, j = 0, star = p.npos, mark = 0;
    while (i < f.size()) {
        if (j < p.size() && p[j] == '*') { star = j++; mark = i; }
        else if (j < p.size() && (p[j] == '?' || p[j] == f[i])) { ++i; ++j; }
        else if (star != p.npos) { j = star + 1; i = ++mark; }
        else return false;
    }
    while (j < p.size() && p[j] == '*') ++j;
    return j == p.size();
}

}  // namespace cells
