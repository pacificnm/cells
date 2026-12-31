// Loans, savings, investments, depreciation and bonds.
#include <functional>

#include "evalcore.h"

namespace cells::ev {

double yearShare(double s, double e, int basis);  // fn_dates.cpp
int days360(const Ymd& p, const Ymd& q, bool europe);

static void need(bool ok) { if (!ok) stop(Err::Num); }

static double growth(double r, double n) { return std::pow(1 + r, n); }
static double pmt(double r, double n, double pv, double fv, bool start) {
    need(n != 0);
    if (r == 0) return -(pv + fv) / n;
    need(r > -1);
    const double k = std::expm1(n * std::log1p(r));
    return -(pv * (k + 1) + fv) * r / (k * (start ? 1 + r : 1));
}
static double fv(double r, double n, double p, double pv, bool start) {
    if (r == 0) return -(pv + p * n);
    const double k = r > -1 ? std::expm1(n * std::log1p(r)) : growth(r, n) - 1;
    return -(pv * (k + 1) + p * (start ? 1 + r : 1) * k / r);
}
static double interest(double r, double per, double n, double pv, double end, bool start) {
    need(per >= 1 && per <= n);
    if (start && per == 1) return 0;
    const double p = pmt(r, n, pv, end, start);
    const double i = fv(r, per - 1 - start, p, start ? pv + p : pv, false) * r;
    return i;
}

// Where f crosses zero, starting near a guess. Newton's method first, then a search for a place
// where the sign changes.
static double root(const std::function<double(double)>& f, double guess, double low, double scale) {
    double x = guess;
    for (int i = 0; i < 60; ++i) {
        const double y = f(x), h = std::max(1e-7, std::fabs(x) * 1e-7), d = (f(x + h) - f(x - h)) / (2 * h);
        if (!std::isfinite(y) || !std::isfinite(d) || d == 0) break;
        if (y == 0) return x;
        double n = x - y / d;
        if (n <= low) n = (x + low) / 2;
        if (std::fabs(n - x) <= 1e-14 * std::max(1.0, std::fabs(n))) return n;
        x = n;
        if (std::fabs(x) > 1e10) break;
        if (i == 59 && std::fabs(f(x)) <= 1e-8 * scale) return x;
    }
    double best = HUGE_VAL, a = 0, b = 0, last = low + 1e-9, fl = f(last);
    for (int i = 1; i <= 400; ++i) {
        const double z = low + std::pow(10, -6 + i * 0.03), fz = f(z);
        if (std::isfinite(fl) && std::isfinite(fz) && (fl < 0) != (fz < 0) && std::fabs(z - guess) < best) { best = std::fabs(z - guess); a = last; b = z; }
        last = z; fl = fz;
    }
    need(std::isfinite(best));
    const bool neg = f(a) < 0;
    for (int i = 0; i < 200; ++i) { const double m = (a + b) / 2; if (m == a || m == b) break; ((f(m) < 0) == neg ? a : b) = m; }
    return (a + b) / 2;
}
static bool twoSigns(const std::vector<double>& v) {
    return std::any_of(v.begin(), v.end(), [](double x) { return x > 0; }) && std::any_of(v.begin(), v.end(), [](double x) { return x < 0; });
}
static double sizeOf(const std::vector<double>& v) { double s = 0; for (double x : v) s += std::fabs(x); return s; }

static double ddb(double cost, double salvage, double life, double period, double factor) {
    double r = factor / life, old;
    if (r >= 1) { r = 1; old = period == 1 ? cost : 0; } else old = cost * std::pow(1 - r, period - 1);
    const double now = cost * std::pow(1 - r, period);
    return std::max(0.0, now < salvage ? old - salvage : old - now);
}
// Declining balance that changes to a straight line when that is more.
static double switched(double cost, double salvage, double life, double left, double period, double factor) {
    double sum = 0, rest = cost - salvage, line = 0;
    const double end = std::ceil(period);
    bool straight = false;
    for (double i = 1; i <= end; ++i) {
        double x;
        if (!straight) {
            const double d = ddb(cost, salvage, life, i, factor);
            line = rest / (left - (i - 1));
            if (line > d) { x = line; straight = true; } else { x = d; rest -= d; }
        } else x = line;
        if (i == end) x *= period + 1 - end;
        sum += x;
    }
    return sum;
}
static Op vdb(Args& a) {
    double cost = a.num(0);
    const double salvage = a.num(1), life = a.num(2), s = a.num(3), e = a.num(4), f = a.num(5, 2);
    need(s >= 0 && e >= s && e <= life && cost >= 0 && salvage <= cost && f > 0 && life > 0 && life <= 1e5);
    const double is = std::floor(s), ie = std::ceil(e);
    double sum = 0;
    if (a.truth(6, false)) {
        for (double i = is + 1; i <= ie; ++i) {
            double x = ddb(cost, salvage, life, i, f);
            if (i == is + 1) x *= std::min(e, is + 1) - s;
            else if (i == ie) x *= e + 1 - ie;
            sum += x;
        }
        return Value::number(sum);
    }
    double part = 0;
    if (s > is) part += (s - is) * switched(cost - switched(cost, salvage, life, life, is, f), salvage, life, life - is, 1, f);
    if (e < ie) part += (ie - e) * switched(cost - switched(cost, salvage, life, life, ie - 1, f), salvage, life, life - (ie - 1), 1, f);
    cost -= switched(cost, salvage, life, life, is, f);
    return Value::number(switched(cost, salvage, life, life - is, ie - is, f) - part);
}

// ---- bonds ----

struct Bond { double prev, next, settle, end; double count; int per, basis; };
static double coupon(double maturity, int months) {
    const Ymd m = dateFromSerial(maturity);
    return addMonths(maturity, months, m.d == daysInMonth(m.y, m.m));
}
static Bond bond(double settle, double maturity, int per, int basis) {
    settle = serialArg(settle); maturity = serialArg(maturity);
    need(settle < maturity && (per == 1 || per == 2 || per == 4) && basis >= 0 && basis <= 4);
    const Ymd s = dateFromSerial(settle), m = dateFromSerial(maturity);
    int k = ((m.y - s.y) * 12 + m.m - s.m) / (12 / per) + 1;
    while (k > 0 && coupon(maturity, -(k - 1) * 12 / per) <= settle) --k;
    while (coupon(maturity, -k * 12 / per) > settle) ++k;
    return {coupon(maturity, -k * 12 / per), coupon(maturity, -(k - 1) * 12 / per), settle, maturity, double(k), per, basis};
}
static double between(double s, double e, int basis) { return basis == 0 || basis == 4 ? days360(dateFromSerial(s), dateFromSerial(e), basis == 4) : e - s; }
static double periodDays(const Bond& b) { return b.basis == 1 ? b.next - b.prev : (b.basis == 3 ? 365.0 : 360.0) / b.per; }
static double daysBefore(const Bond& b) { return between(b.prev, b.settle, b.basis); }
static double daysAfter(const Bond& b) { return b.basis == 0 || b.basis == 4 ? periodDays(b) - daysBefore(b) : b.next - b.settle; }

static double price(const Bond& b, double rate, double yield, double redeem) {
    const double E = periodDays(b), d = daysAfter(b) / E, A = daysBefore(b) / E, c = 100 * rate / b.per, y = yield / b.per;
    if (b.count == 1) return (redeem + c) / (1 + d * y) - A * c;
    double p = redeem / std::pow(1 + y, b.count - 1 + d);
    for (double k = 0; k < b.count; ++k) p += c / std::pow(1 + y, k + d);
    return p - A * c;
}
static double duration(const Bond& b, double rate, double yield) {
    const double d = daysAfter(b) / periodDays(b), c = 100 * rate / b.per, y = 1 + yield / b.per;
    double p = 0, s = 0;
    for (double k = 0; k < b.count; ++k) {
        const double t = k + d, x = (c + (k == b.count - 1 ? 100 : 0)) / std::pow(y, t);
        p += x; s += x * t;
    }
    return s / p / b.per;
}
struct Term { double s, e, share; };
static Term term(Args& a, int basis) {
    const double s = serialArg(a.num(0)), e = serialArg(a.num(1));
    need(s < e);
    return {s, e, yearShare(s, e, a.whole(basis, 0))};
}
static double bill(Args& a) {
    const double s = serialArg(a.num(0)), e = serialArg(a.num(1));
    need(s < e && e <= addMonths(s, 12, false));
    return e - s;
}
static Op accrued(Args& a) {
    const double issue = serialArg(a.num(0)), first = serialArg(a.num(1)), settle = serialArg(a.num(2)), rate = a.num(3), par = a.num(4, 1000);
    const int per = a.whole(5), basis = a.whole(6, 0);
    need(rate > 0 && par > 0 && (per == 1 || per == 2 || per == 4) && basis >= 0 && basis <= 4 && issue < settle);
    const double from = a.truth(7, true) || settle <= first ? issue : first;
    double sum = 0;
    int k = 0;
    while (coupon(first, k * 12 / per) < settle) ++k;
    for (;; --k) {
        const double lo = coupon(first, (k - 1) * 12 / per), hi = coupon(first, k * 12 / per);
        const double s = std::max(lo, from), e = std::min(hi, settle);
        if (e > s) sum += between(s, e, basis) / (basis == 1 ? hi - lo : (basis == 3 ? 365.0 : 360.0) / per);
        if (lo <= from) break;
    }
    return Value::number(par * rate / per * sum);
}

void addMoney(Entries& t) {
    static const char *M = "Money", *B = "Bonds";
    const Entries more = {
        {{"PMT", M, "rate, count, loan, [left_at_end], [at_start]", "The payment each time for a loan", 3, 5}, [](Args& a) -> Op { return Value::number(pmt(a.num(0), a.num(1), a.num(2), a.num(3, 0), a.num(4, 0) != 0)); }, "s"},
        {{"IPMT", M, "rate, which, count, loan, [left_at_end], [at_start]", "The interest part of one payment", 4, 6}, [](Args& a) -> Op { return Value::number(interest(a.num(0), a.num(1), a.num(2), a.num(3), a.num(4, 0), a.num(5, 0) != 0)); }, "s"},
        {{"PPMT", M, "rate, which, count, loan, [left_at_end], [at_start]", "The part of one payment that pays off the loan", 4, 6}, [](Args& a) -> Op {
            const double r = a.num(0), n = a.num(2), pv = a.num(3), end = a.num(4, 0);
            const bool st = a.num(5, 0) != 0;
            return Value::number(pmt(r, n, pv, end, st) - interest(r, a.num(1), n, pv, end, st));
        }, "s"},
        {{"PV", M, "rate, count, payment, [left_at_end], [at_start]", "What later payments are worth now", 3, 5}, [](Args& a) -> Op {
            const double r = a.num(0), n = a.num(1), p = a.num(2), end = a.num(3, 0);
            if (r == 0) return Value::number(-(end + p * n));
            const double k = growth(r, n);
            return Value::number(-(end + p * (a.num(4, 0) != 0 ? 1 + r : 1) * (k - 1) / r) / k);
        }, "s"},
        {{"FV", M, "rate, count, payment, [start_amount], [at_start]", "What savings grow to", 3, 5}, [](Args& a) -> Op { return Value::number(fv(a.num(0), a.num(1), a.num(2), a.num(3, 0), a.num(4, 0) != 0)); }, "s"},
        {{"NPER", M, "rate, payment, loan, [left_at_end], [at_start]", "How many payments it takes", 3, 5}, [](Args& a) -> Op {
            const double r = a.num(0), pv = a.num(2), end = a.num(3, 0), p = a.num(1);
            if (r == 0) { need(p != 0); return Value::number(-(pv + end) / p); }
            const double q = p * (a.num(4, 0) != 0 ? 1 + r : 1), x = (q - end * r) / (q + pv * r);
            need(x > 0 && r > -1);
            return Value::number(std::log(x) / std::log1p(r));
        }, "s"},
        {{"RATE", M, "count, payment, loan, [left_at_end], [at_start], [guess]", "The interest rate for each payment", 3, 6}, [](Args& a) -> Op {
            const double n = a.num(0), p = a.num(1), pv = a.num(2), end = a.num(3, 0), g = a.num(5, 0.1);
            const bool st = a.num(4, 0) != 0;
            need(n > 0 && g > -1);
            const double r = root([&](double x) { return std::fabs(x) < 1e-12 ? pv + p * n + end : -fv(x, n, p, pv, st) + end; }, g, -1, std::fabs(pv) + std::fabs(p * n) + std::fabs(end));
            return Value::number(std::fabs(r) < 1e-14 ? 0 : r);
        }, "s"},
        {{"NPV", M, "rate, amount1, …", "What a list of later amounts is worth now", 2, -1}, [](Args& a) -> Op {
            const double r = a.num(0);
            if (r == -1) stop(Err::Div0);
            double s = 0, k = 1;
            numbers(a, [&](double x) { s += x / (k *= 1 + r); }, 1);
            return Value::number(s);
        }, "s-"},
        {{"IRR", M, "amounts, [guess]", "The yearly return of a list of amounts", 1, 2}, [](Args& a) -> Op {
            const auto v = numberList(a, 0);
            need(twoSigns(v));
            return Value::number(root([&](double r) { double s = 0; for (size_t i = v.size(); i-- > 0;) s = s / (1 + r) + v[i]; return s; }, a.num(1, 0.1), -1, sizeOf(v)));
        }, "-s"},
        {{"MIRR", M, "amounts, loan_rate, invest_rate", "The return when gains are invested again", 3, 3}, [](Args& a) -> Op {
            const auto v = numberList(a, 0);
            const double f = a.num(1), r = a.num(2), n = double(v.size());
            if (!twoSigns(v)) stop(Err::Div0);
            double up = 0, down = 0;
            for (size_t i = 0; i < v.size(); ++i) { if (v[i] > 0) up += v[i] / growth(r, double(i)); else down += v[i] / growth(f, double(i)); }
            return Value::number(std::pow(-up * growth(r, n - 1) / down, 1 / (n - 1)) - 1);
        }},
        {{"XNPV", M, "rate, amounts, dates", "NPV for amounts on any dates", 3, 3}, [](Args& a) -> Op {
            const double r = a.num(0);
            const auto v = numberList(a, 1), d = numberList(a, 2);
            need(v.size() == d.size() && !v.empty() && r > -1);
            double s = 0;
            for (size_t i = 0; i < v.size(); ++i) { need(std::floor(d[i]) >= std::floor(d[0])); s += v[i] / growth(r, (std::floor(d[i]) - std::floor(d[0])) / 365); }
            return Value::number(s);
        }, "s-"},
        {{"XIRR", M, "amounts, dates, [guess]", "The yearly return for amounts on any dates", 2, 3}, [](Args& a) -> Op {
            const auto v = numberList(a, 0), d = numberList(a, 1);
            need(v.size() == d.size() && twoSigns(v));
            for (double x : d) need(std::floor(x) >= std::floor(d[0]));
            return Value::number(root([&](double r) { double s = 0; for (size_t i = 0; i < v.size(); ++i) s += v[i] / growth(r, (std::floor(d[i]) - std::floor(d[0])) / 365); return s; }, a.num(2, 0.1), -1, sizeOf(v)));
        }, "--s"},
        {{"CUMIPMT", M, "rate, count, loan, first, last, at_start", "The interest over several payments", 6, 6}, [](Args& a) -> Op {
            const double r = a.num(0), n = a.num(1), pv = a.num(2), s = std::ceil(a.num(3)), e = std::floor(a.num(4)), k = a.num(5);
            need(r > 0 && n > 0 && pv > 0 && s >= 1 && e >= s && e <= n && (k == 0 || k == 1) && e < 1e6);
            double x = 0;
            for (double i = s; i <= e; ++i) x += interest(r, i, n, pv, 0, k != 0);
            return Value::number(x);
        }, "s"},
        {{"CUMPRINC", M, "rate, count, loan, first, last, at_start", "How much of a loan several payments pay off", 6, 6}, [](Args& a) -> Op {
            const double r = a.num(0), n = a.num(1), pv = a.num(2), s = std::ceil(a.num(3)), e = std::floor(a.num(4)), k = a.num(5);
            need(r > 0 && n > 0 && pv > 0 && s >= 1 && e >= s && e <= n && (k == 0 || k == 1) && e < 1e6);
            const double p = pmt(r, n, pv, 0, k != 0);
            double x = 0;
            for (double i = s; i <= e; ++i) x += p - interest(r, i, n, pv, 0, k != 0);
            return Value::number(x);
        }, "s"},
        {{"ISPMT", M, "rate, which, count, loan", "The interest when the same amount is paid off each time", 4, 4}, [](Args& a) -> Op { const double n = a.num(2); if (n == 0) stop(Err::Div0); return Value::number(a.num(3) * a.num(0) * (a.num(1) / n - 1)); }, "s"},
        {{"EFFECT", M, "rate, times", "The real yearly rate", 2, 2}, [](Args& a) -> Op { const double r = a.num(0), n = std::floor(a.num(1)); need(r > 0 && n >= 1); return Value::number(std::expm1(n * std::log1p(r / n))); }, "s"},
        {{"NOMINAL", M, "real_rate, times", "The yearly rate before compounding", 2, 2}, [](Args& a) -> Op { const double r = a.num(0), n = std::floor(a.num(1)); need(r > 0 && n >= 1); return Value::number(n * std::expm1(std::log1p(r) / n)); }, "s"},
        {{"RRI", M, "count, start, end", "The rate that grows one amount to another", 3, 3}, [](Args& a) -> Op { const double n = a.num(0), p = a.num(1), f = a.num(2); need(n > 0 && p != 0); return Value::number(std::pow(f / p, 1 / n) - 1); }, "s"},
        {{"PDURATION", M, "rate, start, end", "How long one amount takes to grow to another", 3, 3}, [](Args& a) -> Op { const double r = a.num(0), p = a.num(1), f = a.num(2); need(r > 0 && p > 0 && f > 0); return Value::number(std::log(f / p) / std::log1p(r)); }, "s"},
        {{"FVSCHEDULE", M, "amount, rates", "What an amount grows to as rates change", 2, 2}, [](Args& a) -> Op {
            double p = a.num(0);
            a.ev.each(a.op(1), [&](int, int, const Value& v) { p *= 1 + toNum(v); });
            return Value::number(p);
        }, "s-"},
        {{"DOLLARDE", M, "price, fraction", "Reads a price written in fractions, such as 1.02 for 1 2/16", 2, 2}, [](Args& a) -> Op {
            const double x = a.num(0), f = std::floor(a.num(1));
            need(f >= 0);
            if (f == 0) stop(Err::Div0);
            return Value::number(std::trunc(x) + (x - std::trunc(x)) * std::pow(10, std::ceil(std::log10(f))) / f);
        }, "s"},
        {{"DOLLARFR", M, "price, fraction", "Writes a price in fractions", 2, 2}, [](Args& a) -> Op {
            const double x = a.num(0), f = std::floor(a.num(1));
            need(f >= 0);
            if (f == 0) stop(Err::Div0);
            return Value::number(std::trunc(x) + (x - std::trunc(x)) * f / std::pow(10, std::ceil(std::log10(f))));
        }, "s"},
        {{"SLN", M, "cost, left_at_end, life", "What something loses each year, evenly", 3, 3}, [](Args& a) -> Op { const double n = a.num(2); if (n == 0) stop(Err::Div0); return Value::number((a.num(0) - a.num(1)) / n); }, "s"},
        {{"SYD", M, "cost, left_at_end, life, year", "What something loses in a year, more at first", 4, 4}, [](Args& a) -> Op { const double n = a.num(2), k = a.num(3); need(n > 0 && k >= 1 && k <= n); return Value::number((a.num(0) - a.num(1)) * (n - k + 1) * 2 / (n * (n + 1))); }, "s"},
        {{"DB", M, "cost, left_at_end, life, year, [months]", "What something loses in a year, at a fixed rate", 4, 5}, [](Args& a) -> Op {
            const double cost = a.num(0), salvage = a.num(1), life = a.num(2), k = std::floor(a.num(3)), m = std::floor(a.num(4, 12));
            need(cost >= 0 && salvage >= 0 && life > 0 && k >= 1 && m >= 1 && m <= 12 && k <= life + (m < 12) && k < 1e6);
            if (cost == 0) return Value::number(0);
            const double r = roundTo(1 - std::pow(salvage / cost, 1 / life), 3, 0);
            double lost = 0, x = 0;
            for (double i = 1; i <= k; ++i) {
                x = i == 1 ? cost * r * m / 12 : i > life ? (cost - lost) * r * (12 - m) / 12 : (cost - lost) * r;
                lost += x;
            }
            return Value::number(x);
        }, "s"},
        {{"DDB", M, "cost, left_at_end, life, year, [factor]", "What something loses in a year, at double speed", 4, 5}, [](Args& a) -> Op {
            const double cost = a.num(0), salvage = a.num(1), life = a.num(2), k = a.num(3), f = a.num(4, 2);
            need(cost >= 0 && salvage >= 0 && life > 0 && k >= 1 && k <= life && f > 0);
            return Value::number(ddb(cost, salvage, life, k, f));
        }, "s"},
        {{"VDB", M, "cost, left_at_end, life, from, to, [factor], [no_switch]", "What something loses between two times", 5, 7}, vdb, "s"},

        {{"DISC", B, "settlement, maturity, price, redemption, [basis]", "The discount rate", 4, 5}, [](Args& a) -> Op { const Term b = term(a, 4); const double p = a.num(2), r = a.num(3); need(p > 0 && r > 0); return Value::number((1 - p / r) / b.share); }, "s"},
        {{"INTRATE", B, "settlement, maturity, invested, redemption, [basis]", "The interest rate when fully invested", 4, 5}, [](Args& a) -> Op { const Term b = term(a, 4); const double p = a.num(2), r = a.num(3); need(p > 0 && r > 0); return Value::number((r / p - 1) / b.share); }, "s"},
        {{"RECEIVED", B, "settlement, maturity, invested, discount, [basis]", "What is paid out at the end", 4, 5}, [](Args& a) -> Op { const Term b = term(a, 4); const double p = a.num(2), d = a.num(3), k = 1 - d * b.share; need(p > 0 && d > 0 && k > 0); return Value::number(p / k); }, "s"},
        {{"PRICEDISC", B, "settlement, maturity, discount, redemption, [basis]", "The price of a discounted bond", 4, 5}, [](Args& a) -> Op { const Term b = term(a, 4); const double d = a.num(2), r = a.num(3); need(d > 0 && r > 0); return Value::number(r * (1 - d * b.share)); }, "s"},
        {{"YIELDDISC", B, "settlement, maturity, price, redemption, [basis]", "The yearly yield of a discounted bond", 4, 5}, [](Args& a) -> Op { const Term b = term(a, 4); const double p = a.num(2), r = a.num(3); need(p > 0 && r > 0); return Value::number((r / p - 1) / b.share); }, "s"},
        {{"PRICEMAT", B, "settlement, maturity, issue, rate, yield, [basis]", "The price of a bond that pays interest at the end", 5, 6}, [](Args& a) -> Op {
            const Term b = term(a, 5);
            const double i = serialArg(a.num(2)), r = a.num(3), y = a.num(4);
            const int k = a.whole(5, 0);
            need(r >= 0 && y >= 0 && i <= b.s);
            return Value::number((1 + yearShare(i, b.e, k) * r) * 100 / (1 + b.share * y) - yearShare(i, b.s, k) * r * 100);
        }, "s"},
        {{"YIELDMAT", B, "settlement, maturity, issue, rate, price, [basis]", "The yield of a bond that pays interest at the end", 5, 6}, [](Args& a) -> Op {
            const Term b = term(a, 5);
            const double i = serialArg(a.num(2)), r = a.num(3), p = a.num(4);
            const int k = a.whole(5, 0);
            need(r >= 0 && p > 0 && i <= b.s);
            return Value::number(((1 + yearShare(i, b.e, k) * r) / (p / 100 + yearShare(i, b.s, k) * r) - 1) / b.share);
        }, "s"},
        {{"TBILLPRICE", B, "settlement, maturity, discount", "The price of a Treasury bill", 3, 3}, [](Args& a) -> Op { const double n = bill(a), d = a.num(2), p = 100 * (1 - d * n / 360); need(d > 0 && p > 0); return Value::number(p); }, "s"},
        {{"TBILLYIELD", B, "settlement, maturity, price", "The yield of a Treasury bill", 3, 3}, [](Args& a) -> Op { const double n = bill(a), p = a.num(2); need(p > 0); return Value::number((100 - p) / p * 360 / n); }, "s"},
        {{"TBILLEQ", B, "settlement, maturity, discount", "A Treasury bill's yield, as a bond's", 3, 3}, [](Args& a) -> Op {
            const double n = bill(a), d = a.num(2);
            need(d > 0 && d * n < 360);
            if (n <= 182) return Value::number(365 * d / (360 - d * n));
            const double p = 1 - d * n / 360, y = n == 366 ? 366 : 365, h = n / y;
            return Value::number((-2 * h + 2 * std::sqrt(h * h - (2 * h - 1) * (1 - 1 / p))) / (2 * h - 1));
        }, "s"},
        {{"ACCRINT", B, "issue, first_interest, settlement, rate, par, times, [basis], [from_issue]", "Interest that has built up", 6, 8}, accrued, "s"},
        {{"ACCRINTM", B, "issue, settlement, rate, par, [basis]", "Interest that has built up, paid at the end", 4, 5}, [](Args& a) -> Op { const Term b = term(a, 4); const double r = a.num(2), p = a.num(3, 1000); need(r > 0 && p > 0); return Value::number(p * r * b.share); }, "s"},
        {{"COUPPCD", B, "settlement, maturity, times, [basis]", "The last interest date before settlement", 3, 4}, [](Args& a) -> Op { return Value::number(bond(a.num(0), a.num(1), a.whole(2), a.whole(3, 0)).prev); }, "s"},
        {{"COUPNCD", B, "settlement, maturity, times, [basis]", "The next interest date after settlement", 3, 4}, [](Args& a) -> Op { return Value::number(bond(a.num(0), a.num(1), a.whole(2), a.whole(3, 0)).next); }, "s"},
        {{"COUPNUM", B, "settlement, maturity, times, [basis]", "How many interest payments are left", 3, 4}, [](Args& a) -> Op { return Value::number(bond(a.num(0), a.num(1), a.whole(2), a.whole(3, 0)).count); }, "s"},
        {{"COUPDAYBS", B, "settlement, maturity, times, [basis]", "Days since the last interest date", 3, 4}, [](Args& a) -> Op { return Value::number(daysBefore(bond(a.num(0), a.num(1), a.whole(2), a.whole(3, 0)))); }, "s"},
        {{"COUPDAYS", B, "settlement, maturity, times, [basis]", "Days between interest dates", 3, 4}, [](Args& a) -> Op { return Value::number(periodDays(bond(a.num(0), a.num(1), a.whole(2), a.whole(3, 0)))); }, "s"},
        {{"COUPDAYSNC", B, "settlement, maturity, times, [basis]", "Days until the next interest date", 3, 4}, [](Args& a) -> Op { return Value::number(daysAfter(bond(a.num(0), a.num(1), a.whole(2), a.whole(3, 0)))); }, "s"},
        {{"PRICE", B, "settlement, maturity, rate, yield, redemption, times, [basis]", "The price of a bond", 6, 7}, [](Args& a) -> Op {
            const Bond b = bond(a.num(0), a.num(1), a.whole(5), a.whole(6, 0));
            const double r = a.num(2), y = a.num(3), m = a.num(4);
            need(r >= 0 && y >= 0 && m > 0);
            return Value::number(price(b, r, y, m));
        }, "s"},
        {{"YIELD", B, "settlement, maturity, rate, price, redemption, times, [basis]", "The yield of a bond", 6, 7}, [](Args& a) -> Op {
            const Bond b = bond(a.num(0), a.num(1), a.whole(5), a.whole(6, 0));
            const double r = a.num(2), p = a.num(3), m = a.num(4);
            need(r >= 0 && p > 0 && m > 0);
            if (b.count == 1) {
                const double E = periodDays(b), A = daysBefore(b) / E, c = r / b.per;
                return Value::number((m / 100 + c - (p / 100 + A * c)) / (p / 100 + A * c) * b.per * E / daysAfter(b));
            }
            return Value::number(root([&](double y) { return price(b, r, y, m) - p; }, std::max(r, 0.01), -double(b.per), 100));
        }, "s"},
        {{"DURATION", B, "settlement, maturity, rate, yield, times, [basis]", "The average time until a bond pays", 5, 6}, [](Args& a) -> Op {
            const Bond b = bond(a.num(0), a.num(1), a.whole(4), a.whole(5, 0));
            const double r = a.num(2), y = a.num(3);
            need(r >= 0 && y >= 0);
            return Value::number(duration(b, r, y));
        }, "s"},
        {{"MDURATION", B, "settlement, maturity, rate, yield, times, [basis]", "How a bond's price moves with its yield", 5, 6}, [](Args& a) -> Op {
            const Bond b = bond(a.num(0), a.num(1), a.whole(4), a.whole(5, 0));
            const double r = a.num(2), y = a.num(3);
            need(r >= 0 && y >= 0);
            return Value::number(duration(b, r, y) / (1 + y / b.per));
        }, "s"},
    };
    t.insert(t.end(), more.begin(), more.end());
}

}  // namespace cells::ev
