#include "report.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <numeric>
#include <set>
#include <unordered_map>

#include "eval.h"
#include "format.h"
#include "keys.h"
#include "workbook.h"

namespace cells {

using namespace keyed;
using K = Expr::Kind;

static const char* const kMarks[kMarkKinds] = {"auto", "bar", "line", "area", "square", "circle", "text", "pie"};
const char* markName(MarkKind k) { return kMarks[int(k)]; }
bool markFromName(const std::string& s, MarkKind& out) {
    for (int i = 0; i < kMarkKinds; ++i) if (s == kMarks[i]) { out = MarkKind(i); return true; }
    return false;
}
const char* shelfName(Shelf s) {
    static const char* const n[kShelves] = {"columns", "rows", "color", "size", "label", "detail", "tooltip", "filter"};
    return n[int(s)];
}
std::vector<Pill>* Report::pills(Shelf s) {
    std::vector<Pill>* const l[kShelves] = {&across, &down, &color, &size, &label, &detail, &tip, nullptr};
    return l[int(s)];
}

// ---- keeping reports tidy ----

int Reports::freeId() const { int n = 0; for (auto& r : sheets) n = std::max(n, r.id); return newId(n); }
int Reports::freeFieldId() const { int n = 0; for (auto& f : fields) n = std::max(n, f.id); return newId(n); }
void Reports::tidy() {
    if (fields.size() > size_t(kMaxCalcFields)) fields.resize(kMaxCalcFields);
    if (sheets.size() > size_t(kMaxReports)) sheets.resize(kMaxReports);
    for (auto& f : fields) { f.name = oneLine(f.name); if (f.name.empty()) f.name = "Calculation " + std::to_string(f.id); }
    for (auto& r : sheets) {
        auto fix = [&](Pill& p) {
            const CalcField* f = p.field ? field(p.field) : nullptr;
            if (p.field && (!f || f->sheet != r.sheet)) return false;
            if (p.field) p.col = -1;
            if (p.col < -1 || p.col >= kMaxCols) return false;
            if (p.rows()) p.calc = Calc::None;
            else if (p.total && p.col >= 0 && p.calc == Calc::None) p.calc = Calc::Filled;
            p.most = std::clamp(p.most, 0, 1000);
            return true;
        };
        for (int s = 0; s < int(Shelf::Filters); ++s) {
            auto& l = *r.pills(Shelf(s));
            std::erase_if(l, [&](Pill& p) { return !fix(p); });
            const size_t most = Shelf(s) == Shelf::Color || Shelf(s) == Shelf::Size ? 1 : kMaxShelf;
            if (l.size() > most) l.resize(most);
        }
        std::erase_if(r.size, [](const Pill& p) { return !p.total; });
        std::erase_if(r.filters, [&](ReportFilter& f) { return !fix(f.field) || f.field.rows(); });
        if (r.filters.size() > 20) r.filters.resize(20);
        for (auto& f : r.filters) if (f.values.size() > 5000) f.values.resize(5000);
        r.tone = std::clamp(r.tone, 0, kSeriesColors - 1);
    }
}
// Calls fn for every [field] outside of quoted text, and puts what it returns in its place
static std::string mapFields(const std::string& s, const std::function<std::string(const std::string&)>& fn) {
    std::string o;
    bool quoted = false;
    for (size_t p = 0; p < s.size(); ++p) {
        if (s[p] == '"') quoted = !quoted;
        if (quoted || s[p] != '[') { o += s[p]; continue; }
        std::string name;
        size_t e = p + 1;
        for (; e < s.size(); ++e) {
            if (s[e] == ']' && e + 1 < s.size() && s[e + 1] == ']') ++e;
            else if (s[e] == ']') break;
            name += s[e];
        }
        if (e >= s.size()) return o + s.substr(p);  // never closed: the parser says so
        o += fn(name);
        p = e;
    }
    return o;
}
static std::string bracket(const std::string& name) {
    std::string o = "[";
    for (char c : name) { o += c; if (c == ']') o += c; }
    return o + "]";
}
void Reports::remap(int sheet, const std::function<int(int)>& fn) {
    for (auto& f : fields) if (f.sheet == sheet) f.formula = mapFields(f.formula, [&](const std::string& n) {
        if (n.empty() || n[0] != '#') return "[" + n + "]";
        const int c = std::atoi(n.c_str() + 1);
        return "[#" + std::to_string(c < 0 ? c : fn(c)) + "]";
    });
    auto gone = [&](Pill& p) { return p.col >= 0 && (p.col = fn(p.col)) < 0; };
    for (auto& r : sheets) if (r.sheet == sheet) {
        for (int s = 0; s < int(Shelf::Filters); ++s) std::erase_if(*r.pills(Shelf(s)), gone);
        std::erase_if(r.filters, [&](ReportFilter& f) { return gone(f.field); });
    }
}
void Reports::renameOptions(int sheet, int col, const std::map<std::string, std::string>& names) {
    for (auto& r : sheets) if (r.sheet == sheet) for (auto& f : r.filters) if (f.field.col == col)
        for (auto& v : f.values) if (const auto n = names.find(lower(v)); n != names.end()) v = n->second;
}

// ---- calculated fields ----

std::string fieldName(const Workbook& wb, int sheet, int col) {
    const std::string n = columnLabel(wb, sheet, col);
    for (int c = 0; c < col; ++c) if (lower(columnLabel(wb, sheet, c)) == lower(n)) return n + " (" + colName(col) + ")";
    return n;
}
std::string showFormula(const Workbook& wb, int sheet, const std::string& stored) {
    return mapFields(stored, [&](const std::string& n) -> std::string {
        const int id = n.size() > 1 ? std::atoi(n.c_str() + 1) : 0;
        if (!n.empty() && n[0] == '#') return id < 0 ? "[?]" : bracket(fieldName(wb, sheet, id));
        const CalcField* f = wb.reports().field(id);
        return f ? bracket(f->name) : "[?]";
    });
}
std::string storeFormula(const Workbook& wb, int sheet, const std::string& typed, std::string* why) {
    std::map<std::string, std::string> all;
    for (int c = 0, n = columnsInUse(wb, sheet); c < n; ++c) { all.try_emplace(lower(fieldName(wb, sheet, c)), "[#" + std::to_string(c) + "]"); all.try_emplace("column " + lower(colName(c)), "[#" + std::to_string(c) + "]"); }
    for (auto& f : wb.reports().fields) if (f.sheet == sheet) all.try_emplace(lower(f.name), "[@" + std::to_string(f.id) + "]");
    std::string t = trim(typed);
    if (!t.empty() && t[0] == '=') t = trim(t.substr(1));
    return mapFields(t, [&](const std::string& n) {
        const auto i = all.find(lower(trim(n)));
        if (i != all.end()) return i->second;
        if (why && why->empty()) *why = n == "?" ? "A field that this used was deleted" : "There's no field called " + n;
        return std::string("[#-1]");
    });
}

namespace {
// Functions that make one answer of many rows
bool totals(const Workbook& wb, const Expr& e) {
    static const std::set<std::string> l = {"SUM", "AVERAGE", "AVG", "AVERAGEA", "COUNT", "COUNTA", "COUNTD", "COUNTBLANK", "MEDIAN", "MODE", "MODE.SNGL", "STDEV", "STDEV.S", "STDEV.P", "STDEVP", "VAR", "VAR.S", "VAR.P", "VARP",
        "PRODUCT", "SUMSQ", "SUMPRODUCT", "LARGE", "SMALL", "PERCENTILE", "PERCENTILE.INC", "PERCENTILE.EXC", "QUARTILE", "QUARTILE.INC", "QUARTILE.EXC", "GEOMEAN", "HARMEAN", "TRIMMEAN", "SKEW", "KURT", "AVEDEV", "DEVSQ",
        "CORREL", "PEARSON", "SLOPE", "INTERCEPT", "RSQ", "COVARIANCE.P", "COVARIANCE.S", "MINA", "MAXA", "ROWS", "UNIQUE", "TEXTJOIN", "IRR", "NPV"};
    if (e.kind != K::Call) return false;
    if (e.text == "MIN" || e.text == "MAX") return e.args.size() == 1;  // of two fields, they compare them in each row
    if (l.count(e.text)) return true;
    if (const ScriptFunction* f = const_cast<Workbook&>(wb).engine().find(e.text)) return std::any_of(f->params.begin(), f->params.end(), [](auto& p) { return p.type == "range"; });
    return false;
}
struct Compiled {
    ExprPtr expr;
    std::vector<std::string> names;  // in the formula
    std::vector<int> cols, fields;   // what they stand for: a column, or the calculated field where that is -1
    bool total = false, adds = false;
    std::string error;
};
// Only names the compiler itself makes look like this
std::string nameFor(size_t i) { return "CELLS_FIELD_" + std::to_string(i) + "_"; }

class Compiler {
public:
    explicit Compiler(const Workbook& w) : wb(w) {}
    const Compiled& field(int id) {
        if (const auto i = done.find(id); i != done.end()) return i->second;
        static const Compiled loop{{}, {}, {}, {}, false, false, "This field goes around in a circle: it uses itself"};
        static const Compiled gone{{}, {}, {}, {}, false, false, "A field that this used was deleted"};
        if (!open.insert(id).second) return loop;
        const CalcField* f = wb.reports().field(id);
        const Compiled c = f ? compile(*f) : gone;
        open.erase(id);
        return done[id] = c;
    }
    Compiled compile(const CalcField& f) {
        Compiled c;
        if (trim(f.formula).empty()) { c.error = "Write a formula, such as SUM([Price]) or [Price] * 2"; return c; }
        bool lost = false;
        const std::string text = mapFields(f.formula, [&](const std::string& n) {
            const int id = n.size() > 1 ? std::atoi(n.c_str() + 1) : -1;
            const bool col = !n.empty() && n[0] == '#';
            if (id < 0 || (!col && id == 0)) { lost = true; return std::string("0"); }
            for (size_t i = 0; i < c.names.size(); ++i) if (c.cols[i] == (col ? id : -1) && c.fields[i] == (col ? 0 : id)) return c.names[i];
            c.names.push_back(nameFor(c.names.size()));
            c.cols.push_back(col ? id : -1);
            c.fields.push_back(col ? 0 : id);
            return c.names.back();
        });
        if (lost) { c.error = "A field that this used was deleted"; return c; }
        // By itself first, for messages that make sense
        if (const ParseResult r = parseFormula(mapFields(f.formula, [](const std::string&) { return std::string("1"); }), [&](const std::string& n) { return wb.sheetByName(n); }); !r.expr) { c.error = r.error; return c; }
        std::string with = "LET(";
        for (auto& n : c.names) with += n + ",0,";
        const ParseResult r = parseFormula(c.names.empty() ? text : with + text + "\n)", [&](const std::string& n) { return wb.sheetByName(n); });
        if (!r.expr) { c.error = r.error; return c; }
        c.expr = simpler(c.names.empty() ? r.expr : r.expr->args.back());
        for (int id : c.fields) if (id) if (const Compiled& o = field(id); !o.error.empty()) { c.error = o.error; return c; }
        check(c, *c.expr, false, false);
        if (c.error.empty() && c.total && !outside.empty()) c.error = outside + " is outside of a total. Put it in a function such as SUM, MIN or MAX";
        outside.clear();
        if (c.total) c.adds = adds(c, *c.expr);
        return c;
    }

private:
    const Workbook& wb;
    std::map<int, Compiled> done;
    std::set<int> open;
    std::string outside;

    static ExprPtr call(const char* fn, std::vector<ExprPtr> args) { auto e = std::make_shared<Expr>(); e->kind = K::Call; e->text = fn; e->args = std::move(args); return e; }
    static ExprPtr number(double n) { auto e = std::make_shared<Expr>(); e->kind = K::Number; e->num = n; return e; }
    // Names that people know from elsewhere
    static ExprPtr simpler(const ExprPtr& e) {
        auto n = std::make_shared<Expr>(*e);
        for (auto& a : n->args) a = simpler(a);
        if (n->kind == K::Call && n->text == "AVG") n->text = "AVERAGE";
        if (n->kind == K::Call && n->text == "COUNTD" && n->args.size() == 1) return call("IFERROR", {call("ROWS", {call("UNIQUE", {call("TOCOL", {n->args[0], number(1)})})}), number(0)});
        return n;
    }
    std::string shown(const Compiled& c, size_t i) const { if (c.cols[i] >= 0) return "a field"; const CalcField* f = wb.reports().field(c.fields[i]); return f ? bracket(f->name) : "a field"; }
    void check(Compiled& c, const Expr& e, bool inside, bool local) {
        if (!c.error.empty()) return;
        if (e.kind == K::Ref || e.kind == K::Range) { c.error = "Calculated fields work with columns, not cells. Write a column as [Price]"; return; }
        if (e.kind == K::Name) for (size_t i = 0; i < c.names.size(); ++i) if (upper(e.text) == c.names[i]) {
            const bool total = c.fields[i] && field(c.fields[i]).total;
            if (total && inside) c.error = shown(c, i) + " is a total already, so it can't be in another one";
            else if (total) c.total = true;
            else if (!inside && outside.empty()) outside = shownName(c, i);
        }
        if (e.kind == K::Call && !findBuiltin(e.text) && !const_cast<Workbook&>(wb).engine().find(e.text)) {
            bool named = false;  // something made with LET
            for (char ch : e.text) named = named || ch == '_';
            if (!local && !named) { c.error = "There's no function called " + e.text; return; }
        }
        const bool sums = totals(wb, e);
        if (sums) c.total = true;
        for (auto& a : e.args) if (a) check(c, *a, inside || sums, local || e.text == "LET" || e.text == "LAMBDA");
    }
    std::string shownName(const Compiled& c, size_t i) const { if (c.cols[i] >= 0) return at ? bracket(fieldName(wb, at, c.cols[i])) : "A field"; return shown(c, i); }
    // Whether the answers for some rows add up to the answer for all of them
    bool adds(const Compiled& c, const Expr& e) {
        switch (e.kind) {
            case K::Name: for (size_t i = 0; i < c.names.size(); ++i) if (upper(e.text) == c.names[i]) return c.fields[i] && field(c.fields[i]).adds; return false;
            case K::Paren: case K::Unary: case K::Percent: return adds(c, *e.args[0]);
            case K::Call: return e.text == "SUM" || e.text == "COUNT" || e.text == "COUNTA";
            case K::Binary: {
                const bool l = e.args[0]->kind == K::Number, r = e.args[1]->kind == K::Number;
                if (e.op == '+' || e.op == '-') return adds(c, *e.args[0]) && adds(c, *e.args[1]);
                if (e.op == '*') return (l && adds(c, *e.args[1])) || (r && adds(c, *e.args[0]));
                return e.op == '/' && r && adds(c, *e.args[0]);
            }
            default: return false;
        }
    }

public:
    int at = 0;  // the sheet, for the names of columns
};

bool isBlank(const Value& v) { return v.isBlank() || (v.isText() && trim(v.str()).empty()); }
std::string textOf(const Value& v, const std::string& f) { return v.isBool() ? (v.boolean() ? "Checked" : "Not checked") : v.isError() ? errText(v.err()) : oneLine(formatValue(v, f)); }

// The fields of a sheet, for some of its rows. Everything after this counts places in `rows`.
struct Source {
    const Workbook& wb;
    const int id;
    const Sheet* s;
    std::vector<int> rows;
    Compiler compiler;
    std::map<int, FieldInfo> infos;
    std::map<int, std::shared_ptr<Matrix>> cols, calcs;
    std::set<std::string> mistakes;  // the fields with one

    Source(const Workbook& w, int sheet, std::vector<int> r) : wb(w), id(sheet), s(w.sheet(sheet)), rows(std::move(r)), compiler(w) { compiler.at = sheet; }
    std::shared_ptr<Matrix> column(int c) {
        auto& m = cols[c];
        if (!m) { m = std::make_shared<Matrix>(int(rows.size()), 1); for (size_t i = 0; i < rows.size(); ++i) m->v[i] = heldAt(*s, rows[i], c); }
        return m;
    }
    std::shared_ptr<Matrix> calc(int f) {
        auto& m = calcs[f];
        if (m) return m;
        m = std::make_shared<Matrix>(int(rows.size()), 1);
        m->v = byRow(compiler.field(f));
        return calcs[f];
    }
    std::vector<Value> byRow(const Compiled& c) {
        std::vector<std::shared_ptr<Matrix>> l;
        for (size_t i = 0; i < c.names.size(); ++i) l.push_back(c.cols[i] >= 0 ? column(c.cols[i]) : calc(c.fields[i]));
        if (!c.expr || !c.error.empty()) return std::vector<Value>(rows.size(), Value::error(Err::Name));
        return evaluateRows(const_cast<Workbook&>(wb), id, c.expr, c.names, l, int(rows.size()));
    }
    Value total(const Compiled& c, const std::vector<int>& at) {
        if (!c.expr || !c.error.empty()) return Value::error(Err::Name);
        if (at.empty()) return {};
        std::vector<std::shared_ptr<Matrix>> l;
        for (size_t i = 0; i < c.names.size(); ++i) {
            if (c.fields[i]) if (const Compiled& o = compiler.field(c.fields[i]); o.total) { auto m = std::make_shared<Matrix>(0, 1); m->v = {total(o, at)}; l.push_back(m); continue; }
            const auto whole = c.cols[i] >= 0 ? column(c.cols[i]) : calc(c.fields[i]);
            if (at.size() == rows.size()) { l.push_back(whole); continue; }
            auto m = std::make_shared<Matrix>(int(at.size()), 1);
            for (size_t k = 0; k < at.size(); ++k) m->v[k] = whole->v[at[k]];
            l.push_back(m);
        }
        return evaluateTotal(const_cast<Workbook&>(wb), id, c.expr, c.names, l);
    }
    // `f` may be one that isn't in the workbook yet
    FieldInfo info(const CalcField& f, const Compiled& c) {
        FieldInfo o;
        o.error = c.error;
        o.total = c.total;
        o.adds = c.adds;
        o.format = f.format;
        if (!o.error.empty()) return o;
        if (o.format.empty()) o.format = likely(c);
        std::vector<int> all(rows.size());
        std::iota(all.begin(), all.end(), 0);
        std::vector<Value> v;
        if (c.total) v = {total(c, all)};
        else { Source few(wb, id, std::vector<int>(rows.begin(), rows.begin() + std::min<size_t>(rows.size(), 300))); v = few.byRow(c); }
        int n = 0, numbers = 0, bools = 0;
        for (auto& x : v) if (!isBlank(x) && !x.isError()) { ++n; numbers += x.isNumber(); bools += x.isBool(); }
        o.kind = !n || numbers * 2 > n ? isDateFormat(o.format) ? ColumnKind::Date : ColumnKind::Number : bools * 2 > n ? ColumnKind::Bool : ColumnKind::Text;
        for (auto& x : v) if (o.sample.empty() && !isBlank(x)) o.sample = show(x, o.format);
        return o;
    }
    const FieldInfo& info(int f) {
        const auto i = infos.find(f);
        if (i != infos.end()) return i->second;
        const CalcField* x = wb.reports().field(f);
        return infos[f] = info(x ? *x : CalcField(), compiler.field(f));
    }
    static std::string show(const Value& v, const std::string& f) {
        if (!v.isNumber() || !f.empty()) return textOf(v, f);
        const double n = std::round(v.num() * 100) / 100;
        return formatValue(Value::number(std::abs(v.num()) < 0.01 ? v.num() : n), std::abs(n) < 1000 ? "" : n == std::round(n) ? "#,##0" : "#,##0.00");
    }
    // Money stays money when it is added up, and dates stay dates
    std::string likely(const Compiled& c) {
        static const std::set<std::string> dates = {"DATE", "TODAY", "EDATE", "EOMONTH", "DATEVALUE", "WORKDAY", "NOW"}, keeps = {"SUM", "AVERAGE", "MIN", "MAX", "MEDIAN", "ROUND", "ROUNDUP", "ROUNDDOWN", "ABS", "IF", "IFERROR", "N"};
        const Expr* top = c.expr.get();
        while (top->kind == K::Paren) top = top->args[0].get();
        if (top->kind == K::Call && dates.count(top->text)) return "m/d/yyyy";
        bool plain = true;
        int over = 0;
        visit(c.expr, [&](const Expr& e) {
            if (e.kind == K::Call && !keeps.count(e.text)) plain = false;
            if (e.kind == K::Binary && std::string("=<>LGN&^").find(e.op) != std::string::npos && e.op) plain = false;
            if (e.kind == K::Binary && e.op == '/') visit(e.args[1], [&](const Expr& x) { over += x.kind == K::Name; });
        });
        if (!plain || over) return {};
        std::string f;
        for (size_t i = 0; i < c.names.size(); ++i) {
            std::string g;
            if (c.cols[i] >= 0) { const ColumnType* t = wb.lookType(id, c.cols[i]); if (t && t->kind == Kind::Currency) g = t->format; else if (t && t->dated() && c.names.size() == 1 && top->kind != K::Binary) g = t->format; }
            else if (const std::string x = info(c.fields[i]).format; x.find('%') == x.npos) g = x;
            if (f.empty()) f = g;
        }
        return f;
    }

    bool isTotal(const Pill& p) { return p.field && info(p.field).total; }
    Pill fix(Pill p) {  // a formula that was changed can mean something else where it is used
        if (!p.field) return p;
        const FieldInfo& i = info(p.field);
        if (i.total) { p.total = true; p.calc = Calc::None; }
        else if (p.total) { const auto& l = calcsFor(i.kind); if (std::find(l.begin(), l.end(), p.calc) == l.end()) p.calc = l.front(); }
        return p;
    }
    ColumnKind kind(const Pill& p) { return p.field ? info(p.field).kind : p.col >= 0 ? columnKind(wb, id, p.col) : ColumnKind::Text; }
    const std::vector<Value>& values(const Pill& p) { return p.field ? calc(p.field)->v : column(p.col)->v; }

    struct Number { double v = kNone; std::string format, text; };
    Number number(const Pill& p, const std::vector<int>& at) {
        Number o;
        if (p.rows()) { o.v = double(at.size()); o.format = "#,##0"; return o; }
        if (isTotal(p)) {
            const Value v = total(compiler.field(p.field), at);
            o.format = info(p.field).format;
            if (v.isError()) { if (v.err() != Err::Div0) mistakes.insert(wb.reports().field(p.field)->name); }  // nothing to divide by: no answer
            else if (v.isNumber()) o.v = v.num();
            else if (!isBlank(v)) o.text = textOf(v, {});
            return o;
        }
        if (p.col >= 0) {
            std::vector<int> r(at.size());
            for (size_t i = 0; i < at.size(); ++i) r[i] = rows[at[i]];
            const CalcResult c = calculate(wb, id, r.data(), int(r.size()), p.col, p.calc);
            if (!c.error.empty()) mistakes.insert(columnLabel(wb, id, p.col));
            else if (c.value) { o.v = *c.value; o.format = c.format; }
            else if (additive(p)) o.v = 0;
            if (p.calc >= Calc::Filled && o.format.empty()) o.format = "#,##0";
            return o;
        }
        const auto& all = values(p);
        const FieldInfo& i = info(p.field);
        if (p.calc >= Calc::Filled) {
            int full = 0, on = 0;
            std::set<std::string> seen;
            for (int k : at) { const Value& v = all[k]; on += v.isBool() && v.boolean(); if (isBlank(v)) continue; ++full; if (p.calc == Calc::Unique) seen.insert(lower(textOf(v, i.format))); }
            const double n = double(std::max<size_t>(1, at.size()));
            o.format = "#,##0";
            switch (p.calc) {
                case Calc::Filled: o.v = full; break;
                case Calc::Blank: o.v = n - full; break;
                case Calc::Unique: o.v = double(seen.size()); break;
                case Calc::Checked: o.v = on; break;
                case Calc::Unchecked: o.v = n - on; break;
                default: o.v = (p.calc == Calc::PercentFilled ? full : p.calc == Calc::PercentBlank ? n - full : on) / n; o.format = "0.0%";
            }
            return o;
        }
        std::vector<double> x;
        for (int k : at) { const Value& v = all[k]; if (v.isError()) { mistakes.insert(wb.reports().field(p.field)->name); return o; } if (v.isNumber()) x.push_back(v.num()); }
        o.format = isDateFormat(i.format) && p.calc != Calc::Min && p.calc != Calc::Max ? std::string() : i.format;
        if (x.empty() || (p.calc == Calc::Deviation && x.size() < 2)) { if (p.calc == Calc::Sum) o.v = 0; return o; }
        o.v = statistic(x, p.calc);
        if (o.format.empty()) o.v = std::round(o.v * 1e10) / 1e10;
        return o;
    }
    bool additive(const Pill& p) { return p.rows() || (isTotal(p) ? info(p.field).adds : p.calc == Calc::Sum || p.calc == Calc::Filled || p.calc == Calc::Blank || p.calc == Calc::Checked || p.calc == Calc::Unchecked); }
    Keys keys(const Pill& p, const std::vector<int>& at) {
        if (p.rows()) {
            Keys k;
            for (size_t i = 0; i < at.size(); ++i) {
                std::string n = rowName(wb, id, rows[at[i]]);
                if (n.empty()) n = "Row " + std::to_string(rows[at[i]] + 1);
                k.first.push_back(int(i));
                k.list.push_back(int(i));
                k.keys.push_back({oneLine(n), oneLine(n), Value::number(double(i)), -1, false});
            }
            k.first.push_back(int(at.size()));
            return k;
        }
        const ColumnKind what = kind(p);
        if (p.ranges && what == ColumnKind::Number) {
            std::vector<double> x;
            const auto& v = values(p);
            std::string f = p.field ? info(p.field).format : std::string();
            for (int i : at) { x.push_back(v[i].isNumber() ? v[i].num() : kNone); if (p.col >= 0 && f.empty() && v[i].isNumber()) f = wb.formatAt(*s, rows[i], p.col); }
            return binKeys(x, f == "General" ? std::string() : f, 0);
        }
        if (p.field) { std::vector<Value> v; for (int i : at) v.push_back(values(p)[i]); return keysOf(v, what, info(p.field).format, p.step); }
        std::vector<int> r;
        for (int i : at) r.push_back(rows[i]);
        return keysOf(wb, *s, r, p.col, p.step);
    }
};
std::vector<int> everyPlace(size_t n) { std::vector<int> l(n); std::iota(l.begin(), l.end(), 0); return l; }

// A limit as a number; for days, the first or the last one the words mean
std::optional<double> limitOf(const std::string& t, ColumnKind k, bool last) {
    if (trim(t).empty()) return {};
    if (k == ColumnKind::Date) {
        double a = 0, b = 0;
        if (dateWords(t, std::floor(nowSerial()), a, b)) return last ? b : a;
    }
    return textToNumber(trim(t));
}
struct Limits2 { std::optional<double> least, most; bool day = false;
    bool holds(double v) const { if (day) v = std::floor(v); return !(least && v < *least - 1e-9) && !(most && v > *most + 1e-9); } };
Limits2 limitsOf(const ReportFilter& f, ColumnKind k) { return {limitOf(f.least, k, false), limitOf(f.most, k, true), k == ColumnKind::Date}; }
}  // namespace

FieldInfo fieldInfo(const Workbook& wb, const CalcField& f) {
    Source s(wb, f.sheet, matchingRows(wb, f.sheet, {}));
    if (!s.s) { FieldInfo i; i.error = "The sheet this works with was deleted"; return i; }
    // It isn't in the workbook yet, or not like this, so what uses itself has to be found from here
    std::set<int> seen;
    std::function<bool(const std::string&)> uses = [&](const std::string& t) {
        bool yes = false;
        mapFields(t, [&](const std::string& n) { if (n.size() > 1 && n[0] == '@') { const int id = std::atoi(n.c_str() + 1); if (id == f.id) yes = true; else if (seen.insert(id).second) if (const CalcField* o = wb.reports().field(id)) yes = uses(o->formula) || yes; } return std::string(); });
        return yes;
    };
    if (f.id && uses(f.formula)) { FieldInfo i; i.error = "This field goes around in a circle: it uses itself"; return i; }
    return s.info(f, s.compiler.compile(f));
}

// ---- fields on shelves ----

ColumnKind pillKind(const Workbook& wb, int sheet, const Pill& p) {
    if (!p.field) return p.col >= 0 ? columnKind(wb, sheet, p.col) : ColumnKind::Text;
    const CalcField* f = wb.reports().field(p.field);
    return f ? fieldInfo(wb, *f).kind : ColumnKind::Text;
}
std::string pillName(const Workbook& wb, int sheet, const Pill& p) {
    if (p.rows()) return p.total ? "Number of rows" : "Each row";
    const CalcField* f = p.field ? wb.reports().field(p.field) : nullptr;
    if (p.field && !f) return "?";
    if (p.total) {
        if (p.col >= 0) return measureName(wb, sheet, {p.calc, p.col});
        static const char* const names[kCalcCount] = {"", "Sum of ", "Average ", "Median ", "Smallest ", "Largest ", "Range of ", "Standard deviation of ", "Filled in, ", "Empty, ", "Different values, ", "Percent filled in, ", "Percent empty, ", "Checked, ", "Not checked, ", "Percent checked, "};
        return names[int(p.calc)] + f->name;
    }
    const std::string n = f ? f->name : columnLabel(wb, sheet, p.col);
    static const char* const steps[] = {"", "Day of ", "Week of ", "Month of ", "Quarter of ", "Year of "};
    if (p.step != DateStep::Auto) return steps[int(p.step)] + n;
    return p.ranges ? n + ", in ranges" : n;
}
bool isMeasure(const Workbook& wb, int sheet, int col, int field) {
    if (field) { const CalcField* f = wb.reports().field(field); if (!f) return false; const FieldInfo i = fieldInfo(wb, *f); return i.total || (i.kind == ColumnKind::Number && i.error.empty()); }
    const ColumnType* t = wb.lookType(sheet, col);
    return !(t && t->stamped()) && columnKind(wb, sheet, col) == ColumnKind::Number;
}
Pill columnPill(const Workbook& wb, int sheet, int col, int field) {
    Pill p;
    p.col = field ? -1 : col;
    p.field = field;
    if (!p.col && !field && col < 0) return p;
    if (col < 0 && !field) { p.total = true; return p; }
    p.total = isMeasure(wb, sheet, col, field);
    if (!p.total) return p;
    if (field) { const CalcField* f = wb.reports().field(field); if (!fieldInfo(wb, *f).total) p.calc = Calc::Sum; return p; }
    const ColumnType* t = wb.lookType(sheet, col);
    p.calc = t && t->kind == Kind::Percent ? Calc::Average : Calc::Sum;
    return p;
}
std::vector<int> reportColumns(const Workbook& wb, int sheet) {
    std::vector<int> l = pageColumns(wb, sheet);
    if (const Sheet* s = wb.sheet(sheet); s && columnsInUse(wb, sheet) > s->primary) l.insert(std::lower_bound(l.begin(), l.end(), s->primary), s->primary);
    return l;
}
static bool anyTotal(const std::vector<Pill>& l) { return std::any_of(l.begin(), l.end(), [](auto& p) { return p.total; }); }
static bool anyPart(const std::vector<Pill>& l) { return std::any_of(l.begin(), l.end(), [](auto& p) { return !p.total; }); }
void addPill(const Workbook& wb, Report& r, const Pill& p) {
    const bool date = !p.total && pillKind(wb, r.sheet, p) == ColumnKind::Date;
    auto put = [&](std::vector<Pill>& l) {  // headings come before numbers
        if (p.total) l.push_back(p); else l.insert(std::find_if(l.begin(), l.end(), [](auto& x) { return x.total; }), p);
    };
    if (p.total) {
        const bool a = anyTotal(r.across), d = anyTotal(r.down);
        if (a || d) { const bool dots = a != d && !anyPart(r.across) && !anyPart(r.down); put(dots == a ? r.down : r.across); return; }
        put(anyPart(r.down) && !anyPart(r.across) ? r.across : r.down);
        return;
    }
    if (p.rows()) { r.detail.push_back(p); return; }
    const bool dots = anyTotal(r.across) && anyTotal(r.down);
    if (dots) { if (r.color.empty()) r.color = {p}; else r.detail.push_back(p); return; }
    if (date || (!anyPart(r.across) && !anyTotal(r.across))) { if (date && anyTotal(r.across)) put(r.down); else put(r.across); return; }
    if (anyTotal(r.across) && !anyPart(r.down)) { put(r.down); return; }
    if ((anyTotal(r.across) || anyTotal(r.down)) && r.color.empty()) { r.color = {p}; return; }
    put(r.down);
}
std::vector<std::string> pillValues(const Workbook& wb, int sheet, const Pill& pill, size_t limit) {
    Source s(wb, sheet, matchingRows(wb, sheet, {}));
    std::vector<std::string> out;
    if (!s.s || (pill.field && (!wb.reports().field(pill.field) || !s.info(pill.field).error.empty()))) return out;
    const Keys k = s.keys(pill, everyPlace(s.rows.size()));
    std::vector<const Key*> l;
    std::vector<char> used(k.keys.size());
    for (int i : k.list) used[i] = 1;
    for (size_t i = 0; i < k.keys.size(); ++i) if (used[i]) l.push_back(&k.keys[i]);
    if (!k.dates && !k.ranges) std::stable_sort(l.begin(), l.end(), [](auto* a, auto* b) { return before(*a, *b); });
    for (auto* x : l) if (out.size() < limit) out.push_back(x->label);
    return out;
}
std::string filterText(const Workbook& wb, int sheet, const ReportFilter& f) { return filterText(pillName(wb, sheet, f.field), f); }
std::string filterText(const std::string& n, const ReportFilter& f) {
    if (!f.values.empty()) {
        std::string v;
        for (size_t i = 0; i < f.values.size() && i < 3; ++i) v += (i ? ", " : "") + f.values[i];
        if (f.values.size() > 3) v += " and " + std::to_string(f.values.size() - 3) + " more";
        return n + (f.exclude ? ": not " : ": ") + v;
    }
    if (!f.least.empty() && f.least == f.most) return n + ": " + f.least;
    if (!f.least.empty() && !f.most.empty()) return n + ": " + f.least + " to " + f.most;
    if (!f.least.empty()) return n + ": from " + f.least;
    if (!f.most.empty()) return n + ": up to " + f.most;
    return n + ": all";
}
std::string badLimit(const Workbook& wb, int sheet, const ReportFilter& f) {
    const ColumnKind k = pillKind(wb, sheet, f.field);
    for (auto* t : {&f.least, &f.most}) if (!trim(*t).empty() && !limitOf(*t, k, false)) return k == ColumnKind::Date ? "\"" + *t + "\" isn't a date. Write 1/31/2027, or words such as today or 30 days ago" : "\"" + *t + "\" isn't a number";
    const Limits2 l = limitsOf(f, k);
    return l.least && l.most && *l.least > *l.most ? "The first has to be smaller than the second" : std::string();
}

// ---- ready-made visuals ----

namespace {
struct Used { std::vector<Pill> parts, totals; int dates = 0; };
Used usedIn(const Workbook& wb, const Report& r) {
    Used u;
    auto add = [](std::vector<Pill>& l, const Pill& p) { if (std::none_of(l.begin(), l.end(), [&](auto& x) { return x.same(p); })) l.push_back(p); };
    for (auto* l : {&r.across, &r.down, &r.color, &r.detail, &r.label}) for (auto& p : *l) if (!p.total) add(u.parts, p);
    for (auto* l : {&r.down, &r.across, &r.size, &r.color, &r.label}) for (auto& p : *l) if (p.total) add(u.totals, p);
    // Dates first, then the rest in the order they had
    std::stable_sort(u.parts.begin(), u.parts.end(), [&](auto& a, auto& b) { const bool x = pillKind(wb, r.sheet, a) == ColumnKind::Date, y = pillKind(wb, r.sheet, b) == ColumnKind::Date; return x && !y; });
    for (auto& p : u.parts) u.dates += pillKind(wb, r.sheet, p) == ColumnKind::Date;
    return u;
}
}  // namespace
bool canShow(const Workbook& wb, const Report& r, Visual v) {
    const Used u = usedIn(wb, r);
    const size_t d = u.parts.size(), m = u.totals.size();
    switch (v) {
        case Visual::Table: return d + m > 0;
        case Visual::Highlight: case Visual::HeatMap: case Visual::Bars: case Visual::Pie: case Visual::Tree: case Visual::Bubbles: return d > 0;
        case Visual::Stacked: case Visual::Beside: return d > 1;
        case Visual::Lines: case Visual::Area: return u.dates > 0 || std::any_of(u.parts.begin(), u.parts.end(), [](auto& p) { return p.ranges; });
        case Visual::Scatter: return m > 1;
        case Visual::Histogram: return std::any_of(u.totals.begin(), u.totals.end(), [&](const Pill& p) { return !p.rows() && pillKind(wb, r.sheet, p) == ColumnKind::Number && !(p.field && p.calc == Calc::None); });
    }
    return false;
}
void showAs(const Workbook& wb, Report& r, Visual v) {
    if (!canShow(wb, r, v)) return;
    Used u = usedIn(wb, r);
    auto &d = u.parts, &m = u.totals;
    if (m.empty()) m.push_back([] { Pill p; p.total = true; return p; }());
    r.across.clear(); r.down.clear(); r.color.clear(); r.size.clear(); r.label.clear(); r.detail.clear();
    r.mark = MarkKind::Auto;
    r.stack = Stack::Stacked;
    const auto rest = [&](size_t from) { return std::vector<Pill>(d.begin() + std::min(from, d.size()), d.end()); };
    const auto one = [&] { if (m.size() > 1) r.tip.insert(r.tip.end(), m.begin() + 1, m.end()); };
    auto crossed = [&](bool heads) {  // the first field on top when there are two or more, and no numbers there
        if (d.size() > 1 && !heads) { r.across = {d[0]}; r.down = rest(1); } else r.down = d;
    };
    switch (v) {
        case Visual::Table: r.mark = MarkKind::Text; crossed(m.size() > 1); if (m.size() > 1) r.across = m; else r.label = m; break;
        case Visual::Highlight: r.mark = MarkKind::Square; crossed(false); r.color = {m[0]}; r.label = {m[0]}; one(); break;
        case Visual::HeatMap: r.mark = MarkKind::Square; crossed(false); r.size = {m[0]}; r.color = {m[m.size() > 1]}; break;
        case Visual::Bars: r.mark = MarkKind::Bar; if (u.dates) { r.across = {d[0]}; r.down = rest(1); r.down.insert(r.down.end(), m.begin(), m.end()); } else { r.down = d; r.across = m; } break;
        case Visual::Stacked: r.mark = MarkKind::Bar; r.across = {d[0]}; r.color = {d[1]}; r.down = rest(2); r.down.push_back(m[0]); one(); break;
        case Visual::Beside: r.mark = MarkKind::Bar; r.stack = Stack::Beside; r.across = {d[0]}; r.color = {d[1]}; r.down = rest(2); r.down.push_back(m[0]); one(); break;
        case Visual::Lines: case Visual::Area: {
            r.mark = v == Visual::Lines ? MarkKind::Line : MarkKind::Area;
            size_t at = 0;
            while (at + 1 < d.size() && !d[at].ranges && pillKind(wb, r.sheet, d[at]) != ColumnKind::Date) ++at;
            r.across = {d[at]};
            d.erase(d.begin() + at);
            if (!d.empty()) r.color = {d[0]};
            r.down = rest(1);
            r.down.insert(r.down.end(), m.begin(), m.end());
            break;
        }
        case Visual::Pie: r.mark = MarkKind::Pie; r.color = {d.back()}; d.pop_back(); r.across = d; r.size = {m[0]}; one(); break;
        case Visual::Scatter: {
            r.mark = MarkKind::Circle; r.across = {m[0]}; r.down = {m[1]};
            if (m.size() > 2) r.size = {m[2]};
            if (d.empty()) r.detail = {Pill()}; else r.detail = {d[0]};
            if (d.size() > 1) { r.color = {d[1]}; r.detail.insert(r.detail.end(), d.begin() + 2, d.end()); }
            break;
        }
        case Visual::Tree: r.mark = MarkKind::Square; r.size = {m[0]}; r.color = {m[m.size() > 1]}; r.label = {d[0], m[0]}; r.detail = rest(1); break;
        case Visual::Bubbles: r.mark = MarkKind::Circle; r.size = {m[0]}; r.color = {d[0]}; r.label = {d[0]}; r.detail = rest(1); one(); break;
        case Visual::Histogram: {
            Pill p = *std::find_if(m.begin(), m.end(), [&](const Pill& p) { return !p.rows() && pillKind(wb, r.sheet, p) == ColumnKind::Number && !(p.field && p.calc == Calc::None); }), n;
            p.total = false; p.calc = Calc::None; p.ranges = true;
            n.total = true;
            r.mark = MarkKind::Bar; r.across = {p}; r.down = {n};
            if (!d.empty()) r.color = {d[0]};
            break;
        }
    }
    for (auto* l : {&r.across, &r.down}) if (l->size() > size_t(kMaxShelf)) l->resize(kMaxShelf);
}

// ---- names, and reports to start with ----

std::string reportTitle(const Workbook& wb, const Report& r) {
    if (!trim(r.name).empty()) return r.name;
    if (!wb.sheet(r.sheet)) return "Report";
    std::vector<std::string> what, by;
    auto add = [&](std::vector<std::string>& l, const Pill& p) { const std::string n = pillName(wb, r.sheet, p); if (std::find(l.begin(), l.end(), n) == l.end()) l.push_back(n); };
    for (auto* l : {&r.down, &r.across, &r.size, &r.label, &r.color}) for (auto& p : *l) if (p.total) add(what, p);
    for (auto* l : {&r.across, &r.down, &r.color, &r.detail}) for (auto& p : *l) if (!p.total) add(by, p);
    auto list = [](const std::vector<std::string>& l) { std::string o; for (size_t i = 0; i < l.size(); ++i) o += (!i ? "" : i + 1 == l.size() ? " and " : ", ") + l[i]; return o; };
    if (what.empty() && by.empty()) return "New report";
    if (what.size() > 3) what.resize(3);
    if (by.size() > 3) by.resize(3);
    const std::string w = what.empty() ? wb.sheetName(r.sheet) : what.size() == 1 && what[0] == "Number of rows" ? wb.sheetName(r.sheet) : list(what);
    return by.empty() ? w : w + " by " + list(by);
}
std::optional<Report> reportFrom(const Workbook& wb, const Chart& chart, const std::string& title, const std::string& text) {
    Chart c = chart;
    c.tidy();
    Report r;
    r.sheet = c.sheet;
    r.name = title;
    r.about = text;
    r.tone = c.color;
    r.target = c.target;
    r.stack = c.stack;
    r.numbers = c.numbers;
    if (c.filter.filters()) {
        if (!c.filter.sets.empty() || (!c.filter.all && c.filter.conditions.size() > 1)) return {};
        for (auto& x : c.filter.conditions) {
            if (!x.complete()) continue;
            ReportFilter f;
            f.field.col = x.col;
            const ColumnKind k = columnKind(wb, c.sheet, x.col);
            std::vector<std::string> lines;
            for (size_t p = 0; p <= x.value.size();) { const size_t e = std::min(x.value.find('\n', p), x.value.size()); if (const std::string l = trim(x.value.substr(p, e - p)); !l.empty()) lines.push_back(l); p = e + 1; }
            switch (x.op) {
                case Match::Is: case Match::AnyOf: case Match::IsNot: case Match::NoneOf:
                    if (k == ColumnKind::Date || k == ColumnKind::Number) { if (x.op != Match::Is) return {}; f.least = f.most = x.value; break; }
                    f.values = lines; f.exclude = x.op == Match::IsNot || x.op == Match::NoneOf; break;
                case Match::AtLeast: f.least = x.value; break;
                case Match::AtMost: f.most = x.value; break;
                case Match::Within: f.least = f.most = x.value; break;
                case Match::Empty: case Match::NotEmpty: f.values = {"Empty"}; f.exclude = x.op == Match::NotEmpty; break;
                default: return {};
            }
            r.filters.push_back(f);
        }
    }
    auto total = [](const Measure& m) { Pill p; p.total = true; p.calc = m.calc; p.col = m.calc == Calc::None ? -1 : m.col; return p; };
    Pill by;
    by.col = c.by;
    by.step = c.step;
    by.order = c.order;
    by.most = columnKind(wb, c.sheet, std::max(0, c.by)) == ColumnKind::Date ? 0 : c.most;
    const Pill first = total(c.measures[0]);
    if (c.kind == ChartKind::Number) { r.mark = MarkKind::Text; r.label = {first}; return r; }
    if (c.by < 0) return {};
    if (c.split >= 0 && !c.pie()) { Pill p; p.col = c.split; r.color = {p}; }
    if (c.tint && c.bars() && c.split < 0) { Pill p; p.col = c.by; r.color = {p}; }
    switch (c.kind) {
        case ChartKind::Scatter: {
            if (c.measures[0].col < 0) return {};
            Pill x, y;
            x.total = y.total = true;
            x.calc = y.calc = Calc::Average;  // of one row
            x.col = c.by; y.col = c.measures[0].col;
            r.across = {x}; r.down = {y}; r.detail = {Pill()}; r.mark = MarkKind::Circle;
            break;
        }
        case ChartKind::Pie: case ChartKind::Donut: by.most = std::min(by.most ? by.most : kSeriesColors, kSeriesColors); r.mark = MarkKind::Pie; r.color = {by}; r.size = {first}; break;
        default: {
            std::vector<Pill> l;
            for (auto& m : c.measures) { l.push_back(total(m)); if (c.split >= 0) break; }
            r.mark = c.bars() ? MarkKind::Bar : c.kind == ChartKind::Line ? MarkKind::Line : MarkKind::Area;
            (c.kind == ChartKind::Bar ? r.down : r.across) = {by};
            (c.kind == ChartKind::Bar ? r.across : r.down) = l;
        }
    }
    return r;
}
std::vector<std::pair<Report, std::pair<int, int>>> starterReports(const Workbook& wb, int sheet) {
    std::vector<std::pair<Report, std::pair<int, int>>> out;
    for (auto& c : starterCharts(wb, sheet)) if (auto r = reportFrom(wb, c, {}, {})) out.push_back({*r, {c.wide, c.tall}});
    return out;
}

// ---- what a report sheet shows ----

ReportData reportData(const Workbook& wb, const Report& report, const std::vector<ReportFilter>& more) {
    ReportData out;
    if (!wb.sheet(report.sheet)) { out.problem = "The sheet this showed was deleted. Undo brings it back."; return out; }
    if (report.empty()) { out.problem = "Put fields on Columns and Rows to start."; return out; }
    Source src(wb, report.sheet, matchingRows(wb, report.sheet, {}));
    Report r = report;
    for (int s = 0; s < int(Shelf::Filters); ++s) for (auto& p : *r.pills(Shelf(s))) {
        if (p.field && !src.info(p.field).error.empty()) { out.problem = wb.reports().field(p.field)->name + ": " + src.info(p.field).error + "."; return out; }
        p = src.fix(p);
    }
    std::erase_if(r.size, [](auto& p) { return !p.total; });
    for (auto& f : more) {
        std::erase_if(r.filters, [&](auto& x) { return x.field.same(f.field); });
        r.filters.push_back(f);
    }

    // Which rows count
    std::vector<int> at = everyPlace(src.rows.size());
    bool filtered = false;
    std::vector<ReportFilter> late;  // on totals, so on marks
    for (auto& f : r.filters) {
        if (!f.active()) continue;
        if (f.field.field && !src.info(f.field.field).error.empty()) { out.problem = wb.reports().field(f.field.field)->name + ": " + src.info(f.field.field).error + "."; return out; }
        f.field = src.fix(f.field);
        if (f.field.total) { late.push_back(f); continue; }
        filtered = true;
        std::vector<int> keep;
        if (!f.values.empty()) {
            std::set<std::string> want;
            for (auto& v : f.values) want.insert(lower(v));
            const Keys k = src.keys(f.field, at);
            std::vector<char> hit(k.keys.size());
            for (size_t i = 0; i < hit.size(); ++i) hit[i] = want.count(lower(k.keys[i].label)) > 0;
            for (size_t i = 0; i < at.size(); ++i) {
                bool any = false;
                for (int j = k.first[i]; j < k.first[i + 1]; ++j) any = any || hit[k.list[j]];
                if (any != f.exclude) keep.push_back(at[i]);
            }
        } else {
            const ColumnKind what = src.kind(f.field);
            const Limits2 l = limitsOf(f, what);
            const auto& v = src.values(f.field);
            for (int i : at) if ((!l.least && !l.most) || (v[i].isNumber() && l.holds(v[i].num()))) keep.push_back(i);
        }
        at = std::move(keep);
    }
    if (at.empty()) { out.problem = filtered ? "No rows match the filters." : "There are no rows yet."; return out; }

    // The numbers for the axes, and how the marks look
    auto split = [](const std::vector<Pill>& l, bool total) { std::vector<Pill> o; for (auto& p : l) if (p.total == total) o.push_back(p); return o; };
    const std::vector<Pill> heads = split(r.across, false), sides = split(r.down, false);
    std::vector<Pill> xs = split(r.across, true), ys = split(r.down, true);
    MarkKind mark = r.mark;
    const bool sizes = !r.size.empty(), shades = !r.color.empty() && r.color[0].total;
    auto follows = [&](const std::vector<Pill>& l) { return !l.empty() && (l.back().ranges || src.kind(l.back()) == ColumnKind::Date) && !l.back().rows(); };
    if (mark == MarkKind::Auto) {
        if (!xs.empty() && !ys.empty()) mark = MarkKind::Circle;
        else if (!xs.empty() || !ys.empty()) { const auto& along = ys.empty() ? sides : heads; mark = follows(along) && !along.back().ranges ? MarkKind::Line : MarkKind::Bar; }
        else mark = (shades || sizes) && r.label.empty() ? MarkKind::Square : MarkKind::Text;
    }
    if (mark == MarkKind::Pie || ((mark == MarkKind::Text || mark == MarkKind::Square) && !xs.empty() && !ys.empty())) {
        if (mark == MarkKind::Pie) { if (r.size.empty()) for (auto* l : {&ys, &xs, &r.label}) for (auto& p : *l) if (p.total && r.size.empty()) r.size = {p}; xs.clear(); }
        else xs.insert(xs.end(), ys.begin(), ys.end());
        ys.clear();
    }
    if (mark == MarkKind::Pie && r.size.empty()) { Pill p; p.total = true; r.size = {p}; }
    out.mark = mark;
    out.written = (mark == MarkKind::Text || mark == MarkKind::Square) && (!xs.empty() || !ys.empty());
    // Bars, lines and areas need something to measure
    if (xs.empty() && ys.empty() && (mark == MarkKind::Bar || mark == MarkKind::Line || mark == MarkKind::Area)) {
        Pill p;
        p.total = true;
        if (heads.empty() && !sides.empty()) xs = {p}; else ys = {p};
    }
    if (mark == MarkKind::Bar || mark == MarkKind::Line || mark == MarkKind::Area) if (!xs.empty() && !ys.empty()) { out.notes.push_back(std::string(mark == MarkKind::Bar ? "Bars" : mark == MarkKind::Line ? "Lines" : "Areas") + " need numbers in one direction only, so this shows dots."); out.mark = mark = MarkKind::Circle; }

    // Every part is a field whose values make marks: the headings first
    struct Part { Pill p; Keys k; std::vector<int> place; std::vector<int> order; };
    std::vector<Part> parts;
    const Pill lead = !ys.empty() ? ys[0] : !xs.empty() ? xs[0] : sizes || !r.size.empty() ? r.size[0] : shades ? r.color[0] : [&] { for (auto& p : r.label) if (p.total) return p; Pill p; p.total = true; return p; }();
    auto partOf = [&](const Pill& p) -> int {
        for (size_t i = 0; i < parts.size(); ++i) if (parts[i].p.same(p)) return int(i);
        Part q{p, src.keys(p, at), {}, {}};
        const int n = int(q.k.keys.size());
        q.order = everyPlace(n);
        const bool row = q.k.dates || q.k.ranges;
        if (!row) std::stable_sort(q.order.begin(), q.order.end(), [&](int a, int b) { return before(q.k.keys[a], q.k.keys[b]); });
        if (p.order == ChartOrder::LabelDown) std::reverse(q.order.begin(), q.order.end());
        if (!p.rows() && (p.order == ChartOrder::Value || p.order == ChartOrder::ValueDown || (p.most && p.most < n))) {
            std::vector<std::vector<int>> in(n);
            for (size_t i = 0; i < at.size(); ++i) for (int j = q.k.first[i]; j < q.k.first[i + 1]; ++j) in[q.k.list[j]].push_back(at[i]);
            std::vector<double> size(n);
            for (int i = 0; i < n; ++i) size[i] = in[i].empty() ? kNone : src.number(lead, in[i]).v;
            auto by = [&](bool down) { return [&size, down](int a, int b) { if (std::isnan(size[a]) || std::isnan(size[b])) return !std::isnan(size[a]) && std::isnan(size[b]); return down ? size[a] > size[b] : size[a] < size[b]; }; };
            if (p.order == ChartOrder::Value || p.order == ChartOrder::ValueDown) std::stable_sort(q.order.begin(), q.order.end(), by(p.order == ChartOrder::ValueDown));
            if (p.most && p.most < n) {
                std::vector<int> top = q.order;
                std::stable_sort(top.begin(), top.end(), by(true));
                const std::set<int> keep(top.begin(), top.begin() + p.most);
                std::erase_if(q.order, [&](int i) { return !keep.count(i); });
                out.notes.push_back(pillName(wb, r.sheet, p) + ": the largest " + std::to_string(p.most) + " of " + std::to_string(n) + ".");
            }
        }
        q.place.assign(n, -1);
        for (size_t i = 0; i < q.order.size(); ++i) q.place[q.order[i]] = int(i);
        if (q.k.without) out.notes.push_back(many(q.k.without, "row has", "rows have") + (q.k.dates ? " no date in " : " no number in ") + pillName(wb, r.sheet, p) + ".");
        parts.push_back(std::move(q));
        return int(parts.size()) - 1;
    };
    std::vector<int> headParts, sideParts, labelParts, detailParts;
    for (auto& p : heads) { headParts.push_back(partOf(p)); out.acrossNames.push_back(pillName(wb, r.sheet, p)); }
    for (auto& p : sides) { sideParts.push_back(partOf(p)); out.downNames.push_back(pillName(wb, r.sheet, p)); }
    const int colorPart = !r.color.empty() && !r.color[0].total ? partOf(r.color[0]) : -1;
    for (auto& p : r.detail) if (!p.total) { detailParts.push_back(partOf(p)); out.detailNames.push_back(pillName(wb, r.sheet, p)); }
    for (auto& p : r.label) labelParts.push_back(p.total ? -1 : partOf(p));
    auto names = [&](const std::vector<Pill>& l, std::vector<std::string>& to) { for (auto& p : l) to.push_back(pillName(wb, r.sheet, p)); };
    names(r.label, out.labelNames);
    names(r.tip, out.tipNames);
    for (auto& p : r.detail) if (p.total) { r.tip.push_back(p); out.tipNames.push_back(pillName(wb, r.sheet, p)); }

    // Each different combination of values is a mark
    struct Node { int parent, key; };
    std::vector<Node> nodes{{-1, 0}};
    std::unordered_map<uint64_t, int> kids;
    std::vector<std::vector<int>> in;   // the rows of each leaf
    std::vector<int> leafOf, leaves;    // by node; and the node of each leaf
    bool full = false;
    {
        std::vector<int> now, next;
        for (size_t i = 0; i < at.size(); ++i) {
            now.assign(1, 0);
            for (auto& q : parts) {
                next.clear();
                for (int n : now) for (int j = q.k.first[i]; j < q.k.first[i + 1]; ++j) {
                    const int key = q.place[q.k.list[j]];
                    if (key < 0) continue;
                    const auto [x, fresh] = kids.try_emplace(uint64_t(n) << 32 | uint32_t(key), int(nodes.size()));
                    if (fresh) { if (nodes.size() > size_t(kMaxMarks) * 12) { kids.erase(x); full = true; continue; } nodes.push_back({n, key}); }
                    next.push_back(x->second);
                }
                now.swap(next);
            }
            leafOf.resize(nodes.size(), -1);
            for (int n : now) {
                if (leafOf[n] < 0) { if (in.size() >= size_t(kMaxMarks)) { full = true; continue; } leafOf[n] = int(in.size()); in.emplace_back(); leaves.push_back(n); }
                in[leafOf[n]].push_back(at[i]);
            }
        }
    }
    if (full) out.notes.push_back("Only the first " + many(kMaxMarks, "mark", "marks") + " are shown.");
    std::vector<std::vector<int>> keyed(in.size(), std::vector<int>(parts.size()));  // the values of each mark
    for (size_t i = 0; i < in.size(); ++i) for (int n = leaves[i], d = int(parts.size()) - 1; d >= 0; --d, n = nodes[n].parent) keyed[i][d] = nodes[n].key;
    auto keyAt = [&](int part, int place) -> const Key& { return parts[part].k.keys[parts[part].order[place]]; };

    // Filters on totals
    if (!late.empty()) {
        std::vector<char> gone(in.size());
        for (auto& f : late) {
            const Limits2 l = limitsOf(f, ColumnKind::Number);
            for (size_t i = 0; i < in.size(); ++i) { const double v = src.number(f.field, in[i]).v; if ((l.least || l.most) && (std::isnan(v) || !l.holds(v))) gone[i] = 1; }
        }
        size_t n = 0;
        for (size_t i = 0; i < in.size(); ++i) if (!gone[i]) { if (n != i) { in[n] = std::move(in[i]); keyed[n] = std::move(keyed[i]); } ++n; }
        in.resize(n); keyed.resize(n);
    }
    if (in.empty()) { out.problem = filtered || !late.empty() ? "No rows match the filters." : "There is nothing to show for these fields."; if (!out.notes.empty() && late.empty() && !filtered) out.problem = out.notes[0]; out.notes.clear(); return out; }

    {  // in the order of their values
        std::vector<int> order = everyPlace(in.size());
        std::stable_sort(order.begin(), order.end(), [&](int x, int y) { return keyed[x] < keyed[y]; });
        std::vector<std::vector<int>> i2, k2;
        for (int i : order) { i2.push_back(std::move(in[i])); k2.push_back(std::move(keyed[i])); }
        in.swap(i2);
        keyed.swap(k2);
    }

    // The headings, sorted
    auto headings = [&](const std::vector<int>& which, std::vector<ReportData::Head>& to, bool fill, bool& follow) {
        std::map<std::vector<int>, int> all;
        auto of = [&](size_t i) { std::vector<int> k; for (int p : which) k.push_back(keyed[i][p]); return k; };
        for (size_t i = 0; i < in.size(); ++i) all.try_emplace(of(i), 0);
        follow = fill && !which.empty();
        if (follow && in.size()) {  // dates without rows have a place too
            const int n = int(parts[which.back()].order.size());
            std::set<std::vector<int>> outer;
            for (auto& [k, x] : all) outer.insert(std::vector<int>(k.begin(), k.end() - 1));
            if (outer.size() * n <= size_t(kMaxHeads) * 2) for (auto k : outer) { k.push_back(0); for (int i = 0; i < n; ++i) { k.back() = i; all.try_emplace(k, 0); } }
        }
        int n = 0;
        for (auto& [k, x] : all) {
            x = n++;
            if (n > kMaxHeads) continue;
            ReportData::Head h;
            for (size_t i = 0; i < k.size(); ++i) { const Key& y = keyAt(which[i], k[i]); h.labels.push_back(y.label); h.ticks.push_back(y.tick); }
            to.push_back(std::move(h));
        }
        if (n > kMaxHeads) out.notes.push_back("Only " + many(kMaxHeads, "heading", "headings") + " of " + formatValue(Value::number(n), "#,##0") + " are shown.");
        std::vector<int> place;
        for (size_t i = 0; i < in.size(); ++i) place.push_back(all[of(i)]);
        return place;
    };
    const std::vector<int> acrossOf = headings(headParts, out.across, follows(heads) && heads.back().order != ChartOrder::Value && heads.back().order != ChartOrder::ValueDown && !heads.back().most, out.acrossFollows);
    const std::vector<int> downOf = headings(sideParts, out.down, follows(sides) && sides.back().order != ChartOrder::Value && sides.back().order != ChartOrder::ValueDown && !sides.back().most, out.downFollows);

    // Colors: eight at most, the rest is gray
    std::vector<int> colorOf;  // by place
    if (colorPart >= 0) {
        const Part& q = parts[colorPart];
        const int n = int(q.order.size());
        std::vector<int> seen(n, 0);
        std::vector<double> size(n, 0);
        for (size_t i = 0; i < in.size(); ++i) { seen[keyed[i][colorPart]] = 1; if (n > kSeriesColors) { const double v = src.number(lead, in[i]).v; if (!std::isnan(v)) size[keyed[i][colorPart]] += std::abs(v); } }
        std::vector<int> used;
        for (int i = 0; i < n; ++i) if (seen[i]) used.push_back(i);
        const bool own = q.p.col >= 0 && wb.lookType(r.sheet, q.p.col) && wb.lookType(r.sheet, q.p.col)->picks();
        const size_t most = own ? 40 : mark == MarkKind::Circle && !xs.empty() && !ys.empty() ? 3 : kSeriesColors;  // dots anywhere: only three can be told apart by everyone
        const bool other = used.size() > most;
        if (other) {
            std::vector<int> top = used;
            std::stable_sort(top.begin(), top.end(), [&](int a, int b) { return size[a] > size[b]; });
            const std::set<int> keep(top.begin(), top.begin() + (most == 3 ? 3 : most - 1));
            std::erase_if(used, [&](int i) { return !keep.count(i); });
        }
        colorOf.assign(n, int(used.size()));
        std::vector<const Key*> keys;
        for (size_t i = 0; i < used.size(); ++i) { colorOf[used[i]] = int(i); keys.push_back(&keyAt(colorPart, used[i])); }
        std::vector<ChartData::Color> tones;
        if (q.p.col >= 0) tones = colorsFor(wb, r.sheet, q.p.col, keys, q.k.dates);
        else for (size_t i = 0; i < keys.size(); ++i) tones.push_back({keys[i]->blank ? -1 : int(i) % kSeriesColors, -1});
        for (size_t i = 0; i < keys.size(); ++i) out.colors.push_back({keys[i]->label, tones[i].slot, tones[i].rgb});
        if (other) out.colors.push_back({"Other", -1, -1});
        out.colorName = pillName(wb, r.sheet, q.p);
    } else if (shades) { out.colorName = pillName(wb, r.sheet, r.color[0]); out.shaded = true; }
    if (!r.size.empty()) { out.sizeName = pillName(wb, r.sheet, r.size[0]); out.sized = true; }

    // The marks
    for (auto& p : xs) out.xs.push_back({pillName(wb, r.sheet, p), {}, src.additive(p)});
    for (auto& p : ys) out.ys.push_back({pillName(wb, r.sheet, p), {}, src.additive(p)});
    std::map<std::vector<int>, int> lines;
    std::map<std::string, int> said;  // totals that are words get colors
    auto longer = [](std::string& f, const std::string& g) { if (g.size() > f.size()) f = g; };
    bool low = true, lowSize = true, any = false;
    for (size_t i = 0; i < in.size(); ++i) {
        if (acrossOf[i] >= int(out.across.size()) || downOf[i] >= int(out.down.size())) continue;
        ReportMark m;
        m.across = acrossOf[i];
        m.down = downOf[i];
        m.shade = m.size = kNone;
        if (colorPart >= 0) m.color = colorOf[keyed[i][colorPart]];
        else if (shades) {
            const auto n = src.number(r.color[0], in[i]);
            if (!n.text.empty()) m.color = said.try_emplace(n.text, int(said.size())).first->second;
            else if (!std::isnan(n.v)) { m.shade = n.v; out.shadeLow = low ? n.v : std::min(out.shadeLow, n.v); out.shadeHigh = low ? n.v : std::max(out.shadeHigh, n.v); low = false; longer(out.shadeFormat, n.format); }
        }
        if (!r.size.empty()) { const auto n = src.number(r.size[0], in[i]); m.size = n.v; if (!std::isnan(n.v)) { out.sizeLow = lowSize ? n.v : std::min(out.sizeLow, n.v); out.sizeHigh = lowSize ? n.v : std::max(out.sizeHigh, n.v); lowSize = false; longer(out.sizeFormat, n.format); any = true; } }
        for (size_t k = 0; k < xs.size(); ++k) { const auto n = src.number(xs[k], in[i]); m.x.push_back(n.v); longer(out.xs[k].format, n.format); any = any || !std::isnan(n.v); }
        for (size_t k = 0; k < ys.size(); ++k) { const auto n = src.number(ys[k], in[i]); m.y.push_back(n.v); longer(out.ys[k].format, n.format); any = any || !std::isnan(n.v); }
        for (size_t k = 0; k < r.label.size(); ++k) {
            if (labelParts[k] >= 0) { m.label.push_back(keyAt(labelParts[k], keyed[i][labelParts[k]]).label); continue; }
            const auto n = src.number(r.label[k], in[i]);
            m.label.push_back(!n.text.empty() ? n.text : std::isnan(n.v) ? "\u2013" : Source::show(Value::number(n.v), n.format));
        }
        for (int d : detailParts) m.details.push_back(keyAt(d, keyed[i][d]).label);
        for (auto& p : r.tip) {
            if (p.total) { const auto n = src.number(p, in[i]); m.tips.push_back(!n.text.empty() ? n.text : std::isnan(n.v) ? "\u2013" : Source::show(Value::number(n.v), n.format)); continue; }
            const Keys k = src.keys(p, in[i]);
            std::set<int> seen(k.list.begin(), k.list.end());
            m.tips.push_back(seen.empty() ? "\u2013" : seen.size() == 1 ? k.keys[*seen.begin()].label : formatValue(Value::number(double(seen.size())), "#,##0") + " different values");
        }
        std::vector<int> line;  // everything that isn't a heading
        for (size_t d = 0; d < parts.size(); ++d) if (std::find(headParts.begin(), headParts.end(), int(d)) == headParts.end() && std::find(sideParts.begin(), sideParts.end(), int(d)) == sideParts.end()) line.push_back(keyed[i][d]);
        m.line = lines.try_emplace(line, int(lines.size())).first->second;
        for (int k : in[i]) m.rows.push_back(src.rows[k]);
        out.marks.push_back(std::move(m));
    }
    if (!said.empty()) {  // in the order of the alphabet, whichever comes first in the sheet
        out.shaded = false;
        std::vector<int> place(said.size());
        int n = 0;
        for (auto& [t, i] : said) { place[i] = n; out.colors.push_back({t, n < kSeriesColors ? n : -1, -1}); ++n; }
        for (auto& m : out.marks) if (m.color >= 0) m.color = place[m.color];
    }
    if (!any && (!xs.empty() || !ys.empty())) { out.problem = "There are no numbers to show."; out.marks.clear(); return out; }
    if (mark == MarkKind::Pie) {
        const size_t had = out.marks.size();
        std::erase_if(out.marks, [](auto& m) { return !(m.size > 0); });
        if (out.marks.empty()) { out.problem = "There is nothing above zero to show."; return out; }
        if (const int n = int(had - out.marks.size())) out.notes.push_back(many(n, "slice is", "slices are") + " left out, because a pie can't show less than nothing.");
    }
    if (std::string t = trim(r.target); !t.empty()) out.target = textToNumber(t);
    if (!src.mistakes.empty()) { std::string l; for (auto& m : src.mistakes) l += (l.empty() ? "" : ", ") + m; out.notes.push_back("Mistakes in " + l + " leave holes here."); }
    // In the order they are piled up: by color, then by what else they are
    std::stable_sort(out.marks.begin(), out.marks.end(), [](auto& a, auto& b) { return std::tie(a.down, a.across, a.color) < std::tie(b.down, b.across, b.color); });
    return out;
}

static std::string shownNumber(double v, const std::string& f) { return std::isnan(v) ? "\u2013" : Source::show(Value::number(v), f); }
std::vector<std::pair<std::string, std::string>> ReportData::about(const ReportMark& m) const {
    std::vector<std::pair<std::string, std::string>> o;
    auto add = [&](const std::string& n, const std::string& v) { if (std::none_of(o.begin(), o.end(), [&](auto& x) { return x.first == n; })) o.push_back({n, v}); };
    for (size_t i = 0; i < acrossNames.size(); ++i) add(acrossNames[i], across[m.across].labels[i]);
    for (size_t i = 0; i < downNames.size(); ++i) add(downNames[i], down[m.down].labels[i]);
    if (m.color >= 0) add(colorName, colors[m.color].name);
    for (size_t i = 0; i < m.details.size(); ++i) add(detailNames[i], m.details[i]);
    for (size_t i = 0; i < ys.size(); ++i) add(ys[i].name, shownNumber(m.y[i], ys[i].format));
    for (size_t i = 0; i < xs.size(); ++i) add(xs[i].name, shownNumber(m.x[i], xs[i].format));
    if (sized) add(sizeName, shownNumber(m.size, sizeFormat));
    if (shaded) add(colorName, shownNumber(m.shade, shadeFormat));
    for (size_t i = 0; i < m.label.size(); ++i) add(labelNames[i], m.label[i]);
    for (size_t i = 0; i < m.tips.size(); ++i) add(tipNames[i], m.tips[i]);
    return o;
}
std::vector<std::vector<std::string>> ReportData::table(bool plain) const {
    std::vector<std::vector<std::string>> out(1);
    for (auto& m : marks) {
        std::vector<std::string> row;
        for (auto& [n, v] : about(m)) { if (out.size() == 1) out[0].push_back(n); row.push_back(v); }
        if (plain) {  // these come in the same order
            auto put = [&](const std::string& n, double v) { for (size_t i = 0; i < out[0].size(); ++i) if (out[0][i] == n) row[i] = std::isnan(v) ? std::string() : numberToText(v); };
            for (size_t i = 0; i < ys.size(); ++i) put(ys[i].name, m.y[i]);
            for (size_t i = 0; i < xs.size(); ++i) put(xs[i].name, m.x[i]);
            if (sized) put(sizeName, m.size);
            if (shaded) put(colorName, m.shade);
        }
        out.push_back(std::move(row));
    }
    return out;
}


// ---- filters of a whole dashboard ----

bool BoardFilter::reaches(const Report& r) const { return use(r.sheet) && std::find(skips.begin(), skips.end(), r.id) == skips.end(); }
ReportFilter BoardFilter::filter(const Use& u) const {
    ReportFilter f;
    f.field = u.pill();
    f.values = values; f.exclude = exclude; f.least = least; f.most = most;
    f.shown = true;
    return f;
}
bool usable(const Workbook& wb, const BoardFilter::Use& u) {
    if (!wb.sheet(u.sheet)) return false;
    if (!u.field) return u.col >= 0;
    const CalcField* f = wb.reports().field(u.field);
    return f && f->sheet == u.sheet && !fieldInfo(wb, *f).total;
}
std::string boardFilterName(const Workbook& wb, const BoardFilter& f) {
    if (!f.name.empty()) return f.name;
    for (auto& u : f.uses) if (usable(wb, u)) return pillName(wb, u.sheet, u.pill());
    return "Filter";
}
ColumnKind filterKind(const Workbook& wb, const BoardFilter::Use& u) {
    const ColumnKind k = pillKind(wb, u.sheet, u.pill());
    return k == ColumnKind::Date || k == ColumnKind::Number ? k : ColumnKind::Text;
}
std::vector<BoardFilter::Use> filterFields(const Workbook& wb, int sheet) {
    std::vector<BoardFilter::Use> l;
    for (int c : reportColumns(wb, sheet)) l.push_back({sheet, c, 0});
    for (auto& f : wb.reports().fields) if (f.sheet == sheet) if (const FieldInfo i = fieldInfo(wb, f); i.error.empty() && !i.total) l.push_back({sheet, -1, f.id});
    return l;
}
std::vector<BoardFilter::Use> matchingFields(const Workbook& wb, const std::vector<int>& reports, const BoardFilter::Use& first) {
    std::vector<BoardFilter::Use> out{first};
    const ColumnKind kind = filterKind(wb, first);
    const std::string name = lower(trim(pillName(wb, first.sheet, first.pill())));
    for (int id : reports) {
        const Report* r = wb.reports().find(id);
        if (!r || !wb.sheet(r->sheet) || std::any_of(out.begin(), out.end(), [&](auto& u) { return u.sheet == r->sheet; })) continue;
        const auto all = filterFields(wb, r->sheet);
        auto i = std::find_if(all.begin(), all.end(), [&](auto& u) { return lower(trim(pillName(wb, u.sheet, u.pill()))) == name && filterKind(wb, u) == kind; });
        if (i == all.end() && kind == ColumnKind::Date) {
            // Dates have other names elsewhere, such as Due and Paid on. The ones in use there are meant most likely
            std::vector<Pill> used;
            for (int other : reports) if (const Report* o = wb.reports().find(other); o && o->sheet == r->sheet) {
                for (auto& f : o->filters) used.push_back(f.field);
                for (int s = 0; s < int(Shelf::Filters); ++s) for (auto& p : *o->pills(Shelf(s))) used.push_back(p);
            }
            for (auto& p : used) if (i == all.end() && !p.total) i = std::find_if(all.begin(), all.end(), [&](auto& u) { return u.col == p.col && u.field == p.field && filterKind(wb, u) == kind; });
        }
        if (i != all.end()) out.push_back(*i);
    }
    return out;
}
std::vector<std::string> boardFilterValues(const Workbook& wb, const BoardFilter& f) {
    std::vector<std::string> out;
    std::set<std::string> had;
    for (auto& u : f.uses) if (usable(wb, u)) for (auto& v : pillValues(wb, u.sheet, u.pill())) if (had.insert(lower(v)).second) out.push_back(v);
    return out;
}
Report onBoard(const Workbook& wb, Report r, const std::vector<BoardFilter>& filters) {
    std::vector<ReportFilter> more;
    for (auto& f : filters) {
        const BoardFilter::Use* u = f.use(r.sheet);
        if (!u || !f.reaches(r) || !usable(wb, *u)) continue;
        std::erase_if(r.filters, [&](auto& x) { return x.shown && !x.field.total && x.field.col == u->col && x.field.field == u->field; });
        if (const ReportFilter x = f.filter(*u); x.active()) more.push_back(x);
    }
    r.filters.insert(r.filters.end(), more.begin(), more.end());
    return r;
}
}  // namespace cells
