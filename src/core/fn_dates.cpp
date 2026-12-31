// Dates and times beyond the basic ones in eval.cpp.
#include <set>

#include "evalcore.h"

namespace cells::ev {

static int second(double s) {  // seconds into the day, rounded
    if (s < 0 || s >= 2958466) stop(Err::Num);
    return int(std::fmod(std::floor((s - std::floor(s)) * 86400 + 0.5), 86400));
}
int days360(const Ymd& p, const Ymd& q, bool europe) {
    int d1 = p.d, d2 = q.d;
    if (europe) { d1 = std::min(d1, 30); d2 = std::min(d2, 30); }
    else {
        const bool end = p.m == 2 && d1 == daysInMonth(p.y, 2);
        if (end && q.m == 2 && d2 == daysInMonth(q.y, 2)) d2 = 30;
        if (end) d1 = 30;
        if (d2 == 31 && d1 >= 30) d2 = 30;
        if (d1 == 31) d1 = 30;
    }
    return (q.y - p.y) * 360 + (q.m - p.m) * 30 + d2 - d1;
}
static bool leap(int y) { return daysInMonth(y, 2) == 29 && y != 1900; }
// The share of a year between two dates, counted in one of Excel's five ways.
double yearShare(double s, double e, int basis) {
    if (basis < 0 || basis > 4) stop(Err::Num);
    s = std::floor(s); e = std::floor(e);
    if (s > e) std::swap(s, e);
    const Ymd p = dateFromSerial(s), q = dateFromSerial(e);
    if (basis == 0 || basis == 4) return days360(p, q, basis == 4) / 360.0;
    if (basis == 2) return (e - s) / 360;
    if (basis == 3) return (e - s) / 365;
    if (s == e) return 0;
    if (p.y == q.y || (q.y == p.y + 1 && (q.m < p.m || (q.m == p.m && q.d <= p.d)))) {
        bool feb = false;
        if (p.y == q.y) feb = leap(p.y);
        else feb = (leap(p.y) && serialFromDate(p.y, 2, 29) >= s) || (leap(q.y) && serialFromDate(q.y, 2, 29) <= e);
        return (e - s) / (feb ? 366 : 365);
    }
    double days = 0;
    for (int y = p.y; y <= q.y; ++y) days += leap(y) ? 366 : 365;
    return (e - s) / (days / (q.y - p.y + 1));
}
static int isoWeek(double s) {
    const int w = (weekdayOf(s) + 5) % 7;  // 0 = Monday
    const double thursday = s - w + 3;
    const Ymd d = dateFromSerial(std::max(thursday, 0.0));
    return int((thursday - serialFromDate(d.y, 1, 1)) / 7) + 1;
}

struct Week { bool off[7]; };  // Monday first
static Week weekend(Args& a, int i) {
    Week w{{false, false, false, false, false, true, true}};
    if (!a.given(i)) return w;
    const Value v = a.val(i);
    if (v.isText()) {
        if (v.str().size() != 7) stop(Err::Value);
        for (int k = 0; k < 7; ++k) { if (v.str()[k] != '0' && v.str()[k] != '1') stop(Err::Value); w.off[k] = v.str()[k] == '1'; }
        return w;
    }
    const int n = a.whole(i);
    std::fill(w.off, w.off + 7, false);
    if (n >= 1 && n <= 7) { w.off[(n + 4) % 7] = w.off[(n + 5) % 7] = true; return w; }
    if (n >= 11 && n <= 17) { w.off[(n - 11 + 6) % 7] = true; return w; }
    stop(Err::Num);
}
static std::set<double> holidays(Args& a, int i) {
    std::set<double> h;
    if (!a.given(i)) return h;
    a.ev.each(a.op(i), [&](int, int, const Value& v) { h.insert(std::floor(toNum(v))); });
    return h;
}
static bool works(double s, const Week& w, const std::set<double>& h) { return !w.off[(weekdayOf(s) + 5) % 7] && !h.count(s); }
static Op workingDays(Args& a, const Week& w, int hol) {
    double s = serialArg(a.num(0)), e = serialArg(a.num(1));
    const auto h = holidays(a, hol);
    const int sign = s > e ? -1 : 1;
    if (s > e) std::swap(s, e);
    int week = 0;
    for (bool off : w.off) week += !off;
    const double whole = std::floor((e - s + 1) / 7);
    double n = whole * week;
    for (double d = s + whole * 7; d <= e; ++d) n += !w.off[(weekdayOf(d) + 5) % 7];
    for (double d : h) n -= d >= s && d <= e && !w.off[(weekdayOf(d) + 5) % 7];
    return Value::number(n * sign);
}
static Op workday(Args& a, const Week& w, int hol) {
    double s = serialArg(a.num(0));
    int n = int(std::trunc(std::clamp(a.num(1), -1e7, 1e7)));
    const auto h = holidays(a, hol);
    if (std::all_of(w.off, w.off + 7, [](bool b) { return b; })) stop(Err::Value);
    const int step = n < 0 ? -1 : 1;
    n = std::abs(n);
    if (n > 2958466) stop(Err::Num);
    if (h.empty() && n > 7) {  // jump over whole weeks
        int week = 0;
        for (bool off : w.off) week += !off;
        const int k = (n - 1) / week;
        s += 7.0 * k * step;
        n -= k * week;
        if (s < 0 || s >= 2958466) stop(Err::Num);
    }
    while (n > 0) { s += step; if (s < 0 || s >= 2958466) stop(Err::Num); n -= works(s, w, h); }
    return Value::number(s);
}

void addDates(Entries& t) {
    static const char* D = "Date and time";
    const Entries more = {
        {{"TIME", D, "hour, minute, second", "Makes a time", 3, 3}, [](Args& a) -> Op {
            const double s = std::floor(a.num(0)) * 3600 + std::floor(a.num(1)) * 60 + std::floor(a.num(2));
            if (s < 0) stop(Err::Num);
            return Value::number(std::fmod(s, 86400) / 86400);
        }, "s"},
        {{"HOUR", D, "time", "The hour of a time, 0 to 23", 1, 1}, [](Args& a) -> Op { return Value::number(second(a.num(0)) / 3600); }, "s"},
        {{"MINUTE", D, "time", "The minute of a time, 0 to 59", 1, 1}, [](Args& a) -> Op { return Value::number(second(a.num(0)) / 60 % 60); }, "s"},
        {{"SECOND", D, "time", "The second of a time, 0 to 59", 1, 1}, [](Args& a) -> Op { return Value::number(second(a.num(0)) % 60); }, "s"},
        {{"DATEVALUE", D, "text", "Turns text into a date", 1, 1}, [](Args& a) -> Op {
            const Value v = a.val(0);
            if (v.isError()) return v;
            std::string f;
            const auto n = v.isText() ? textToNumber(v.str(), &f) : std::nullopt;
            if (!n || !isDateFormat(f)) stop(Err::Value);
            return Value::number(std::floor(*n));
        }, "s"},
        {{"TIMEVALUE", D, "text", "Turns text into a time", 1, 1}, [](Args& a) -> Op {
            const Value v = a.val(0);
            if (v.isError()) return v;
            std::string f;
            const auto n = v.isText() ? textToNumber(v.str(), &f) : std::nullopt;
            if (!n || !isDateFormat(f)) stop(Err::Value);
            return Value::number(*n - std::floor(*n));
        }, "s"},
        {{"DAYS", D, "end, start", "How many days between two dates", 2, 2}, [](Args& a) -> Op { const double e = serialArg(a.num(0)); return Value::number(e - serialArg(a.num(1))); }, "s"},
        {{"DAYS360", D, "start, end, [european]", "Days between two dates, with 30 days in every month", 2, 3}, [](Args& a) -> Op {
            const double s = serialArg(a.num(0)), e = serialArg(a.num(1));
            return Value::number(days360(dateFromSerial(s), dateFromSerial(e), a.truth(2, false)));
        }, "s"},
        {{"ISOWEEKNUM", D, "date", "The week of the year, as Europe counts it", 1, 1}, [](Args& a) -> Op { return Value::number(isoWeek(serialArg(a.num(0)))); }, "s"},
        {{"WEEKNUM", D, "date, [type]", "The week of the year", 1, 2}, [](Args& a) -> Op {
            const double s = serialArg(a.num(0));
            const int k = a.whole(1, 1);
            if (k == 21) return Value::number(isoWeek(s));
            const int first = k == 1 ? 0 : k == 2 ? 1 : k >= 11 && k <= 17 ? (k - 10) % 7 : -1;  // 0 = Sunday
            if (first < 0) stop(Err::Num);
            const double jan = serialFromDate(dateFromSerial(s).y, 1, 1);
            const int lead = (weekdayOf(jan) - 1 - first + 7) % 7;
            return Value::number(std::floor((s - jan + lead) / 7) + 1);
        }, "s"},
        {{"NETWORKDAYS", D, "start, end, [holidays]", "Working days between two dates", 2, 3}, [](Args& a) -> Op { return workingDays(a, weekend(a, 99), 2); }, "ss-"},
        {{"NETWORKDAYS.INTL", D, "start, end, [weekend], [holidays]", "Working days, with the weekend you choose", 2, 4}, [](Args& a) -> Op { return workingDays(a, weekend(a, 2), 3); }, "sss-"},
        {{"WORKDAY", D, "start, days, [holidays]", "The date some working days later", 2, 3}, [](Args& a) -> Op { return workday(a, weekend(a, 99), 2); }, "ss-"},
        {{"WORKDAY.INTL", D, "start, days, [weekend], [holidays]", "WORKDAY, with the weekend you choose", 2, 4}, [](Args& a) -> Op { return workday(a, weekend(a, 2), 3); }, "sss-"},
        {{"YEARFRAC", D, "start, end, [basis]", "Years between two dates, as a decimal", 2, 3}, [](Args& a) -> Op { const double s = serialArg(a.num(0)), e = serialArg(a.num(1)); return Value::number(yearShare(s, e, a.whole(2, 0))); }, "s"},
    };
    t.insert(t.end(), more.begin(), more.end());
}

}  // namespace cells::ev
