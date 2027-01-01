// Functions that find, pick, sort and rearrange cells, functions that take a LAMBDA, checks on
// what a value is, and the database functions.
#include <unordered_map>

#include "evalcore.h"

namespace cells::ev {

static Matrix strip(const std::vector<Value>& v, bool down) {
    Matrix m(down ? int(v.size()) : 1, down ? 1 : int(v.size()));
    m.v = v;
    return m;
}
// A block of values that may turn out empty.
static Op finish(Matrix m) { return block(std::move(m)); }
static void small(double rows, double cols) { if (rows * cols > 5e6) stop(Err::Num); }
static const Sheet& sheetOf(Args& a, const Op& o) {
    const Sheet* s = a.ev.wb && o.kind == Op::Rng ? a.ev.wb->sheet(o.sheet) : nullptr;
    if (!s) stop(Err::Value);
    return *s;
}
// The reference in argument i. Something that isn't one is a mistake.
static Op ref(Args& a, int i) {
    const Op o = a.op(i);
    if (o.kind == Op::Val && o.v.isError()) throw Stop{o.v};
    if (o.kind != Op::Rng) stop(Err::Value);
    return o;
}
static Op own(Args& a) {
    if (!a.ev.wb || a.ev.row < 0) stop(Err::Value);
    Op o;
    o.kind = Op::Rng; o.sheet = a.ev.own; o.r = {a.ev.row, a.ev.col, a.ev.row, a.ev.col};
    return o;
}
static Op counting(int from, int n, bool down) {
    Matrix m(down ? n : 1, down ? 1 : n);
    for (int i = 0; i < n; ++i) m.v[i] = Value::number(from + i);
    return block(std::move(m));
}
static Op checked(Args& a, int i) {
    const Op o = a.op(i);
    if (o.kind == Op::Val && o.v.isError()) throw Stop{o.v};
    return o;
}

static Op offset(Args& a) {
    Op o = ref(a, 0);
    const int dr = a.whole(1, 0), dc = a.whole(2, 0);
    int h = a.whole(3, o.rows()), w = a.whole(4, o.cols());
    if (!h || !w) stop(Err::Ref);
    int64_t r0 = int64_t(o.r.r0) + dr, c0 = int64_t(o.r.c0) + dc;
    if (h < 0) { r0 += h + 1; h = -h; }
    if (w < 0) { c0 += w + 1; w = -w; }
    if (r0 < 0 || c0 < 0 || r0 + h > kMaxRows || c0 + w > kMaxCols) stop(Err::Ref);
    o.r = {int(r0), int(c0), int(r0) + h - 1, int(c0) + w - 1};
    return o;
}
// "R2C3" or "R[-1]C[2]", from the formula's own cell.
static bool r1c1(const std::string& s, size_t& p, int row, int col, int& r, int& c) {
    auto part = [&](char letter, int at, int& out) {
        if (p >= s.size() || s[p] != letter) return false;
        ++p;
        const bool rel = p < s.size() && s[p] == '[';
        p += rel;
        size_t n = p;
        if (n < s.size() && s[n] == '-') ++n;
        while (n < s.size() && s[n] >= '0' && s[n] <= '9') ++n;
        const int v = n > p && n - p < 9 ? std::atoi(s.substr(p, n - p).c_str()) : 0;
        if (rel && (n >= s.size() || s[n] != ']')) return false;
        out = rel || n == p ? at + v : v - 1;
        p = n + rel;
        return true;
    };
    return part('R', row, r) && part('C', col, c);
}
static Op indirect(Args& a) {
    if (!a.ev.wb) stop(Err::Ref);
    std::string s = trim(a.str(0));
    Op o;
    o.kind = Op::Rng;
    o.sheet = a.ev.own;
    if (a.truth(1, true)) {
        const auto p = parseFormula(s, [&](const std::string& n) { return a.ev.wb->sheetByName(n); });
        if (!p.expr) stop(Err::Ref);
        if (p.expr->kind == K::Call && p.expr->text == "ANCHORARRAY") return a.ev.eval(*p.expr);
        if (p.expr->kind != K::Ref && p.expr->kind != K::Range) stop(Err::Ref);
        return a.ev.eval(*p.expr);
    }
    if (const size_t bang = s.rfind('!'); bang != s.npos) {
        std::string n = s.substr(0, bang);
        if (n.size() > 1 && n[0] == '\'') n = n.substr(1, n.size() - 2);
        o.sheet = a.ev.wb->sheetByName(n);
        if (!o.sheet) stop(Err::Ref);
        s = s.substr(bang + 1);
    }
    s = upper(s);
    size_t p = 0;
    int r0, c0, r1, c1;
    if (!r1c1(s, p, a.ev.row, a.ev.col, r0, c0)) stop(Err::Ref);
    r1 = r0; c1 = c0;
    if (p < s.size() && s[p] == ':' && !r1c1(s, ++p, a.ev.row, a.ev.col, r1, c1)) stop(Err::Ref);
    if (p != s.size()) stop(Err::Ref);
    o.r = {std::min(r0, r1), std::min(c0, c1), std::max(r0, r1), std::max(c0, c1)};
    if (o.r.r0 < 0 || o.r.c0 < 0 || o.r.r1 >= kMaxRows || o.r.c1 >= kMaxCols) stop(Err::Ref);
    return o;
}

static int order(const Value& a, const Value& b, int way) {  // blanks always go last
    if (a.isBlank() || b.isBlank()) return int(a.isBlank()) - int(b.isBlank());
    return compareValues(a, b) * way;
}
static int way(double d) { if (d != 1 && d != -1) stop(Err::Value); return int(d); }
static Matrix flip(const Matrix& m) {
    Matrix o(m.cols, m.rows);
    for (int i = 0; i < m.rows; ++i) for (int j = 0; j < m.cols; ++j) o.at(j, i) = m.at(i, j);
    return o;
}
static Matrix pickRows(const Matrix& m, const std::vector<int>& rows) {
    Matrix o(int(rows.size()), m.cols);
    for (size_t i = 0; i < rows.size(); ++i) for (int j = 0; j < m.cols; ++j) o.at(int(i), j) = m.at(rows[i], j);
    return o;
}
static std::vector<double> flatNumbers(Args& a, int i) {
    std::vector<double> v;
    const Matrix m = a.ev.grid(a.op(i));
    for (auto& x : m.v) v.push_back(toNum(x));
    return v;
}
static Op sorted(Args& a) {
    const bool byCol = a.truth(3, false);
    Matrix m = a.ev.grid(checked(a, 0));
    if (byCol) m = flip(m);
    std::vector<double> idx = {1}, ways = {1};
    if (a.given(1)) idx = flatNumbers(a, 1);
    if (a.given(2)) ways = flatNumbers(a, 2);
    if (ways.size() != 1 && ways.size() != idx.size()) stop(Err::Value);
    for (double& d : idx) { d = std::floor(d); if (d < 1 || d > m.cols) stop(Err::Value); }
    for (double d : ways) way(d);
    std::vector<int> rows(m.rows);
    for (int i = 0; i < m.rows; ++i) rows[i] = i;
    std::stable_sort(rows.begin(), rows.end(), [&](int x, int y) {
        for (size_t k = 0; k < idx.size(); ++k)
            if (const int c = order(m.at(x, int(idx[k]) - 1), m.at(y, int(idx[k]) - 1), int(ways[ways.size() == 1 ? 0 : k]))) return c < 0;
        return false;
    });
    m = pickRows(m, rows);
    return finish(byCol ? flip(m) : m);
}
static Op sortedBy(Args& a) {
    Matrix m = a.ev.grid(checked(a, 0));
    std::vector<std::pair<Matrix, int>> keys;
    bool byCol = false;
    for (int i = 1; i < a.size(); i += 2) {
        keys.emplace_back(a.ev.grid(checked(a, i)), way(a.num(i + 1, 1)));
        const Matrix& k = keys.back().first;
        if (i == 1) byCol = k.rows == 1 && m.rows != 1;
        if (byCol ? k.rows != 1 || k.cols != m.cols : k.cols != 1 || k.rows > m.rows) stop(Err::Value);
    }
    if (byCol) m = flip(m);
    std::vector<int> rows(m.rows);
    for (int i = 0; i < m.rows; ++i) rows[i] = i;
    auto at = [](const Matrix& k, int i) { return i < int(k.v.size()) ? k.v[i] : Value(); };
    std::stable_sort(rows.begin(), rows.end(), [&](int x, int y) {
        for (auto& [k, w] : keys) if (const int c = order(at(k, x), at(k, y), w)) return c < 0;
        return false;
    });
    m = pickRows(m, rows);
    return finish(byCol ? flip(m) : m);
}
static Op filter(Args& a) {
    const Op src = checked(a, 0), inc = checked(a, 1);
    const Matrix m = a.ev.grid(src);
    const bool cols = inc.rows() == 1 && inc.cols() == src.cols() && src.rows() != 1;
    if (!cols && inc.cols() != 1) stop(Err::Value);
    // Blocks made from long ranges stop at the last used row, so their lengths can differ.
    if (!cols && inc.rows() != src.rows() && (std::max(inc.rows(), src.rows()) <= 1000 || inc.kind == src.kind)) stop(Err::Value);
    std::vector<int> keep;
    for (int i = 0; i < (cols ? m.cols : m.rows); ++i)
        if (toBool(cols ? a.ev.at(inc, 0, i) : i < inc.rows() ? a.ev.at(inc, i, 0) : Value())) keep.push_back(i);
    if (keep.empty()) { if (a.given(2)) return a.op(2); throw Stop{Value::error(Err::Calc, "Nothing passes the test")}; }
    return finish(cols ? flip(pickRows(flip(m), keep)) : pickRows(m, keep));
}
static std::string tag(const Value& v) {
    if (v.isNumber()) { char b[40]; std::snprintf(b, sizeof b, "n%.15g", v.num() == 0 ? 0 : v.num()); return b; }
    if (v.isText()) return "t" + lower(v.str());
    if (v.isError()) return std::string("e") + errText(v.err());
    return v.isBool() ? v.boolean() ? "T" : "F" : "n0";
}
static Op unique(Args& a) {
    const bool byCol = a.truth(1, false), once = a.truth(2, false);
    Matrix m = a.ev.grid(checked(a, 0));
    if (byCol) m = flip(m);
    std::unordered_map<std::string, int> seen;
    std::vector<std::string> tags;
    for (int i = 0; i < m.rows; ++i) {
        std::string k;
        for (int j = 0; j < m.cols; ++j) { const std::string t = tag(m.at(i, j)); k += std::to_string(t.size()) + ":" + t; }
        ++seen[k];
        tags.push_back(std::move(k));
    }
    std::vector<int> keep;
    for (int i = 0; i < m.rows; ++i) { int& n = seen[tags[i]]; if (once ? n == 1 : n > 0) { keep.push_back(i); if (!once) n = 0; } }
    if (keep.empty()) stop(Err::Calc);
    m = pickRows(m, keep);
    return finish(byCol ? flip(m) : m);
}
static Op slice(Args& a, bool take) {
    const Op o = checked(a, 0);
    auto part = [&](int i, int n, int& from, int& count) {
        from = 0; count = n;
        if (!a.given(i)) return;
        const int k = a.whole(i);
        const int d = int(std::min(std::abs(double(k)), double(n)));
        if (take) { count = d; from = k < 0 ? n - d : 0; } else { count = n - d; from = k > 0 ? d : 0; }
        if (!count) stop(Err::Calc);
    };
    int r, h, c, w;
    part(1, o.rows(), r, h);
    part(2, o.cols(), c, w);
    if (o.kind == Op::Val) return o;
    if (o.kind == Op::Arr) small(h, w);
    return sub(o, r, c, h, w, a.ev);
}
static Op choose(Args& a, bool rows) {
    Matrix m = a.ev.grid(checked(a, 0));
    const int n = rows ? a.op(0).rows() : m.cols;
    if (!rows) m = flip(m);
    std::vector<int> keep;
    for (int i = 1; i < a.size(); ++i)
        for (double d : flatNumbers(a, i)) {
            d = std::trunc(d);
            if (d == 0 || std::fabs(d) > n) stop(Err::Value);
            keep.push_back(int(d < 0 ? n + d : d - 1));
        }
    small(double(keep.size()), m.cols);
    Matrix o(int(keep.size()), m.cols);
    for (size_t i = 0; i < keep.size(); ++i) for (int j = 0; j < m.cols; ++j) if (keep[i] < m.rows) o.at(int(i), j) = m.at(keep[i], j);
    return finish(rows ? o : flip(o));
}
static Op stack(Args& a, bool down) {
    std::vector<Matrix> all;
    double n = 0; int w = 0;
    for (int i = 0; i < a.size(); ++i) {
        Matrix m = a.ev.grid(a.op(i));
        if (!down) m = flip(m);
        n += m.rows;
        w = std::max(w, m.cols);
        all.push_back(std::move(m));
    }
    small(n, w);
    Matrix o(int(n), w);
    int r = 0;
    for (auto& m : all) for (int i = 0; i < m.rows; ++i, ++r) for (int j = 0; j < w; ++j) o.at(r, j) = j < m.cols ? m.at(i, j) : Value::error(Err::NA);
    return finish(down ? o : flip(o));
}
static Op toLine(Args& a, bool down) {
    const int skip = a.whole(1, 0);
    Matrix m = a.ev.grid(checked(a, 0));
    if (skip < 0 || skip > 3) stop(Err::Value);
    if (a.truth(2, false)) m = flip(m);
    std::vector<Value> v;
    for (auto& x : m.v) if (!((skip & 1 && x.isBlank()) || (skip & 2 && x.isError()))) v.push_back(x);
    return finish(strip(v, down));
}
static Op wrapped(Args& a, bool rows) {
    const Op o = checked(a, 0);
    if (o.rows() > 1 && o.cols() > 1) stop(Err::Value);
    const Matrix m = a.ev.grid(o);
    const int n = a.whole(1);
    if (n < 1) stop(Err::Num);
    const Value pad = a.given(2) ? a.val(2) : Value::error(Err::NA);
    const int size = int(m.v.size()), w = std::min(n, size), h = (size + w - 1) / w;
    Matrix r(h, w);
    for (int i = 0; i < h * w; ++i) r.v[i] = i < size ? m.v[i] : pad;
    return finish(rows ? r : flip(r));
}

static Op lambdaArg(Args& a, int i) {
    const Op f = a.op(i);
    if (f.kind == Op::Val && f.v.isError()) throw Stop{f.v};
    if (f.kind != Op::Fun) throw Stop{Value::error(Err::Value, "The last value has to be a LAMBDA")};
    return f;
}
// What a LAMBDA gives for one position, which has to be a single value.
static Value one(Args& a, const Op& f, const std::vector<Op>& v) {
    try {
        const Op o = a.ev.apply(f, v);
        if (o.many()) return Value::error(Err::Calc, "Each answer has to be one value");
        return a.ev.single(o);
    } catch (const Stop& s) { return s.v; }
}
static Op cell(Args& a, const Op& o, int i, int j) { return i < o.rows() && j < o.cols() ? sub(o, i, j, 1, 1, a.ev) : Op(Value::error(Err::NA)); }
static int height(Args& a, const Op& o) { return o.rows() > 1000 ? std::max(1, a.ev.usedRows(o)) : o.rows(); }

static Op fold(Args& a, bool every) {
    const Op o = checked(a, 1), f = lambdaArg(a, 2);
    Op sum = a.op(0);
    const int h = height(a, o), w = o.cols();
    small(h, w);
    Matrix m(every ? h : 0, every ? w : 0);
    for (int i = 0; i < h; ++i) for (int j = 0; j < w; ++j) {
        try { sum = a.ev.apply(f, {sum, cell(a, o, i, j)}); } catch (const Stop& s) { sum = s.v; }
        if (every) m.at(i, j) = sum.many() ? Value::error(Err::Calc) : a.ev.single(sum);
    }
    return every ? finish(std::move(m)) : sum;
}

// DSUM and friends: the numbers in one column, from the rows that match a table of tests.
static std::vector<Value> records(Args& a, bool fieldOptional = false) {
    const Op db = ref(a, 0), crit = ref(a, 2);
    int field = -1;
    auto column = [&](const Value& v) {
        const std::string want = lower(toStr(v));
        for (int j = 0; j < db.cols(); ++j) if (lower(toStr(a.ev.at(db, 0, j))) == want) return j;
        return -1;
    };
    if (a.given(1)) {
        const Value f = a.val(1);
        field = f.isNumber() ? int(std::clamp(f.num(), 0.0, 1e6)) - 1 : column(f);
        if (field < 0 || field >= db.cols()) stop(Err::Value);
    } else if (!fieldOptional) stop(Err::Value);
    struct One { int col; Test test; };
    std::vector<std::vector<One>> any;
    for (int i = 1; i < std::max(2, a.ev.usedRows(crit)) && i < crit.rows(); ++i) {
        std::vector<One> every;
        for (int j = 0; j < crit.cols(); ++j) {
            const Value v = a.ev.at(crit, i, j), head = a.ev.at(crit, 0, j);
            if (v.isError()) throw Stop{v};
            if (v.isBlank() || head.isBlank()) continue;
            const int c = column(head);
            if (c < 0) stop(Err::Value);
            Test t(v);
            // Plain text matches everything that starts with it.
            if (t.want.isText() && !v.str().empty() && std::string("<>=").find(v.str()[0]) == std::string::npos) { t.pattern += U'*'; t.wildcard = true; }
            every.push_back({c, t});
        }
        any.push_back(std::move(every));
    }
    std::vector<Value> out;
    for (int i = 1; i < a.ev.usedRows(db); ++i) {
        bool ok = false;
        for (auto& every : any) ok = ok || std::all_of(every.begin(), every.end(), [&](const One& t) { return t.test(a.ev.at(db, i, t.col)); });
        if (ok) out.push_back(field < 0 ? Value::number(1) : a.ev.at(db, i, field));
    }
    return out;
}
static std::vector<double> recordNumbers(Args& a) {
    std::vector<double> v;
    for (auto& x : records(a)) { if (x.isError()) throw Stop{x}; if (x.isNumber()) v.push_back(x.num()); }
    return v;
}
double variance(const std::vector<double>& v, bool sample);

static Op info(Args& a) {
    const std::string what = lower(a.str(0));
    const Op o = a.given(1) ? ref(a, 1) : own(a);
    const Sheet& s = sheetOf(a, o);
    const Value v = a.ev.at(o, 0, 0);
    if (what == "address") {
        std::string n = "$" + colName(o.r.c0) + "$" + std::to_string(o.r.r0 + 1);
        return Value::text(o.sheet == a.ev.own ? n : quoteSheet(s.name) + "!" + n);
    }
    if (what == "row") return Value::number(o.r.r0 + 1);
    if (what == "col") return Value::number(o.r.c0 + 1);
    if (what == "contents") return v.isBlank() ? Value::number(0) : v;
    if (what == "type") return Value::text(v.isBlank() ? "b" : v.isText() ? "l" : "v");
    if (what == "filename") {
        const std::string& p = a.ev.wb->path();
        return Value::text("[" + p.substr(p.find_last_of("/\\") + 1) + "]" + s.name);
    }
    if (what == "protect") return Value::number(1);
    if (what == "prefix") return Value::text("");
    if (what == "width") { const auto i = s.colSize.find(o.r.c0); return Value::number(i == s.colSize.end() ? 8 : std::max(0, (i->second - 5) / 7)); }
    stop(Err::Value);
}

void addLookup(Entries& t) {
    static const char *Q = "Lookup", *R = "Lists and blocks", *I = "Checks", *X = "Database", *F = "LET and LAMBDA";
    const Entries more = {
        {{"ROW", Q, "[cell]", "The row number of a cell", 0, 1}, [](Args& a) -> Op { const Op o = a.given(0) ? ref(a, 0) : own(a); return counting(o.r.r0 + 1, o.rows(), true); }},
        {{"COLUMN", Q, "[cell]", "The column number of a cell", 0, 1}, [](Args& a) -> Op { const Op o = a.given(0) ? ref(a, 0) : own(a); return counting(o.r.c0 + 1, o.cols(), false); }},
        {{"ROWS", Q, "range", "How many rows are in a range", 1, 1}, [](Args& a) -> Op { return Value::number(checked(a, 0).rows()); }},
        {{"COLUMNS", Q, "range", "How many columns are in a range", 1, 1}, [](Args& a) -> Op { return Value::number(checked(a, 0).cols()); }},
        {{"OFFSET", Q, "cell, rows, columns, [height], [width]", "The range some rows and columns away", 3, 5}, offset},
        {{"INDIRECT", Q, "text, [a1_style]", "The cell or range that text names", 1, 2}, indirect},
        {{"ADDRESS", Q, "row, column, [kind], [a1_style], [sheet]", "Writes a cell's name as text", 2, 5}, [](Args& a) -> Op {
            const int r = a.whole(0), c = a.whole(1), k = a.whole(2, 1);
            if (r < 1 || c < 1 || r > kMaxRows || c > kMaxCols || k < 1 || k > 4) stop(Err::Value);
            const bool ar = k <= 2, ac = k == 1 || k == 3;
            std::string o;
            if (a.given(4)) if (const std::string s = a.str(4); !s.empty()) o = quoteSheet(s) + "!";
            if (a.truth(3, true)) o += (ac ? "$" : "") + colName(c - 1) + (ar ? "$" : "") + std::to_string(r);
            else o += (ar ? "R" + std::to_string(r) : "R[" + std::to_string(r) + "]") + (ac ? "C" + std::to_string(c) : "C[" + std::to_string(c) + "]");
            return Value::text(o);
        }, "s"},
        {{"LOOKUP", Q, "find, list, [answers]", "Looks something up in a sorted list", 2, 3}, [](Args& a) -> Op {
            const Value want = a.val(0);
            const Op o = checked(a, 1);
            const bool down = o.cols() <= o.rows();
            const int k = lookup(a.ev, o, down, want, 2);
            if (k < 0) stop(Err::NA);
            if (!a.given(2)) return down ? sub(o, k, o.cols() - 1, 1, 1, a.ev) : sub(o, o.rows() - 1, k, 1, 1, a.ev);
            const Op r = checked(a, 2);
            if (r.rows() > 1 && r.cols() > 1) stop(Err::NA);
            const bool rd = r.rows() > 1 || (r.cols() == 1 && down);
            if (k >= (rd ? r.rows() : r.cols())) stop(Err::NA);
            return rd ? sub(r, k, 0, 1, 1, a.ev) : sub(r, 0, k, 1, 1, a.ev);
        }, "s-"},
        {{"XMATCH", Q, "find, list, [match], [direction]", "Where something is in a list", 2, 4}, [](Args& a) -> Op {
            const Value want = a.val(0);
            const Op o = checked(a, 1);
            if (o.rows() > 1 && o.cols() > 1) stop(Err::Value);
            const int m = a.whole(2, 0), d = a.whole(3, 1);
            if (m < -1 || m > 2 || d == 0 || std::abs(d) > 2) stop(Err::Value);
            const int k = lookup(a.ev, o, o.cols() == 1, want, m == 0 ? 0 : m == -1 ? 4 : m == 1 ? 5 : 1, d < 0 && d != -2);
            if (k < 0) stop(Err::NA);
            return Value::number(k + 1);
        }, "s-ss"},
        {{"FORMULATEXT", Q, "cell", "Shows a cell's formula as text", 1, 1}, [](Args& a) -> Op {
            const Op o = ref(a, 0);
            sheetOf(a, o);
            const auto& f = a.ev.wb->sheet(o.sheet)->at(o.r.r0, o.r.c0).formula;
            if (!f) stop(Err::NA);
            return Value::text("=" + printFormula(f, [&](int id) { return a.ev.wb->sheetName(id); }));
        }},
        {{"AREAS", Q, "range", "How many separate ranges there are", 1, 1}, [](Args& a) -> Op { ref(a, 0); return Value::number(1); }},
        {{"SHEET", Q, "[cell or name]", "A sheet's place in the workbook", 0, 1}, [](Args& a) -> Op {
            if (!a.ev.wb) stop(Err::Value);
            const Op o = a.given(0) ? checked(a, 0) : own(a);
            const int id = o.kind == Op::Rng ? o.sheet : a.ev.wb->sheetByName(toStr(a.ev.single(o)));
            const auto& all = a.ev.wb->order();
            const auto i = std::find(all.begin(), all.end(), id);
            if (i == all.end()) stop(Err::NA);
            return Value::number(double(i - all.begin() + 1));
        }},
        {{"SHEETS", Q, "[range]", "How many sheets there are", 0, 1}, [](Args& a) -> Op { if (a.given(0)) { ref(a, 0); return Value::number(1); } if (!a.ev.wb) stop(Err::Value); return Value::number(double(a.ev.wb->order().size())); }},
        {{"HYPERLINK", Q, "address, [text]", "Shows the text of a link", 1, 2}, [](Args& a) -> Op { return a.val(a.given(1) ? 1 : 0); }, "s"},
        {{"CELL", Q, "what, [cell]", "Tells you about a cell, such as \"address\" or \"type\"", 1, 2}, info},
        {{"SINGLE", Q, "range", "The value on the formula's own row or column. Also written @", 1, 1}, [](Args& a) -> Op {
            const Op o = a.op(0);
            if (!o.many()) return o;
            if (o.kind == Op::Arr) return a.ev.at(o, 0, 0);
            const bool r = a.ev.row >= o.r.r0 && a.ev.row <= o.r.r1, c = a.ev.col >= o.r.c0 && a.ev.col <= o.r.c1;
            if ((o.rows() > 1 && !r) || (o.cols() > 1 && !c)) stop(Err::Value);
            return sub(o, o.rows() > 1 ? a.ev.row - o.r.r0 : 0, o.cols() > 1 ? a.ev.col - o.r.c0 : 0, 1, 1, a.ev);
        }},
        {{"ANCHORARRAY", Q, "cell", "Every cell that a formula fills. Also written A1#", 1, 1}, [](Args& a) -> Op {
            Op o = ref(a, 0);
            const Sheet& s = sheetOf(a, o);
            const auto i = s.spills.find({o.r.r0, o.r.c0});
            if (i == s.spills.end() || i->second.blocked) {
                if (const Value v = a.ev.at(o, 0, 0); v.isError()) throw Stop{v};
                if (!s.at(o.r.r0, o.r.c0).formula) stop(Err::Ref);
                return o;
            }
            o.r.r1 = o.r.r0 + i->second.rows - 1;
            o.r.c1 = o.r.c0 + i->second.cols - 1;
            return o;
        }},

        {{"FILTER", R, "range, tests, [if_none]", "The rows that pass a test", 2, 3}, filter},
        {{"SORT", R, "range, [column], [order], [by_column]", "Puts rows in order. Order 1 goes up, -1 goes down", 1, 4}, sorted},
        {{"SORTBY", R, "range, by1, [order1], …", "Puts rows in order by another range", 2, -1}, sortedBy},
        {{"UNIQUE", R, "range, [by_column], [only_once]", "Each different row, once", 1, 3}, unique},
        {{"TRANSPOSE", R, "range", "Swaps rows and columns", 1, 1}, [](Args& a) -> Op { return finish(flip(a.ev.grid(checked(a, 0)))); }},
        {{"TAKE", R, "range, rows, [columns]", "The first rows or columns, or the last with a minus", 2, 3}, [](Args& a) -> Op { return slice(a, true); }},
        {{"DROP", R, "range, rows, [columns]", "Leaves out the first rows or columns, or the last with a minus", 2, 3}, [](Args& a) -> Op { return slice(a, false); }},
        {{"CHOOSEROWS", R, "range, row1, …", "Picks rows by number", 2, -1}, [](Args& a) -> Op { return choose(a, true); }},
        {{"CHOOSECOLS", R, "range, column1, …", "Picks columns by number", 2, -1}, [](Args& a) -> Op { return choose(a, false); }},
        {{"VSTACK", R, "range1, …", "Puts ranges on top of each other", 1, -1}, [](Args& a) -> Op { return stack(a, true); }},
        {{"HSTACK", R, "range1, …", "Puts ranges side by side", 1, -1}, [](Args& a) -> Op { return stack(a, false); }},
        {{"TOCOL", R, "range, [skip], [by_column]", "Makes one column. Skip 1 leaves out blanks, 2 errors, 3 both", 1, 3}, [](Args& a) -> Op { return toLine(a, true); }},
        {{"TOROW", R, "range, [skip], [by_column]", "Makes one row. Skip 1 leaves out blanks, 2 errors, 3 both", 1, 3}, [](Args& a) -> Op { return toLine(a, false); }},
        {{"WRAPROWS", R, "range, count, [fill_with]", "Breaks a list into rows", 2, 3}, [](Args& a) -> Op { return wrapped(a, true); }},
        {{"WRAPCOLS", R, "range, count, [fill_with]", "Breaks a list into columns", 2, 3}, [](Args& a) -> Op { return wrapped(a, false); }},
        {{"EXPAND", R, "range, rows, [columns], [fill_with]", "Makes a block larger", 2, 4}, [](Args& a) -> Op {
            const Matrix m = a.ev.grid(checked(a, 0));
            const int h = a.whole(1, m.rows), w = a.whole(2, m.cols);
            if (h < m.rows || w < m.cols) stop(Err::Value);
            small(h, w);
            const Value pad = a.given(3) ? a.val(3) : Value::error(Err::NA);
            Matrix o(h, w);
            for (int i = 0; i < h; ++i) for (int j = 0; j < w; ++j) o.at(i, j) = i < m.rows && j < m.cols ? m.at(i, j) : pad;
            return finish(std::move(o));
        }},

        {{"LET", F, "name1, value1, …, calculation", "Gives names to parts of a calculation", 1, -1}, [](Args& a) -> Op {
            if (!a.ex || a.size() % 2 == 0) stop(Err::Value);
            struct D { Vars& v; size_t n; ~D() { v.resize(n); } } keep{a.ev.vars, a.ev.vars.size()};
            for (int i = 0; i + 1 < a.size(); i += 2) {
                if ((*a.ex)[i]->kind != K::Name) stop(Err::Name);
                Op v = a.ev.safe(*(*a.ex)[i + 1]);
                a.ev.vars.emplace_back(upper((*a.ex)[i]->text), std::move(v));
            }
            return a.op(a.size() - 1);
        }},
        {{"LAMBDA", F, "name1, …, calculation", "A calculation to use in MAP, BYROW, REDUCE and others", 1, -1}, [](Args& a) -> Op {
            if (!a.ex) stop(Err::Value);
            auto l = std::make_shared<Lambda>();
            for (int i = 0; i + 1 < a.size(); ++i) { if ((*a.ex)[i]->kind != K::Name) stop(Err::Name); l->params.push_back(upper((*a.ex)[i]->text)); }
            l->body = a.ex->back();
            l->vars = a.ev.vars;
            Op o;
            o.kind = Op::Fun;
            o.fn = l;
            return o;
        }},
        {{"MAP", F, "range1, …, lambda", "Changes every cell with a LAMBDA", 2, -1}, [](Args& a) -> Op {
            const Op f = lambdaArg(a, a.size() - 1);
            std::vector<Op> in;
            int h = 1, w = 1;
            for (int i = 0; i + 1 < a.size(); ++i) { in.push_back(checked(a, i)); h = std::max(h, height(a, in.back())); w = std::max(w, in.back().cols()); }
            small(h, w);
            Matrix m(h, w);
            for (int i = 0; i < h; ++i) for (int j = 0; j < w; ++j) {
                std::vector<Op> v;
                for (auto& o : in) v.push_back(cell(a, o, i, j));
                m.at(i, j) = one(a, f, v);
            }
            return finish(std::move(m));
        }},
        {{"REDUCE", F, "start, range, lambda", "Goes through cells, building up one answer", 3, 3}, [](Args& a) -> Op { return fold(a, false); }},
        {{"SCAN", F, "start, range, lambda", "REDUCE, showing every step", 3, 3}, [](Args& a) -> Op { return fold(a, true); }},
        {{"BYROW", F, "range, lambda", "One answer for each row", 2, 2}, [](Args& a) -> Op {
            const Op o = checked(a, 0), f = lambdaArg(a, 1);
            Matrix m(height(a, o), 1);
            for (int i = 0; i < m.rows; ++i) m.v[i] = one(a, f, {sub(o, i, 0, 1, o.cols(), a.ev)});
            return finish(std::move(m));
        }},
        {{"BYCOL", F, "range, lambda", "One answer for each column", 2, 2}, [](Args& a) -> Op {
            const Op o = checked(a, 0), f = lambdaArg(a, 1);
            Matrix m(1, o.cols());
            for (int i = 0; i < m.cols; ++i) m.v[i] = one(a, f, {sub(o, 0, i, o.rows(), 1, a.ev)});
            return finish(std::move(m));
        }},
        {{"MAKEARRAY", F, "rows, columns, lambda", "Works out a block from row and column numbers", 3, 3}, [](Args& a) -> Op {
            const int h = a.whole(0), w = a.whole(1);
            const Op f = lambdaArg(a, 2);
            if (h < 1 || w < 1) stop(Err::Value);
            small(h, w);
            Matrix m(h, w);
            for (int i = 0; i < h; ++i) for (int j = 0; j < w; ++j) m.at(i, j) = one(a, f, {Value::number(i + 1), Value::number(j + 1)});
            return finish(std::move(m));
        }},

        {{"ISTEXT", I, "value", "TRUE if it's text", 1, 1}, [](Args& a) -> Op { return Value::boolean(a.val(0).isText()); }, "s"},
        {{"ISNONTEXT", I, "value", "TRUE if it isn't text", 1, 1}, [](Args& a) -> Op { return Value::boolean(!a.val(0).isText()); }, "s"},
        {{"ISLOGICAL", I, "value", "TRUE if it's TRUE or FALSE", 1, 1}, [](Args& a) -> Op { return Value::boolean(a.val(0).isBool()); }, "s"},
        {{"ISNA", I, "value", "TRUE if it's #N/A", 1, 1}, [](Args& a) -> Op { const Value v = a.val(0); return Value::boolean(v.isError() && v.err() == Err::NA); }, "s"},
        {{"ISERR", I, "value", "TRUE if it's an error other than #N/A", 1, 1}, [](Args& a) -> Op { const Value v = a.val(0); return Value::boolean(v.isError() && v.err() != Err::NA); }, "s"},
        {{"ISEVEN", I, "number", "TRUE if it's an even number", 1, 1}, [](Args& a) -> Op { return Value::boolean(std::fmod(std::trunc(a.num(0)), 2) == 0); }, "s"},
        {{"ISODD", I, "number", "TRUE if it's an odd number", 1, 1}, [](Args& a) -> Op { return Value::boolean(std::fmod(std::trunc(a.num(0)), 2) != 0); }, "s"},
        {{"ISREF", I, "value", "TRUE if it's a cell or a range", 1, 1}, [](Args& a) -> Op { return Value::boolean((a.ex ? a.ev.safe(*(*a.ex)[0]) : a.op(0)).kind == Op::Rng); }},
        {{"ISFORMULA", I, "cell", "TRUE if a cell holds a formula", 1, 1}, [](Args& a) -> Op {
            const Op o = ref(a, 0);
            const Sheet& s = sheetOf(a, o);
            small(o.rows(), o.cols());
            Matrix m(o.rows(), o.cols());
            for (int i = 0; i < m.rows; ++i) for (int j = 0; j < m.cols; ++j) m.at(i, j) = Value::boolean(bool(s.at(o.r.r0 + i, o.r.c0 + j).formula));
            return finish(std::move(m));
        }},
        {{"N", I, "value", "The value as a number, with 0 for text", 1, 1}, [](Args& a) -> Op {
            const Op o = a.op(0);
            const Value v = a.ev.at(o, 0, 0);
            return v.isError() ? v : Value::number(v.isText() ? 0 : v.num());
        }},
        {{"NA", I, "", "The error #N/A, for \"not available\"", 0, 0}, [](Args&) -> Op { return Value::error(Err::NA); }},
        {{"TRUE", "Logic", "", "TRUE", 0, 0}, [](Args&) -> Op { return Value::boolean(true); }},
        {{"FALSE", "Logic", "", "FALSE", 0, 0}, [](Args&) -> Op { return Value::boolean(false); }},
        {{"XOR", "Logic", "test1, …", "TRUE if an odd number of tests are TRUE", 1, -1}, [](Args& a) -> Op {
            bool r = false, any = false;
            for (int i = 0; i < a.size(); ++i) {
                const Op o = a.op(i);
                if (!o.multi()) { r ^= toBool(o.v); any = true; continue; }
                a.ev.each(o, [&](int, int, const Value& v) { if (v.isError()) throw Stop{v}; if (!v.isText()) { r ^= v.num() != 0; any = true; } });
            }
            if (!any) stop(Err::Value);
            return Value::boolean(r);
        }},
        {{"TYPE", I, "value", "1 number, 2 text, 4 TRUE or FALSE, 16 error, 64 block", 1, 1}, [](Args& a) -> Op {
            const Op o = a.ex ? a.ev.safe(*(*a.ex)[0]) : a.op(0);
            if (o.kind == Op::Fun) return Value::number(128);
            if (o.many()) return Value::number(64);
            const Value v = a.ev.single(o);
            return Value::number(v.isText() ? 2 : v.isBool() ? 4 : v.isError() ? 16 : 1);
        }},
        {{"ERROR.TYPE", I, "error", "A number for each kind of error", 1, 1}, [](Args& a) -> Op {
            const Value v = a.val(0);
            if (!v.isError()) stop(Err::NA);
            static constexpr int n[kErrCount] = {1, 2, 3, 4, 5, 6, 7, 6, 3, 9, 14};
            return Value::number(n[int(v.err())]);
        }, "s"},

        {{"DSUM", X, "table, column, tests", "Adds a column where rows match", 3, 3}, [](Args& a) -> Op { double s = 0; for (double x : recordNumbers(a)) s += x; return Value::number(s); }},
        {{"DAVERAGE", X, "table, column, tests", "Averages a column where rows match", 3, 3}, [](Args& a) -> Op { const auto v = recordNumbers(a); if (v.empty()) stop(Err::Div0); double s = 0; for (double x : v) s += x; return Value::number(s / double(v.size())); }},
        {{"DCOUNT", X, "table, column, tests", "Counts numbers where rows match", 3, 3}, [](Args& a) -> Op { double n = 0; for (auto& v : records(a, true)) n += v.isNumber(); return Value::number(n); }},
        {{"DCOUNTA", X, "table, column, tests", "Counts filled cells where rows match", 3, 3}, [](Args& a) -> Op { double n = 0; for (auto& v : records(a, true)) n += !v.isBlank(); return Value::number(n); }},
        {{"DMAX", X, "table, column, tests", "The largest number where rows match", 3, 3}, [](Args& a) -> Op { const auto v = recordNumbers(a); return Value::number(v.empty() ? 0 : *std::max_element(v.begin(), v.end())); }},
        {{"DMIN", X, "table, column, tests", "The smallest number where rows match", 3, 3}, [](Args& a) -> Op { const auto v = recordNumbers(a); return Value::number(v.empty() ? 0 : *std::min_element(v.begin(), v.end())); }},
        {{"DPRODUCT", X, "table, column, tests", "Multiplies a column where rows match", 3, 3}, [](Args& a) -> Op { const auto v = recordNumbers(a); double p = !v.empty(); for (double x : v) p *= x; return Value::number(p); }},
        {{"DGET", X, "table, column, tests", "The one value where a row matches", 3, 3}, [](Args& a) -> Op { const auto v = records(a); if (v.empty()) stop(Err::Value); if (v.size() > 1) stop(Err::Num); return v[0]; }},
        {{"DSTDEV", X, "table, column, tests", "STDEV where rows match", 3, 3}, [](Args& a) -> Op { return Value::number(std::sqrt(variance(recordNumbers(a), true))); }},
        {{"DSTDEVP", X, "table, column, tests", "STDEVP where rows match", 3, 3}, [](Args& a) -> Op { return Value::number(std::sqrt(variance(recordNumbers(a), false))); }},
        {{"DVAR", X, "table, column, tests", "VAR where rows match", 3, 3}, [](Args& a) -> Op { return Value::number(variance(recordNumbers(a), true)); }},
        {{"DVARP", X, "table, column, tests", "VARP where rows match", 3, 3}, [](Args& a) -> Op { return Value::number(variance(recordNumbers(a), false)); }},
    };
    t.insert(t.end(), more.begin(), more.end());
}

}  // namespace cells::ev
