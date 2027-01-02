// What the built-in functions share. Only eval.cpp and the fn_*.cpp files use this.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

#include "vault.h"
#include "eval.h"
#include "format.h"
#include "workbook.h"

namespace cells::ev {

using K = Expr::Kind;


// What part of a formula works out to: one value, a range on a sheet, or a block of values.
struct Lambda;
struct Op {
    enum Kind { Val, Rng, Arr, Fun } kind = Val;
    Value v;
    int sheet = 0;
    Range r;
    std::shared_ptr<Matrix> m;
    std::shared_ptr<Lambda> fn;  // Fun: something made with LAMBDA
    Op() = default;
    Op(Value x) : v(std::move(x)) {}
    int rows() const { return kind == Rng ? r.r1 - r.r0 + 1 : kind == Arr ? m->rows : 1; }
    int cols() const { return kind == Rng ? r.c1 - r.c0 + 1 : kind == Arr ? m->cols : 1; }
    bool multi() const { return kind == Rng || kind == Arr; }
    bool many() const { return multi() && (rows() > 1 || cols() > 1); }
};

using Vars = std::vector<std::pair<std::string, Op>>;  // names from LET and LAMBDA, in capitals
struct Lambda { std::vector<std::string> params; ExprPtr body; Vars vars; };

// Thrown to stop a function with an error value.
struct Stop { Value v; };
[[noreturn]] inline void stop(Err e) { throw Stop{Value::error(e)}; }

struct Eval;
struct Args {
    Eval& ev;
    const std::vector<ExprPtr>* ex = nullptr;
    const std::vector<Op>* ready = nullptr;  // used instead of working out `ex` when set
    int size() const { return int(ready ? ready->size() : ex->size()); }
    bool given(int i) const { return i < size() && (!ex || (*ex)[i]->kind != K::Missing); }
    Op op(int i) const;
    Value val(int i) const;            // one value; may be an error
    double num(int i) const;
    double num(int i, double def) const { return given(i) ? num(i) : def; }
    int whole(int i) const;
    int whole(int i, int def) const { return given(i) ? whole(i) : def; }
    std::string str(int i) const;
    bool truth(int i) const;
    bool truth(int i, bool def) const { return given(i) ? truth(i) : def; }
};
using Fn = Op (*)(Args&);

struct Eval {
    Workbook* wb = nullptr;
    int own = 0;
    int row = -1, col = -1;  // the formula's own cell, or -1
    int depth = 0;
    Vars vars{};

    // Formulas get an error for an encrypted cell, also while the password is entered: their answers are saved as they are
    static const Value& open(const Value& v) {
        static const Value no = Value::error(Err::Value, "This cell is encrypted, so formulas can't use it");
        return isSealed(v) ? no : v;
    }
    Value at(const Op& o, int i, int j) const {
        if (o.kind == Op::Val || o.kind == Op::Fun) return single(o);
        if (o.kind == Op::Arr) return i < o.m->rows && j < o.m->cols ? o.m->at(i, j) : Value();
        return open(wb->valueAt(o.sheet, o.r.r0 + i, o.r.c0 + j));
    }
    // Calls fn(i, j, value) for everything that isn't blank.
    template <class F> void each(const Op& o, F fn) const {
        if (o.kind == Op::Val || o.kind == Op::Fun) fn(0, 0, single(o));
        else if (o.kind == Op::Arr) {
            for (int i = 0; i < o.m->rows; ++i) for (int j = 0; j < o.m->cols; ++j) if (!o.m->at(i, j).isBlank()) fn(i, j, o.m->at(i, j));
        } else if (const Sheet* s = wb->sheet(o.sheet)) {
            s->each(o.r, [&](int r, int c, const Cell& x) { if (!x.value.isBlank()) fn(r - o.r.r0, c - o.r.c0, open(x.value)); });
        }
    }
    // Rows worth looking at: past this, a range on a sheet is blank.
    int usedRows(const Op& o) const {
        if (o.kind != Op::Rng) return o.rows();
        const Sheet* s = wb->sheet(o.sheet);
        int n = 0;
        if (s) for (int c = o.r.c0; c <= o.r.c1 && c < s->colCount(); ++c) n = std::max(n, s->colRowBound(c) - o.r.r0);
        return std::clamp(n, 0, o.rows());
    }
    Value single(const Op& o) const {
        if (o.kind == Op::Val) return o.v;
        if (o.kind == Op::Fun) return Value::error(Err::Calc, "A LAMBDA has to be given values");
        if (o.rows() == 1 && o.cols() == 1) return at(o, 0, 0);
        return Value::error(Err::Value, "This needs one value, not a range");
    }

    Op eval(const Expr& e);
    Op binary(const Expr& e);
    Op call(const Expr& e);
    Op safe(const Expr& e) { try { return eval(e); } catch (const Stop& s) { return s.v; } }  // an error becomes a value
    Op apply(const Op& fn, const std::vector<Op>& args);
    // The values as a block of their own. Empty rows past the end of long ranges are left out.
    Matrix grid(const Op& o) const;
};

double toNum(const Value& v);
bool toBool(const Value& v);
std::string toStr(const Value& v);
int cmpNum(double a, double b);
Value applyBinary(char op, const Value& a, const Value& b);
std::vector<double> numberList(const Args& a, int i);
bool wild(const std::u32string& pattern, const std::u32string& text);
bool hasWild(const std::string& s);
double roundTo(double x, int digits, int mode);  // mode 0 nearest, 1 away from zero, -1 toward zero
Op sub(const Op& o, int i, int j, int rows, int cols, Eval& ev);
int lookup(Eval& ev, const Op& o, bool down, const Value& want, int mode, bool fromEnd = false);
double serialArg(double s);
double addMonths(double serial, int months, bool end);
Value textValue(std::string s);
Op block(Matrix m);  // one value when it is 1 by 1; an empty block is an error

// Numbers for SUM and friends: in ranges only real numbers count, but a value typed as an
// argument is converted.
template <class F> void numbers(Args& a, F fn, int from = 0) {
    for (int i = from; i < a.size(); ++i) {
        const Op o = a.op(i);
        if (!o.multi()) fn(toNum(o.v));
        else a.ev.each(o, [&](int, int, const Value& v) {
            if (v.isError()) throw Stop{v};
            if (v.isNumber()) fn(v.num());
        });
    }
}
struct Multi { double sum = 0, count = 0; };
// Adds up `sum` (or counts) where every range passes its test. Pairs start at argument `first`.
Multi conditional(Args& a, const Op* sum, int first);

// A test such as ">5", "<>closed" or "north*".
struct Test {
    char op = '=';
    Value want;
    std::u32string pattern;
    bool wildcard = false, blankText = false;
    explicit Test(const Value& v) {
        if (!v.isText()) { want = v.isBlank() ? Value::number(0) : v; return; }
        std::string s = v.str();
        bool had = true;
        if (s.rfind("<=", 0) == 0) { op = 'L'; s.erase(0, 2); }
        else if (s.rfind(">=", 0) == 0) { op = 'G'; s.erase(0, 2); }
        else if (s.rfind("<>", 0) == 0) { op = 'N'; s.erase(0, 2); }
        else if (!s.empty() && (s[0] == '<' || s[0] == '>' || s[0] == '=')) { op = s[0]; s.erase(0, 1); }
        else had = false;
        if (s.empty()) { blankText = true; if (!had) op = 'B'; return; }
        want = parseInput(s).value;
        if (want.isText()) {
            want = Value::text(s);
            pattern = toU32(lower(s));
            wildcard = hasWild(s);
        }
    }
    bool operator()(const Value& v) const {
        if (blankText) {
            if (op == 'B') return v.isBlank() || (v.isText() && v.str().empty());
            return op == '=' ? v.isBlank() : op == 'N' ? !v.isBlank() : false;
        }
        bool eq;
        if (want.isText()) {
            if (op == '=' || op == 'N') {
                eq = v.isText() && (wildcard ? wild(pattern, toU32(lower(v.str()))) : lower(v.str()) == toU8(pattern));
                return eq == (op == '=');
            }
            if (!v.isText()) return false;
        } else {
            if (op == '=' || op == 'N') {
                if (v.type() == want.type()) eq = want.isError() ? v.err() == want.err() : cmpNum(v.num(), want.num()) == 0;
                else if (v.isText() && want.isNumber()) { auto n = textToNumber(v.str()); eq = n && *n == want.num(); }
                else eq = false;
                return eq == (op == '=');
            }
            if (v.type() != want.type()) return false;
        }
        const int c = compareValues(v, want);
        return op == '<' ? c < 0 : op == '>' ? c > 0 : op == 'L' ? c <= 0 : c >= 0;
    }
};


// Works out fn(values) for each position, repeating single values, rows and columns.
template <class F> Op spread(Eval& ev, const std::vector<Op>& ops, F fn) {
    int rows = 1, cols = 1;
    for (auto& o : ops) { rows = std::max(rows, o.rows()); cols = std::max(cols, o.cols()); }
    if (rows > 1000) { rows = 1; for (auto& o : ops) if (o.rows() > 1) rows = std::max(rows, ev.usedRows(o)); }
    if (double(rows) * cols > 5e6) stop(Err::Num);
    Matrix m(rows, cols);
    std::vector<Value> v(ops.size());
    for (int i = 0; i < rows; ++i)
        for (int j = 0; j < cols; ++j) {
            for (size_t k = 0; k < ops.size(); ++k) {
                const Op& o = ops[k];
                const int a = o.rows() == 1 ? 0 : i, b = o.cols() == 1 ? 0 : j;
                v[k] = a < o.rows() && b < o.cols() ? ev.at(o, a, b) : Value::error(Err::NA);
            }
            try { m.at(i, j) = fn(v); } catch (const Stop& s) { m.at(i, j) = s.v; }
        }
    return block(std::move(m));
}

// `each` marks the arguments that take one value: given a range, the function runs for every cell
// in it. One letter for each argument, "s" for one value and "-" for a range; the last one repeats,
// or everything after a "*" does.
struct Entry { FunctionInfo info; Fn fn; const char* each = nullptr; };
using Entries = std::vector<Entry>;
void addMath(Entries& t);
void addStatistics(Entries& t);
void addText(Entries& t);
void addDates(Entries& t);
void addMoney(Entries& t);
void addLookup(Entries& t);
void addEngineering(Entries& t);
inline void alias(Entries& t, std::initializer_list<std::pair<const char*, const char*>> names) {
    for (auto [is, was] : names)
        for (size_t i = 0; i < t.size(); ++i) if (std::string_view(t[i].info.name) == was) { Entry e = t[i]; e.info.name = is; t.push_back(e); break; }
}

}  // namespace cells::ev
