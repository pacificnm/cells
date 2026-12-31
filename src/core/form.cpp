#include "form.h"

#include <algorithm>
#include <cmath>

#include "arrange.h"
#include "format.h"
#include "workbook.h"

namespace cells {

bool Form::operator==(const Form& o) const {
    auto same = [](const Picture& a, const Picture& b) { return a == b || (a && b && *a == *b); };
    return name == o.name && title == o.title && about == o.about && button == o.button && thanks == o.thanks && url == o.url && closed == o.closed && open == o.open &&
           again == o.again && renew == o.renew && printing == o.printing && items == o.items && same(cover, o.cover) && same(logo, o.logo);
}
void Form::remap(const std::function<int(int)>& fn) {
    for (int i = int(items.size()); i-- > 0;) {
        items[i].when.remap(fn);
        if (items[i].section) continue;
        if (const int c = fn(items[i].col); c >= 0) items[i].col = c; else take(i);
    }
}
void remapForms(std::vector<Form>& forms, const std::function<int(int)>& fn) { for (auto& f : forms) f.remap(fn); }
void Form::rename(int col, const std::map<std::string, std::string>& names) {
    auto to = [&](std::string& s) { if (const auto n = names.find(lower(trim(s))); n != names.end()) s = n->second; };
    auto lines = [&](std::string& s) {
        std::string o;
        for (size_t p = 0; p <= s.size();) { const size_t e = std::min(s.find('\n', p), s.size()); std::string x = s.substr(p, e - p); to(x); o += (p ? "\n" : "") + x; p = e + 1; }
        s = o;
    };
    for (auto& q : items) {
        if (!q.section && q.col == col) { to(q.start); for (auto& o : q.only) to(o); }
        for (auto& c : q.when.conditions) if (c.col == col) lines(c.value);
        for (auto& s : q.when.sets) for (auto& c : s.conditions) if (c.col == col) lines(c.value);
    }
}
void Form::take(int i) {
    // What stood beside it starts the line now
    if (i + 1 < int(items.size()) && !items[i].beside) items[i + 1].beside = false;
    items.erase(items.begin() + i);
}
int Form::move(int i, int to, bool beside) {
    FormItem q = items[i];
    take(i);
    if (to > i) --to;
    to = std::clamp(to, 0, int(items.size()));
    q.beside = beside && !q.section && to > 0 && !items[to - 1].section;
    if (to < int(items.size()) && !q.beside) items[to].beside = false;
    items.insert(items.begin() + to, q);
    return to;
}

int nextRow(const Sheet& s) {
    int top = s.nameRows;
    for (int c = 0; c < s.colCount(); ++c)
        for (int r = s.colRowBound(c) - 1; r >= top; --r) if (const Cell& x = s.at(r, c); !x.value.isBlank() || x.formula) { top = r + 1; break; }
    return top;
}
ColumnType formType(const Workbook& wb, int id, int col) {
    ColumnType t;
    const Sheet* s = wb.sheet(id);
    if (!s) return t;
    if (const auto i = s->colType.find(col); i != s->colType.end()) return i->second;
    const ColumnKind k = columnKind(wb, id, col);
    if (k == ColumnKind::Date) t = wb.suggestType(id, col, Kind::Date);
    if (k == ColumnKind::Bool) t.kind = Kind::Checkbox;
    return t;
}
// The formula that continues this column in a new row, if the rows above have one.
static ExprPtr nextFormula(const Workbook& wb, const Sheet& s, int col, int row) {
    if (row - 1 < s.nameRows) return nullptr;
    const ExprPtr& f = s.at(row - 1, col).formula;
    if (!f) return nullptr;
    if (const auto sp = s.spills.find({row - 1, col}); sp != s.spills.end() && (sp->second.rows > 1 || sp->second.cols > 1)) return nullptr;
    auto name = [&](int id) { return wb.sheetName(id); };
    if (row - 2 >= s.nameRows) {  // a total at the bottom is not like the row above it
        const ExprPtr& g = s.at(row - 2, col).formula;
        if (!g || printFormula(offsetRefs(g, 1, 0), name, true) != printFormula(f, name, true)) return nullptr;
    } else {
        bool own = true;
        visit(f, [&](const Expr& e) {
            if ((e.kind != Expr::Kind::Ref && e.kind != Expr::Kind::Range) || e.wholeCols) return;
            own = own && (e.a.absRow || e.a.row == row - 1) && (e.kind == Expr::Kind::Ref || e.b.absRow || e.b.row == row - 1);
        });
        if (!own) return nullptr;
    }
    return offsetRefs(f, 1, 0);
}
bool worksItOut(const Workbook& wb, int id, int col) {
    const Sheet* s = wb.sheet(id);
    if (!s) return false;
    const int row = nextRow(*s);
    return nextFormula(wb, *s, col, row) || (row > s->nameRows && s->at(row - 1, col).spilled);
}
Form defaultForm(const Workbook& wb, int id) {
    Form f;
    const Sheet* s = wb.sheet(id);
    if (!s) return f;
    f.title = s->name;
    for (int c = 0, n = columnsInUse(wb, id); c < n && f.items.size() < 200; ++c) {
        const auto hidden = s->colSize.find(c);
        if ((hidden != s->colSize.end() && !hidden->second) || worksItOut(wb, id, c)) continue;
        bool used = !columnTitle(wb, id, c).empty() || s->colType.count(c);
        if (!used) s->each({s->nameRows, c, kMaxRows - 1, c}, [&](int, int, const Cell& x) { used = used || !x.value.isBlank(); });
        if (!used) continue;
        FormItem q;
        q.col = c;
        f.items.push_back(q);
    }
    return f;
}
std::string questionTitle(const Workbook& wb, int id, const FormItem& q) {
    if (!q.title.empty() || q.section) return q.title;
    const std::string t = columnTitle(wb, id, q.col);
    return t.empty() ? "Column " + colName(q.col) : t;
}

// Nothing typed into a form is ever a formula.
static std::string guard(const std::string& s) { return !s.empty() && (s[0] == '=' || s[0] == '\'') ? "'" + s : s; }
Value answerValue(const Workbook& wb, int id, int col, const Answer& a) {
    if (trim(a.text).empty()) return {};
    const ColumnType t = formType(wb, id, col);
    if (t.kind == Kind::Any && a.text[0] == '=') return Value::text(a.text);
    if (t.kind == Kind::LongText) return Value::text(a.text);
    return t.read(guard(a.text));
}
std::vector<int> columnsBefore(const Form& f, int item) {
    std::vector<int> v;
    for (int i = 0; i < item && i < int(f.items.size()); ++i) if (!f.items[i].section) v.push_back(f.items[i].col);
    return v;
}
std::vector<char> shownItems(const Workbook& wb, int id, const Form& f, const Answers& a) {
    std::vector<char> out(f.items.size(), 1);
    std::map<int, Value> seen;     // answers so far. A question that is out of sight counts as empty
    std::vector<char> before;      // columns that were asked about
    bool section = true;
    for (size_t i = 0; i < f.items.size(); ++i) {
        const FormItem& q = f.items[i];
        View v = q.when;
        // A condition on something that comes later can't decide yet, so it is left out
        auto keep = [&](std::vector<Condition>& l) { std::erase_if(l, [&](auto& c) { return c.col < 0 || c.col >= int(before.size()) || !before[c.col]; }); };
        keep(v.conditions);
        for (auto& s : v.sets) keep(s.conditions);
        const bool on = !v.filters() || meets(wb, id, v, seen);
        if (q.section) { out[i] = section = on; continue; }
        out[i] = section && on;
        if (q.col >= int(before.size())) before.resize(q.col + 1);
        before[q.col] = 1;
        if (const auto x = a.find(q.col); out[i] && x != a.end()) seen[q.col] = answerValue(wb, id, q.col, x->second);
    }
    return out;
}

std::optional<std::string> problem(const Workbook& wb, int id, const FormItem& q, const Answer& a) {
    if (q.section) return {};
    const ColumnType t = formType(wb, id, q.col);
    const Value v = answerValue(wb, id, q.col, a);
    if (v.isBlank() || (t.kind == Kind::Checkbox && v.isBool() && !v.boolean())) {
        if (!q.required) return {};
        return t.kind == Kind::Checkbox ? "This has to be checked." : "This needs an answer.";
    }
    if (!t.fits(v)) switch (t.kind) {
        case Kind::Email: if (q.check) return "This doesn't look like an email address."; break;
        case Kind::Url: if (q.check) return "This doesn't look like a web address."; break;
        case Kind::Phone: if (q.check) return "This doesn't look like a phone number."; break;
        case Kind::Date: return "This isn't a date.";
        case Kind::Checkbox: return "This has to be yes or no.";
        case Kind::Whole: return v.isNumber() ? "This has to be a whole number." : "This isn't a number.";
        case Kind::Select: case Kind::MultiSelect: return "This isn't one of the options.";
        default: return "This isn't a number.";
    }
    if (t.picks() && !q.only.empty()) for (auto& p : t.parts(valueToText(v))) {
        auto is = [&](const std::string& o) { return lower(o) == lower(p); };
        const bool any = std::any_of(q.only.begin(), q.only.end(), [&](auto& o) { return t.option(o) >= 0; });
        if (any && std::none_of(q.only.begin(), q.only.end(), is)) return p + " can't be chosen here.";
    }
    if (t.kind == Kind::Link) for (auto& p : wb.linkParts(t, a.text)) if (p.row < 0) return "There is no " + p.name + " in " + wb.sheetName(t.target) + ".";
    const bool number = t.numeric() || t.kind == Kind::Date || (t.kind == Kind::Any && columnKind(wb, id, q.col) == ColumnKind::Number);
    if (number) {
        auto limit = [&](const std::string& s) -> std::optional<double> { const Value x = t.read(s); return x.isNumber() ? std::optional(x.num()) : std::nullopt; };
        const auto lo = limit(q.least), hi = limit(q.most);
        const bool date = t.kind == Kind::Date;
        if ((lo || hi) && !v.isNumber()) return "This isn't a number.";
        if (lo && v.num() < *lo) return (date ? "The earliest is " : "The smallest is ") + q.least + ".";
        // The last day counts to its end
        if (hi && (date && *hi == std::floor(*hi) ? std::floor(v.num()) : v.num()) > *hi) return (date ? "The latest is " : "The largest is ") + q.most + ".";
    } else if (!t.picks() && t.kind != Kind::Checkbox && t.kind != Kind::Link) {
        const int n = int(toU32(a.text).size());
        auto limit = [](const std::string& s) { const Value x = parseInput(s).value; return x.isNumber() ? int(std::clamp(x.num(), 0.0, 1e9)) : -1; };
        const int lo = limit(q.least), hi = limit(q.most);
        if (lo >= 0 && n < lo) return "This needs at least " + std::to_string(lo) + (lo == 1 ? " character." : " characters.");
        if (hi >= 0 && n > hi) return "This can have " + std::to_string(hi) + (hi == 1 ? " character" : " characters") + " at most. It has " + std::to_string(n) + ".";
    }
    return {};
}

int submitForm(Workbook& wb, int id, const Form& f, const Answers& answers) {
    const Sheet* s = wb.sheet(id);
    if (!s) return -1;
    const int row = nextRow(*s);
    if (row >= kMaxRows) return -1;
    const auto shown = shownItems(wb, id, f, answers);
    struct Put { int col; Answer a; ColumnType t; Value v; };
    std::vector<Put> puts;
    for (size_t i = 0; i < f.items.size(); ++i) if (const auto a = answers.find(f.items[i].col); shown[i] && !f.items[i].section && a != answers.end())
        if (Value v = answerValue(wb, id, a->first, a->second); !v.isBlank()) puts.push_back({a->first, a->second, formType(wb, id, a->first), std::move(v)});
    std::vector<std::pair<int, ExprPtr>> formulas;
    for (int c = 0; c < s->colCount(); ++c) if (ExprPtr e = nextFormula(wb, *s, c, row); e && std::none_of(puts.begin(), puts.end(), [c](auto& p) { return p.col == c; })) formulas.emplace_back(c, std::move(e));
    wb.begin();
    // Numbers look as they do in the row above
    if (row > s->nameRows) for (int c = 0, n = s->colCount(); c < n; ++c)
        if (const std::string look = wb.styleAt(id, row - 1, c).format; !look.empty() && look != wb.styleAt(id, row, c).format) wb.restyle(id, {row, c, row, c}, [&](Style& x) { x.format = look; });
    for (auto& p : puts) {
        const bool typed = s->colType.count(p.col);
        if (!p.a.rich.empty() && p.t.kind == Kind::LongText) {
            Cell x = s->at(row, p.col);
            x.value = p.v;
            x.rich = std::make_shared<const std::string>(p.a.rich);
            wb.setCell(id, row, p.col, x);
        } else wb.setInput(id, row, p.col, guard(!typed && p.t.kind != Kind::Any ? editText(p.v, p.t.format) : p.a.text));
    }
    for (auto& [c, e] : formulas) { Cell x = s->at(row, c); x.formula = e; x.value = {}; wb.setCell(id, row, c, x); }
    wb.commit();
    return row;
}

}  // namespace cells
