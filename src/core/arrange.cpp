#include "arrange.h"

#include "vault.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <optional>
#include <unordered_map>

#include "eval.h"
#include "format.h"

namespace cells {

// ---- the rules themselves ----

static const char* const kNames[kMatchCount] = {"contains", "not_contains", "is", "is_not", "any_of", "none_of", "greater", "less", "at_least", "at_most", "within", "empty", "not_empty"};
const char* matchName(Match m) { return kNames[int(m)]; }
bool matchFromName(const std::string& s, Match& out) {
    for (int i = 0; i < kMatchCount; ++i) if (s == kNames[i]) { out = Match(i); return true; }
    return false;
}
static const char* const kCalcs[kCalcCount] = {"none", "sum", "average", "median", "min", "max", "range", "deviation", "filled", "empty", "unique", "percent_filled", "percent_empty", "checked", "unchecked", "percent_checked"};
const char* calcName(Calc c) { return kCalcs[int(c)]; }
bool calcFromName(const std::string& s, Calc& out) {
    for (int i = 0; i < kCalcCount; ++i) if (s == kCalcs[i]) { out = Calc(i); return true; }
    return false;
}
Calc View::summary(int col) const {
    for (auto& s : summaries) if (s.col == col) return s.calc;
    return Calc::None;
}
void View::setSummary(int col, Calc c) {
    std::erase_if(summaries, [col](auto& s) { return s.col == col; });
    if (c != Calc::None) summaries.push_back({col, c});
}
bool View::filters() const { return !filterCols().empty(); }
std::vector<int> View::filterCols() const {
    std::vector<int> v;
    auto add = [&](const std::vector<Condition>& l) { for (auto& c : l) if (c.complete() && std::find(v.begin(), v.end(), c.col) == v.end()) v.push_back(c.col); };
    add(conditions);
    for (auto& s : sets) add(s.conditions);
    return v;
}
void View::remap(const std::function<int(int)>& fn) {
    auto each = [&](auto& list) { for (auto& x : list) x.col = fn(x.col); std::erase_if(list, [](auto& x) { return x.col < 0; }); };
    each(conditions);
    each(groupBy);
    each(sortBy);
    each(colors);
    each(summaries);
    for (auto& s : sets) { const bool had = !s.conditions.empty(); each(s.conditions); if (had && s.conditions.empty()) s.all = true; }
    std::erase_if(sets, [](auto& s) { return s.all && s.conditions.empty(); });
}

void View::setColor(int col, const std::string& label, int color) {
    const std::string value = lower(label);
    std::erase_if(colors, [&](auto& c) { return c.col == col && c.value == value; });
    if (color >= 0) colors.push_back({col, value, color & 0xFFFFFF});
}

// ---- matching ----

// What a cell counts as in filters and groups. An empty check box is one that isn't checked.
const Value& heldAt(const Sheet& s, int r, int c) {
    static const Value no = Value::boolean(false);
    const Value& v = s.at(r, c).value;
    if (!v.isBlank()) return masked(v);
    const ColumnType* t = s.typeAt(r, c);
    return t && t->kind == Kind::Checkbox ? no : v;
}
std::string oneLine(std::string s) { for (char& c : s) if (c == '\n' || c == '\r' || c == '\t') c = ' '; return trim(s); }

static double addMonths(double day, int n) {
    const Ymd d = dateFromSerial(day);
    const int m0 = d.y * 12 + d.m - 1 + n, y = m0 / 12, m = m0 % 12 + 1;
    return serialFromDate(y, m, std::min(d.d, daysInMonth(y, m)));
}
bool dateWords(const std::string& words, double today, double& from, double& to) {
    std::string w = lower(trim(words));
    auto day = [&](double d) { from = to = d; return true; };
    auto span = [&](double a, double b) { from = a; to = b; return true; };
    if (w == "today") return day(today);
    if (w == "yesterday") return day(today - 1);
    if (w == "tomorrow") return day(today + 1);
    if (w.rfind("the ", 0) == 0) w.erase(0, 4);
    if (w == "past week") return span(today - 7, today);
    if (w == "past month") return span(addMonths(today, -1), today);
    if (w == "past year") return span(addMonths(today, -12), today);
    if (w == "next week") return span(today, today + 7);
    if (w == "next month") return span(today, addMonths(today, 1));
    if (w == "next year") return span(today, addMonths(today, 12));
    const Ymd t = dateFromSerial(today);
    if (w == "this week") { const double a = today - (weekdayOf(today) - 1); return span(a, a + 6); }
    if (w == "this month") return span(serialFromDate(t.y, t.m, 1), serialFromDate(t.y, t.m, daysInMonth(t.y, t.m)));
    if (w == "this year") return span(serialFromDate(t.y, 1, 1), serialFromDate(t.y, 12, 31));
    if (w == "last week") { const double a = today - (weekdayOf(today) - 1) - 7; return span(a, a + 6); }
    if (w == "last month") { const double a = addMonths(serialFromDate(t.y, t.m, 1), -1); return span(a, serialFromDate(t.y, t.m, 1) - 1); }
    if (w == "last year") return span(serialFromDate(t.y - 1, 1, 1), serialFromDate(t.y - 1, 12, 31));
    if (w == "this quarter" || w == "last quarter") {
        const double a = addMonths(serialFromDate(t.y, (t.m - 1) / 3 * 3 + 1, 1), w[0] == 'l' ? -3 : 0);
        return span(a, addMonths(a, 3) - 1);
    }
    const size_t a = w.find(' ');  // "3 days ago", "one month from now"
    if (a == w.npos) return false;
    const std::string num = w.substr(0, a);
    std::string rest = w.substr(a + 1);
    int n = 0;
    if (num == "one") n = 1;
    else if (num.size() < 6 && num.find_first_not_of("0123456789") == num.npos) n = std::atoi(num.c_str());
    else return false;
    const size_t b = rest.find(' ');
    if (b == rest.npos) return false;
    std::string unit = rest.substr(0, b);
    if (unit.back() == 's') unit.pop_back();
    rest = rest.substr(b + 1);
    if (rest == "ago") n = -n; else if (rest != "from now") return false;
    if (unit == "day") return day(today + n);
    if (unit == "week") return day(today + 7.0 * n);
    if (std::abs(n) > 12000) return false;
    if (unit == "month") return day(addMonths(today, n));
    if (unit == "year" && std::abs(n) < 1000) return day(addMonths(today, n * 12));
    return false;
}

namespace {
struct Test {
    const Workbook& wb;
    const Sheet& s;
    int col;
    Match op;
    std::string low;                 // the value, in small letters
    std::optional<double> num;
    bool date = false, span = false; // num is a day; from and to are days
    double from = 0, to = 0;
    std::vector<std::string> any;
    const std::map<int, Value>* form;  // values to test instead of a row's

    Test(const Workbook& w, const Sheet& sh, const Condition& c, double today, const std::map<int, Value>* f = nullptr) : wb(w), s(sh), col(c.col), op(c.op), low(lower(oneLine(c.value))), form(f) {
        if (op == Match::AnyOf || op == Match::NoneOf) {
            for (size_t p = 0; p <= c.value.size();) {
                const size_t e = std::min(c.value.find('\n', p), c.value.size());
                if (const std::string v = lower(trim(c.value.substr(p, e - p))); !v.empty()) any.push_back(v);
                p = e + 1;
            }
            return;
        }
        if (dateWords(c.value, today, from, to)) { span = date = true; if (from == to) num = from; }
        else {
            std::string f;
            num = textToNumber(trim(c.value), &f);
            date = num && isDateFormat(f) && *num == std::floor(*num) && *num >= 1;
            if (date) { span = true; from = to = *num; }
        }
    }
    const Value& cell(int r) const {
        if (!form) return heldAt(s, r, col);
        const auto i = form->find(col);
        return i != form->end() && !i->second.isBlank() ? i->second : heldAt(s, r, col);  // r is an empty row then
    }
    std::string text(int r) const { return form ? formatValue(cell(r), wb.formatAt(s, r, col)) : wb.display(s.id, r, col); }
    std::string shown(int r) const { const Value& v = cell(r); return v.isBool() ? lower(valueToText(v)) : lower(oneLine(text(r))); }
    bool same(int r, const Value& v) const {
        if (v.isNumber() && num) {
            if (date) return std::floor(v.num()) == *num;
            if (std::abs(v.num() - *num) <= 1e-9 * std::max(1.0, std::abs(*num))) return true;
        }
        return shown(r) == low;
    }
    bool operator()(int r) const {
        const Value& v = cell(r);
        const bool blank = v.isBlank() || (v.isText() && trim(v.str()).empty());
        switch (op) {
            case Match::Empty: return blank;
            case Match::NotEmpty: return !blank;
            case Match::Contains: return !blank && shown(r).find(low) != std::string::npos;
            case Match::NotContains: return blank || shown(r).find(low) == std::string::npos;
            case Match::Is: return !blank && same(r, v);
            case Match::IsNot: return blank || !same(r, v);
            case Match::AnyOf: case Match::NoneOf: {
                bool in = !blank && std::find(any.begin(), any.end(), shown(r)) != any.end();
                if (const ColumnType* t = wb.lookAt(s.id, r, col); !blank && !in && t && t->kind == Kind::Link)
                    for (auto& p : wb.linkParts(*t, text(r))) in = in || std::find(any.begin(), any.end(), lower(oneLine(p.name))) != any.end();
                if (const ColumnType* t = wb.lookAt(s.id, r, col); !blank && !in && t && t->kind == Kind::MultiSelect)
                    for (auto& p : t->parts(text(r))) in = in || std::find(any.begin(), any.end(), lower(oneLine(p))) != any.end();
                return in == (op == Match::AnyOf);
            }
            case Match::Within: return v.isNumber() && span && std::floor(v.num()) >= from && std::floor(v.num()) <= to;
            default: break;
        }
        if (blank || v.isError()) return false;
        int c;
        if (v.isNumber() && num) { const double x = date ? std::floor(v.num()) : v.num(); c = x < *num ? -1 : x > *num; }
        else if (v.isText() && !num) c = compareValues(v, Value::text(low));
        else return false;
        return op == Match::Greater ? c > 0 : op == Match::Less ? c < 0 : op == Match::AtLeast ? c >= 0 : c <= 0;
    }
};
struct TestSet {
    bool all;
    std::vector<Test> tests;
    std::vector<TestSet> sets;
    bool empty() const { return tests.empty() && sets.empty(); }
    bool operator()(int r) const {
        for (auto& t : tests) if (t(r) != all) return !all;
        for (auto& t : sets) if (t(r) != all) return !all;
        return all;
    }
};
}  // namespace

bool meets(const Workbook& wb, int id, const View& v, const std::map<int, Value>& row) {
    const Sheet* s = wb.sheet(id);
    if (!s) return true;
    const double today = std::floor(nowSerial());
    TestSet test{v.all, {}, {}};
    auto add = [&](TestSet& t, const std::vector<Condition>& l) { for (auto& c : l) if (c.complete()) t.tests.emplace_back(wb, *s, c, today, &row); };
    add(test, v.conditions);
    for (auto& g : v.sets) { TestSet t{g.all, {}, {}}; add(t, g.conditions); if (!t.empty()) test.sets.push_back(std::move(t)); }
    return test.empty() || test(nextRow(*s));
}

std::vector<int> matchingRows(const Workbook& wb, int id, const View& v) {
    std::vector<int> rows;
    const Sheet* s = wb.sheet(id);
    if (!s) return rows;
    const double today = std::floor(nowSerial());
    TestSet test{v.all, {}, {}};
    auto add = [&](TestSet& t, const std::vector<Condition>& l) { for (auto& c : l) if (c.complete()) t.tests.emplace_back(wb, *s, c, today); };
    add(test, v.conditions);
    for (auto& g : v.sets) { TestSet t{g.all, {}, {}}; add(t, g.conditions); if (!t.empty()) test.sets.push_back(std::move(t)); }
    std::vector<char> full(std::max(0, s->rowBound() - s->nameRows));
    s->each({s->nameRows, 0, kMaxRows - 1, kMaxCols - 1}, [&](int r, int, const Cell& x) { if (!x.value.isBlank() || x.formula) full[r - s->nameRows] = 1; });
    for (int i = 0; i < int(full.size()); ++i) if (full[i] && (test.empty() || test(s->nameRows + i))) rows.push_back(s->nameRows + i);
    return rows;
}
std::vector<std::string> linkChoices(const Workbook& wb, const ColumnType& t, const std::string& now, int sheet, int row) {
    std::vector<std::string> out;
    const Sheet* to = wb.sheet(t.target);
    if (!to) return out;
    const bool some = to->view.filters();
    std::vector<int> show = some ? matchingRows(wb, t.target, to->view) : std::vector<int>();
    if (some) { for (auto& l : wb.linkParts(t, now)) if (l.row >= 0) show.push_back(l.row); std::sort(show.begin(), show.end()); }
    for (auto& [n, r] : wb.names(t.target)->list) if ((t.target != sheet || r != row) && (!some || std::binary_search(show.begin(), show.end(), r))) out.push_back(n);
    return out;
}

// ---- arranging ----

int Arrangement::lineOf(int r) const {
    if (r < header) return r;
    if (r >= end) return r - end + header + int(lines.size());
    return at[r - header] < 0 ? -1 : header + at[r - header];
}
int Arrangement::rowOf(int l) const {
    if (l < header) return l;
    if (l - header >= int(lines.size())) return l - header - int(lines.size()) + end;
    return std::max(-1, lines[l - header]);
}
const GroupLine* Arrangement::groupAt(int l) const {
    if (l < header || l - header >= int(lines.size()) || lines[l - header] >= 0) return nullptr;
    const int n = ~lines[l - header];
    return n < kSummaryLine ? &groups[n] : nullptr;
}
const GroupLine* Arrangement::summaryAt(int l) const {
    if (l < header || l - header >= int(lines.size()) || lines[l - header] >= 0) return nullptr;
    const int n = ~lines[l - header];
    return n >= kSummaryLine ? &groups[n - kSummaryLine] : nullptr;
}

// The places in `rows` in the order of the rules. Rows that are the same in all of them keep the order of the sheet.
static std::vector<int> sortedPlaces(const Workbook& wb, const Sheet& s, const std::vector<int>& rows, const std::vector<SortBy>& by) {
    std::vector<int> order(rows.size());
    std::iota(order.begin(), order.end(), 0);
    if (by.empty()) return order;
    std::vector<std::vector<Value>> keys(by.size());
    for (size_t k = 0; k < by.size(); ++k) {
        const ColumnType* t = wb.lookType(s.id, by[k].col);
        std::unordered_map<std::string, Value> known;  // options take a while to look up, and come back a lot
        keys[k].reserve(rows.size());
        for (int r : rows) {
            const Value& v = heldAt(s, r, by[k].col);
            if (v.isText() && trim(v.str()).empty()) keys[k].emplace_back();
            else if (t && t->picks() && v.isText()) { const auto [i, fresh] = known.try_emplace(v.str()); if (fresh) i->second = t->order(v); keys[k].push_back(i->second); }
            else keys[k].push_back(v);
        }
    }
    std::stable_sort(order.begin(), order.end(), [&](int x, int y) {
        for (size_t k = 0; k < by.size(); ++k) {
            const Value &p = keys[k][x], &q = keys[k][y];
            if (p.isBlank() != q.isBlank()) return q.isBlank();  // blanks last, either way
            if (p.isBlank()) continue;
            if (const int d = compareValues(p, q)) return by[k].descending ? d > 0 : d < 0;
        }
        return false;
    });
    return order;
}
Arrangement arrange(const Workbook& wb, int id, const std::set<int>& keep, std::set<std::string>& closed) {
    Arrangement a;
    const Sheet* s = wb.sheet(id);
    if (!s) return a;
    const View& v = s->view;
    if (!v.filters() && v.groupBy.empty() && v.sortBy.empty()) return a;
    a.on = true;
    a.header = a.end = std::max(s->nameRows, s->freezeRows);
    const double today = std::floor(nowSerial());

    TestSet test{v.all, {}, {}};
    auto add = [&](TestSet& t, const std::vector<Condition>& l) { for (auto& c : l) if (c.complete()) t.tests.emplace_back(wb, *s, c, today); };
    add(test, v.conditions);
    for (auto& g : v.sets) { TestSet t{g.all, {}, {}}; add(t, g.conditions); if (!t.empty()) test.sets.push_back(std::move(t)); }

    std::vector<char> full(std::max(0, s->rowBound() - a.header));
    s->each({a.header, 0, kMaxRows - 1, kMaxCols - 1}, [&](int r, int, const Cell& x) { if (!x.value.isBlank() || x.formula) full[r - a.header] = 1; });
    while (!full.empty() && !full.back()) full.pop_back();
    a.end = a.header + int(full.size());
    a.at.assign(full.size(), -1);
    std::vector<int> rows;
    for (int i = 0; i < int(full.size()); ++i) {
        const int r = a.header + i;
        const bool match = full[i] && (test.empty() || test(r));
        a.total += full[i];
        a.matching += match;
        if (match || keep.count(r)) rows.push_back(r);
    }

    std::vector<int> order = sortedPlaces(wb, *s, rows, v.sortBy);
    const int levels = std::min<int>(kMaxGroupBy, int(v.groupBy.size()));
    if (!levels) {
        for (int i : order) { a.at[rows[i] - a.header] = int(a.lines.size()); a.lines.push_back(rows[i]); }
        return a;
    }
    // Rows whose cells look the same go together. The first one's value decides where they go.
    struct Key { std::string label; Value value; int rank = 0, color = 0; bool picked = false; };
    std::vector<std::vector<Key>> keys(levels);
    std::vector<std::vector<int>> of(levels, std::vector<int>(rows.size()));
    for (int k = 0; k < levels; ++k) {
        const int c = v.groupBy[k].col;
        std::unordered_map<std::string, int> ids;
        for (size_t i = 0; i < rows.size(); ++i) {
            const Value& val = heldAt(*s, rows[i], c);
            std::string label = val.isBool() ? valueToText(val) : oneLine(wb.display(id, rows[i], c));
            const auto [it, fresh] = ids.try_emplace(lower(label), int(keys[k].size()));
            if (fresh) keys[k].push_back({label, label.empty() ? Value() : val});
            else if (Value& have = keys[k][it->second].value; have.isNumber() && val.isNumber() && val.num() < have.num()) have = val;
            of[k][i] = it->second;
        }
        if (const ColumnType* t = wb.lookType(id, c)) for (auto& key : keys[k]) key.value = t->order(key.value);
        std::vector<int> order(keys[k].size());
        std::iota(order.begin(), order.end(), 0);
        std::stable_sort(order.begin(), order.end(), [&](int x, int y) {
            const Value &p = keys[k][x].value, &q = keys[k][y].value;
            if (p.isBlank() || q.isBlank()) return !p.isBlank() && q.isBlank();  // blanks last, either way
            const int d = compareValues(p, q);
            return v.groupBy[k].descending ? d > 0 : d < 0;
        });
        for (size_t i = 0; i < order.size(); ++i) keys[k][order[i]].rank = int(i);
    }
    // A value has one color wherever it is a heading. It counts hidden rows too, so that a filter
    // doesn't change it. Each level starts further on, which keeps it apart from the one above.
    constexpr int palette = int(std::size(kGroupColors));
    for (int k = 0; k < levels; ++k) {
        const int c = v.groupBy[k].col;
        std::unordered_map<std::string, int> auto_;
        auto give = [&](const std::string& low) { if (!low.empty()) auto_.try_emplace(low, kGroupColors[(auto_.size() + k * 5) % palette]); };
        for (int i = 0; i < int(full.size()); ++i) if (full[i]) { const Value& v = heldAt(*s, a.header + i, c); give(lower(v.isBool() ? valueToText(v) : oneLine(wb.display(id, a.header + i, c)))); }
        for (auto& key : keys[k]) {
            const std::string low = lower(key.label);
            const auto it = auto_.find(low);
            key.color = it == auto_.end() ? kNoGroupColor : it->second;
            if (const ColumnType* t = wb.lookType(id, c); t && t->picks())  // an option brings its own
                if (const auto p = t->parts(key.label); !p.empty()) if (const int i = t->option(p[0]); i >= 0) key.color = t->options[i].color;
            for (auto& p : v.colors) if (p.col == c && p.value == low) { key.color = p.color; key.picked = true; }
        }
    }
    std::stable_sort(order.begin(), order.end(), [&](int x, int y) {
        for (int k = 0; k < levels; ++k) if (of[k][x] != of[k][y]) return keys[k][of[k][x]].rank < keys[k][of[k][y]].rank;
        return false;
    });
    auto path = [&](int i, int level) {
        std::string p;
        for (int k = 0; k <= level; ++k) p += std::to_string(v.groupBy[k].col) + ":" + lower(keys[k][of[k][i]].label) + "\n";
        return p;
    };
    if (!closed.empty()) for (int i = 0; i < int(rows.size()); ++i) if (keep.count(rows[i])) for (int k = 0; k < levels; ++k) closed.erase(path(i, k));
    a.order.reserve(rows.size());
    int now[kMaxGroupBy], hidden = levels;  // the group each level is in; levels from `hidden` on are inside a closed one
    // After its last row, each group that shows ends with its summary, the innermost first
    auto finish = [&](int from) { if (v.summaryRow) for (int k = std::min(hidden, levels - 1); k >= from; --k) a.lines.push_back(~(now[k] + kSummaryLine)); };
    for (size_t n = 0; n < order.size(); ++n) {
        const int i = order[n];
        a.order.push_back(rows[i]);
        int from = levels;
        for (int k = levels - 1; k >= 0; --k) if (!n || of[k][i] != of[k][order[n - 1]]) from = k;
        if (n) finish(from);
        if (from <= hidden) hidden = levels;
        for (int k = from; k < levels && hidden == levels; ++k) {
            GroupLine g;
            g.level = k;
            g.first = int(n);
            g.col = v.groupBy[k].col;
            g.label = keys[k][of[k][i]].label;
            g.color = keys[k][of[k][i]].color;
            g.picked = keys[k][of[k][i]].picked;
            g.path = path(i, k);
            g.open = !closed.count(g.path);
            now[k] = int(a.groups.size());
            a.lines.push_back(~now[k]);
            if (!g.open) hidden = k;
            a.groups.push_back(std::move(g));
        }
        for (int k = 0; k < levels && k <= hidden; ++k) ++a.groups[now[k]].count;
        if (hidden < levels) continue;
        a.at[rows[i] - a.header] = int(a.lines.size());
        a.lines.push_back(rows[i]);
    }
    if (!order.empty()) finish(0);
    return a;
}

// ---- summaries ----

const std::vector<Calc>& calcsFor(ColumnKind k) {
    static const std::vector<Calc> number = {Calc::Sum, Calc::Average, Calc::Median, Calc::Min, Calc::Max, Calc::Spread, Calc::Deviation, Calc::Filled, Calc::Blank, Calc::Unique, Calc::PercentFilled, Calc::PercentBlank};
    static const std::vector<Calc> date = {Calc::Min, Calc::Max, Calc::Spread, Calc::Filled, Calc::Blank, Calc::Unique, Calc::PercentFilled, Calc::PercentBlank};
    static const std::vector<Calc> yes = {Calc::Checked, Calc::Unchecked, Calc::PercentChecked};
    static const std::vector<Calc> text = {Calc::Filled, Calc::Blank, Calc::Unique, Calc::PercentFilled, Calc::PercentBlank};
    return k == ColumnKind::Number ? number : k == ColumnKind::Date ? date : k == ColumnKind::Bool ? yes : text;
}
double statistic(std::vector<double>& x, Calc calc) {
    const double sum = std::accumulate(x.begin(), x.end(), 0.0), mean = sum / double(x.size());
    double r = 0;
    switch (calc) {
        case Calc::Sum: r = sum; break;
        case Calc::Average: r = mean; break;
        case Calc::Median: {
            const size_t m = x.size() / 2;
            std::nth_element(x.begin(), x.begin() + m, x.end());
            r = x[m];
            if (x.size() % 2 == 0) r = (r + *std::max_element(x.begin(), x.begin() + m)) / 2;
            break;
        }
        case Calc::Min: r = *std::min_element(x.begin(), x.end()); break;
        case Calc::Max: r = *std::max_element(x.begin(), x.end()); break;
        case Calc::Spread: r = *std::max_element(x.begin(), x.end()) - *std::min_element(x.begin(), x.end()); break;
        default: { double d = 0; for (double v : x) d += (v - mean) * (v - mean); r = std::sqrt(d / double(x.size() - 1)); }
    }
    return r;
}
CalcResult calculate(const Workbook& wb, int id, const int* rows, int count, int col, Calc calc) {
    CalcResult out;
    const Sheet* s = wb.sheet(id);
    if (!s || calc == Calc::None || count <= 0) return out;
    auto whole = [&](int n) { out.value = n; out.format = "#,##0"; return out; };
    auto percent = [&](int n) { out.value = std::round(1000.0 * n / count) / 1000; out.format = n % count && (n * 100LL) % count ? "0.0%" : "0%"; return out; };
    if (calc >= Calc::Filled) {
        int full = 0, on = 0;
        std::set<std::string> seen;
        for (int i = 0; i < count; ++i) {
            const Value& v = heldAt(*s, rows[i], col);
            on += v.isBool() && v.boolean();
            if (v.isBlank() || (v.isText() && trim(v.str()).empty())) continue;
            ++full;
            if (calc == Calc::Unique) seen.insert(lower(oneLine(wb.display(id, rows[i], col))));
        }
        switch (calc) {
            case Calc::Filled: return whole(full);
            case Calc::Blank: return whole(count - full);
            case Calc::Unique: return whole(int(seen.size()));
            case Calc::PercentFilled: return percent(full);
            case Calc::PercentBlank: return percent(count - full);
            case Calc::Checked: return whole(on);
            case Calc::Unchecked: return whole(count - on);
            default: return percent(on);
        }
    }
    // As in Excel, text counts for nothing and a mistake in one cell shows in the answer
    std::vector<double> x;
    int first = -1;
    for (int i = 0; i < count; ++i) {
        const Value& v = s->at(rows[i], col).value;
        if (v.isError()) { out.error = wb.display(id, rows[i], col); return out; }
        if (!v.isNumber()) continue;
        if (first < 0) first = rows[i];
        x.push_back(v.num());
    }
    if (x.empty() || (calc == Calc::Deviation && x.size() < 2)) return out;
    double r = statistic(x, calc);
    if (!std::isfinite(r)) { out.error = "#NUM!"; return out; }
    // It looks like the numbers it comes from, with decimals where whole numbers give a fraction
    std::string f = wb.formatAt(*s, first, col);
    const ColumnType* t = wb.lookAt(id, first, col);
    if (t && t->kind == Kind::Whole) f = t->format;
    if (isDateFormat(f) && calc != Calc::Min && calc != Calc::Max) f.clear();
    const bool general = f.empty() || f == "General" || f == "@";
    if (general) { f.clear(); r = std::round(r * 1e10) / 1e10; }  // 0.1 + 0.2
    if (calc == Calc::Average || calc == Calc::Median || calc == Calc::Deviation || (t && t->kind == Kind::Whole)) {
        if (general) { if (std::abs(r) >= 0.01) r = std::round(r * 100) / 100; }
        else if (const double shown = f.find('%') == f.npos ? r : r * 100; !isDateFormat(f) && f.find('.') == f.npos && std::abs(shown - std::round(shown)) > 1e-9 * std::max(1.0, std::abs(shown))) f = changeDecimals(changeDecimals(f, 1), 1);
    }
    out.value = r;
    out.format = f;
    return out;
}
SummaryText summarize(const Workbook& wb, int id, const int* rows, int count, int col, Calc calc) {
    SummaryText out;
    const CalcResult r = calculate(wb, id, rows, count, col, calc);
    if (!r.error.empty()) { out.text = r.error; out.error = true; }
    else if (r.value) out.text = formatValue(Value::number(*r.value), r.format, &out.red);
    return out;
}

// ---- about columns ----

ColumnKind columnKind(const Workbook& wb, int id, int col) {
    const Sheet* s = wb.sheet(id);
    if (const ColumnType* t = wb.lookType(id, col); t && t->kind != Kind::Any) return t->dated() ? ColumnKind::Date : t->kind == Kind::Checkbox ? ColumnKind::Bool : t->numeric() ? ColumnKind::Number : ColumnKind::Text;
    int n = 0, nums = 0, dates = 0, bools = 0;
    if (s) for (int r = s->nameRows, e = s->colRowBound(col); r < e && n < 1000; ++r) {
        const Value& v = s->at(r, col).value;
        if (v.isBlank() || v.isError() || (v.isText() && v.str().empty())) continue;
        ++n;
        bools += v.isBool();
        if (v.isNumber()) { ++nums; dates += isDateFormat(wb.styleAt(id, r, col).format); }
    }
    if (!n) return ColumnKind::Text;
    if (bools * 2 > n) return ColumnKind::Bool;
    if (nums * 2 > n) return dates * 2 > nums ? ColumnKind::Date : ColumnKind::Number;
    return ColumnKind::Text;
}
std::vector<std::string> columnChoices(const Workbook& wb, int id, int col, size_t limit) {
    std::unordered_map<std::string, size_t> seen;
    std::vector<std::pair<Value, std::string>> v;
    const Sheet* s = wb.sheet(id);
    const ColumnType* type = wb.lookType(id, col);
    const ColumnType* t = type && type->picks() ? type : nullptr;
    const ColumnType* link = type && type->kind == Kind::Link ? type : nullptr;
    std::vector<std::string> named;  // options come first, in their own order
    if (t) for (auto& o : t->options) if (seen.try_emplace(lower(o.name), 0).second) named.push_back(o.name);
    if (s) s->each({s->nameRows, col, kMaxRows - 1, col}, [&](int r, int, const Cell& x) {
        if (x.value.isBlank() || seen.size() >= limit) return;
        const std::string all = oneLine(wb.display(id, r, col));
        std::vector<std::string> parts;
        if (link) for (auto& p : wb.linkParts(*link, all)) parts.push_back(p.name);
        for (std::string& p : t ? t->parts(all) : link ? parts : std::vector<std::string>{all}) if (!p.empty() && seen.try_emplace(lower(p), 0).second) v.emplace_back(x.value, std::move(p));
    });
    std::stable_sort(v.begin(), v.end(), [](auto& a, auto& b) { return compareValues(a.first, b.first) < 0; });
    std::vector<std::string> out = std::move(named);
    for (auto& [k, t] : v) out.push_back(std::move(t));
    return out;
}
std::string columnTitle(const Workbook& wb, int id, int col) {
    const Sheet* s = wb.sheet(id);
    if (!s) return {};
    if (const auto t = s->colTitle.find(col); t != s->colTitle.end()) return t->second;
    return s->nameRows > 0 ? oneLine(wb.display(id, s->nameRows - 1, col)) : std::string();
}
std::string columnAbout(const Workbook& wb, int id, int col) {
    const Sheet* s = wb.sheet(id);
    if (!s) return {};
    const auto t = s->colAbout.find(col);
    return t == s->colAbout.end() ? std::string() : t->second;
}
int columnsInUse(const Workbook& wb, int id) {
    const Sheet* s = wb.sheet(id);
    if (!s) return 0;
    int n = s->used().c1 + 1;
    if (!s->colTitle.empty()) n = std::max(n, s->colTitle.rbegin()->first + 1);
    if (!s->colAbout.empty()) n = std::max(n, s->colAbout.rbegin()->first + 1);
    if (!s->colType.empty()) n = std::max(n, s->colType.rbegin()->first + 1);
    return n;
}
bool anyColumns(const Workbook& wb, int id) {
    const int n = columnsInUse(wb, id);
    const Sheet* s = wb.sheet(id);
    for (int c = 0; c < n; ++c) {
        if (s->filledCol(c)) continue;
        bool used = s->colTitle.count(c) || s->colAbout.count(c) || s->colType.count(c);
        if (!used) s->each({0, c, kMaxRows - 1, c}, [&](int, int, const Cell& x) { used = used || !x.value.isBlank() || x.formula; });
        if (used) return true;
    }
    return false;
}
std::string columnLabel(const Workbook& wb, int id, int col) {
    const std::string t = columnTitle(wb, id, col);
    return t.empty() ? colName(col) : t;
}
NamesGuess guessNames(const Workbook& wb, int id, bool marked) {
    const Sheet* s = wb.sheet(id);
    if (!s) return {};
    const Range u = s->used();
    if (u.r1 <= u.r0) return {};
    const int r = u.r0;
    std::set<std::string> names;
    bool look = s->freezeRows == r + 1, kinds = false;
    int data = 0, unnamed = 0;  // columns with something under the first row, and those without a name
    for (int c = u.c0; c <= u.c1; ++c) {
        if (s->filledCol(c)) continue;
        const Cell &x = s->at(r, c), &next = s->at(r + 1, c);
        int below = 0, words = 0;
        s->each({r + 1, c, std::min(u.r1, r + 1000), c}, [&](int, int, const Cell& y) { if (!y.value.isBlank()) { ++below; words += y.value.isText(); } });
        data += below > 0;
        if (x.value.isBlank() && !x.formula) { unnamed += below > 0; continue; }
        const std::string name = trim(oneLine(wb.display(id, r, c)));
        if (x.formula || x.spilled || x.value.isError() || name.empty() || toU32(name).size() > 200) return {};
        if (!marked && !x.value.isText()) return {};  // years, for example, are names only where the file says so
        if (!names.insert(lower(name)).second) return {};
        // Titles that say something else mean that this row isn't about names
        if (const auto t = s->colTitle.find(c); t != s->colTitle.end() && lower(t->second) != lower(name)) return {};
        kinds = kinds || (below > 1 && !words);
        const Style &a = wb.styleAt(id, r, c), &b = wb.styleAt(id, r + 1, c);
        look = look || (a.bold && !b.bold) || (!next.value.isBlank() && a.fill != b.fill);
    }
    if (!data || (unnamed && ((!marked && !look) || int(names.size()) <= 2 * unnamed))) return {};
    if (marked || look || (kinds && names.size() > 2)) return {r + 1, true};
    return names.size() > 1 ? NamesGuess{r + 1, false} : NamesGuess{};
}

}  // namespace cells
