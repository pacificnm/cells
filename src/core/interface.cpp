#include "interface.h"

#include <algorithm>
#include <random>
#include <cmath>
#include <map>
#include <set>

#include "arrange.h"
#include "eval.h"
#include "format.h"
#include "workbook.h"

namespace cells {

static const char* const kKindNames[kPageKinds] = {"overview", "calendar", "cards", "details", "dashboard"};
const char* pageKindName(PageKind k) { return kKindNames[int(k)]; }
bool pageKindFromName(const std::string& s, PageKind& out) {
    for (int i = 0; i < kPageKinds; ++i) if (s == kKindNames[i]) { out = PageKind(i); return true; }
    return false;
}

bool Page::operator==(const Page& o) const {
    auto same = [](const Picture& a, const Picture& b) { return a == b || (a && b && *a == *b); };
    return id == o.id && kind == o.kind && name == o.name && about == o.about && hidden == o.hidden && sheet == o.sheet && filter == o.filter && sortCol == o.sortCol && descending == o.descending &&
           dateCol == o.dateCol && endCol == o.endCol && span == o.span && colorCol == o.colorCol && size == o.size && underCol == o.underCol && opens == o.opens &&
           details == o.details && edits == o.edits && adds == o.adds && searches == o.searches && items == o.items && filters == o.filters && same(cover, o.cover) && same(logo, o.logo);
}
void Page::remap(int id, const std::function<int(int)>& fn) {
    for (auto& x : items) if (x.type == PageItem::Plot && x.chart.sheet == id) x.chart.remap(fn);
    for (auto& f : filters) std::erase_if(f.uses, [&](auto& u) { return u.sheet == id && u.col >= 0 && (u.col = fn(u.col)) < 0; });
    std::erase_if(filters, [](auto& f) { return f.uses.empty(); });
    if (sheet != id) return;
    filter.remap(fn);
    for (int* c : {&sortCol, &dateCol, &endCol, &colorCol, &underCol}) if (*c >= 0) *c = fn(*c);
    for (auto& x : items) x.when.remap(fn);
    for (int i = int(items.size()) - 1; i >= 0; --i) if (auto& x = items[i]; x.type == PageItem::Field && (x.col = fn(x.col)) < 0) takeItem(items, i);
}

const Page* findPage(const Interfaces& all, int id, int* place) {
    for (size_t i = 0; i < all.size(); ++i) for (auto& p : all[i].pages) if (p.id == id) { if (place) *place = int(i); return &p; }
    return nullptr;
}
bool sharedIds = false;
int newId(int most) {
    if (!sharedIds && most < 900000000) return most + 1;
    static std::mt19937 rng{std::random_device{}()};
    return std::uniform_int_distribution<int>(1000000, 899999999)(rng);
}
int freePageId(const Interfaces& all) { int n = 0; for (auto& f : all) for (auto& p : f.pages) n = std::max(n, p.id); return newId(n); }
int freeInterfaceId(const Interfaces& all) { int n = 0; for (auto& f : all) n = std::max(n, f.id); return newId(n); }

void tidyInterfaces(Interfaces& all) {
    if (all.size() > size_t(kMaxInterfaces)) all.resize(kMaxInterfaces);
    std::set<int> ids;
    for (auto& f : all) {
        if (f.pages.size() > size_t(kMaxPages)) f.pages.resize(kMaxPages);
        if (trim(f.name).empty()) f.name = "Interface";
        for (auto& p : f.pages) ids.insert(p.id);
    }
    for (auto& f : all) for (auto& p : f.pages) {
        if (trim(p.name).empty()) p.name = "Page";
        for (int* c : {&p.sortCol, &p.dateCol, &p.endCol, &p.colorCol, &p.underCol}) if (*c < -1 || *c >= kMaxCols) *c = -1;
        p.size = std::clamp(p.size, 0, 2);
        p.filter.groupBy.clear(); p.filter.colors.clear(); p.filter.summaries.clear(); p.filter.sortBy.clear();
        if (p.filter.empty()) p.filter.all = true;
        const bool over = p.kind == PageKind::Overview, board = p.kind == PageKind::Dashboard;
        if (!board) p.filters.clear();
        if (p.filters.size() > size_t(kMaxBoardFilters)) p.filters.resize(kMaxBoardFilters);
        std::set<int> known;
        for (auto& x : p.filters) {
            x.name = oneLine(trim(x.name)).substr(0, 1000);
            if (x.values.size() > 5000) x.values.resize(5000);
            std::set<int> sheets;
            std::erase_if(x.uses, [&](auto& u) { if (u.field > 0) u.col = -1; else u.field = 0; return (!u.field && (u.col < 0 || u.col >= kMaxCols)) || !sheets.insert(u.sheet).second; });
        }
        std::erase_if(p.filters, [&](auto& x) { return x.id < 1 || x.uses.empty() || !known.insert(x.id).second; });
        int charts = 0;
        std::set<int> had;
        std::erase_if(p.items, [&](const PageItem& x) {
            if (board) return x.type == PageItem::Plot || x.type == PageItem::Show ? ++charts > kMaxCharts : x.type != PageItem::Words;
            if (x.type == PageItem::Plot || x.type == PageItem::Show || over != (x.type >= PageItem::Group)) return true;
            if (x.type == PageItem::Field) return x.col < 0 || x.col >= kMaxCols || !had.insert(x.col).second;
            return x.type == PageItem::PageLink && !ids.count(x.page);
        });
        if (p.items.size() > size_t(kMaxPageItems)) p.items.resize(kMaxPageItems);
        for (auto& x : p.items) if (x.type == PageItem::Plot) x.chart.tidy(); else x.chart = {};
        for (auto& x : p.items) if (x.type == PageItem::Show) { x.wide = std::clamp(x.wide, 3, 12); x.tall = std::clamp(x.tall, 0, 2); } else { x.report = 0; x.wide = 6; x.tall = 1; }
        for (auto& x : p.items) if (!x.heads() || x.color < 0 || x.color > 0xFFFFFF) x.color = -1;
        for (size_t i = 0; i < p.items.size(); ++i) {
            PageItem& x = p.items[i];
            const bool field = x.type == PageItem::Field, details = p.kind == PageKind::Details;
            x.size = std::clamp(x.size, 0, 2);
            if (!details || !field || !i || p.items[i - 1].isSection()) x.beside = false;
            if (!details || !field) { x.size = 1; x.locked = false; }
            if (!details || !(field || x.isSection())) x.when = {};
            x.when.groupBy.clear(); x.when.colors.clear(); x.when.summaries.clear(); x.when.sortBy.clear();
            if (x.when.empty()) x.when.all = true;
        }
        const Page* d = p.details ? findPage(all, p.details) : nullptr;
        if (!d || d->kind != PageKind::Details || d->sheet != p.sheet) p.details = 0;
    }
}
std::vector<int> boardReports(const Page& p) {
    std::vector<int> l;
    for (auto& x : p.items) if (x.type == PageItem::Show && std::find(l.begin(), l.end(), x.report) == l.end()) l.push_back(x.report);
    return l;
}
void renameOptions(View& v, int col, const std::map<std::string, std::string>& names) {
    auto fix = [&](std::vector<Condition>& l) {
        for (auto& c : l) if (c.col == col) {
            std::string o;
            for (size_t p = 0; p <= c.value.size();) {
                const size_t e = std::min(c.value.find('\n', p), c.value.size());
                const std::string x = c.value.substr(p, e - p);
                const auto n = names.find(lower(trim(x)));
                o += (p ? "\n" : "") + (n == names.end() ? x : n->second);
                p = e + 1;
            }
            c.value = o;
        }
    };
    fix(v.conditions);
    for (auto& s : v.sets) fix(s.conditions);
}

std::vector<int> pageColumns(const Workbook& wb, int id) {
    std::vector<int> out;
    const Sheet* s = wb.sheet(id);
    if (!s) return out;
    for (int c = 0, n = columnsInUse(wb, id); c < n; ++c) {
        const auto w = s->colSize.find(c);
        if (c == s->primary || (w != s->colSize.end() && !w->second)) continue;
        bool used = !columnTitle(wb, id, c).empty() || s->colType.count(c);
        if (!used) s->each({s->nameRows, c, kMaxRows - 1, c}, [&](int, int, const Cell& x) { used = used || !x.value.isBlank(); });
        if (used) out.push_back(c);
    }
    return out;
}
std::vector<char> shownFields(const Workbook& wb, int id, int row, const std::vector<PageItem>& items) {
    std::vector<char> out(items.size(), 1);
    const Sheet* s = wb.sheet(id);
    if (!s) return out;
    std::map<int, Value> cells;
    for (auto& x : items) for (int c : x.when.filterCols()) cells.emplace(c, heldAt(*s, row, c));
    bool section = true;
    for (size_t i = 0; i < items.size(); ++i) {
        const bool on = !items[i].when.filters() || meets(wb, id, items[i].when, cells);
        if (items[i].isSection()) section = on;
        out[i] = section && on;
    }
    return out;
}
void pairFields(const Workbook& wb, Page& p, int across) {
    const Sheet* s = wb.sheet(p.sheet);
    int on = 0;
    for (auto& x : p.items) {
        if (x.type != PageItem::Field) { on = 0; continue; }
        const auto t = s ? s->colType.find(x.col) : std::map<int, ColumnType>::const_iterator();
        if (s && t != s->colType.end() && t->second.kind == Kind::LongText) { x.beside = false; on = 0; continue; }
        x.beside = on > 0;
        on = (on + 1) % across;
    }
}
Page newPage(const Workbook& wb, PageKind kind, int id) {
    Page p;
    p.kind = kind;
    const Sheet* s = wb.sheet(id);
    if (kind == PageKind::Overview || !s) return p;
    p.sheet = id;
    if (kind == PageKind::Dashboard) return p;  // its report sheets belong to the workbook
    const size_t most = kind == PageKind::Cards ? 5 : kind == PageKind::Calendar ? 0 : kMaxPageItems;
    for (int c : pageColumns(wb, id)) {
        const ColumnType t = formType(wb, id, c);
        if (t.filled()) continue;  // there to add
        if (t.kind == Kind::Date && p.dateCol < 0 && kind == PageKind::Calendar) p.dateCol = c;
        if (t.kind == Kind::Select && p.colorCol < 0 && kind != PageKind::Details) p.colorCol = c;
        if (p.items.size() < most && !(kind == PageKind::Cards && t.kind == Kind::LongText)) { PageItem i; i.col = c; p.items.push_back(i); }
    }
    if (kind == PageKind::Calendar && p.dateCol < 0 && formType(wb, id, s->primary).kind == Kind::Date) p.dateCol = s->primary;
    if (kind == PageKind::Details && p.items.size() > 7) pairFields(wb, p, 2);
    return p;
}
void startBoard(const Workbook& wb, Page& p, Reports& reports) {
    auto put = [&](int id, int wide, int tall) { PageItem i; i.type = PageItem::Show; i.report = id; i.wide = wide; i.tall = tall; p.items.push_back(i); };
    for (auto& r : wb.reports().sheets) if (r.sheet == p.sheet && !r.empty() && p.items.size() < 8) { const bool number = reportData(wb, r).number(); put(r.id, number ? 3 : 6, number ? 0 : 1); }
    std::stable_sort(p.items.begin(), p.items.end(), [](auto& a, auto& b) { return a.tall < b.tall; });  // numbers on top
    if (!p.items.empty()) return;
    for (auto& [r, size] : starterReports(wb, p.sheet)) { Report n = r; n.id = reports.freeId(); reports.sheets.push_back(n); put(n.id, size.first, size.second); }
}
void startOverview(Page& p, const std::vector<Page>& others, const std::string& heading) {
    PageItem g;
    g.type = PageItem::Group;
    g.title = heading;
    p.items.push_back(g);
    for (auto& o : others) if (o.kind != PageKind::Overview) { PageItem l; l.type = PageItem::PageLink; l.page = o.id; p.items.push_back(l); }
}
void linkPage(Interface& f, int page) {
    for (auto& o : f.pages) if (o.kind == PageKind::Overview) {
        size_t at = 0;
        bool side = false;
        for (size_t i = 0; i < o.items.size(); ++i) { if (o.items[i].type == PageItem::Group) side = o.items[i].side; if (!side) at = i + 1; }
        PageItem l;
        l.type = PageItem::PageLink;
        l.page = page;
        o.items.insert(o.items.begin() + at, l);
        return;
    }
}
std::string rowName(const Workbook& wb, int id, int row) {
    const Sheet* s = wb.sheet(id);
    return s ? trim(wb.display(id, row, s->primary)) : std::string();
}

std::vector<int> pageRows(const Workbook& wb, const Page& p, const std::string& search) {
    const Sheet* s = wb.sheet(p.sheet);
    if (!s) return {};
    std::vector<int> rows = matchingRows(wb, p.sheet, p.filter);
    if (const std::string want = lower(trim(search)); !want.empty()) {
        const int n = s->colCount();
        std::erase_if(rows, [&](int r) {
            for (int c = 0; c < n; ++c) if (!s->at(r, c).value.isBlank() && lower(wb.display(p.sheet, r, c)).find(want) != std::string::npos) return false;
            return true;
        });
    }
    if (p.sortCol >= 0) {
        const ColumnType* t = wb.lookType(p.sheet, p.sortCol);
        std::vector<std::pair<Value, int>> keys;
        keys.reserve(rows.size());
        for (int r : rows) { const Value& v = heldAt(*s, r, p.sortCol); keys.emplace_back(t ? t->order(v) : v, r); }
        std::stable_sort(keys.begin(), keys.end(), [&](auto& a, auto& b) {
            if (a.first.isBlank() || b.first.isBlank()) return !a.first.isBlank() && b.first.isBlank();  // blanks last, either way
            const int d = compareValues(a.first, b.first);
            return p.descending ? d > 0 : d < 0;
        });
        for (size_t i = 0; i < keys.size(); ++i) rows[i] = keys[i].second;
    }
    return rows;
}

// ---- calendars ----

static bool isDay(const Value& v) { return v.isNumber() && v.num() >= 61 && v.num() < 2958466; }  // March 1, 1900 to the end of 9999
std::vector<DayEntry> dayEntries(const Workbook& wb, const Page& p, const std::vector<int>& rows) {
    std::vector<DayEntry> out;
    const Sheet* s = wb.sheet(p.sheet);
    if (!s || p.dateCol < 0) return out;
    for (int r : rows) {
        const Value& a = s->at(r, p.dateCol).value;
        if (!isDay(a)) continue;
        DayEntry e;
        e.row = r;
        e.from = e.to = int(std::floor(a.num()));
        if (const std::string& f = wb.formatAt(*s, r, p.dateCol); f.find('h') != f.npos) e.time = a.num() - e.from;
        if (p.endCol >= 0) if (const Value& b = s->at(r, p.endCol).value; isDay(b)) e.to = std::max(e.from, int(std::floor(b.num())));
        out.push_back(e);
    }
    return out;
}
bool canEdit(const Workbook& wb, int id, int row, int col) {
    const Sheet* s = wb.sheet(id);
    return s && !s->filledCol(col) && row >= 0 && row < kMaxRows && col >= 0 && col < kMaxCols && !s->at(row, col).formula && !s->at(row, col).spilled;
}
bool canMove(const Workbook& wb, const Page& p, int row) {
    const Sheet* s = wb.sheet(p.sheet);
    if (!s || p.dateCol < 0 || !p.edits || !canEdit(wb, p.sheet, row, p.dateCol) || !isDay(s->at(row, p.dateCol).value)) return false;
    return p.endCol < 0 || !isDay(s->at(row, p.endCol).value) || canEdit(wb, p.sheet, row, p.endCol);
}
void moveDays(Workbook& wb, const Page& p, int row, int days) {
    if (!days || !canMove(wb, p, row)) return;
    const std::set<int> cols = {p.dateCol, p.endCol < 0 ? p.dateCol : p.endCol};
    for (int c : cols) if (const Value v = wb.valueAt(p.sheet, row, c); isDay(v) && !isDay(Value::number(v.num() + days))) return;
    wb.begin();
    for (int c : cols) {
        Cell x = wb.sheet(p.sheet)->at(row, c);
        if (!isDay(x.value)) continue;
        x.value = Value::number(x.value.num() + days);
        wb.setCell(p.sheet, row, c, x);
    }
    wb.commit();
}
void setField(Workbook& wb, int id, int row, int col, const Answer& a) {
    if (!canEdit(wb, id, row, col)) return;
    const ColumnType* t = wb.typeAt(id, row, col);
    if (t && t->kind == Kind::LongText) {
        Cell x = wb.sheet(id)->at(row, col);
        x.value = a.text.empty() ? Value() : Value::text(a.text);
        x.rich = a.rich.empty() ? nullptr : std::make_shared<const std::string>(a.rich);
        wb.setCell(id, row, col, x);
    } else wb.setInput(id, row, col, !a.text.empty() && a.text[0] == '=' && !(t && t->kind == Kind::Encrypted) ? "'" + a.text : a.text);
}

}  // namespace cells
