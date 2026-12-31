// Statistics: spread, ranking, trends, and the probability distributions.
#include <functional>
#include <map>
#include <numbers>

#include "evalcore.h"

namespace cells::ev {

using List = std::vector<double>;

static List all(Args& a, int from = 0) { List v; numbers(a, [&](double x) { v.push_back(x); }, from); return v; }
// For AVERAGEA and friends, where text counts as 0 and TRUE as 1.
static List allA(Args& a) {
    List v;
    for (int i = 0; i < a.size(); ++i) {
        const Op o = a.op(i);
        if (!o.multi()) v.push_back(toNum(o.v));
        else a.ev.each(o, [&](int, int, const Value& x) { if (x.isError()) throw Stop{x}; v.push_back(x.isText() ? 0 : x.num()); });
    }
    return v;
}
static double mean(const List& v) {
    if (v.empty()) stop(Err::Div0);
    double s = 0, e = 0;
    for (double x : v) s += x;
    s /= double(v.size());
    for (double x : v) e += x - s;
    return s + e / double(v.size());
}
static double squares(const List& v) { const double m = mean(v); double s = 0; for (double x : v) s += (x - m) * (x - m); return s; }
double variance(const List& v, bool sample) {
    if (v.size() < (sample ? 2u : 1u)) stop(Err::Div0);
    return squares(v) / double(v.size() - sample);
}
double percentile(List v, double k, bool inclusive) {
    if (v.empty()) stop(Err::Num);
    std::sort(v.begin(), v.end());
    const double n = double(v.size());
    if (inclusive ? k < 0 || k > 1 : k <= 0 || k >= 1) stop(Err::Num);
    const double at = inclusive ? k * (n - 1) : k * (n + 1) - 1;
    if (at < -1e-12 || at > n - 1 + 1e-12) stop(Err::Num);
    const double lo = std::floor(std::clamp(at, 0.0, n - 1)), f = std::clamp(at, 0.0, n - 1) - lo;
    const size_t i = size_t(lo);
    return i + 1 < v.size() ? v[i] + f * (v[i + 1] - v[i]) : v[i];
}
static void pairLists(Args& a, int i, int j, List& x, List& y) {
    const Matrix p = a.ev.grid(a.op(i)), q = a.ev.grid(a.op(j));
    if (p.v.size() != q.v.size() && a.op(i).rows() * double(a.op(i).cols()) != a.op(j).rows() * double(a.op(j).cols())) stop(Err::NA);
    for (size_t k = 0; k < std::min(p.v.size(), q.v.size()); ++k) {
        if (p.v[k].isError()) throw Stop{p.v[k]};
        if (q.v[k].isError()) throw Stop{q.v[k]};
        if (p.v[k].isNumber() && q.v[k].isNumber()) { x.push_back(p.v[k].num()); y.push_back(q.v[k].num()); }
    }
}
struct Both { double n = 0, mx = 0, my = 0, sxx = 0, syy = 0, sxy = 0; };
static Both both(Args& a, int i, int j) {
    List x, y;
    pairLists(a, i, j, x, y);
    if (x.empty()) stop(Err::Div0);
    Both b;
    b.n = double(x.size()); b.mx = mean(x); b.my = mean(y);
    for (size_t k = 0; k < x.size(); ++k) { const double p = x[k] - b.mx, q = y[k] - b.my; b.sxx += p * p; b.syy += q * q; b.sxy += p * q; }
    return b;
}

// ---- distributions ----

static double lgam(double x) {
#ifdef _WIN32
    return std::lgamma(x);
#else
    int sign;
    return ::lgamma_r(x, &sign);
#endif
}
static double normal(double z) { return 0.5 * std::erfc(-z / std::numbers::sqrt2); }
static double normalDensity(double z) { return std::exp(-z * z / 2) / std::sqrt(2 * std::numbers::pi); }
// The lower part of the gamma distribution.
static double gammaP(double a, double x, bool upperPart = false) {
    if (x <= 0) return upperPart ? 1 : 0;
    const double f = std::exp(a * std::log(x) - x - lgam(a));
    if (x < a + 1) {
        double s = 1 / a, d = s;
        for (double k = a + 1; k < a + 100000 && std::fabs(d) > std::fabs(s) * 1e-17; ++k) { d *= x / k; s += d; }
        return upperPart ? 1 - s * f : s * f;
    }
    double b = x + 1 - a, c = 1e300, d = 1 / b, h = d;
    for (int i = 1; i < 100000; ++i) {
        const double an = -i * (i - a);
        b += 2;
        d = an * d + b; if (std::fabs(d) < 1e-300) d = 1e-300;
        c = b + an / c; if (std::fabs(c) < 1e-300) c = 1e-300;
        d = 1 / d;
        const double q = d * c;
        h *= q;
        if (std::fabs(q - 1) < 1e-16) break;
    }
    return upperPart ? f * h : 1 - f * h;
}
// The lower part of the beta distribution.
static double betaI(double a, double b, double x) {
    if (x <= 0) return 0;
    if (x >= 1) return 1;
    if (x > (a + 1) / (a + b + 2)) return 1 - betaI(b, a, 1 - x);
    const double f = std::exp(lgam(a + b) - lgam(a) - lgam(b) + a * std::log(x) + b * std::log1p(-x));
    double c = 1, d = 1 - (a + b) * x / (a + 1);
    if (std::fabs(d) < 1e-300) d = 1e-300;
    d = 1 / d;
    double h = d;
    for (int m = 1; m < 10000; ++m) {
        for (int odd = 0; odd < 2; ++odd) {
            const double n = odd ? -(a + m) * (a + b + m) * x / ((a + 2 * m) * (a + 2 * m + 1)) : m * (b - m) * x / ((a + 2 * m - 1) * (a + 2 * m));
            d = 1 + n * d; if (std::fabs(d) < 1e-300) d = 1e-300;
            c = 1 + n / c; if (std::fabs(c) < 1e-300) c = 1e-300;
            d = 1 / d;
            h *= d * c;
        }
        if (std::fabs(d * c - 1) < 1e-16) break;
    }
    return f * h / a;
}
static double studentT(double t, double df) {  // lower part
    const double tail = 0.5 * betaI(df / 2, 0.5, df / (df + t * t));
    return t > 0 ? 1 - tail : tail;
}
static double studentTail(double t, double df) { return studentT(-t, df); }
static double fisherF(double x, double a, double b) { return x <= 0 ? 0 : betaI(a / 2, b / 2, a * x / (a * x + b)); }
static double fisherTail(double x, double a, double b) { return x <= 0 ? 1 : betaI(b / 2, a / 2, b / (a * x + b)); }

// The x where a rising function reaches p.
static double inverse(const std::function<double(double)>& f, double p, double lo, double hi) {
    if (!std::isfinite(hi)) { hi = std::max(1.0, lo + 1); while (f(hi) < p) { hi = hi * 2; if (hi > 1e300) stop(Err::Num); } }
    if (!std::isfinite(lo)) { lo = -1; while (f(lo) > p) { lo *= 2; if (lo < -1e300) stop(Err::Num); } }
    for (int i = 0; i < 400; ++i) {
        const double m = lo + (hi - lo) / 2;
        if (m == lo || m == hi) break;
        (f(m) < p ? lo : hi) = m;
    }
    return lo + (hi - lo) / 2;
}
static double normalInverse(double p) {
    if (p <= 0 || p >= 1) stop(Err::Num);
    if (p > 0.5) return -normalInverse(1 - p);
    return inverse(normal, p, -40, 1);
}
static constexpr double kInf = HUGE_VAL;
static double prob(double p) { if (p < 0 || p > 1) stop(Err::Num); return p; }
static void need(bool ok) { if (!ok) stop(Err::Num); }
static double logChoose(double n, double k) { return lgam(n + 1) - lgam(k + 1) - lgam(n - k + 1); }
static double binomial(double k, double n, double p) {
    if (p == 0) return k == 0;
    if (p == 1) return k == n;
    if (n < 1000) {  // exact enough by multiplying, without rounding from logarithms
        double c = 1;
        for (double i = 1; i <= std::min(k, n - k); ++i) c = c * (n - std::min(k, n - k) + i) / i;
        const double r = c * std::pow(p, k) * std::pow(1 - p, n - k);
        if (std::isfinite(r) && r > 1e-290) return r;
    }
    return std::exp(logChoose(n, k) + k * std::log(p) + (n - k) * std::log1p(-p));
}
static double binomialSum(double k, double n, double p) { return k >= n ? 1 : k < 0 ? 0 : p <= 0 ? 1 : p >= 1 ? 0 : betaI(n - k, k + 1, 1 - p); }

static Op rank(Args& a, bool average) {
    const double x = a.num(0);
    const List v = numberList(a, 1);
    const bool rising = a.num(2, 0) != 0;
    double before = 0, same = 0;
    for (double y : v) { same += cmpNum(x, y) == 0; before += cmpNum(y, x) * (rising ? -1 : 1) > 0; }
    if (!same) stop(Err::NA);
    return Value::number(before + 1 + (average ? (same - 1) / 2 : 0));
}
static Op percentRank(Args& a, bool inclusive) {
    List v = numberList(a, 0);
    const double x = a.num(1);
    const int digits = a.whole(2, 3);
    if (v.empty() || digits < 1) stop(Err::Num);
    std::sort(v.begin(), v.end());
    if (x < v.front() || x > v.back()) stop(Err::NA);
    const size_t i = std::lower_bound(v.begin(), v.end(), x) - v.begin();
    double at = double(i);
    if (v[i] != x) at = double(i - 1) + (x - v[i - 1]) / (v[i] - v[i - 1]);
    const double n = double(v.size());
    const double r = inclusive ? (n == 1 ? 1 : at / (n - 1)) : (at + 1) / (n + 1);
    return Value::number(roundTo(r, digits, -1));
}
static Op modes(Args& a, bool several) {
    const List v = all(a);
    std::map<double, int> m;
    int most = 1;
    for (double x : v) most = std::max(most, ++m[x]);
    if (most < 2) stop(Err::NA);
    List out;
    for (double x : v) if (m[x] == most) { out.push_back(x); m[x] = 0; if (!several) break; }
    Matrix r(int(out.size()), 1);
    for (size_t i = 0; i < out.size(); ++i) r.v[i] = Value::number(out[i]);
    return block(std::move(r));
}
static Op extremeIfs(Args& a, int sign) {
    const Op s = a.op(0);
    if ((a.size() - 1) % 2) stop(Err::NA);
    std::vector<Op> rs;
    std::vector<Test> ts;
    int n = a.ev.usedRows(s);
    for (int i = 1; i + 1 < a.size(); i += 2) {
        rs.push_back(a.op(i));
        ts.emplace_back(a.val(i + 1));
        if (rs.back().rows() != s.rows() || rs.back().cols() != s.cols()) stop(Err::Value);
    }
    double best = 0;
    bool any = false;
    for (int i = 0; i < n; ++i) for (int j = 0; j < s.cols(); ++j) {
        bool ok = true;
        for (size_t k = 0; ok && k < rs.size(); ++k) ok = ts[k](a.ev.at(rs[k], i, j));
        if (!ok) continue;
        const Value v = a.ev.at(s, i, j);
        if (v.isError()) throw Stop{v};
        if (v.isNumber() && (!any || (v.num() - best) * sign > 0)) { best = v.num(); any = true; }
    }
    return Value::number(best);
}

// ---- fitting a line through several columns ----

struct Fit { List b; double c = 0; Matrix stats; bool constant = true; int k = 0; bool columns = true; };
struct Data { std::vector<List> x; List y; bool columns = true; };  // x[variable][row]
static List flat(const Matrix& m) { List v; for (auto& x : m.v) { if (x.isError()) throw Stop{x}; if (!x.isNumber()) stop(Err::Value); v.push_back(x.num()); } return v; }
static std::vector<List> variables(const Matrix& m, bool columns, size_t rows) {
    const List v = flat(m);
    std::vector<List> x;
    if (m.v.size() == rows && (m.rows == 1 || m.cols == 1)) return {v};
    const int k = columns ? m.cols : m.rows, n = columns ? m.rows : m.cols;
    for (int i = 0; i < k; ++i) { List l; for (int r = 0; r < n; ++r) l.push_back(columns ? v[size_t(r) * m.cols + i] : v[size_t(i) * m.cols + r]); x.push_back(l); }
    return x;
}
static Data fitData(Args& a, int xi) {
    Data d;
    const Matrix y = a.ev.grid(a.op(0));
    d.y = flat(y);
    if (a.given(xi)) {
        const Matrix x = a.ev.grid(a.op(xi));
        d.columns = y.v.size() == x.v.size() ? y.cols == 1 || y.rows > 1 : y.cols == 1;
        d.x = variables(x, d.columns, d.y.size());
        for (auto& l : d.x) if (l.size() != d.y.size()) stop(Err::Ref);
    } else {
        d.columns = y.cols == 1;
        List l;
        for (size_t i = 0; i < d.y.size(); ++i) l.push_back(double(i + 1));
        d.x = {l};
    }
    return d;
}
// Least squares by the QR method, on numbers with their averages taken away.
static Fit fit(const Data& d, bool constant) {
    const int n = int(d.y.size()), k = int(d.x.size());
    if (n <= 0 || k > 64 || n < k) stop(Err::Num);
    Fit f;
    f.k = k; f.constant = constant; f.columns = d.columns;
    std::vector<List> q = d.x;
    List y = d.y, mx(k), b(k);
    const double my = constant ? mean(y) : 0;
    for (int j = 0; j < k; ++j) { mx[j] = constant ? mean(q[j]) : 0; for (auto& v : q[j]) v -= mx[j]; }
    for (auto& v : y) v -= my;
    double total = 0;
    for (double v : y) total += v * v;
    std::vector<List> R(k, List(k));
    std::vector<bool> dead(k);
    List yq(k);
    for (int j = 0; j < k; ++j) {
        double was = 0, len = 0;
        for (double v : q[j]) was += v * v;
        for (int again = 0; again < 2; ++again)
            for (int i = 0; i < j; ++i) if (!dead[i]) { double s = 0; for (int r = 0; r < n; ++r) s += q[i][r] * q[j][r]; R[i][j] += s; for (int r = 0; r < n; ++r) q[j][r] -= s * q[i][r]; }
        for (double v : q[j]) len += v * v;
        if (len <= was * 1e-20 || len == 0) { dead[j] = true; continue; }  // this column adds nothing new
        R[j][j] = std::sqrt(len);
        for (auto& v : q[j]) v /= R[j][j];
        for (int r = 0; r < n; ++r) yq[j] += q[j][r] * y[r];
        for (int r = 0; r < n; ++r) y[r] -= yq[j] * q[j][r];
    }
    int used = 0;
    for (int j = k; j-- > 0;) if (!dead[j]) { ++used; double s = yq[j]; for (int i = j + 1; i < k; ++i) s -= R[j][i] * b[i]; b[j] = s / R[j][j]; }
    f.b = b;
    f.c = my;
    for (int j = 0; j < k; ++j) f.c -= b[j] * mx[j];
    if (!constant) f.c = 0;
    double left = 0;
    for (double v : y) left += v * v;
    const double df = n - used - constant, se2 = df > 0 ? left / df : 0;
    // The spread of each number comes from the inverse of R.
    std::vector<List> inv(k, List(k));
    for (int c = 0; c < k; ++c) if (!dead[c]) for (int i = c; i >= 0; --i) if (!dead[i]) { double s = i == c; for (int j = i + 1; j <= c; ++j) s -= R[i][j] * inv[j][c]; inv[i][c] = s / R[i][i]; }
    f.stats = Matrix(5, k + 1);
    for (auto& v : f.stats.v) v = Value::error(Err::NA);
    double cv = constant ? 1.0 / n : 0;
    for (int j = 0; j < k; ++j) {
        double s = 0, z = 0;
        for (int c = 0; c < k; ++c) s += inv[j][c] * inv[j][c];
        for (int i = 0; i < k; ++i) z += mx[i] * inv[i][j];
        cv += z * z;
        f.stats.at(1, k - 1 - j) = Value::number(std::sqrt(s * se2));
    }
    if (constant) f.stats.at(1, k) = Value::number(std::sqrt(cv * se2));
    f.stats.at(2, 0) = Value::number(total ? 1 - left / total : 1);
    f.stats.at(2, 1) = df > 0 ? Value::number(std::sqrt(se2)) : Value::number(0);
    f.stats.at(3, 0) = left > 0 && df > 0 ? Value::number((total - left) / used / se2) : Value::error(Err::Num);
    f.stats.at(3, 1) = Value::number(df);
    f.stats.at(4, 0) = Value::number(total - left);
    f.stats.at(4, 1) = Value::number(left);
    return f;
}
static Op line(Args& a, bool power) {
    Data d = fitData(a, 1);
    if (power) for (auto& y : d.y) { if (y <= 0) stop(Err::Num); y = std::log(y); }
    Fit f = fit(d, a.truth(2, true));
    for (int j = 0; j < f.k; ++j) f.stats.at(0, f.k - 1 - j) = Value::number(power ? std::exp(f.b[j]) : f.b[j]);
    f.stats.at(0, f.k) = Value::number(power ? std::exp(f.c) : f.c);
    if (!a.truth(3, false)) { f.stats.rows = 1; f.stats.v.resize(f.k + 1); }
    return block(std::move(f.stats));
}
static Op trend(Args& a, bool power) {
    Data d = fitData(a, 1);
    if (power) for (auto& y : d.y) { if (y <= 0) stop(Err::Num); y = std::log(y); }
    const Fit f = fit(d, a.truth(3, true));
    std::vector<List> x = d.x;
    int rows = d.columns ? int(d.y.size()) : 1, cols = d.columns ? 1 : int(d.y.size());
    if (a.given(2)) {
        const Matrix m = a.ev.grid(a.op(2));
        if (f.k == 1) { x = {flat(m)}; rows = m.rows; cols = m.cols; }
        else { x = variables(m, d.columns, 0); if (int(x.size()) != f.k) stop(Err::Ref); rows = d.columns ? m.rows : 1; cols = d.columns ? 1 : m.cols; }
    }
    Matrix out(rows, cols);
    for (size_t i = 0; i < out.v.size(); ++i) { double y = f.c; for (int j = 0; j < f.k; ++j) y += f.b[j] * x[j][i]; out.v[i] = Value::number(power ? std::exp(y) : y); }
    return block(std::move(out));
}

void addStatistics(Entries& t) {
    static const char *S = "Statistics", *P = "Probability";
    const Entries more = {
        {{"STDEV", S, "number1, …", "The standard deviation of a sample", 1, -1}, [](Args& a) -> Op { return Value::number(std::sqrt(variance(all(a), true))); }},
        {{"STDEVP", S, "number1, …", "The standard deviation of everything", 1, -1}, [](Args& a) -> Op { return Value::number(std::sqrt(variance(all(a), false))); }},
        {{"VAR", S, "number1, …", "The variance of a sample", 1, -1}, [](Args& a) -> Op { return Value::number(variance(all(a), true)); }},
        {{"VARP", S, "number1, …", "The variance of everything", 1, -1}, [](Args& a) -> Op { return Value::number(variance(all(a), false)); }},
        {{"STDEVA", S, "value1, …", "STDEV, counting text as 0", 1, -1}, [](Args& a) -> Op { return Value::number(std::sqrt(variance(allA(a), true))); }},
        {{"STDEVPA", S, "value1, …", "STDEVP, counting text as 0", 1, -1}, [](Args& a) -> Op { return Value::number(std::sqrt(variance(allA(a), false))); }},
        {{"VARA", S, "value1, …", "VAR, counting text as 0", 1, -1}, [](Args& a) -> Op { return Value::number(variance(allA(a), true)); }},
        {{"VARPA", S, "value1, …", "VARP, counting text as 0", 1, -1}, [](Args& a) -> Op { return Value::number(variance(allA(a), false)); }},
        {{"AVERAGEA", S, "value1, …", "The average, counting text as 0", 1, -1}, [](Args& a) -> Op { return Value::number(mean(allA(a))); }},
        {{"MAXA", S, "value1, …", "The largest value, counting text as 0", 1, -1}, [](Args& a) -> Op { const List v = allA(a); return Value::number(v.empty() ? 0 : *std::max_element(v.begin(), v.end())); }},
        {{"MINA", S, "value1, …", "The smallest value, counting text as 0", 1, -1}, [](Args& a) -> Op { const List v = allA(a); return Value::number(v.empty() ? 0 : *std::min_element(v.begin(), v.end())); }},
        {{"MAXIFS", S, "range, range1, test1, …", "The largest number that passes several tests", 3, -1}, [](Args& a) -> Op { return extremeIfs(a, 1); }, "-*-s"},
        {{"MINIFS", S, "range, range1, test1, …", "The smallest number that passes several tests", 3, -1}, [](Args& a) -> Op { return extremeIfs(a, -1); }, "-*-s"},
        {{"MODE", S, "number1, …", "The most common number", 1, -1}, [](Args& a) -> Op { return modes(a, false); }},
        {{"MODE.MULT", S, "number1, …", "All of the most common numbers", 1, -1}, [](Args& a) -> Op { return modes(a, true); }},
        {{"RANK", S, "number, range, [rising]", "Where a number comes in a list", 2, 3}, [](Args& a) -> Op { return rank(a, false); }, "s-s"},
        {{"RANK.AVG", S, "number, range, [rising]", "RANK, sharing ties equally", 2, 3}, [](Args& a) -> Op { return rank(a, true); }, "s-s"},
        {{"PERCENTILE", S, "range, share", "The number that a share of the list is below, such as 0.9", 2, 2}, [](Args& a) -> Op { return Value::number(percentile(numberList(a, 0), a.num(1), true)); }, "-s"},
        {{"PERCENTILE.EXC", S, "range, share", "PERCENTILE, leaving out the ends", 2, 2}, [](Args& a) -> Op { return Value::number(percentile(numberList(a, 0), a.num(1), false)); }, "-s"},
        {{"QUARTILE", S, "range, quarter", "The number a quarter, half or three quarters up a list", 2, 2}, [](Args& a) -> Op { return Value::number(percentile(numberList(a, 0), a.whole(1) / 4.0, true)); }, "-s"},
        {{"QUARTILE.EXC", S, "range, quarter", "QUARTILE, leaving out the ends", 2, 2}, [](Args& a) -> Op { return Value::number(percentile(numberList(a, 0), a.whole(1) / 4.0, false)); }, "-s"},
        {{"PERCENTRANK", S, "range, number, [digits]", "How far up a list a number is, from 0 to 1", 2, 3}, [](Args& a) -> Op { return percentRank(a, true); }, "-s"},
        {{"PERCENTRANK.EXC", S, "range, number, [digits]", "PERCENTRANK, leaving out the ends", 2, 3}, [](Args& a) -> Op { return percentRank(a, false); }, "-s"},
        {{"GEOMEAN", S, "number1, …", "The geometric mean", 1, -1}, [](Args& a) -> Op { const List v = all(a); if (v.empty()) stop(Err::Num); double s = 0; for (double x : v) { need(x > 0); s += std::log(x); } return Value::number(std::exp(s / double(v.size()))); }},
        {{"HARMEAN", S, "number1, …", "The harmonic mean", 1, -1}, [](Args& a) -> Op { const List v = all(a); if (v.empty()) stop(Err::Num); double s = 0; for (double x : v) { need(x > 0); s += 1 / x; } return Value::number(double(v.size()) / s); }},
        {{"TRIMMEAN", S, "range, share", "The average without the highest and lowest", 2, 2}, [](Args& a) -> Op {
            List v = numberList(a, 0);
            const double p = a.num(1);
            need(p >= 0 && p < 1 && !v.empty());
            std::sort(v.begin(), v.end());
            const size_t cut = size_t(std::floor(double(v.size()) * p / 2 + 1e-12));
            return Value::number(mean(List(v.begin() + cut, v.end() - cut)));
        }},
        {{"AVEDEV", S, "number1, …", "The average distance from the average", 1, -1}, [](Args& a) -> Op { const List v = all(a); if (v.empty()) stop(Err::Num); const double m = mean(v); double s = 0; for (double x : v) s += std::fabs(x - m); return Value::number(s / double(v.size())); }},
        {{"DEVSQ", S, "number1, …", "Adds the squares of distances from the average", 1, -1}, [](Args& a) -> Op { const List v = all(a); if (v.empty()) stop(Err::Num); return Value::number(squares(v)); }},
        {{"SKEW", S, "number1, …", "How lopsided a sample is", 1, -1}, [](Args& a) -> Op {
            const List v = all(a);
            const double n = double(v.size());
            if (n < 3) stop(Err::Div0);
            const double m = mean(v), sd = std::sqrt(variance(v, true));
            if (sd == 0) stop(Err::Div0);
            double s = 0;
            for (double x : v) s += std::pow((x - m) / sd, 3);
            return Value::number(s * n / ((n - 1) * (n - 2)));
        }},
        {{"SKEW.P", S, "number1, …", "How lopsided all the numbers are", 1, -1}, [](Args& a) -> Op {
            const List v = all(a);
            if (v.size() < 3) stop(Err::Div0);
            const double m = mean(v), sd = std::sqrt(variance(v, false));
            if (sd == 0) stop(Err::Div0);
            double s = 0;
            for (double x : v) s += std::pow((x - m) / sd, 3);
            return Value::number(s / double(v.size()));
        }},
        {{"KURT", S, "number1, …", "How sharp the peak of a sample is", 1, -1}, [](Args& a) -> Op {
            const List v = all(a);
            const double n = double(v.size());
            if (n < 4) stop(Err::Div0);
            const double m = mean(v), sd = std::sqrt(variance(v, true));
            if (sd == 0) stop(Err::Div0);
            double s = 0;
            for (double x : v) s += std::pow((x - m) / sd, 4);
            return Value::number(s * n * (n + 1) / ((n - 1) * (n - 2) * (n - 3)) - 3 * (n - 1) * (n - 1) / ((n - 2) * (n - 3)));
        }},
        {{"CORREL", S, "range1, range2", "How closely two lists move together, from -1 to 1", 2, 2}, [](Args& a) -> Op { const Both b = both(a, 0, 1); if (b.sxx == 0 || b.syy == 0) stop(Err::Div0); return Value::number(b.sxy / std::sqrt(b.sxx * b.syy)); }},
        {{"COVAR", S, "range1, range2", "The covariance of everything", 2, 2}, [](Args& a) -> Op { const Both b = both(a, 0, 1); return Value::number(b.sxy / b.n); }},
        {{"COVARIANCE.S", S, "range1, range2", "The covariance of a sample", 2, 2}, [](Args& a) -> Op { const Both b = both(a, 0, 1); if (b.n < 2) stop(Err::Div0); return Value::number(b.sxy / (b.n - 1)); }},
        {{"SLOPE", S, "range_y, range_x", "How steep the best line is", 2, 2}, [](Args& a) -> Op { const Both b = both(a, 1, 0); if (b.sxx == 0) stop(Err::Div0); return Value::number(b.sxy / b.sxx); }},
        {{"INTERCEPT", S, "range_y, range_x", "Where the best line crosses zero", 2, 2}, [](Args& a) -> Op { const Both b = both(a, 1, 0); if (b.sxx == 0) stop(Err::Div0); return Value::number(b.my - b.sxy / b.sxx * b.mx); }},
        {{"RSQ", S, "range_y, range_x", "How well the best line fits, from 0 to 1", 2, 2}, [](Args& a) -> Op { const Both b = both(a, 1, 0); if (b.sxx == 0 || b.syy == 0) stop(Err::Div0); return Value::number(b.sxy * b.sxy / b.sxx / b.syy); }},
        {{"STEYX", S, "range_y, range_x", "The usual error of the best line", 2, 2}, [](Args& a) -> Op { const Both b = both(a, 1, 0); if (b.sxx == 0 || b.n < 3) stop(Err::Div0); return Value::number(std::sqrt((b.syy - b.sxy * b.sxy / b.sxx) / (b.n - 2))); }},
        {{"FORECAST", S, "x, range_y, range_x", "Reads a value off the best line", 3, 3}, [](Args& a) -> Op { const double x = a.num(0); const Both b = both(a, 2, 1); if (b.sxx == 0) stop(Err::Div0); return Value::number(b.my + b.sxy / b.sxx * (x - b.mx)); }, "s-"},
        {{"LINEST", S, "range_y, [range_x], [constant], [details]", "The slopes of the best line, and where it crosses zero", 1, 4}, [](Args& a) -> Op { return line(a, false); }},
        {{"LOGEST", S, "range_y, [range_x], [constant], [details]", "The best growth curve", 1, 4}, [](Args& a) -> Op { return line(a, true); }},
        {{"TREND", S, "range_y, [range_x], [new_x], [constant]", "Values along the best line", 1, 4}, [](Args& a) -> Op { return trend(a, false); }},
        {{"GROWTH", S, "range_y, [range_x], [new_x], [constant]", "Values along the best growth curve", 1, 4}, [](Args& a) -> Op { return trend(a, true); }},
        {{"FREQUENCY", S, "range, limits", "How many numbers fall in each group", 2, 2}, [](Args& a) -> Op {
            const List v = numberList(a, 0), lim = numberList(a, 1);
            Matrix m(int(lim.size()) + 1, 1);
            List n(lim.size() + 1);
            for (double x : v) { size_t best = lim.size(); for (size_t i = 0; i < lim.size(); ++i) if (x <= lim[i] && (best == lim.size() || lim[i] < lim[best])) best = i; ++n[best]; }
            for (size_t i = 0; i < n.size(); ++i) m.v[i] = Value::number(n[i]);
            return block(std::move(m));
        }},
        {{"STANDARDIZE", S, "number, mean, deviation", "How many deviations from the mean", 3, 3}, [](Args& a) -> Op { const double x = a.num(0), m = a.num(1), s = a.num(2); need(s > 0); return Value::number((x - m) / s); }, "s"},
        {{"FISHER", S, "number", "The Fisher transformation", 1, 1}, [](Args& a) -> Op { const double x = a.num(0); need(std::fabs(x) < 1); return Value::number(std::atanh(x)); }, "s"},
        {{"FISHERINV", S, "number", "Undoes the Fisher transformation", 1, 1}, [](Args& a) -> Op { return Value::number(std::tanh(a.num(0))); }, "s"},
        {{"PROB", S, "values, chances, lowest, [highest]", "The chance of a value between limits", 3, 4}, [](Args& a) -> Op {
            List x, p;
            pairLists(a, 0, 1, x, p);
            const double lo = a.num(2), hi = a.num(3, lo);
            double s = 0, r = 0;
            for (size_t i = 0; i < x.size(); ++i) { need(p[i] > 0 && p[i] <= 1); s += p[i]; if (x[i] >= lo && x[i] <= hi) r += p[i]; }
            need(std::fabs(s - 1) < 1e-7);
            return Value::number(r);
        }},

        {{"NORM.DIST", P, "x, mean, deviation, cumulative", "The normal distribution", 4, 4}, [](Args& a) -> Op { const double x = a.num(0), m = a.num(1), s = a.num(2); need(s > 0); return Value::number(a.truth(3) ? normal((x - m) / s) : normalDensity((x - m) / s) / s); }, "s"},
        {{"NORM.INV", P, "chance, mean, deviation", "The x for a chance in the normal distribution", 3, 3}, [](Args& a) -> Op { const double p = a.num(0), m = a.num(1), s = a.num(2); need(s > 0); return Value::number(m + s * normalInverse(p)); }, "s"},
        {{"NORM.S.DIST", P, "z, cumulative", "The standard normal distribution", 2, 2}, [](Args& a) -> Op { const double z = a.num(0); return Value::number(a.truth(1) ? normal(z) : normalDensity(z)); }, "s"},
        {{"NORMSDIST", P, "z", "The standard normal distribution", 1, 1}, [](Args& a) -> Op { return Value::number(normal(a.num(0))); }, "s"},
        {{"NORM.S.INV", P, "chance", "The z for a chance in the standard normal distribution", 1, 1}, [](Args& a) -> Op { return Value::number(normalInverse(a.num(0))); }, "s"},
        {{"PHI", P, "z", "The height of the standard normal curve", 1, 1}, [](Args& a) -> Op { return Value::number(normalDensity(a.num(0))); }, "s"},
        {{"GAUSS", P, "z", "The chance of being between 0 and z", 1, 1}, [](Args& a) -> Op { return Value::number(normal(a.num(0)) - 0.5); }, "s"},
        {{"T.DIST", P, "x, freedom, cumulative", "Student's t-distribution", 3, 3}, [](Args& a) -> Op {
            const double x = a.num(0), n = std::floor(a.num(1));
            need(n >= 1);
            return Value::number(a.truth(2) ? studentT(x, n) : std::exp(lgam((n + 1) / 2) - lgam(n / 2)) / std::sqrt(n * std::numbers::pi) * std::pow(1 + x * x / n, -(n + 1) / 2));
        }, "s"},
        {{"T.DIST.2T", P, "x, freedom", "Both ends of Student's t-distribution", 2, 2}, [](Args& a) -> Op { const double x = a.num(0), n = std::floor(a.num(1)); need(x >= 0 && n >= 1); return Value::number(2 * studentTail(x, n)); }, "s"},
        {{"T.DIST.RT", P, "x, freedom", "The upper end of Student's t-distribution", 2, 2}, [](Args& a) -> Op { const double x = a.num(0), n = std::floor(a.num(1)); need(n >= 1); return Value::number(studentTail(x, n)); }, "s"},
        {{"TDIST", P, "x, freedom, ends", "One or both ends of Student's t-distribution", 3, 3}, [](Args& a) -> Op { const double x = a.num(0), n = std::floor(a.num(1)), k = std::floor(a.num(2)); need(x >= 0 && n >= 1 && (k == 1 || k == 2)); return Value::number(k * studentTail(x, n)); }, "s"},
        {{"T.INV", P, "chance, freedom", "The x for a chance in Student's t-distribution", 2, 2}, [](Args& a) -> Op {
            const double p = a.num(0), n = std::floor(a.num(1));
            need(p > 0 && p < 1 && n >= 1);
            const double q = std::min(p, 1 - p), x = q == 0.5 ? 0 : inverse([&](double v) { return studentT(v, n); }, q, -kInf, 0);
            return Value::number(p > 0.5 ? -x : x);
        }, "s"},
        {{"T.INV.2T", P, "chance, freedom", "The x for both ends of Student's t-distribution", 2, 2}, [](Args& a) -> Op {
            const double p = a.num(0), n = std::floor(a.num(1));
            need(p > 0 && p <= 1 && n >= 1);
            return Value::number(p == 1 ? 0 : -inverse([&](double v) { return studentT(v, n); }, p / 2, -kInf, 0));
        }, "s"},
        {{"CHISQ.DIST", P, "x, freedom, cumulative", "The chi-squared distribution", 3, 3}, [](Args& a) -> Op {
            const double x = a.num(0), n = std::floor(a.num(1));
            need(x >= 0 && n >= 1);
            if (a.truth(2)) return Value::number(gammaP(n / 2, x / 2));
            return Value::number(x == 0 ? (n == 2 ? 0.5 : n < 2 ? kInf : 0) : std::exp((n / 2 - 1) * std::log(x) - x / 2 - n / 2 * std::numbers::ln2 - lgam(n / 2)));
        }, "s"},
        {{"CHISQ.DIST.RT", P, "x, freedom", "The upper end of the chi-squared distribution", 2, 2}, [](Args& a) -> Op { const double x = a.num(0), n = std::floor(a.num(1)); need(x >= 0 && n >= 1); return Value::number(gammaP(n / 2, x / 2, true)); }, "s"},
        {{"CHISQ.INV", P, "chance, freedom", "The x for a chance in the chi-squared distribution", 2, 2}, [](Args& a) -> Op { const double p = a.num(0), n = std::floor(a.num(1)); need(p >= 0 && p < 1 && n >= 1); return Value::number(p == 0 ? 0 : inverse([&](double v) { return gammaP(n / 2, v / 2); }, p, 0, kInf)); }, "s"},
        {{"CHISQ.INV.RT", P, "chance, freedom", "The x for the upper end of the chi-squared distribution", 2, 2}, [](Args& a) -> Op { const double p = a.num(0), n = std::floor(a.num(1)); need(p > 0 && p <= 1 && n >= 1); return Value::number(p == 1 ? 0 : inverse([&](double v) { return -gammaP(n / 2, v / 2, true); }, -p, 0, kInf)); }, "s"},
        {{"CHISQ.TEST", P, "actual, expected", "The chance that differences are only luck", 2, 2}, [](Args& a) -> Op {
            const Matrix x = a.ev.grid(a.op(0)), y = a.ev.grid(a.op(1));
            if (x.rows != y.rows || x.cols != y.cols || x.v.size() < 2) stop(Err::NA);
            double s = 0;
            for (size_t i = 0; i < x.v.size(); ++i) if (x.v[i].isNumber() && y.v[i].isNumber()) { if (y.v[i].num() == 0) stop(Err::Div0); const double d = x.v[i].num() - y.v[i].num(); s += d * d / y.v[i].num(); }
            const double df = x.rows > 1 && x.cols > 1 ? double(x.rows - 1) * (x.cols - 1) : double(x.v.size() - 1);
            return Value::number(gammaP(df / 2, s / 2, true));
        }},
        {{"F.DIST", P, "x, freedom1, freedom2, cumulative", "The F distribution", 4, 4}, [](Args& a) -> Op {
            const double x = a.num(0), m = std::floor(a.num(1)), n = std::floor(a.num(2));
            need(x >= 0 && m >= 1 && n >= 1);
            if (a.truth(3)) return Value::number(fisherF(x, m, n));
            return Value::number(x == 0 ? (m == 2 ? 1 : m < 2 ? kInf : 0) : std::exp(lgam((m + n) / 2) - lgam(m / 2) - lgam(n / 2) + m / 2 * std::log(m / n) + (m / 2 - 1) * std::log(x) - (m + n) / 2 * std::log1p(m * x / n)));
        }, "s"},
        {{"F.DIST.RT", P, "x, freedom1, freedom2", "The upper end of the F distribution", 3, 3}, [](Args& a) -> Op { const double x = a.num(0), m = std::floor(a.num(1)), n = std::floor(a.num(2)); need(x >= 0 && m >= 1 && n >= 1); return Value::number(fisherTail(x, m, n)); }, "s"},
        {{"F.INV", P, "chance, freedom1, freedom2", "The x for a chance in the F distribution", 3, 3}, [](Args& a) -> Op { const double p = a.num(0), m = std::floor(a.num(1)), n = std::floor(a.num(2)); need(p >= 0 && p < 1 && m >= 1 && n >= 1); return Value::number(p == 0 ? 0 : inverse([&](double v) { return fisherF(v, m, n); }, p, 0, kInf)); }, "s"},
        {{"F.INV.RT", P, "chance, freedom1, freedom2", "The x for the upper end of the F distribution", 3, 3}, [](Args& a) -> Op { const double p = a.num(0), m = std::floor(a.num(1)), n = std::floor(a.num(2)); need(p > 0 && p <= 1 && m >= 1 && n >= 1); return Value::number(p == 1 ? 0 : inverse([&](double v) { return -fisherTail(v, m, n); }, -p, 0, kInf)); }, "s"},
        {{"F.TEST", P, "range1, range2", "The chance that two lists spread equally", 2, 2}, [](Args& a) -> Op {
            const List x = numberList(a, 0), y = numberList(a, 1);
            const double p = variance(x, true), q = variance(y, true);
            if (p == 0 || q == 0) stop(Err::Div0);
            const double r = fisherF(p / q, double(x.size() - 1), double(y.size() - 1));
            return Value::number(2 * std::min(r, 1 - r));
        }},
        {{"T.TEST", P, "range1, range2, ends, kind", "The chance that two averages are equal. Kind 1 is pairs, 2 equal spread, 3 unequal", 4, 4}, [](Args& a) -> Op {
            const double ends = std::floor(a.num(2)), kind = std::floor(a.num(3));
            need((ends == 1 || ends == 2) && kind >= 1 && kind <= 3);
            double z, df;
            if (kind == 1) {
                List x, y;
                pairLists(a, 0, 1, x, y);
                for (size_t i = 0; i < x.size(); ++i) x[i] -= y[i];
                df = double(x.size()) - 1;
                z = mean(x) / std::sqrt(variance(x, true) / double(x.size()));
            } else {
                const List x = numberList(a, 0), y = numberList(a, 1);
                const double n = double(x.size()), m = double(y.size()), p = variance(x, true), q = variance(y, true);
                if (kind == 2) { df = n + m - 2; z = (mean(x) - mean(y)) / std::sqrt(((n - 1) * p + (m - 1) * q) / df * (1 / n + 1 / m)); }
                else { const double u = p / n, v = q / m; df = (u + v) * (u + v) / (u * u / (n - 1) + v * v / (m - 1)); z = (mean(x) - mean(y)) / std::sqrt(u + v); }
            }
            if (!std::isfinite(z)) stop(Err::Div0);
            return Value::number(ends * studentTail(std::fabs(z), df));
        }},
        {{"Z.TEST", P, "range, mean, [deviation]", "The chance of an average this high", 2, 3}, [](Args& a) -> Op {
            const List v = numberList(a, 0);
            const double x = a.num(1), s = a.given(2) ? a.num(2) : std::sqrt(variance(v, true));
            if (v.empty()) stop(Err::NA);
            if (s <= 0) stop(Err::Div0);
            return Value::number(normal(-(mean(v) - x) / (s / std::sqrt(double(v.size())))));
        }},
        {{"BINOM.DIST", P, "wins, tries, chance, cumulative", "The binomial distribution", 4, 4}, [](Args& a) -> Op { const double k = std::floor(a.num(0)), n = std::floor(a.num(1)), p = prob(a.num(2)); need(k >= 0 && k <= n); return Value::number(a.truth(3) ? binomialSum(k, n, p) : binomial(k, n, p)); }, "s"},
        {{"BINOM.DIST.RANGE", P, "tries, chance, wins, [most_wins]", "The chance of a number of wins", 3, 4}, [](Args& a) -> Op {
            const double n = std::floor(a.num(0)), p = prob(a.num(1)), k = std::floor(a.num(2)), m = std::floor(a.num(3, k));
            need(n >= 0 && k >= 0 && k <= n && m >= k && m <= n);
            return Value::number(m == k ? binomial(k, n, p) : binomialSum(m, n, p) - binomialSum(k - 1, n, p));
        }, "s"},
        {{"BINOM.INV", P, "tries, chance, limit", "The fewest wins that reach a chance", 3, 3}, [](Args& a) -> Op {
            const double n = std::floor(a.num(0)), p = a.num(1), q = a.num(2);
            need(n >= 0 && n < 1e15 && p > 0 && p < 1 && q > 0 && q < 1);
            double lo = 0, hi = n;
            while (lo < hi) { const double m = std::floor((lo + hi) / 2); if (binomialSum(m, n, p) >= q) hi = m; else lo = m + 1; }
            return Value::number(lo);
        }, "s"},
        {{"NEGBINOM.DIST", P, "losses, wins, chance, cumulative", "The negative binomial distribution", 4, 4}, [](Args& a) -> Op {
            const double f = std::floor(a.num(0)), s = std::floor(a.num(1)), p = prob(a.num(2));
            need(f >= 0 && s >= 1 && p > 0);
            return Value::number(a.truth(3) ? betaI(s, f + 1, p) : std::exp(logChoose(f + s - 1, s - 1) + s * std::log(p) + (f > 0 ? f * std::log1p(-p) : 0)));
        }, "s"},
        {{"NEGBINOMDIST", P, "losses, wins, chance", "The negative binomial distribution", 3, 3}, [](Args& a) -> Op {
            const double f = std::floor(a.num(0)), s = std::floor(a.num(1)), p = prob(a.num(2));
            need(f >= 0 && s >= 1 && p > 0);
            return Value::number(std::exp(logChoose(f + s - 1, s - 1) + s * std::log(p) + (f > 0 ? f * std::log1p(-p) : 0)));
        }, "s"},
        {{"HYPGEOM.DIST", P, "wins, drawn, all_wins, all, cumulative", "The hypergeometric distribution", 5, 5}, [](Args& a) -> Op {
            const double k = std::floor(a.num(0)), n = std::floor(a.num(1)), M = std::floor(a.num(2)), N = std::floor(a.num(3));
            need(k >= 0 && n > 0 && M >= 0 && N > 0 && n <= N && M <= N && k <= std::min(n, M));
            double s = 0;
            const double lo = std::max(0.0, n + M - N);
            need(k - lo < 1e6 && N < 1e15);
            for (double i = a.truth(4) ? lo : k; i <= k; ++i) if (i >= lo) s += std::exp(logChoose(M, i) + logChoose(N - M, n - i) - logChoose(N, n));
            return Value::number(s);
        }, "s"},
        {{"HYPGEOMDIST", P, "wins, drawn, all_wins, all", "The hypergeometric distribution", 4, 4}, [](Args& a) -> Op {
            const double k = std::floor(a.num(0)), n = std::floor(a.num(1)), M = std::floor(a.num(2)), N = std::floor(a.num(3));
            need(k >= std::max(0.0, n + M - N) && n > 0 && N > 0 && n <= N && M <= N && k <= std::min(n, M));
            return Value::number(std::exp(logChoose(M, k) + logChoose(N - M, n - k) - logChoose(N, n)));
        }, "s"},
        {{"POISSON.DIST", P, "count, mean, cumulative", "The Poisson distribution", 3, 3}, [](Args& a) -> Op { const double k = std::floor(a.num(0)), m = a.num(1); need(k >= 0 && m >= 0); return Value::number(a.truth(2) ? gammaP(k + 1, m, true) : m == 0 ? k == 0 : std::exp(k * std::log(m) - m - lgam(k + 1))); }, "s"},
        {{"EXPON.DIST", P, "x, rate, cumulative", "The exponential distribution", 3, 3}, [](Args& a) -> Op { const double x = a.num(0), l = a.num(1); need(x >= 0 && l > 0); return Value::number(a.truth(2) ? -std::expm1(-l * x) : l * std::exp(-l * x)); }, "s"},
        {{"GAMMA", P, "number", "The gamma function", 1, 1}, [](Args& a) -> Op { const double x = a.num(0); need(x > 0 || x != std::floor(x)); return Value::number(std::tgamma(x)); }, "s"},
        {{"GAMMALN", P, "number", "The logarithm of the gamma function", 1, 1}, [](Args& a) -> Op { const double x = a.num(0); need(x > 0); return Value::number(lgam(x)); }, "s"},
        {{"GAMMA.DIST", P, "x, alpha, beta, cumulative", "The gamma distribution", 4, 4}, [](Args& a) -> Op {
            const double x = a.num(0), p = a.num(1), b = a.num(2);
            need(x >= 0 && p > 0 && b > 0);
            if (a.truth(3)) return Value::number(gammaP(p, x / b));
            return Value::number(x == 0 ? (p == 1 ? 1 / b : p < 1 ? kInf : 0) : std::exp((p - 1) * std::log(x) - x / b - p * std::log(b) - lgam(p)));
        }, "s"},
        {{"GAMMA.INV", P, "chance, alpha, beta", "The x for a chance in the gamma distribution", 3, 3}, [](Args& a) -> Op { const double p = a.num(0), k = a.num(1), b = a.num(2); need(p >= 0 && p < 1 && k > 0 && b > 0); return Value::number(p == 0 ? 0 : b * inverse([&](double v) { return gammaP(k, v); }, p, 0, kInf)); }, "s"},
        {{"BETA.DIST", P, "x, alpha, beta, cumulative, [low], [high]", "The beta distribution", 4, 6}, [](Args& a) -> Op {
            const double p = a.num(1), q = a.num(2), lo = a.num(4, 0), hi = a.num(5, 1), x = (a.num(0) - lo) / (hi - lo);
            need(p > 0 && q > 0 && hi > lo && x >= 0 && x <= 1);
            if (a.truth(3)) return Value::number(betaI(p, q, x));
            return Value::number(std::exp(lgam(p + q) - lgam(p) - lgam(q)) * std::pow(x, p - 1) * std::pow(1 - x, q - 1) / (hi - lo));
        }, "s"},
        {{"BETADIST", P, "x, alpha, beta, [low], [high]", "The beta distribution, cumulative", 3, 5}, [](Args& a) -> Op {
            const double p = a.num(1), q = a.num(2), lo = a.num(3, 0), hi = a.num(4, 1), x = (a.num(0) - lo) / (hi - lo);
            need(p > 0 && q > 0 && hi > lo && x >= 0 && x <= 1);
            return Value::number(betaI(p, q, x));
        }, "s"},
        {{"BETA.INV", P, "chance, alpha, beta, [low], [high]", "The x for a chance in the beta distribution", 3, 5}, [](Args& a) -> Op {
            const double c = a.num(0), p = a.num(1), q = a.num(2), lo = a.num(3, 0), hi = a.num(4, 1);
            need(c > 0 && c < 1 && p > 0 && q > 0 && hi > lo);
            return Value::number(lo + (hi - lo) * inverse([&](double v) { return betaI(p, q, v); }, c, 0, 1));
        }, "s"},
        {{"LOGNORM.DIST", P, "x, mean, deviation, cumulative", "The lognormal distribution", 4, 4}, [](Args& a) -> Op { const double x = a.num(0), m = a.num(1), s = a.num(2); need(x > 0 && s > 0); const double z = (std::log(x) - m) / s; return Value::number(a.truth(3) ? normal(z) : normalDensity(z) / (s * x)); }, "s"},
        {{"LOGNORMDIST", P, "x, mean, deviation", "The lognormal distribution, cumulative", 3, 3}, [](Args& a) -> Op { const double x = a.num(0), m = a.num(1), s = a.num(2); need(x > 0 && s > 0); return Value::number(normal((std::log(x) - m) / s)); }, "s"},
        {{"LOGNORM.INV", P, "chance, mean, deviation", "The x for a chance in the lognormal distribution", 3, 3}, [](Args& a) -> Op { const double p = a.num(0), m = a.num(1), s = a.num(2); need(s > 0); return Value::number(std::exp(m + s * normalInverse(p))); }, "s"},
        {{"WEIBULL.DIST", P, "x, alpha, beta, cumulative", "The Weibull distribution", 4, 4}, [](Args& a) -> Op { const double x = a.num(0), k = a.num(1), b = a.num(2); need(x >= 0 && k > 0 && b > 0); const double z = std::pow(x / b, k); return Value::number(a.truth(3) ? -std::expm1(-z) : k / b * std::pow(x / b, k - 1) * std::exp(-z)); }, "s"},
        {{"CONFIDENCE", P, "alpha, deviation, count", "The margin around an average, with the normal distribution", 3, 3}, [](Args& a) -> Op { const double p = a.num(0), s = a.num(1), n = std::floor(a.num(2)); need(p > 0 && p < 1 && s > 0 && n >= 1); return Value::number(-normalInverse(p / 2) * s / std::sqrt(n)); }, "s"},
        {{"CONFIDENCE.T", P, "alpha, deviation, count", "The margin around an average, with Student's t-distribution", 3, 3}, [](Args& a) -> Op {
            const double p = a.num(0), s = a.num(1), n = std::floor(a.num(2));
            need(p > 0 && p < 1 && s > 0 && n >= 1);
            if (n == 1) stop(Err::Div0);
            return Value::number(-inverse([&](double v) { return studentT(v, n - 1); }, p / 2, -kInf, 0) * s / std::sqrt(n));
        }, "s"},
    };
    t.insert(t.end(), more.begin(), more.end());
    alias(t, {{"STDEV.S", "STDEV"}, {"STDEV.P", "STDEVP"}, {"VAR.S", "VAR"}, {"VAR.P", "VARP"}, {"MODE.SNGL", "MODE"}, {"RANK.EQ", "RANK"}, {"PERCENTILE.INC", "PERCENTILE"}, {"QUARTILE.INC", "QUARTILE"},
              {"PERCENTRANK.INC", "PERCENTRANK"}, {"PEARSON", "CORREL"}, {"COVARIANCE.P", "COVAR"}, {"FORECAST.LINEAR", "FORECAST"}, {"NORMDIST", "NORM.DIST"}, {"NORMINV", "NORM.INV"}, {"NORMSINV", "NORM.S.INV"},
              {"TINV", "T.INV.2T"}, {"CHIDIST", "CHISQ.DIST.RT"}, {"CHIINV", "CHISQ.INV.RT"}, {"CHITEST", "CHISQ.TEST"}, {"FDIST", "F.DIST.RT"}, {"FINV", "F.INV.RT"}, {"FTEST", "F.TEST"}, {"TTEST", "T.TEST"}, {"ZTEST", "Z.TEST"},
              {"BINOMDIST", "BINOM.DIST"}, {"CRITBINOM", "BINOM.INV"}, {"POISSON", "POISSON.DIST"}, {"EXPONDIST", "EXPON.DIST"}, {"GAMMALN.PRECISE", "GAMMALN"}, {"GAMMADIST", "GAMMA.DIST"}, {"GAMMAINV", "GAMMA.INV"},
              {"BETAINV", "BETA.INV"}, {"LOGINV", "LOGNORM.INV"}, {"WEIBULL", "WEIBULL.DIST"}, {"CONFIDENCE.NORM", "CONFIDENCE"}});
}

}  // namespace cells::ev
