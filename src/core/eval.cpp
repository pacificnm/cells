#include "eval.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <optional>
#include <unordered_map>

#include "evalcore.h"
#include "format.h"
#include "workbook.h"

namespace cells {

using K = Expr::Kind;

namespace ev {

double toNum(const Value& v) {
    switch (v.type()) {
        case Value::Type::Text:
            if (auto n = textToNumber(v.str())) return *n;
            stop(Err::Value);
        case Value::Type::Error: throw Stop{v};
        default: return v.num();
    }
}
bool toBool(const Value& v) {
    if (v.isError()) throw Stop{v};
    if (v.isText()) {
        const std::string u = upper(v.str());
        if (u == "TRUE") return true;
        if (u == "FALSE") return false;
        stop(Err::Value);
    }
    return v.num() != 0;
}
std::string toStr(const Value& v) {
    if (v.isError()) throw Stop{v};
    return valueToText(v);
}

int cmpNum(double a, double b) {
    if (a == b) return 0;
    if (std::fabs(a - b) <= 1e-13 * std::max(std::fabs(a), std::fabs(b))) {
        char x[40], y[40];
        std::snprintf(x, sizeof x, "%.14e", a);
        std::snprintf(y, sizeof y, "%.14e", b);
        if (!std::strcmp(x, y)) return 0;
    }
    return a < b ? -1 : 1;
}

Value applyBinary(char op, const Value& a, const Value& b) {
    if (a.isError()) return a;
    if (b.isError()) return b;
    try {
        switch (op) {
            case '+': return Value::number(toNum(a) + toNum(b));
            case '-': return Value::number(toNum(a) - toNum(b));
            case '*': return Value::number(toNum(a) * toNum(b));
            case '/': {
                const double x = toNum(a), y = toNum(b);
                return y == 0 ? Value::error(Err::Div0) : Value::number(x / y);
            }
            case '^': {
                const double x = toNum(a), y = toNum(b);
                if (x == 0 && y == 0) return Value::error(Err::Num);
                if (x == 0 && y < 0) return Value::error(Err::Div0);
                return Value::number(std::pow(x, y));
            }
            case '&': return Value::text(toStr(a) + toStr(b));
            default: {
                const int c = compareValues(a, b);
                return Value::boolean(op == '=' ? c == 0 : op == 'N' ? c != 0 : op == '<' ? c < 0 : op == '>' ? c > 0 : op == 'L' ? c <= 0 : c >= 0);
            }
        }
    } catch (const Stop& s) { return s.v; }
}

Op Eval::binary(const Expr& e) {
    const Op a = eval(*e.args[0]), b = eval(*e.args[1]);
    const int ar = a.rows(), ac = a.cols(), br = b.rows(), bc = b.cols();
    if (ar * double(ac) == 1 && br * double(bc) == 1) return applyBinary(e.op, single(a), single(b));
    // Ranges and blocks are worked out cell by cell.
    int rows = std::max(ar, br), cols = std::max(ac, bc);
    if (rows > 1000) rows = std::max({ar == 1 ? 1 : usedRows(a), br == 1 ? 1 : usedRows(b), 1});
    if (double(rows) * cols > 5e6) stop(Err::Num);
    Op o;
    o.kind = Op::Arr;
    o.m = std::make_shared<Matrix>(rows, cols);
    for (int i = 0; i < rows; ++i)
        for (int j = 0; j < cols; ++j) {
            const int ai = ar == 1 ? 0 : i, aj = ac == 1 ? 0 : j, bi = br == 1 ? 0 : i, bj = bc == 1 ? 0 : j;
            o.m->at(i, j) = ai >= ar || aj >= ac || bi >= br || bj >= bc ? Value::error(Err::NA) : applyBinary(e.op, at(a, ai, aj), at(b, bi, bj));
        }
    return o;
}

Op Eval::eval(const Expr& e) {
    struct D { int& d; ~D() { --d; } } d{++depth};
    if (depth > 1500) stop(Err::Num);
    switch (e.kind) {
        case K::Number: return Value::number(e.num);
        case K::Text: return Value::text(e.text);
        case K::Bool: return Value::boolean(e.num != 0);
        case K::Error: return Value::error(Err(int(e.num)));
        case K::Missing: return Value();
        case K::Paren: return eval(*e.args[0]);
        case K::Ref:
        case K::Range: {
            Op o;
            o.kind = Op::Rng;
            o.sheet = e.sheet ? e.sheet : own;
            o.r = e.range();
            if (!wb || !wb->sheet(o.sheet)) return Value::error(Err::Ref);
            return o;
        }
        case K::Unary:
        case K::Percent: {
            const Op a = eval(*e.args[0]);
            if (e.kind == K::Unary && e.op == '+') return a;
            auto f = [&](const Value& v) {
                if (v.isError()) return v;
                try { return Value::number(e.kind == K::Percent ? toNum(v) / 100 : -toNum(v)); } catch (const Stop& s) { return s.v; }
            };
            if (a.rows() == 1 && a.cols() == 1) return f(single(a));
            const int rows = std::max(1, usedRows(a));
            if (double(rows) * a.cols() > 5e6) stop(Err::Num);
            Op o;
            o.kind = Op::Arr;
            o.m = std::make_shared<Matrix>(rows, a.cols());
            for (int i = 0; i < rows; ++i) for (int j = 0; j < a.cols(); ++j) o.m->at(i, j) = f(at(a, i, j));
            return o;
        }
        case K::Binary: return binary(e);
        case K::Call: return call(e);
        case K::Array: {
            Matrix m(int(e.args.size() / size_t(e.num)), int(e.num));
            for (size_t i = 0; i < e.args.size(); ++i) m.v[i] = eval(*e.args[i]).v;
            return block(std::move(m));
        }
        case K::Name: {
            const std::string n = upper(e.text);
            for (size_t i = vars.size(); i-- > 0;) if (vars[i].first == n) return vars[i].second;
            return Value::error(Err::Name);
        }
    }
    return Value();
}

Matrix Eval::grid(const Op& o) const {
    const int rows = o.rows() > 1000 ? std::max(1, usedRows(o)) : o.rows(), cols = o.cols();
    if (o.kind == Op::Arr && rows == o.m->rows) return *o.m;
    if (o.kind == Op::Fun) stop(Err::Calc);
    if (double(rows) * cols > 5e6) stop(Err::Num);
    Matrix m(rows, cols);
    each(o, [&](int i, int j, const Value& v) { if (i < rows) m.at(i, j) = v; });
    return m;
}
Op Eval::apply(const Op& f, const std::vector<Op>& args) {
    if (f.kind != Op::Fun) stop(Err::Value);
    const auto l = f.fn;  // kept alive while it runs
    if (args.size() != l->params.size()) throw Stop{Value::error(Err::Value, "This LAMBDA takes " + std::to_string(l->params.size()) + " values")};
    struct D { Vars& a; Vars b; ~D() { a.swap(b); } } keep{vars, vars};
    vars = l->vars;
    for (size_t i = 0; i < args.size(); ++i) vars.emplace_back(l->params[i], args[i]);
    return eval(*l->body);
}
Op block(Matrix m) {
    if (m.v.empty()) throw Stop{Value::error(Err::Calc, "There is nothing to show")};
    if (m.v.size() == 1) return m.v[0];
    Op o;
    o.kind = Op::Arr;
    o.m = std::make_shared<Matrix>(std::move(m));
    return o;
}

Op Args::op(int i) const { return ready ? (*ready)[i] : ev.eval(*(*ex)[i]); }
Value Args::val(int i) const { return ev.single(op(i)); }
double Args::num(int i) const { return toNum(val(i)); }
int Args::whole(int i) const {
    const double d = std::floor(num(i));
    if (std::fabs(d) > 2e9) stop(Err::Num);
    return int(d);
}
std::string Args::str(int i) const { return toStr(val(i)); }
bool Args::truth(int i) const { return toBool(val(i)); }

// ---- helpers shared by the functions ----

std::vector<double> numberList(const Args& a, int i) {
    std::vector<double> v;
    const Op o = a.op(i);
    if (!o.multi()) v.push_back(toNum(o.v));
    else a.ev.each(o, [&](int, int, const Value& x) {
        if (x.isError()) throw Stop{x};
        if (x.isNumber()) v.push_back(x.num());
    });
    return v;
}

bool wild(const std::u32string& p, const std::u32string& s) {
    size_t i = 0, j = 0, star = p.npos, mark = 0;
    while (j < s.size()) {
        if (i < p.size() && p[i] == U'*') { star = i++; mark = j; continue; }
        const bool esc = i + 1 < p.size() && p[i] == U'~' && (p[i + 1] == U'*' || p[i + 1] == U'?' || p[i + 1] == U'~');
        if (i < p.size() && (esc ? p[i + 1] == s[j] : p[i] == U'?' || p[i] == s[j])) { i += esc ? 2 : 1; ++j; }
        else if (star != p.npos) { i = star + 1; j = ++mark; }
        else return false;
    }
    while (i < p.size() && p[i] == U'*') ++i;
    return i == p.size();
}
bool hasWild(const std::string& s) { return s.find_first_of("*?~") != s.npos; }

// Adds up `sum` (or counts) where every range passes its test. Pairs start at argument `first`.
Multi conditional(Args& a, const Op* sum, int first) {
    std::vector<Op> rs;
    std::vector<Test> ts;
    for (int i = first; i + 1 < a.size(); i += 2) { rs.push_back(a.op(i)); ts.emplace_back(a.val(i + 1)); }
    if ((a.size() - first) % 2) stop(Err::NA);
    const int R = rs[0].rows(), C = rs[0].cols();
    int n = 0;
    bool blanks = true;
    for (size_t k = 0; k < rs.size(); ++k) {
        if (rs[k].rows() != R || rs[k].cols() != C) stop(Err::Value);
        n = std::max(n, a.ev.usedRows(rs[k]));
        blanks = blanks && ts[k](Value());
    }
    Op s;
    if (sum) {
        s = *sum;
        if (s.kind == Op::Rng) {  // SUMIF lets the sum range be a different size: only its corner counts
            s.r.r1 = std::min(s.r.r0 + R - 1, kMaxRows - 1);
            s.r.c1 = std::min(s.r.c0 + C - 1, kMaxCols - 1);
        }
        if (blanks) n = std::max(n, a.ev.usedRows(s));
    }
    Multi out;
    for (int j = 0; j < C; ++j)
        for (int i = 0; i < n; ++i) {
            bool ok = true;
            for (size_t k = 0; ok && k < rs.size(); ++k) ok = ts[k](a.ev.at(rs[k], i, j));
            if (!ok) continue;
            if (sum) {
                const Value v = a.ev.at(s, i, j);
                if (v.isError()) throw Stop{v};
                if (v.isNumber()) { out.sum += v.num(); ++out.count; }
            } else ++out.count;
        }
    if (!sum && blanks) out.count += double(R - n) * C;
    return out;
}

double roundTo(double x, int digits, int mode) {  // mode 0 nearest, 1 away from zero, -1 toward zero
    if (digits > 15) return x;
    if (digits < -300) return 0;
    const double p = std::pow(10.0, std::abs(digits)), a = std::fabs(x);
    double s = digits >= 0 ? a * p : a / p;
    if (s >= 1e15) return x;
    char b[40];
    std::snprintf(b, sizeof b, "%.15g", s);  // 2.675 * 100 is 267.5, not 267.49999999999997
    s = std::strtod(b, nullptr);
    s = mode == 0 ? std::floor(s + 0.5) : mode > 0 ? std::ceil(s) : std::floor(s);
    s = digits >= 0 ? s / p : s * p;
    return x < 0 ? -s : s;
}

Op sub(const Op& o, int i, int j, int rows, int cols, Eval& ev) {
    if (o.kind == Op::Rng) {
        Op r = o;
        r.r = {o.r.r0 + i, o.r.c0 + j, o.r.r0 + i + rows - 1, o.r.c0 + j + cols - 1};
        return r;
    }
    if (rows == 1 && cols == 1) return ev.at(o, i, j);
    Op r;
    r.kind = Op::Arr;
    r.m = std::make_shared<Matrix>(rows, cols);
    for (int a = 0; a < rows; ++a) for (int b = 0; b < cols; ++b) r.m->at(a, b) = ev.at(o, i + a, j + b);
    return r;
}

// Finds `want` along a row or column. mode: 0 exact, 1 exact with wildcards,
// 2 the largest that isn't greater (sorted list), 3 the smallest that isn't less (sorted down),
// 4 exact or next smaller, 5 exact or next larger. Returns -1 if it isn't there.
int lookup(Eval& ev, const Op& o, bool down, const Value& want, int mode, bool fromEnd) {
    if (want.isError()) throw Stop{want};
    const Value w = want.isBlank() ? Value::number(0) : want;
    const int n = down ? ev.usedRows(o) : o.cols();
    auto get = [&](int k) { return down ? ev.at(o, k, 0) : ev.at(o, 0, k); };
    if (mode == 2 || mode == 3) {
        int best = -1;
        for (int k = 0; k < n; ++k) {
            const Value v = get(k);
            if (v.type() != w.type()) continue;
            const int c = compareValues(v, w);
            if (mode == 2 ? c <= 0 : c >= 0) best = k; else break;
        }
        return best;
    }
    const bool wc = mode == 1 && w.isText() && hasWild(w.str());
    const std::u32string pat = wc ? toU32(lower(w.str())) : std::u32string();
    int best = -1;
    Value bestV;
    for (int q = 0; q < n; ++q) {
        const int k = fromEnd ? n - 1 - q : q;
        const Value v = get(k);
        if (v.type() != w.type()) continue;
        if (wc) { if (wild(pat, toU32(lower(v.str())))) return k; continue; }
        const int c = compareValues(v, w);
        if (c == 0) return k;
        if ((mode == 4 && c < 0 && (best < 0 || compareValues(v, bestV) > 0)) || (mode == 5 && c > 0 && (best < 0 || compareValues(v, bestV) < 0))) { best = k; bestV = v; }
    }
    return best;
}

Op vhlookup(Args& a, bool vertical) {
    const Value want = a.val(0);
    const Op t = a.op(1);
    const int idx = a.whole(2);
    if (idx < 1) stop(Err::Value);
    if (idx > (vertical ? t.cols() : t.rows())) stop(Err::Ref);
    const int k = lookup(a.ev, t, vertical, want, a.truth(3, true) ? 2 : 1);
    if (k < 0) stop(Err::NA);
    return vertical ? sub(t, k, idx - 1, 1, 1, a.ev) : sub(t, idx - 1, k, 1, 1, a.ev);
}

double serialArg(double s) { if (s < 0 || s >= 2958466) stop(Err::Num); return std::floor(s); }
double addMonths(double serial, int months, bool end) {
    const Ymd d = dateFromSerial(serialArg(serial));
    const int64_t t = int64_t(d.y) * 12 + d.m - 1 + months;
    if (t < 1900 * 12 || t >= 10000L * 12) stop(Err::Num);
    const int y = int(t / 12), m = int(t % 12) + 1, last = daysInMonth(y, m);
    return serialFromDate(y, m, end ? last : std::min(d.d, last));
}

int textIndex(Args& a, bool exact) {
    std::u32string what = toU32(a.str(0)), in = toU32(a.str(1));
    const int st = a.whole(2, 1);
    if (st < 1 || st > int(in.size()) + 1) stop(Err::Value);
    if (exact) {
        const size_t p = in.find(what, st - 1);
        if (p == in.npos) stop(Err::Value);
        return int(p) + 1;
    }
    what = toU32(lower(toU8(what)));
    in = toU32(lower(toU8(in)));
    what += U'*';
    for (size_t p = st - 1; p <= in.size(); ++p) if (wild(what, in.substr(p))) return int(p) + 1;
    stop(Err::Value);
}

Op extreme(Args& a, int sign) {
    double best = 0;
    bool any = false;
    numbers(a, [&](double n) { if (!any || (n - best) * sign > 0) best = n; any = true; });
    return Value::number(best);
}
Op logical(Args& a, bool all) {
    bool res = all, any = false;
    for (int i = 0; i < a.size(); ++i) {
        const Op o = a.op(i);
        if (!o.multi()) { any = true; const bool b = toBool(o.v); res = all ? res && b : res || b; }
        else a.ev.each(o, [&](int, int, const Value& v) {
            if (v.isError()) throw Stop{v};
            if (v.isText()) return;
            any = true;
            res = all ? res && v.num() != 0 : res || v.num() != 0;
        });
    }
    if (!any) stop(Err::Value);
    return Value::boolean(res);
}
Op nth(Args& a, bool large) {
    auto v = numberList(a, 0);
    const double kd = a.num(1);
    const int k = int(std::ceil(std::min(kd, 2e9)));
    if (kd < 1 || k > int(v.size())) stop(Err::Num);
    const auto it = v.begin() + (large ? int(v.size()) - k : k - 1);
    std::nth_element(v.begin(), it, v.end());
    return Value::number(*it);
}
Op substr(Args& a, bool right) {
    const std::u32string s = toU32(a.str(0));
    const int n = a.whole(1, 1);
    if (n < 0) stop(Err::Value);
    const size_t k = std::min(size_t(n), s.size());
    return Value::text(toU8(right ? s.substr(s.size() - k) : s.substr(0, k)));
}
Value textValue(std::string s) {
    if (s.size() > 131068 && toU32(s).size() > 32767) stop(Err::Value);
    return Value::text(std::move(s));
}

static std::vector<Entry> firstFunctions() {
    static const char *M = "Math and statistics", *C = "Conditional totals", *L = "Logic", *Q = "Lookup", *T = "Text", *D = "Date and time", *I = "Checks";
    std::vector<Entry> t = {
        {{"SUM", M, "number1, …", "Adds numbers together", 1, -1}, [](Args& a) -> Op {
            // Neumaier's method, so that long lists don't drift.
            double s = 0, c = 0;
            numbers(a, [&](double n) { const double x = s + n; c += std::fabs(s) >= std::fabs(n) ? (s - x) + n : (n - x) + s; s = x; });
            return Value::number(std::isfinite(s) ? s + c : s);
        }},
        {{"AVERAGE", M, "number1, …", "The average of some numbers", 1, -1}, [](Args& a) -> Op {
            double s = 0, n = 0;
            numbers(a, [&](double x) { s += x; ++n; });
            if (!n) stop(Err::Div0);
            return Value::number(s / n);
        }},
        {{"MIN", M, "number1, …", "The smallest number", 1, -1}, [](Args& a) -> Op { return extreme(a, -1); }},
        {{"MAX", M, "number1, …", "The largest number", 1, -1}, [](Args& a) -> Op { return extreme(a, 1); }},
        {{"COUNT", M, "value1, …", "How many cells hold numbers", 1, -1}, [](Args& a) -> Op {
            double n = 0;
            for (int i = 0; i < a.size(); ++i) {
                const Op o = a.op(i);
                if (!o.multi()) n += o.v.isNumber() || o.v.isBool() || (o.v.isBlank()) || (o.v.isText() && textToNumber(o.v.str()));
                else a.ev.each(o, [&](int, int, const Value& v) { n += v.isNumber(); });
            }
            return Value::number(n);
        }},
        {{"COUNTA", M, "value1, …", "How many cells aren't empty", 1, -1}, [](Args& a) -> Op {
            double n = 0;
            for (int i = 0; i < a.size(); ++i) { const Op o = a.op(i); if (!o.multi()) ++n; else a.ev.each(o, [&](int, int, const Value&) { ++n; }); }
            return Value::number(n);
        }},
        {{"COUNTBLANK", M, "range", "How many cells are empty", 1, 1}, [](Args& a) -> Op {
            const Op o = a.op(0);
            double n = double(o.rows()) * o.cols();
            a.ev.each(o, [&](int, int, const Value& v) { if (!v.isBlank() && !(v.isText() && v.str().empty())) --n; });
            return Value::number(n);
        }},
        {{"ROUND", M, "number, digits", "Rounds to a number of decimal places", 2, 2}, [](Args& a) -> Op { const double x = a.num(0); return Value::number(roundTo(x, a.whole(1), 0)); }},
        {{"ROUNDUP", M, "number, digits", "Rounds away from zero", 2, 2}, [](Args& a) -> Op { const double x = a.num(0); return Value::number(roundTo(x, a.whole(1), 1)); }},
        {{"ROUNDDOWN", M, "number, digits", "Rounds toward zero", 2, 2}, [](Args& a) -> Op { const double x = a.num(0); return Value::number(roundTo(x, a.whole(1), -1)); }},
        {{"ABS", M, "number", "The number without its sign", 1, 1}, [](Args& a) -> Op { return Value::number(std::fabs(a.num(0))); }},
        {{"INT", M, "number", "Rounds down to a whole number", 1, 1}, [](Args& a) -> Op { return Value::number(std::floor(a.num(0))); }},
        {{"MOD", M, "number, divisor", "What is left after dividing", 2, 2}, [](Args& a) -> Op {
            const double x = a.num(0), y = a.num(1);
            if (y == 0) stop(Err::Div0);
            double r = std::fmod(x, y);
            if (r != 0 && (r < 0) != (y < 0)) r += y;
            return Value::number(r);
        }},
        {{"POWER", M, "number, power", "A number raised to a power", 2, 2}, [](Args& a) -> Op { const Value x = a.val(0); return applyBinary('^', x, a.val(1)); }},
        {{"SQRT", M, "number", "The square root", 1, 1}, [](Args& a) -> Op { const double x = a.num(0); if (x < 0) stop(Err::Num); return Value::number(std::sqrt(x)); }},
        {{"PRODUCT", M, "number1, …", "Multiplies numbers together", 1, -1}, [](Args& a) -> Op {
            double p = 1;
            bool any = false;
            numbers(a, [&](double n) { p *= n; any = true; });
            return Value::number(any ? p : 0);
        }},
        {{"SUMPRODUCT", M, "range1, range2, …", "Multiplies matching cells, then adds them", 1, -1}, [](Args& a) -> Op {
            std::vector<Op> v;
            int n = kMaxRows;
            for (int i = 0; i < a.size(); ++i) {
                v.push_back(a.op(i));
                if (v[i].rows() != v[0].rows() || v[i].cols() != v[0].cols()) {
                    // Blocks made from whole columns are shorter than the columns themselves.
                    if (v[i].cols() != v[0].cols() || (v[i].kind != Op::Arr && v[0].kind != Op::Arr)) stop(Err::Value);
                }
                n = std::min(n, a.ev.usedRows(v[i]));
            }
            double s = 0;
            for (int i = 0; i < n; ++i)
                for (int j = 0; j < v[0].cols(); ++j) {
                    double p = 1;
                    for (auto& o : v) {
                        const Value x = a.ev.at(o, i, j);
                        if (x.isError()) throw Stop{x};
                        p *= x.isNumber() ? x.num() : 0;
                    }
                    s += p;
                }
            return Value::number(s);
        }},
        {{"MEDIAN", M, "number1, …", "The middle number", 1, -1}, [](Args& a) -> Op {
            std::vector<double> v;
            numbers(a, [&](double n) { v.push_back(n); });
            if (v.empty()) stop(Err::Num);
            std::sort(v.begin(), v.end());
            const size_t m = v.size() / 2;
            return Value::number(v.size() % 2 ? v[m] : (v[m - 1] + v[m]) / 2);
        }},
        {{"LARGE", M, "range, k", "The k-th largest number", 2, 2}, [](Args& a) -> Op { return nth(a, true); }},
        {{"SMALL", M, "range, k", "The k-th smallest number", 2, 2}, [](Args& a) -> Op { return nth(a, false); }},

        {{"SUMIF", C, "range, test, [sum_range]", "Adds the cells that pass one test", 2, 3}, [](Args& a) -> Op {
            const Op s = a.op(a.given(2) ? 2 : 0);
            const std::vector<Op> two = {a.op(0), Op(a.val(1))};
            Args b{a.ev, nullptr, &two};
            return Value::number(conditional(b, &s, 0).sum);
        }},
        {{"SUMIFS", C, "sum_range, range1, test1, …", "Adds the cells that pass several tests", 3, -1}, [](Args& a) -> Op {
            const Op s = a.op(0);
            if (s.rows() != a.op(1).rows() || s.cols() != a.op(1).cols()) stop(Err::Value);
            return Value::number(conditional(a, &s, 1).sum);
        }},
        {{"COUNTIF", C, "range, test", "Counts the cells that pass one test", 2, 2}, [](Args& a) -> Op { return Value::number(conditional(a, nullptr, 0).count); }},
        {{"COUNTIFS", C, "range1, test1, …", "Counts the rows that pass several tests", 2, -1}, [](Args& a) -> Op { return Value::number(conditional(a, nullptr, 0).count); }},
        {{"AVERAGEIF", C, "range, test, [average_range]", "Averages the cells that pass one test", 2, 3}, [](Args& a) -> Op {
            const Op s = a.op(a.given(2) ? 2 : 0);
            const std::vector<Op> two = {a.op(0), Op(a.val(1))};
            Args b{a.ev, nullptr, &two};
            const Multi m = conditional(b, &s, 0);
            if (!m.count) stop(Err::Div0);
            return Value::number(m.sum / m.count);
        }},
        {{"AVERAGEIFS", C, "average_range, range1, test1, …", "Averages the cells that pass several tests", 3, -1}, [](Args& a) -> Op {
            const Op s = a.op(0);
            if (s.rows() != a.op(1).rows() || s.cols() != a.op(1).cols()) stop(Err::Value);
            const Multi m = conditional(a, &s, 1);
            if (!m.count) stop(Err::Div0);
            return Value::number(m.sum / m.count);
        }},

        {{"IF", L, "test, if_true, [if_false]", "Picks one of two answers", 2, 3}, [](Args& a) -> Op {
            if (const Op t = a.op(0); t.many()) {
                auto arg = [&](int i, Value none) { return a.given(i) ? a.ev.safe(*(*a.ex)[i]) : Op(std::move(none)); };
                if (!a.ex) stop(Err::Value);
                return spread(a.ev, {t, arg(1, Value::number(0)), arg(2, a.size() < 3 ? Value::boolean(false) : Value::number(0))}, [](const std::vector<Value>& v) { return toBool(v[0]) ? v[1] : v[2]; });
            }
            if (a.truth(0)) return a.given(1) ? a.op(1) : Op(Value::number(0));
            return a.size() < 3 ? Op(Value::boolean(false)) : a.given(2) ? a.op(2) : Op(Value::number(0));
        }},
        {{"IFS", L, "test1, answer1, …", "The answer for the first test that is true", 2, -1}, [](Args& a) -> Op {
            if (a.size() % 2) stop(Err::NA);
            for (int i = 0; i < a.size(); i += 2) if (a.truth(i)) return a.op(i + 1);
            stop(Err::NA);
        }},
        {{"AND", L, "test1, …", "TRUE if every test is true", 1, -1}, [](Args& a) -> Op { return logical(a, true); }},
        {{"OR", L, "test1, …", "TRUE if any test is true", 1, -1}, [](Args& a) -> Op { return logical(a, false); }},
        {{"NOT", L, "test", "Turns TRUE into FALSE and back", 1, 1}, [](Args& a) -> Op { return Value::boolean(!a.truth(0)); }},
        {{"IFERROR", L, "value, if_error", "A fallback for when there's an error", 2, 2}, [](Args& a) -> Op {
            try { Op o = a.op(0); if (o.many()) return spread(a.ev, {o, a.op(1)}, [](const std::vector<Value>& v) { return v[0].isError() ? v[1] : v[0]; }); if (!a.ev.single(o).isError() || (o.multi() && o.rows() * double(o.cols()) > 1)) return o; } catch (const Stop&) {}
            return a.op(1);
        }},
        {{"IFNA", L, "value, if_na", "A fallback for when nothing is found", 2, 2}, [](Args& a) -> Op {
            try {
                Op o = a.op(0);
                if (o.many()) return spread(a.ev, {o, a.op(1)}, [](const std::vector<Value>& v) { return v[0].isError() && v[0].err() == Err::NA ? v[1] : v[0]; });
                const Value v = a.ev.single(o);
                if (!(v.isError() && v.err() == Err::NA)) return o;
            } catch (const Stop& s) { if (s.v.err() != Err::NA) throw; }
            return a.op(1);
        }},
        {{"SWITCH", L, "value, match1, answer1, …, [otherwise]", "The answer that matches a value", 3, -1}, [](Args& a) -> Op {
            const Value v = a.val(0);
            if (v.isError()) return v;
            int i = 1;
            for (; i + 1 < a.size(); i += 2) {
                const Value w = a.val(i);
                if (w.isError()) return w;
                if (compareValues(v, w) == 0) return a.op(i + 1);
            }
            if (i < a.size()) return a.op(i);
            stop(Err::NA);
        }},

        {{"VLOOKUP", Q, "value, table, column, [approximate]", "Finds a row by its first column", 3, 4}, [](Args& a) -> Op { return vhlookup(a, true); }},
        {{"HLOOKUP", Q, "value, table, row, [approximate]", "Finds a column by its first row", 3, 4}, [](Args& a) -> Op { return vhlookup(a, false); }},
        {{"XLOOKUP", Q, "value, look_in, return_from, [if_missing], [match], [search]", "Finds a value and returns its match", 3, 6}, [](Args& a) -> Op {
            const Value want = a.val(0);
            const Op in = a.op(1), out = a.op(2);
            const int mm = a.whole(4, 0), sm = a.whole(5, 1);
            if (in.rows() > 1 && in.cols() > 1) stop(Err::Value);
            const bool down = in.cols() == 1;
            if (down ? out.rows() != in.rows() : out.cols() != in.cols()) stop(Err::Value);
            if (mm < -1 || mm > 2) stop(Err::Value);
            const int k = lookup(a.ev, in, down, want, mm == 0 ? 0 : mm == 2 ? 1 : mm < 0 ? 4 : 5, sm < 0);
            if (k < 0) { if (a.given(3)) return a.op(3); stop(Err::NA); }
            return down ? sub(out, k, 0, 1, out.cols(), a.ev) : sub(out, 0, k, out.rows(), 1, a.ev);
        }},
        {{"INDEX", Q, "range, row, [column]", "The cell at a position in a range", 2, 3}, [](Args& a) -> Op {
            const Op o = a.op(0);
            int r = a.whole(1, 0), c = a.whole(2, 0);
            if (a.size() < 3) { if (o.rows() == 1) { c = r; r = 1; } else if (o.cols() == 1) c = 1; }
            if (r < 0 || c < 0) stop(Err::Value);
            if (r > o.rows() || c > o.cols()) stop(Err::Ref);
            return sub(o, r ? r - 1 : 0, c ? c - 1 : 0, r ? 1 : o.rows(), c ? 1 : o.cols(), a.ev);
        }},
        {{"MATCH", Q, "value, range, [type]", "The position of a value in a range", 2, 3}, [](Args& a) -> Op {
            const Op o = a.op(1);
            if (o.rows() > 1 && o.cols() > 1) stop(Err::NA);
            const double t = a.num(2, 1);
            const int k = lookup(a.ev, o, o.cols() == 1, a.val(0), t == 0 ? 1 : t > 0 ? 2 : 3);
            if (k < 0) stop(Err::NA);
            return Value::number(k + 1);
        }},
        {{"CHOOSE", Q, "number, choice1, …", "Picks from a list by number", 2, -1}, [](Args& a) -> Op {
            const int n = a.whole(0);
            if (n < 1 || n >= a.size()) stop(Err::Value);
            return a.op(n);
        }},

        {{"LEFT", T, "text, [count]", "The first characters", 1, 2}, [](Args& a) -> Op { return substr(a, false); }},
        {{"RIGHT", T, "text, [count]", "The last characters", 1, 2}, [](Args& a) -> Op { return substr(a, true); }},
        {{"MID", T, "text, start, count", "Characters from the middle", 3, 3}, [](Args& a) -> Op {
            const std::u32string s = toU32(a.str(0));
            const int st = a.whole(1), n = a.whole(2);
            if (st < 1 || n < 0) stop(Err::Value);
            return st > int(s.size()) ? Value::text("") : Value::text(toU8(s.substr(st - 1, n)));
        }},
        {{"LEN", T, "text", "How many characters", 1, 1}, [](Args& a) -> Op { return Value::number(double(toU32(a.str(0)).size())); }},
        {{"TRIM", T, "text", "Removes extra spaces", 1, 1}, [](Args& a) -> Op {
            std::string o;
            for (char c : a.str(0)) if (c != ' ' || (!o.empty() && o.back() != ' ')) o += c;
            if (!o.empty() && o.back() == ' ') o.pop_back();
            return Value::text(o);
        }},
        {{"UPPER", T, "text", "Changes to capital letters", 1, 1}, [](Args& a) -> Op { return Value::text(upper(a.str(0))); }},
        {{"LOWER", T, "text", "Changes to small letters", 1, 1}, [](Args& a) -> Op { return Value::text(lower(a.str(0))); }},
        {{"CONCAT", T, "text1, …", "Joins text together", 1, -1}, [](Args& a) -> Op {
            std::string o;
            for (int i = 0; i < a.size(); ++i) {
                const Op x = a.op(i);
                const int n = a.ev.usedRows(x);
                for (int r = 0; r < n; ++r) for (int c = 0; c < x.cols(); ++c) { o += toStr(a.ev.at(x, r, c)); if (o.size() > 200000) stop(Err::Value); }
            }
            return textValue(std::move(o));
        }},
        {{"TEXTJOIN", T, "separator, skip_empty, text1, …", "Joins text with a separator", 3, -1}, [](Args& a) -> Op {
            const std::string sep = a.str(0);
            const bool skip = a.truth(1);
            std::string o;
            bool first = true;
            for (int i = 2; i < a.size(); ++i) {
                const Op x = a.op(i);
                const int n = skip ? a.ev.usedRows(x) : x.rows();
                for (int r = 0; r < n; ++r) for (int c = 0; c < x.cols(); ++c) {
                    const std::string t = toStr(a.ev.at(x, r, c));
                    if (skip && t.empty()) continue;
                    if (!first) o += sep;
                    first = false;
                    o += t;
                    if (o.size() > 200000) stop(Err::Value);
                }
            }
            return textValue(std::move(o));
        }},
        {{"SUBSTITUTE", T, "text, old, new, [which]", "Replaces text with other text", 3, 4}, [](Args& a) -> Op {
            const std::string s = a.str(0), from = a.str(1), to = a.str(2);
            const int which = a.given(3) ? a.whole(3) : 0;
            if (a.given(3) && which < 1) stop(Err::Value);
            if (from.empty()) return Value::text(s);
            std::string o;
            size_t p = 0;
            int n = 0;
            for (size_t q; (q = s.find(from, p)) != s.npos; p = q + from.size()) {
                o.append(s, p, q - p);
                o += !which || ++n == which ? to : from;
                if (o.size() > 200000) stop(Err::Value);
            }
            return textValue(o + s.substr(p));
        }},
        {{"FIND", T, "find, text, [start]", "Where some text starts, matching capitals", 2, 3}, [](Args& a) -> Op { return Value::number(textIndex(a, true)); }},
        {{"SEARCH", T, "find, text, [start]", "Where some text starts, ignoring capitals", 2, 3}, [](Args& a) -> Op { return Value::number(textIndex(a, false)); }},
        {{"TEXT", T, "value, format", "Shows a number in a format you choose", 2, 2}, [](Args& a) -> Op {
            Value v = a.val(0);
            if (v.isError()) return v;
            const std::string f = a.str(1);
            if (v.isBlank()) v = Value::number(0);
            if (v.isText()) if (auto n = textToNumber(v.str())) v = Value::number(*n);
            return Value::text(f.empty() ? "" : formatValue(v, f));
        }},
        {{"VALUE", T, "text", "Turns text into a number", 1, 1}, [](Args& a) -> Op { const Value v = a.val(0); if (v.isBool()) stop(Err::Value); return Value::number(toNum(v)); }},

        {{"TODAY", D, "", "Today's date", 0, 0}, [](Args&) -> Op { return Value::number(std::floor(nowSerial())); }},
        {{"NOW", D, "", "The date and time now", 0, 0}, [](Args&) -> Op { return Value::number(nowSerial()); }},
        {{"DATE", D, "year, month, day", "Makes a date", 3, 3}, [](Args& a) -> Op {
            int y = a.whole(0);
            const int m = a.whole(1), d = a.whole(2);
            if (y >= 0 && y < 1900) y += 1900;
            if (y < 1900 || y > 9999 || std::abs(m) > 120000 || std::abs(d) > 4000000) stop(Err::Num);
            const int64_t t = int64_t(y) * 12 + m - 1;
            if (t < 0) stop(Err::Num);
            const double s = serialFromDate(y, m, d);
            if (s < 0 || s >= 2958466) stop(Err::Num);
            return Value::number(s);
        }},
        {{"YEAR", D, "date", "The year of a date", 1, 1}, [](Args& a) -> Op { return Value::number(dateFromSerial(serialArg(a.num(0))).y); }},
        {{"MONTH", D, "date", "The month of a date, 1 to 12", 1, 1}, [](Args& a) -> Op { return Value::number(dateFromSerial(serialArg(a.num(0))).m); }},
        {{"DAY", D, "date", "The day of a date, 1 to 31", 1, 1}, [](Args& a) -> Op { return Value::number(dateFromSerial(serialArg(a.num(0))).d); }},
        {{"WEEKDAY", D, "date, [type]", "The day of the week as a number", 1, 2}, [](Args& a) -> Op {
            const int w = weekdayOf(serialArg(a.num(0))) - 1, t = a.whole(1, 1);  // w: 0 = Sunday
            if (t == 1 || t == 17) return Value::number(w + 1);
            if (t == 2 || t == 11) return Value::number((w + 6) % 7 + 1);
            if (t == 3) return Value::number((w + 6) % 7);
            if (t >= 12 && t <= 16) return Value::number((w - (t - 10) + 7) % 7 + 1);
            stop(Err::Num);
        }},
        {{"EDATE", D, "date, months", "The same day some months later", 2, 2}, [](Args& a) -> Op { const double s = a.num(0); return Value::number(addMonths(s, a.whole(1), false)); }},
        {{"EOMONTH", D, "date, months", "The last day of a month", 2, 2}, [](Args& a) -> Op { const double s = a.num(0); return Value::number(addMonths(s, a.whole(1), true)); }},
        {{"DATEDIF", D, "start, end, unit", "Days, months or years between two dates", 3, 3}, [](Args& a) -> Op {
            const double s = serialArg(a.num(0)), e = serialArg(a.num(1));
            const std::string u = upper(a.str(2));
            if (s > e) stop(Err::Num);
            const Ymd p = dateFromSerial(s), q = dateFromSerial(e);
            const int months = (q.y - p.y) * 12 + q.m - p.m - (q.d < p.d);
            if (u == "D") return Value::number(e - s);
            if (u == "M") return Value::number(months);
            if (u == "Y") return Value::number(months / 12);
            if (u == "YM") return Value::number(months % 12);
            if (u == "MD") {
                if (q.d >= p.d) return Value::number(q.d - p.d);
                const int pm = q.m == 1 ? 12 : q.m - 1, py = q.m == 1 ? q.y - 1 : q.y;
                return Value::number(std::max(0, daysInMonth(py, pm) - p.d) + q.d);
            }
            if (u == "YD") {
                double st = serialFromDate(q.y, p.m, p.d);
                if (st > e) st = serialFromDate(q.y - 1, p.m, p.d);
                return Value::number(e - st);
            }
            stop(Err::Num);
        }},

        {{"ISBLANK", I, "value", "TRUE if a cell is empty", 1, 1}, [](Args& a) -> Op { return Value::boolean(a.val(0).isBlank()); }},
        {{"ISNUMBER", I, "value", "TRUE if it's a number", 1, 1}, [](Args& a) -> Op { try { return Value::boolean(a.val(0).isNumber()); } catch (const Stop&) { return Value::boolean(false); } }},
        {{"ISERROR", I, "value", "TRUE if it's an error", 1, 1}, [](Args& a) -> Op { try { return Value::boolean(a.val(0).isError()); } catch (const Stop&) { return Value::boolean(true); } }},
    };
    return t;
}

const std::vector<Entry>& table() {
    static const std::vector<Entry> t = [] {
        std::vector<Entry> v = firstFunctions();
        for (auto [names, each] : std::initializer_list<std::pair<const char*, const char*>>{
                 {" ROUND ROUNDUP ROUNDDOWN ABS INT MOD POWER SQRT NOT LEFT RIGHT MID LEN TRIM UPPER LOWER SUBSTITUTE FIND SEARCH TEXT VALUE DATE YEAR MONTH DAY WEEKDAY EDATE EOMONTH DATEDIF ISBLANK ISNUMBER ISERROR ", "s"},
                 {" VLOOKUP HLOOKUP ", "s-ss"}, {" MATCH ", "s-s"}, {" XLOOKUP ", "s-"}, {" LARGE SMALL COUNTIF ", "-s"}, {" SUMIF AVERAGEIF ", "-s-"}, {" COUNTIFS ", "*-s"}, {" SUMIFS AVERAGEIFS ", "-*-s"}, {" INDEX ", "-s"}})
            for (auto& e : v) if (std::strstr(names, (" " + std::string(e.info.name) + " ").c_str())) e.each = each;
        addMath(v); addStatistics(v); addText(v); addDates(v); addLookup(v); addMoney(v); addEngineering(v);
        return v;
    }();
    return t;
}
// Whether argument i takes one value at a time. See Entry.
static bool oneValue(const char* each, int i) {
    if (!each) return false;
    const char* star = std::strchr(each, '*');
    const int n = int(std::strlen(each));
    if (star && i >= star - each) { const int len = n - int(star - each) - 1; return star[1 + (i - (star - each)) % len] == 's'; }
    return each[std::min(i, n - 1)] == 's';
}

const Entry* findEntry(const std::string& name) {
    static const auto map = [] {
        std::unordered_map<std::string, const Entry*> m;
        for (auto& e : table()) m[e.info.name] = &e;
        return m;
    }();
    const auto i = map.find(name);
    return i == map.end() ? nullptr : i->second;
}

Op Eval::call(const Expr& e) {
    const int n = int(e.args.size());
    if (!vars.empty())
        for (size_t i = vars.size(); i-- > 0;) if (vars[i].first == e.text) {
            const Op f = vars[i].second;
            std::vector<Op> v;
            for (auto& x : e.args) v.push_back(safe(*x));
            return apply(f, v);
        }
    if (const Entry* f = findEntry(e.text)) {
        if (n < f->info.min || (f->info.max >= 0 && n > f->info.max))
            return Value::error(Err::Value, e.text + " takes " + (f->info.args[0] ? f->info.args : "nothing in the brackets"));
        if (!f->each) { Args a{*this, &e.args, nullptr}; return f->fn(a); }
        std::vector<Op> v;
        std::vector<int> which;
        for (int i = 0; i < n; ++i) {
            v.push_back(safe(*e.args[i]));
            if (v[i].many() && oneValue(f->each, i)) which.push_back(i);
        }
        Args a{*this, &e.args, &v};
        if (which.empty()) return f->fn(a);
        std::vector<Op> over;
        for (int i : which) over.push_back(v[i]);
        return spread(*this, over, [&](const std::vector<Value>& x) {
            for (size_t k = 0; k < which.size(); ++k) v[which[k]] = x[k];
            return single(f->fn(a));
        });
    }
    if (!wb || !wb->engine().find(e.text)) return Value::error(Err::Name, "There's no function called " + e.text);
    std::vector<Matrix> args;
    std::vector<bool> given;
    double total = 0;
    for (auto& x : e.args) {
        given.push_back(x->kind != K::Missing);
        const Op o = eval(*x);
        const int rows = o.multi() ? std::max(1, o.rows() > 1000 ? usedRows(o) : o.rows()) : 1;
        if ((total += double(rows) * o.cols()) > 2e6) return Value::error(Err::Value, "That range is too large for a custom function");
        Matrix m(rows, o.cols());
        for (int i = 0; i < rows; ++i) for (int j = 0; j < o.cols(); ++j) m.at(i, j) = at(o, i, j);
        args.push_back(std::move(m));
    }
    return wb->engine().call(e.text, args, given);
}

}  // namespace ev
using namespace ev;

int compareValues(const Value& a, const Value& b) {
    if (a.isBlank() && b.isBlank()) return 0;
    if (a.isBlank()) return compareValues(b.isText() ? Value::text("") : b.isBool() ? Value::boolean(false) : Value::number(0), b);
    if (b.isBlank()) return -compareValues(b, a);
    auto rank = [](const Value& v) { return v.isNumber() ? 0 : v.isText() ? 1 : v.isBool() ? 2 : 3; };
    if (rank(a) != rank(b)) return rank(a) < rank(b) ? -1 : 1;
    if (a.isText()) { const int c = lower(a.str()).compare(lower(b.str())); return c < 0 ? -1 : c > 0; }
    if (a.isError()) return int(a.err()) - int(b.err());
    return cmpNum(a.num(), b.num());
}

const std::vector<FunctionInfo>& builtinFunctions() {
    static const auto v = [] { std::vector<FunctionInfo> o; for (auto& e : table()) o.push_back(e.info); return o; }();
    return v;
}
const FunctionInfo* findBuiltin(const std::string& n) { const Entry* e = findEntry(n); return e ? &e->info : nullptr; }
bool isUnsteady(const std::string& n) { return n == "TODAY" || n == "NOW" || n == "RAND" || n == "RANDBETWEEN" || n == "RANDARRAY"; }
bool takesOneValue(const std::string& n, int i) { const Entry* e = findEntry(n); return e && oneValue(e->each, i); }
bool isRoving(const std::string& n) { return n == "OFFSET" || n == "INDIRECT"; }
bool isVolatile(const std::string& n) { return isUnsteady(n) || isRoving(n) || n == "CELL" || n == "SUBTOTAL" || n == "AGGREGATE" || n == "SHEET" || n == "SHEETS"; }

Value evaluate(Workbook& wb, int sheet, int row, int col, const ExprPtr& e, std::shared_ptr<Matrix>* many) {
    Eval ev{&wb, sheet, row, col};
    try {
        const Op o = ev.eval(*e);
        if (o.many() && many) {
            auto m = std::make_shared<Matrix>(ev.grid(o));
            for (auto& v : m->v) if (v.isBlank()) v = Value::number(0);
            if (m->v.size() > 1) *many = m;
            return m->v[0];
        }
        const Value v = ev.single(o);
        return v.isBlank() ? Value::number(0) : v;
    } catch (const Stop& s) { return s.v; }
}
std::vector<Value> evaluateRows(Workbook& wb, int sheet, const ExprPtr& e, const std::vector<std::string>& names, const std::vector<std::shared_ptr<Matrix>>& columns, int rows) {
    Eval ev{&wb, sheet};
    std::vector<Value> out(rows);
    for (auto& n : names) ev.vars.emplace_back(n, Op());
    const size_t own = names.size();
    for (int r = 0; r < rows; ++r) {
        for (size_t i = 0; i < own; ++i) ev.vars[i].second.v = columns[i]->v[r];
        try { out[r] = ev.single(ev.eval(*e)); } catch (const Stop& s) { out[r] = s.v; }
        ev.vars.resize(own);
    }
    return out;
}
Value evaluateTotal(Workbook& wb, int sheet, const ExprPtr& e, const std::vector<std::string>& names, const std::vector<std::shared_ptr<Matrix>>& columns) {
    Eval ev{&wb, sheet};
    for (size_t i = 0; i < names.size(); ++i) {
        Op o;
        o.kind = Op::Arr;
        o.m = columns[i];
        if (o.m->v.size() == 1 && o.m->cols == 1 && o.m->rows == 0) { o.kind = Op::Val; o.v = o.m->v[0]; }  // a single value
        ev.vars.emplace_back(names[i], std::move(o));
    }
    try { return ev.single(ev.eval(*e)); } catch (const Stop& s) { return s.v; }
}
Value callBuiltin(const std::string& name, const std::vector<Matrix>& args) {
    const Entry* f = findEntry(upper(name));
    if (!f) return Value::error(Err::Name, "There's no built-in function called " + name);
    const int n = int(args.size());
    if (n < f->info.min || (f->info.max >= 0 && n > f->info.max)) return Value::error(Err::Value, std::string(f->info.name) + " takes " + f->info.args);
    Eval ev;
    std::vector<Op> ops;
    for (auto& m : args) {
        if (m.rows == 1 && m.cols == 1) { ops.emplace_back(m.at(0, 0)); continue; }
        Op o;
        o.kind = Op::Arr;
        o.m = std::make_shared<Matrix>(m);
        ops.push_back(o);
    }
    Args a{ev, nullptr, &ops};
    try { return ev.single(f->fn(a)); } catch (const Stop& s) { return s.v; }
}

}  // namespace cells
