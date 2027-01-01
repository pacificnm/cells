#include "formula.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

namespace cells {

using K = Expr::Kind;

std::string colName(int col) {
    std::string s;
    for (++col; col > 0; col = (col - 1) / 26) s.insert(s.begin(), char('A' + (col - 1) % 26));
    return s;
}
std::string cellName(int row, int col) { return colName(col) + std::to_string(row + 1); }
std::string rangeName(const Range& r) {
    if (r.r0 == r.r1 && r.c0 == r.c1) return cellName(r.r0, r.c0);
    if (r.r0 == 0 && r.r1 == kMaxRows - 1) return colName(r.c0) + ":" + colName(r.c1);
    if (r.c0 == 0 && r.c1 == kMaxCols - 1) return std::to_string(r.r0 + 1) + ":" + std::to_string(r.r1 + 1);
    return cellName(r.r0, r.c0) + ":" + cellName(r.r1, r.c1);
}

namespace {
bool alpha(char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); }
bool digit(char c) { return c >= '0' && c <= '9'; }
bool identStart(char c) { return alpha(c) || c == '_' || static_cast<unsigned char>(c) >= 0x80; }
bool ident(char c) { return identStart(c) || digit(c) || c == '.'; }

// Reads "$A", returning its length, or 0.
size_t readCol(std::string_view s, size_t p, RefEnd& r) {
    size_t i = p;
    r.absCol = i < s.size() && s[i] == '$';
    if (r.absCol) ++i;
    int c = 0, n = 0;
    while (i < s.size() && alpha(s[i]) && n < 4) { c = c * 26 + (s[i] & 31); ++i; ++n; }
    if (n == 0 || n > 3 || c > kMaxCols) return 0;
    r.col = c - 1;
    return i - p;
}
size_t readRow(std::string_view s, size_t p, RefEnd& r) {
    size_t i = p;
    r.absRow = i < s.size() && s[i] == '$';
    if (r.absRow) ++i;
    int v = 0, n = 0;
    while (i < s.size() && digit(s[i]) && n < 8) { v = v * 10 + (s[i] - '0'); ++i; ++n; }
    if (n == 0 || n > 7 || v < 1 || v > kMaxRows) return 0;
    r.row = v - 1;
    return i - p;
}
bool ends(std::string_view s, size_t p) { return p >= s.size() || (!ident(s[p]) && s[p] != '$' && s[p] != '('); }

// Reads A1, A1:B2, A:B or 1:2 at p. Returns its length, or 0.
size_t readRef(std::string_view s, size_t p, Expr& e) {
    RefEnd a, b;
    size_t i = p;
    if (size_t n = readCol(s, i, a)) {
        if (size_t m = readRow(s, i + n, a); m && ends(s, i + n + m)) {
            i += n + m;
            e.kind = K::Ref;
            e.a = a;
            if (i < s.size() && s[i] == ':') {
                size_t n2 = readCol(s, i + 1, b), m2 = n2 ? readRow(s, i + 1 + n2, b) : 0;
                if (m2 && ends(s, i + 1 + n2 + m2)) { i += 1 + n2 + m2; e.kind = K::Range; }
            }
        } else if (i + n < s.size() && s[i + n] == ':') {
            size_t n2 = readCol(s, i + n + 1, b);
            if (!n2 || !ends(s, i + n + 1 + n2)) return 0;
            i += n + 1 + n2;
            a.row = 0; b.row = kMaxRows - 1;
            a.absRow = b.absRow = true;
            e.kind = K::Range; e.a = a; e.wholeCols = true;
        } else return 0;
    } else if (size_t m = readRow(s, i, a); m && i + m < s.size() && s[i + m] == ':') {
        size_t m2 = readRow(s, i + m + 1, b);
        if (!m2 || !ends(s, i + m + 1 + m2)) return 0;
        i += m + 1 + m2;
        a.col = 0; b.col = kMaxCols - 1;
        a.absCol = b.absCol = true;
        e.kind = K::Range; e.a = a; e.wholeRows = true;
    } else return 0;
    if (e.kind == K::Range) {
        if (a.row > b.row) { std::swap(a.row, b.row); std::swap(a.absRow, b.absRow); }
        if (a.col > b.col) { std::swap(a.col, b.col); std::swap(a.absCol, b.absCol); }
        e.a = a; e.b = b;
    }
    return i - p;
}

// Reads "Name!" or "'Any name'!" at p. Returns its length, or 0.
size_t readSheet(std::string_view s, size_t p, std::string& name) {
    size_t i = p;
    name.clear();
    if (i < s.size() && s[i] == '\'') {
        for (++i;; ++i) {
            if (i >= s.size()) return 0;
            if (s[i] == '\'') {
                if (i + 1 < s.size() && s[i + 1] == '\'') ++i;
                else break;
            }
            name += s[i];
        }
        ++i;
    } else {
        while (i < s.size() && ident(s[i])) name += s[i++];
    }
    return !name.empty() && i < s.size() && s[i] == '!' ? i + 1 - p : 0;
}

struct Fail { std::string msg; size_t pos; };

struct Parser {
    std::string_view s;
    const SheetId& sheets;
    bool stored;
    size_t p = 0;
    int depth = 0;
    std::vector<std::string> names{};  // from LET and LAMBDA, in capitals

    void ws() { while (p < s.size() && (s[p] == ' ' || s[p] == '\n' || s[p] == '\t' || s[p] == '\r')) ++p; }
    char peek() { ws(); return p < s.size() ? s[p] : 0; }
    [[noreturn]] void fail(std::string m) { throw Fail{std::move(m), p}; }

    static ExprPtr bin(char op, ExprPtr a, ExprPtr b) {
        auto e = std::make_shared<Expr>();
        e->kind = K::Binary; e->op = op; e->args = {std::move(a), std::move(b)};
        return e;
    }
    static ExprPtr wrap(const char* fn, ExprPtr a) {
        auto e = std::make_shared<Expr>();
        e->kind = K::Call; e->text = fn; e->args = {std::move(a)};
        return e;
    }
    // A1# is everything that the formula in A1 fills.
    ExprPtr spill(ExprPtr e) {
        if (e->kind != K::Ref || p >= s.size() || s[p] != '#') return e;
        ++p;
        return wrap("ANCHORARRAY", e);
    }
    // At a name followed by a comma, reads both. Otherwise reads nothing.
    std::string binding() {
        peek();
        size_t i = p;
        if (i >= s.size() || !identStart(s[i])) return {};
        while (i < s.size() && ident(s[i])) ++i;
        const std::string n(s.substr(p, i - p));
        while (i < s.size() && (s[i] == ' ' || s[i] == '\n')) ++i;
        if (i >= s.size() || s[i] != ',' || looksLikeCell(n) || upper(n) == "TRUE" || upper(n) == "FALSE") return {};
        p = i + 1;
        return n;
    }
    // Inside LET( or LAMBDA(, which give names to things.
    void scoped(Expr& e) {
        const size_t outer = names.size();
        const bool let = e.text == "LET";
        for (;;) {
            const std::string n = binding();
            if (n.empty()) break;
            auto x = std::make_shared<Expr>();
            x->kind = K::Name; x->text = n;
            e.args.push_back(x);
            if (let) {
                e.args.push_back(compare());
                if (peek() != ',') fail("LET ends with a calculation that uses its names");
                ++p;
            }
            names.push_back(upper(n));
        }
        e.args.push_back(compare());
        if (peek() != ')') fail(let && e.args.size() == 1 ? "LET starts with a name, then its value" : "Expected a closing bracket");
        ++p;
        names.resize(outer);
    }
    ExprPtr list() {
        auto e = std::make_shared<Expr>();
        e->kind = K::Array;
        ++p;
        size_t width = 0, n = 0;
        for (;;) {
            auto x = unary();
            const Expr* b = x->kind == K::Unary ? x->args[0].get() : x.get();
            if (b->kind != K::Number && (x->kind == K::Unary || (b->kind != K::Text && b->kind != K::Bool && b->kind != K::Error))) fail("Lists in { } can hold only plain values");
            if (x->kind == K::Unary) { auto v = std::make_shared<Expr>(*b); if (x->op == '-') v->num = -v->num; x = v; }
            e->args.push_back(x);
            ++n;
            const char c = peek();
            if (c != ',' && c != ';' && c != '}') fail("Missing a closing }");
            ++p;
            if (c == ',') continue;
            if (!width) width = n;
            if (n != width) fail("Every row in { } needs the same number of values");
            n = 0;
            if (c == '}') break;
        }
        e->num = double(width);
        return e;
    }
    ExprPtr compare() {
        struct D { int& d; ~D() { --d; } } d{++depth};
        if (depth > 200) fail("This formula has too many levels of brackets");
        auto l = concat();
        for (;;) {
            char c = peek();
            if (c == '=') { ++p; l = bin('=', l, concat()); }
            else if (c == '<' || c == '>') {
                ++p;
                const char n = p < s.size() ? s[p] : 0;
                char op = c;
                if (n == '=') { op = c == '<' ? 'L' : 'G'; ++p; }
                else if (c == '<' && n == '>') { op = 'N'; ++p; }
                l = bin(op, l, concat());
            } else return l;
        }
    }
    ExprPtr concat() {
        auto l = add();
        while (peek() == '&') { ++p; l = bin('&', l, add()); }
        return l;
    }
    ExprPtr add() {
        auto l = mul();
        for (char c; (c = peek()) == '+' || c == '-';) { ++p; l = bin(c, l, mul()); }
        return l;
    }
    ExprPtr mul() {
        auto l = pow();
        for (char c; (c = peek()) == '*' || c == '/';) { ++p; l = bin(c, l, pow()); }
        return l;
    }
    ExprPtr pow() {
        auto l = unary();
        while (peek() == '^') { ++p; l = bin('^', l, unary()); }
        return l;
    }
    ExprPtr unary() {
        const char c = peek();
        if (c == '-' || c == '+') {
            struct D { int& d; ~D() { --d; } } d{++depth};
            if (depth > 200) fail("This formula is too long");
            ++p;
            auto e = std::make_shared<Expr>();
            e->kind = K::Unary; e->op = c; e->args = {unary()};
            return e;
        }
        auto e = primary();
        while (peek() == '%') {
            ++p;
            auto q = std::make_shared<Expr>();
            q->kind = K::Percent; q->args = {e};
            e = q;
        }
        return e;
    }
    ExprPtr primary() {
        const char c = peek();
        auto e = std::make_shared<Expr>();
        if (!c) fail("The formula ends too soon");
        if (c == '(') {
            ++p;
            e->kind = K::Paren;
            e->args = {compare()};
            if (peek() != ')') fail("Missing a closing bracket");
            ++p;
            return e;
        }
        if (c == '"') {
            e->kind = K::Text;
            for (++p;; ++p) {
                if (p >= s.size()) fail("Missing a closing quotation mark");
                if (s[p] == '"') {
                    if (p + 1 < s.size() && s[p + 1] == '"') ++p;
                    else break;
                }
                e->text += s[p];
            }
            ++p;
            return e;
        }
        if (c == '#') {
            for (int i = 0; i < kErrCount; ++i) {
                const std::string_view t = errText(Err(i));
                if (s.substr(p, t.size()) == t) { p += t.size(); e->kind = K::Error; e->num = i; return e; }
            }
            fail("Unexpected #");
        }
        if (c == '@') { ++p; return wrap("SINGLE", primary()); }
        if (c == '{' && !(stored && s.find_first_not_of("0123456789", p + 1) == s.find("}!", p))) return list();
        if (stored && c == '{') {
            const size_t end = s.find("}!", p);
            if (end == s.npos) fail("Damaged reference");
            const int id = std::atoi(std::string(s.substr(p + 1, end - p - 1)).c_str());
            p = end + 2;
            const size_t n = readRef(s, p, *e);
            if (!n || id < 1) fail("Damaged reference");
            p += n;
            e->sheet = id;
            return spill(e);
        }
        std::string name;
        if (size_t n = readSheet(s, p, name)) {
            const int id = sheets ? sheets(name) : 0;
            if (!id) fail("There's no sheet called " + name);
            p += n;
            const size_t m = readRef(s, p, *e);
            if (!m) fail("Expected a cell after " + name + "!");
            p += m;
            e->sheet = id;
            return spill(e);
        }
        if (size_t n = readRef(s, p, *e)) { p += n; return spill(e); }
        if (digit(c) || c == '.') {
            size_t i = p;
            while (i < s.size() && digit(s[i])) ++i;
            if (i < s.size() && s[i] == '.') { ++i; while (i < s.size() && digit(s[i])) ++i; }
            if (i < s.size() && (s[i] | 32) == 'e') {
                size_t j = i + 1;
                if (j < s.size() && (s[j] == '+' || s[j] == '-')) ++j;
                if (j < s.size() && digit(s[j])) { while (j < s.size() && digit(s[j])) ++j; i = j; }
            }
            if (i == p + 1 && c == '.') fail("Unexpected .");
            e->kind = K::Number;
            e->num = std::strtod(std::string(s.substr(p, i - p)).c_str(), nullptr);
            if (e->num > 1.7e308) fail("That number is too large");
            p = i;
            return e;
        }
        if (identStart(c)) {
            size_t i = p;
            while (i < s.size() && ident(s[i])) ++i;
            const std::string id = upper(s.substr(p, i - p));
            const size_t start = p;
            p = i;
            if (peek() == '(') {
                ++p;
                e->kind = K::Call;
                e->text = id;
                if (id == "LET" || id == "LAMBDA") { scoped(*e); return e; }
                if (peek() == ')') { ++p; return e; }
                for (;;) {
                    if (const char n = peek(); n == ',' || n == ')') e->args.push_back(std::make_shared<Expr>());
                    else e->args.push_back(compare());
                    const char n = peek();
                    if (n == ',') { ++p; continue; }
                    if (n == ')') { ++p; return e; }
                    if (!n) fail("Missing a closing bracket");
                    fail("Expected a comma or a closing bracket");
                }
            }
            if (id == "TRUE" || id == "FALSE") { e->kind = K::Bool; e->num = id == "TRUE"; return e; }
            if (std::find(names.begin(), names.end(), id) != names.end()) { e->kind = K::Name; e->text = std::string(s.substr(start, i - start)); return e; }
            p = start;
            fail("Cells doesn't recognize \"" + std::string(s.substr(start, i - start)) + "\"");
        }
        fail(std::string("Unexpected ") + c);
    }
};

void printEnd(std::string& o, const RefEnd& r, bool col, bool row) {
    if (col) { if (r.absCol) o += '$'; o += colName(r.col); }
    if (row) { if (r.absRow) o += '$'; o += std::to_string(r.row + 1); }
}

void print(std::string& o, const Expr& e, const SheetName& names, bool stored) {
    auto sub = [&](size_t i) { print(o, *e.args[i], names, stored); };
    switch (e.kind) {
        case K::Number: {
            const std::string t = numberToText(e.num);
            char full[40];
            std::snprintf(full, sizeof full, "%.17g", e.num);
            // Keep every digit when 15 of them wouldn't give the same number back.
            o += std::strtod(t.c_str(), nullptr) == e.num ? t : std::string(full);
            break;
        }
        case K::Text:
            o += '"';
            for (char c : e.text) { if (c == '"') o += '"'; o += c; }
            o += '"';
            break;
        case K::Bool: o += e.num ? "TRUE" : "FALSE"; break;
        case K::Error: o += errText(Err(int(e.num))); break;
        case K::Ref:
        case K::Range:
            if (e.sheet) {
                if (stored) o += "{" + std::to_string(e.sheet) + "}!";
                else {
                    const std::string n = names ? names(e.sheet) : std::string();
                    if (n.empty()) { o += "#REF!"; return; }
                    o += quoteSheet(n) + "!";
                }
            }
            printEnd(o, e.a, !e.wholeRows, !e.wholeCols);
            if (e.kind == K::Range) { o += ':'; printEnd(o, e.b, !e.wholeRows, !e.wholeCols); }
            break;
        case K::Unary: o += e.op; sub(0); break;
        case K::Percent: sub(0); o += '%'; break;
        case K::Binary:
            sub(0);
            if (e.op == 'L') o += "<=";
            else if (e.op == 'G') o += ">=";
            else if (e.op == 'N') o += "<>";
            else o += e.op;
            sub(1);
            break;
        case K::Call:
            if (e.text == "ANCHORARRAY" && e.args.size() == 1 && e.args[0]->kind == K::Ref) { sub(0); o += '#'; break; }
            if (e.text == "SINGLE" && e.args.size() == 1 && (e.args[0]->kind == K::Ref || e.args[0]->kind == K::Range || e.args[0]->kind == K::Call || e.args[0]->kind == K::Paren || e.args[0]->kind == K::Name)) { o += '@'; sub(0); break; }
            o += e.text + "(";
            for (size_t i = 0; i < e.args.size(); ++i) { if (i) o += ", "; sub(i); }
            o += ')';
            break;
        case K::Paren: o += '('; sub(0); o += ')'; break;
        case K::Missing: break;
        case K::Name: o += e.text; break;
        case K::Array:
            o += '{';
            for (size_t i = 0; i < e.args.size(); ++i) { if (i) o += i % size_t(e.num) ? "," : ";"; sub(i); }
            o += '}';
            break;
    }
}
}  // namespace

bool looksLikeCell(std::string_view s) {
    RefEnd r;
    const size_t n = readCol(s, 0, r), m = n ? readRow(s, n, r) : 0;
    return m && n + m == s.size();
}

std::string quoteSheet(const std::string& n) {
    bool plain = !n.empty() && identStart(n[0]) && !looksLikeCell(n);
    for (char c : n) plain = plain && ident(c);
    if (plain) return n;
    std::string o = "'";
    for (char c : n) { if (c == '\'') o += c; o += c; }
    return o + "'";
}

bool validSheetName(const std::string& name, std::string* why) {
    auto no = [&](const char* m) { if (why) *why = m; return false; };
    if (trim(name).empty()) return no("Type a name for the sheet.");
    if (toU32(name).size() > 100) return no("Sheet names can have up to 100 characters.");
    for (unsigned char c : name) if (c < 32) return no("Sheet names can't contain line breaks.");
    return true;
}

ParseResult parseFormula(std::string_view text, const SheetId& sheets, bool stored) {
    if (text.size() > 32768) return {nullptr, "This formula is too long", 0};
    Parser ps{text, sheets, stored};
    try {
        auto e = ps.compare();
        if (ps.peek()) ps.fail(ps.peek() == ')' ? "There's an extra closing bracket" : std::string("Unexpected ") + ps.peek());
        return {e, {}, 0};
    } catch (const Fail& f) {
        return {nullptr, f.msg, int(f.pos)};
    }
}
std::string printFormula(const ExprPtr& e, const SheetName& names, bool stored) {
    std::string o;
    if (e) print(o, *e, names, stored);
    return o;
}

ExprPtr mapRefs(const ExprPtr& e, const std::function<ExprPtr(const ExprPtr&)>& fn) {
    if (e->kind == K::Ref || e->kind == K::Range) return fn(e);
    if (e->args.empty()) return e;
    std::vector<ExprPtr> args;
    bool changed = false;
    for (auto& a : e->args) { args.push_back(mapRefs(a, fn)); changed |= args.back() != a; }
    if (!changed) return e;
    auto n = std::make_shared<Expr>(*e);
    n->args = std::move(args);
    return n;
}
void visit(const ExprPtr& e, const std::function<void(const Expr&)>& fn) {
    fn(*e);
    for (auto& a : e->args) visit(a, fn);
}
ExprPtr refError() {
    static const ExprPtr e = [] {
        auto x = std::make_shared<Expr>();
        x->kind = K::Error;
        x->num = int(Err::Ref);
        return x;
    }();
    return e;
}

ExprPtr offsetRefs(const ExprPtr& e, int dr, int dc) {
    return mapRefs(e, [=](const ExprPtr& r) -> ExprPtr {
        auto n = std::make_shared<Expr>(*r);
        auto move = [&](RefEnd& x) {
            if (!x.absRow && !r->wholeCols) x.row += dr;
            if (!x.absCol && !r->wholeRows) x.col += dc;
            return x.row >= 0 && x.row < kMaxRows && x.col >= 0 && x.col < kMaxCols;
        };
        if (!move(n->a)) return refError();
        if (r->kind == K::Range) {
            if (!move(n->b)) return refError();
            if (n->a.row > n->b.row) { std::swap(n->a.row, n->b.row); std::swap(n->a.absRow, n->b.absRow); }
            if (n->a.col > n->b.col) { std::swap(n->a.col, n->b.col); std::swap(n->a.absCol, n->b.absCol); }
        }
        return n;
    });
}

ExprPtr shiftRefs(const ExprPtr& e, int sheet, int own, bool rows, int at, int count) {
    return mapRefs(e, [=](const ExprPtr& r) -> ExprPtr {
        if ((r->sheet ? r->sheet : own) != sheet || (rows ? r->wholeCols : r->wholeRows)) return r;
        const int limit = rows ? kMaxRows : kMaxCols;
        int lo = rows ? r->a.row : r->a.col;
        int hi = r->kind == K::Range ? (rows ? r->b.row : r->b.col) : lo;
        if (count > 0) {
            if (lo >= at) lo += count;
            if (hi >= at) hi += count;
            if (lo >= limit) return refError();
            hi = std::min(hi, limit - 1);
        } else {
            const int end = at - count;  // first index that survives after the gap
            if (lo >= at && hi < end) return refError();
            if (lo >= end) lo += count; else if (lo >= at) lo = at;
            if (hi >= end) hi += count; else if (hi >= at) hi = at - 1;
        }
        auto n = std::make_shared<Expr>(*r);
        (rows ? n->a.row : n->a.col) = lo;
        if (r->kind == K::Range) (rows ? n->b.row : n->b.col) = hi;
        return n;
    });
}
ExprPtr moveRefs(const ExprPtr& e, int sheet, int own, int from, int count, int to) {
    const int z0 = std::min(from, to), z1 = std::max(from, to) + count - 1;  // columns outside of these stay
    return mapRefs(e, [=](const ExprPtr& r) -> ExprPtr {
        if ((r->sheet ? r->sheet : own) != sheet || r->wholeRows) return r;
        const int lo = r->a.col, hi = r->kind == K::Range ? r->b.col : lo;
        if (hi < z0 || lo > z1 || (lo <= z0 && hi >= z1)) return r;
        struct { int lo = kMaxCols, hi = -1; } all, rest;
        auto part = [&](int a, int b, bool moved) {  // in each of these the columns keep their order
            a = std::max(a, lo); b = std::min(b, hi);
            if (a > b) return;
            const int x = movedCol(a, from, count, to), y = movedCol(b, from, count, to);
            all.lo = std::min(all.lo, x); all.hi = std::max(all.hi, y);
            if (!moved) { rest.lo = std::min(rest.lo, x); rest.hi = std::max(rest.hi, y); }
        };
        part(0, z0 - 1, false);
        part(z0, from - 1, false);
        part(from, from + count - 1, true);
        part(from + count, z1, false);
        part(z1 + 1, kMaxCols - 1, false);
        const auto& now = all.hi - all.lo == hi - lo ? all : rest;
        if (now.lo == lo && now.hi == hi) return r;
        auto n = std::make_shared<Expr>(*r);
        n->a.col = now.lo;
        if (r->kind == K::Range) n->b.col = now.hi;
        return n;
    });
}

std::vector<RefSpan> findRefs(std::string_view s) {
    std::vector<RefSpan> out;
    for (size_t p = 0; p < s.size();) {
        if (s[p] == '"') {
            for (++p; p < s.size() && s[p] != '"';) ++p;
            ++p;
            continue;
        }
        std::string sheet;
        const size_t n = readSheet(s, p, sheet);
        Expr e;
        if (const size_t m = readRef(s, p + n, e)) {
            out.push_back({p, n + m, n ? sheet : std::string(), e.range()});
            p += n + m;
        } else if (n) p += n;
        else if (ident(s[p]) || s[p] == '$') { while (p < s.size() && (ident(s[p]) || s[p] == '$')) ++p; }
        else ++p;
    }
    return out;
}

}  // namespace cells
