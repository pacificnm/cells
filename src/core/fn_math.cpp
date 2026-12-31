// Math functions beyond the basic ones in eval.cpp.
#include <map>
#include <numbers>
#include <random>

#include "evalcore.h"

namespace cells::ev {

static std::mt19937_64& dice() { static std::mt19937_64 g{std::random_device{}()}; return g; }
static double random01() { return std::uniform_real_distribution<double>(0, 1)(dice()); }

template <double (*F)(double)> static Op plain(Args& a) { return Value::number(F(a.num(0))); }

static double tidy(double x) {  // 0.7 / 0.1 is 7, not 6.999999999999999
    const double r = std::round(x);
    return std::fabs(x - r) <= 1e-12 * std::max(1.0, std::fabs(x)) ? r : x;
}
static double up(double x, double step) { return step == 0 ? 0 : std::ceil(tidy(x / step)) * step; }
static double down(double x, double step) { return step == 0 ? 0 : std::floor(tidy(x / step)) * step; }
static double neat(double x) { return roundTo(x, 12, 0); }

static double factorial(double n) {
    n = std::floor(n);
    if (n < 0 || n > 170) stop(Err::Num);
    double r = 1;
    for (int i = 2; i <= int(n); ++i) r *= i;
    return r;
}
static double choose(double n, double k) {
    n = std::floor(n); k = std::floor(k);
    if (n < 0 || k < 0 || k > n) stop(Err::Num);
    k = std::min(k, n - k);
    if (k > 1e6) stop(Err::Num);
    double r = 1;
    for (double i = 1; i <= k && std::isfinite(r); ++i) r = r * (n - k + i) / i;
    return r < 1e15 ? std::round(r) : r;
}
static double wholeArg(double x) { x = std::floor(x); if (x < 0 || x > 9007199254740991.0) stop(Err::Num); return x; }
static double gcd(double a, double b) { while (b != 0) { const double t = std::fmod(a, b); a = b; b = t; } return a; }

static Matrix numbersOf(Args& a, int i) {
    Matrix m = a.ev.grid(a.op(i));
    for (auto& v : m.v) { if (v.isError()) throw Stop{v}; if (!v.isNumber()) stop(Err::Value); }
    return m;
}
// Gauss-Jordan with pivoting. Returns the determinant, and turns `m` into its inverse when asked.
static double solve(Matrix& in, bool invert) {
    const int n = in.rows;
    if (n != in.cols) stop(Err::Value);
    if (n > 300) stop(Err::Num);
    std::vector<std::vector<double>> m(n, std::vector<double>(2 * n));
    for (int i = 0; i < n; ++i) { for (int j = 0; j < n; ++j) m[i][j] = in.at(i, j).num(); m[i][n + i] = 1; }
    double det = 1;
    for (int c = 0; c < n; ++c) {
        int p = c;
        double size = 0;
        for (int i = c; i < n; ++i) { if (std::fabs(m[i][c]) > std::fabs(m[p][c])) p = i; }
        for (int j = 0; j < n; ++j) for (int i = 0; i < n; ++i) size = std::max(size, std::fabs(in.at(i, j).num()));
        if (std::fabs(m[p][c]) <= size * 1e-15) { if (invert) stop(Err::Num); return 0; }
        if (p != c) { std::swap(m[p], m[c]); det = -det; }
        det *= m[c][c];
        const double d = m[c][c];
        for (auto& x : m[c]) x /= d;
        for (int i = 0; i < n; ++i) if (i != c && m[i][c] != 0) { const double f = m[i][c]; for (int j = 0; j < 2 * n; ++j) m[i][j] -= f * m[c][j]; }
    }
    if (invert) for (int i = 0; i < n; ++i) for (int j = 0; j < n; ++j) in.at(i, j) = Value::number(m[i][n + j]);
    return det;
}

// Adds up pairs of numbers from two ranges of the same shape.
static Op pairs(Args& a, double (*f)(double, double)) {
    const Matrix x = a.ev.grid(a.op(0)), y = a.ev.grid(a.op(1));
    if (x.v.size() != y.v.size()) stop(Err::NA);
    double s = 0;
    for (size_t i = 0; i < x.v.size(); ++i) {
        if (x.v[i].isError()) throw Stop{x.v[i]};
        if (y.v[i].isError()) throw Stop{y.v[i]};
        if (x.v[i].isNumber() && y.v[i].isNumber()) s += f(x.v[i].num(), y.v[i].num());
    }
    return Value::number(s);
}

double percentile(std::vector<double> v, double k, bool inclusive);  // fn_statistics.cpp
double variance(const std::vector<double>& v, bool sample);

// SUBTOTAL and AGGREGATE: one of a list of summaries, leaving some cells out.
static Op summary(Args& a, int fn, int first, bool hidden, bool errors, bool nested, std::optional<double> k) {
    std::vector<double> v;
    double filled = 0;
    for (int i = first; i < a.size(); ++i) {
        const Op o = a.op(i);
        if (o.kind == Op::Val && o.v.isError()) throw Stop{o.v};
        const Sheet* s = o.kind == Op::Rng ? a.ev.wb->sheet(o.sheet) : nullptr;
        if (!s && fn <= 13) stop(Err::Value);
        a.ev.each(o, [&](int r, int c, const Value& x) {
            if (s) {
                if (hidden) if (const auto h = s->rowSize.find(o.r.r0 + r); h != s->rowSize.end() && h->second == 0) return;
                if (!nested) if (const auto& f = s->at(o.r.r0 + r, o.r.c0 + c).formula) {
                    bool sub = false;
                    visit(f, [&](const Expr& e) { sub = sub || (e.kind == K::Call && (e.text == "SUBTOTAL" || e.text == "AGGREGATE")); });
                    if (sub) return;
                }
            }
            if (x.isError()) { if (errors) return; if (fn != 2 && fn != 3) throw Stop{x}; }
            ++filled;
            if (x.isNumber()) v.push_back(x.num());
        });
    }
    double sum = 0, product = 1;
    for (double x : v) { sum += x; product *= x; }
    const double n = double(v.size());
    if (fn == 2) return Value::number(n);
    if (fn == 3) return Value::number(filled);
    if (fn == 9) return Value::number(sum);
    if (v.empty()) { if (fn == 4 || fn == 5 || fn == 6) return Value::number(0); stop(fn > 11 ? Err::Num : Err::Div0); }
    switch (fn) {
        case 1: return Value::number(sum / n);
        case 4: return Value::number(*std::max_element(v.begin(), v.end()));
        case 5: return Value::number(*std::min_element(v.begin(), v.end()));
        case 6: return Value::number(product);
        case 7: case 8: return Value::number(std::sqrt(variance(v, fn == 7)));
        case 10: case 11: return Value::number(variance(v, fn == 10));
        case 12: return Value::number(percentile(v, 0.5, true));
        case 13: {
            std::map<double, int> m;
            for (double x : v) ++m[x];
            double best = 0; int most = 1;
            for (double x : v) if (m[x] > most) { most = m[x]; best = x; }
            if (most < 2) stop(Err::NA);
            return Value::number(best);
        }
        case 14: case 15: {
            const int i = int(std::ceil(std::clamp(k.value_or(0), -1.0, 2e9)));
            if (i < 1 || i > int(v.size())) stop(Err::Num);
            std::sort(v.begin(), v.end());
            return Value::number(fn == 14 ? v[v.size() - i] : v[i - 1]);
        }
        case 16: case 18: return Value::number(percentile(v, k.value_or(-1), fn == 16));
        case 17: case 19: return Value::number(percentile(v, std::floor(k.value_or(-1)) / 4, fn == 17));
        default: stop(Err::Value);
    }
}

void addMath(Entries& t) {
    static const char* M = "Math";
    static constexpr double pi = std::numbers::pi;
    auto one = [&](const char* name, const char* help, Fn f) { t.push_back({{name, M, "number", help, 1, 1}, f, "s"}); };
    one("SIGN", "1, 0 or -1, for the number's sign", [](Args& a) -> Op { const double x = a.num(0); return Value::number(x > 0 ? 1 : x < 0 ? -1 : 0); });
    one("EXP", "e raised to a power", plain<std::exp>);
    one("LN", "The natural logarithm", [](Args& a) -> Op { const double x = a.num(0); if (x <= 0) stop(Err::Num); return Value::number(std::log(x)); });
    one("LOG10", "The base 10 logarithm", [](Args& a) -> Op { const double x = a.num(0); if (x <= 0) stop(Err::Num); return Value::number(std::log10(x)); });
    one("SIN", "The sine of an angle in radians", plain<std::sin>);
    one("COS", "The cosine of an angle in radians", plain<std::cos>);
    one("TAN", "The tangent of an angle in radians", plain<std::tan>);
    one("ASIN", "The angle with this sine", plain<std::asin>);
    one("ACOS", "The angle with this cosine", plain<std::acos>);
    one("ATAN", "The angle with this tangent", plain<std::atan>);
    one("SINH", "The hyperbolic sine", plain<std::sinh>);
    one("COSH", "The hyperbolic cosine", plain<std::cosh>);
    one("TANH", "The hyperbolic tangent", plain<std::tanh>);
    one("ASINH", "The inverse hyperbolic sine", plain<std::asinh>);
    one("ACOSH", "The inverse hyperbolic cosine", plain<std::acosh>);
    one("ATANH", "The inverse hyperbolic tangent", plain<std::atanh>);
    auto over = [](Args& a, double (*f)(double)) -> Op { const double x = f(a.num(0)); if (x == 0) stop(Err::Div0); return Value::number(1 / x); };
    static auto inv = over;
    one("SEC", "The secant of an angle in radians", [](Args& a) -> Op { return inv(a, std::cos); });
    one("CSC", "The cosecant of an angle in radians", [](Args& a) -> Op { return inv(a, std::sin); });
    one("COT", "The cotangent of an angle in radians", [](Args& a) -> Op { return inv(a, std::tan); });
    one("SECH", "The hyperbolic secant", [](Args& a) -> Op { return inv(a, std::cosh); });
    one("CSCH", "The hyperbolic cosecant", [](Args& a) -> Op { return inv(a, std::sinh); });
    one("COTH", "The hyperbolic cotangent", [](Args& a) -> Op { return inv(a, std::tanh); });
    one("ACOT", "The angle with this cotangent", [](Args& a) -> Op { return Value::number(pi / 2 - std::atan(a.num(0))); });
    one("ACOTH", "The inverse hyperbolic cotangent", [](Args& a) -> Op { const double x = a.num(0); if (std::fabs(x) <= 1) stop(Err::Num); return Value::number(0.5 * std::log((x + 1) / (x - 1))); });
    one("DEGREES", "Radians to degrees", [](Args& a) -> Op { return Value::number(a.num(0) * 180 / pi); });
    one("RADIANS", "Degrees to radians", [](Args& a) -> Op { return Value::number(a.num(0) * pi / 180); });
    one("EVEN", "Rounds away from zero to an even number", [](Args& a) -> Op { const double x = a.num(0), r = std::ceil(std::fabs(x) / 2) * 2; return Value::number(x < 0 ? -r : r); });
    one("ODD", "Rounds away from zero to an odd number", [](Args& a) -> Op { const double x = a.num(0), r = std::max(1.0, std::ceil((std::fabs(x) + 1) / 2) * 2 - 1); return Value::number(x < 0 ? -r : r); });
    one("FACT", "The factorial, such as 3*2*1", [](Args& a) -> Op { return Value::number(factorial(a.num(0))); });
    one("FACTDOUBLE", "The double factorial, such as 5*3*1", [](Args& a) -> Op {
        const double n = std::floor(a.num(0));
        if (n < -1 || n > 300) stop(Err::Num);
        double r = 1;
        for (double i = n; i > 1; i -= 2) r *= i;
        return Value::number(r);
    });
    one("SQRTPI", "The square root of a number times pi", [](Args& a) -> Op { const double x = a.num(0); if (x < 0) stop(Err::Num); return Value::number(std::sqrt(x * pi)); });
    one("ROMAN", "Writes a number in Roman numerals", [](Args& a) -> Op {
        int n = a.whole(0);
        if (n < 0 || n > 3999) stop(Err::Value);
        std::string o;
        for (auto [v, s] : std::initializer_list<std::pair<int, const char*>>{{1000, "M"}, {900, "CM"}, {500, "D"}, {400, "CD"}, {100, "C"}, {90, "XC"}, {50, "L"}, {40, "XL"}, {10, "X"}, {9, "IX"}, {5, "V"}, {4, "IV"}, {1, "I"}})
            while (n >= v) { o += s; n -= v; }
        return Value::text(o);
    });
    t.back().info.max = 2; t.back().info.args = "number, [style]";
    one("ARABIC", "Reads a Roman numeral", [](Args& a) -> Op {
        std::string s = upper(trim(a.str(0)));
        const bool neg = !s.empty() && s[0] == '-';
        if (neg) s.erase(0, 1);
        double sum = 0, last = 0;
        for (size_t i = s.size(); i-- > 0;) {
            const size_t p = std::string("IVXLCDM").find(s[i]);
            if (p == std::string::npos) stop(Err::Value);
            static const double val[] = {1, 5, 10, 50, 100, 500, 1000};
            const double v = val[p];
            sum += v < last ? -v : v;
            last = std::max(last, v);
        }
        return Value::number(neg ? -sum : sum);
    });
    t.back().info.args = "text";

    const Entries more = {
        {{"PI", M, "", "The number pi", 0, 0}, [](Args&) -> Op { return Value::number(pi); }},
        {{"ATAN2", M, "x, y", "The angle to a point", 2, 2}, [](Args& a) -> Op { const double x = a.num(0), y = a.num(1); if (x == 0 && y == 0) stop(Err::Div0); return Value::number(std::atan2(y, x)); }, "s"},
        {{"LOG", M, "number, [base]", "The logarithm in a base you choose", 1, 2}, [](Args& a) -> Op {
            const double x = a.num(0), b = a.num(1, 10);
            if (x <= 0 || b <= 0) stop(Err::Num);
            if (b == 1) stop(Err::Div0);
            return Value::number(b == 10 ? std::log10(x) : b == 2 ? std::log2(x) : std::log(x) / std::log(b));
        }, "s"},
        {{"TRUNC", M, "number, [digits]", "Cuts off decimals", 1, 2}, [](Args& a) -> Op { return Value::number(roundTo(a.num(0), a.whole(1, 0), -1)); }, "s"},
        {{"MROUND", M, "number, multiple", "Rounds to the nearest multiple", 2, 2}, [](Args& a) -> Op {
            const double x = a.num(0), m = a.num(1);
            if (x == 0 || m == 0) return Value::number(0);
            if ((x < 0) != (m < 0)) stop(Err::Num);
            return Value::number(neat(std::floor(tidy(x / m) + 0.5) * m));
        }, "s"},
        {{"CEILING", M, "number, multiple", "Rounds up to a multiple", 2, 2}, [](Args& a) -> Op {
            const double x = a.num(0), m = a.num(1);
            if (x > 0 && m < 0) stop(Err::Num);
            return Value::number(neat(up(x, m)));
        }, "s"},
        {{"FLOOR", M, "number, multiple", "Rounds down to a multiple", 2, 2}, [](Args& a) -> Op {
            const double x = a.num(0), m = a.num(1);
            if (x > 0 && m < 0) stop(Err::Num);
            if (m == 0 && x != 0) stop(Err::Div0);
            return Value::number(neat(down(x, m)));
        }, "s"},
        {{"CEILING.MATH", M, "number, [multiple], [mode]", "Rounds up to a multiple", 1, 3}, [](Args& a) -> Op {
            const double x = a.num(0), m = std::fabs(a.num(1, 1));
            return Value::number(neat(x < 0 && a.num(2, 0) != 0 ? down(x, m) : up(x, m)));
        }, "s"},
        {{"FLOOR.MATH", M, "number, [multiple], [mode]", "Rounds down to a multiple", 1, 3}, [](Args& a) -> Op {
            const double x = a.num(0), m = std::fabs(a.num(1, 1));
            return Value::number(neat(x < 0 && a.num(2, 0) != 0 ? up(x, m) : down(x, m)));
        }, "s"},
        {{"CEILING.PRECISE", M, "number, [multiple]", "Rounds up to a multiple", 1, 2}, [](Args& a) -> Op { return Value::number(neat(up(a.num(0), std::fabs(a.num(1, 1))))); }, "s"},
        {{"FLOOR.PRECISE", M, "number, [multiple]", "Rounds down to a multiple", 1, 2}, [](Args& a) -> Op { return Value::number(neat(down(a.num(0), std::fabs(a.num(1, 1))))); }, "s"},
        {{"QUOTIENT", M, "number, divisor", "Divides and drops the remainder", 2, 2}, [](Args& a) -> Op { const double x = a.num(0), y = a.num(1); if (y == 0) stop(Err::Div0); return Value::number(std::trunc(x / y)); }, "s"},
        {{"GCD", M, "number1, …", "The greatest common divisor", 1, -1}, [](Args& a) -> Op { double g = 0; numbers(a, [&](double x) { g = gcd(wholeArg(x), g); }); return Value::number(g); }},
        {{"LCM", M, "number1, …", "The least common multiple", 1, -1}, [](Args& a) -> Op {
            double l = 1;
            numbers(a, [&](double x) { x = wholeArg(x); l = l == 0 || x == 0 ? 0 : l / gcd(l, x) * x; if (l > 9007199254740991.0) stop(Err::Num); });
            return Value::number(l);
        }},
        {{"COMBIN", M, "count, chosen", "How many ways to choose", 2, 2}, [](Args& a) -> Op { return Value::number(choose(a.num(0), a.num(1))); }, "s"},
        {{"COMBINA", M, "count, chosen", "How many ways to choose, with repeats", 2, 2}, [](Args& a) -> Op {
            const double n = std::floor(a.num(0)), k = std::floor(a.num(1));
            if (n < 0 || k < 0 || (n == 0 && k > 0)) stop(Err::Num);
            return Value::number(n == 0 ? 1 : choose(n + k - 1, k));
        }, "s"},
        {{"PERMUT", M, "count, chosen", "How many ways to choose in order", 2, 2}, [](Args& a) -> Op {
            const double n = std::floor(a.num(0)), k = std::floor(a.num(1));
            if (n <= 0 || k < 0 || k > n || k > 1e6) stop(Err::Num);
            double r = 1;
            for (double i = 0; i < k && std::isfinite(r); ++i) r *= n - i;
            return Value::number(r);
        }, "s"},
        {{"PERMUTATIONA", M, "count, chosen", "How many ways to choose in order, with repeats", 2, 2}, [](Args& a) -> Op {
            const double n = std::floor(a.num(0)), k = std::floor(a.num(1));
            if (n < 0 || k < 0) stop(Err::Num);
            return Value::number(std::pow(n, k));
        }, "s"},
        {{"MULTINOMIAL", M, "number1, …", "How many ways to split into groups", 1, -1}, [](Args& a) -> Op {
            double n = 0, r = 1;
            numbers(a, [&](double x) { x = std::floor(x); if (x < 0) stop(Err::Num); n += x; r *= choose(n, x); });
            return Value::number(r);
        }},
        {{"SUMSQ", M, "number1, …", "Adds the squares", 1, -1}, [](Args& a) -> Op { double s = 0; numbers(a, [&](double x) { s += x * x; }); return Value::number(s); }},
        {{"SUMX2MY2", M, "range_x, range_y", "Adds x² - y² for each pair", 2, 2}, [](Args& a) -> Op { return pairs(a, [](double x, double y) { return x * x - y * y; }); }},
        {{"SUMX2PY2", M, "range_x, range_y", "Adds x² + y² for each pair", 2, 2}, [](Args& a) -> Op { return pairs(a, [](double x, double y) { return x * x + y * y; }); }},
        {{"SUMXMY2", M, "range_x, range_y", "Adds (x - y)² for each pair", 2, 2}, [](Args& a) -> Op { return pairs(a, [](double x, double y) { return (x - y) * (x - y); }); }},
        {{"SERIESSUM", M, "x, first_power, step, coefficients", "Adds a power series", 4, 4}, [](Args& a) -> Op {
            const double x = a.num(0), n = a.num(1), m = a.num(2);
            double s = 0, i = 0;
            for (double c : numberList(a, 3)) s += c * std::pow(x, n + m * i++);
            return Value::number(s);
        }},
        {{"RAND", M, "", "A random number from 0 to 1", 0, 0}, [](Args&) -> Op { return Value::number(random01()); }},
        {{"RANDBETWEEN", M, "lowest, highest", "A random whole number", 2, 2}, [](Args& a) -> Op {
            const double lo = std::ceil(a.num(0)), hi = std::floor(a.num(1));
            if (lo > hi) stop(Err::Num);
            return Value::number(lo + std::floor(random01() * (hi - lo + 1)));
        }, "s"},
        {{"RANDARRAY", M, "[rows], [columns], [lowest], [highest], [whole]", "A block of random numbers", 0, 5}, [](Args& a) -> Op {
            const int r = a.whole(0, 1), c = a.whole(1, 1);
            const double lo = a.num(2, 0), hi = a.num(3, 1);
            const bool whole = a.truth(4, false);
            if (r < 1 || c < 1 || lo > hi) stop(Err::Value);
            if (double(r) * c > 1e6) stop(Err::Num);
            Matrix m(r, c);
            for (auto& v : m.v) v = Value::number(whole ? std::ceil(lo) + std::floor(random01() * (std::floor(hi) - std::ceil(lo) + 1)) : lo + random01() * (hi - lo));
            return block(std::move(m));
        }},
        {{"SEQUENCE", M, "rows, [columns], [start], [step]", "A list of numbers in even steps", 1, 4}, [](Args& a) -> Op {
            const int r = a.whole(0, 1), c = a.whole(1, 1);
            const double from = a.num(2, 1), step = a.num(3, 1);
            if (r < 0 || c < 0) stop(Err::Value);
            if (!r || !c) stop(Err::Calc);
            if (double(r) * c > 1e6) stop(Err::Num);
            Matrix m(r, c);
            for (size_t i = 0; i < m.v.size(); ++i) m.v[i] = Value::number(from + step * double(i));
            return block(std::move(m));
        }},
        {{"SUBTOTAL", M, "kind, range1, …", "Totals a range, leaving out other subtotals. Kind 9 adds, 109 also skips hidden rows", 2, -1}, [](Args& a) -> Op {
            const int k = a.whole(0), fn = k % 100;
            if (!((k >= 1 && k <= 11) || (k >= 101 && k <= 111))) stop(Err::Value);
            return summary(a, fn, 1, k > 100, false, false, {});
        }},
        {{"AGGREGATE", M, "kind, skip, range, [k]", "Totals a range, skipping errors or hidden rows", 3, -1}, [](Args& a) -> Op {
            const int k = a.whole(0), o = a.whole(1);
            if (k < 1 || k > 19 || o < 0 || o > 7) stop(Err::Value);
            const bool hidden = o == 1 || o == 3 || o == 5 || o == 7, errors = o == 2 || o == 3 || o == 6 || o == 7;
            if (k < 14) return summary(a, k, 2, hidden, errors, o > 3, {});
            if (a.size() != 4) stop(Err::Value);
            const std::vector<Op> v = {Op(), Op(), a.op(2)};
            Args b{a.ev, nullptr, &v};
            return summary(b, k, 2, hidden, errors, o > 3, a.num(3));
        }},
        {{"BASE", M, "number, base, [length]", "Writes a number in another base", 2, 3}, [](Args& a) -> Op {
            double n = wholeArg(a.num(0));
            const int b = a.whole(1), len = a.whole(2, 0);
            if (b < 2 || b > 36 || len < 0 || len > 255) stop(Err::Num);
            std::string o;
            do { o.insert(o.begin(), "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ"[int(std::fmod(n, b))]); n = std::floor(n / b); } while (n > 0);
            if (int(o.size()) < len) o.insert(0, len - o.size(), '0');
            return Value::text(o);
        }, "s"},
        {{"DECIMAL", M, "text, base", "Reads a number written in another base", 2, 2}, [](Args& a) -> Op {
            const std::string s = upper(trim(a.str(0)));
            const int b = a.whole(1);
            if (b < 2 || b > 36 || s.size() > 255) stop(Err::Num);
            double n = 0;
            for (char c : s) { const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'Z' ? c - 'A' + 10 : 99; if (d >= b) stop(Err::Num); n = n * b + d; }
            return Value::number(n);
        }, "s"},
        {{"MMULT", M, "block1, block2", "Multiplies two matrices", 2, 2}, [](Args& a) -> Op {
            const Matrix x = numbersOf(a, 0), y = numbersOf(a, 1);
            if (x.cols != y.rows) stop(Err::Value);
            if (double(x.rows) * x.cols * y.cols > 2e8) stop(Err::Num);
            Matrix m(x.rows, y.cols);
            for (int i = 0; i < x.rows; ++i) for (int j = 0; j < y.cols; ++j) { double s = 0; for (int k = 0; k < x.cols; ++k) s += x.at(i, k).num() * y.at(k, j).num(); m.at(i, j) = Value::number(s); }
            return block(std::move(m));
        }},
        {{"MDETERM", M, "block", "The determinant of a matrix", 1, 1}, [](Args& a) -> Op { Matrix m = numbersOf(a, 0); return Value::number(solve(m, false)); }},
        {{"MINVERSE", M, "block", "The inverse of a matrix", 1, 1}, [](Args& a) -> Op { Matrix m = numbersOf(a, 0); solve(m, true); return block(std::move(m)); }},
        {{"MUNIT", M, "size", "A matrix with ones on its diagonal", 1, 1}, [](Args& a) -> Op {
            const int n = a.whole(0);
            if (n < 1 || n > 1000) stop(Err::Value);
            Matrix m(n, n);
            for (int i = 0; i < n; ++i) for (int j = 0; j < n; ++j) m.at(i, j) = Value::number(i == j);
            return block(std::move(m));
        }},
        {{"PERCENTOF", M, "part, whole", "What share one range is of another", 2, 2}, [](Args& a) -> Op {
            double p = 0, w = 0;
            for (double x : numberList(a, 0)) p += x;
            for (double x : numberList(a, 1)) w += x;
            if (w == 0) stop(Err::Div0);
            return Value::number(p / w);
        }},
    };
    t.insert(t.end(), more.begin(), more.end());
    alias(t, {{"ISO.CEILING", "CEILING.PRECISE"}});
}

}  // namespace cells::ev
