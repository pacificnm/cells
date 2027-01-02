#include "format.h"

#include "vault.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <vector>

namespace cells {

static const char* const kMonths[] = {"January", "February", "March", "April", "May", "June", "July",
                                      "August", "September", "October", "November", "December"};
static const char* const kDays[] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};

static int64_t daysFromCivil(int64_t y, int m, int d) {
    y -= m <= 2;
    const int64_t era = (y >= 0 ? y : y - 399) / 400;
    const int64_t yoe = y - era * 400, doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    return era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
}
int daysInMonth(int y, int m) {
    static const int d[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    return m == 2 && ((y % 4 == 0 && y % 100) || y % 400 == 0) ? 29 : d[m - 1];
}
double serialFromDate(int y, int m, int d) {
    int64_t mm = int64_t(y) * 12 + m - 1;
    y = int(mm / 12);
    m = int(mm % 12) + 1;
    const double s = double(daysFromCivil(y, m, 1) + 25567) + d;  // January 1, 1900 is 1
    return s >= 60 ? s + 1 : s;
}
Ymd dateFromSerial(double serial) {
    int64_t s = int64_t(std::floor(serial));
    if (s == 60) return {1900, 2, 29};
    if (s == 0) return {1900, 1, 0};
    int64_t z = s - (s > 60 ? 25569 : 25568) + 719468;
    const int64_t era = (z >= 0 ? z : z - 146096) / 146097, doe = z - era * 146097;
    const int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
    const int d = int(doy - (153 * mp + 2) / 5 + 1), m = int(mp < 10 ? mp + 3 : mp - 9);
    return {int(yoe + era * 400 + (m <= 2)), m, d};
}
int weekdayOf(double serial) { return int((int64_t(std::floor(serial)) + 6) % 7) + 1; }
double nowSerial() { return serialOf(std::time(nullptr)); }
double serialOf(int64_t unixSeconds) {
    const std::time_t t = std::time_t(unixSeconds);
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    return serialFromDate(tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday) + (tm.tm_hour * 3600 + tm.tm_min * 60 + tm.tm_sec) / 86400.0;
}

// ---- number formats ----

static std::vector<std::string> sections(const std::string& f) {
    std::vector<std::string> out(1);
    bool q = false;
    for (size_t i = 0; i < f.size(); ++i) {
        if (f[i] == '\\' && !q && i + 1 < f.size()) { out.back() += f[i]; out.back() += f[++i]; continue; }
        if (f[i] == '"') q = !q;
        if (f[i] == ';' && !q) out.emplace_back();
        else out.back() += f[i];
    }
    return out;
}

struct Tok { char kind; std::string s; };  // 'l' literal, 'd' date part, 'n' digit slot, '.', ',', '%', 'E', '@'

static std::vector<Tok> tokens(const std::string& f, bool date, bool* red) {
    std::vector<Tok> t;
    auto lit = [&](char c) { if (t.empty() || t.back().kind != 'l') t.push_back({'l', {}}); t.back().s += c; };
    for (size_t i = 0; i < f.size(); ++i) {
        const char c = f[i];
        if (c == '"') { for (++i; i < f.size() && f[i] != '"'; ++i) lit(f[i]); }
        else if (c == '\\') { if (++i < f.size()) lit(f[i]); }
        else if (c == '_') { if (++i < f.size()) lit(' '); while (i + 1 < f.size() && (f[i + 1] & 0xC0) == 0x80) ++i; }
        else if (c == '*') ++i;
        else if (c == '[') {
            const size_t e = f.find(']', i);
            if (e == f.npos) break;
            const std::string b = lower(f.substr(i + 1, e - i - 1));
            if (b == "red" && red) *red = true;
            else if (date && !b.empty() && b.find_first_not_of(b[0]) == b.npos && (b[0] == 'h' || b[0] == 'm' || b[0] == 's')) t.push_back({'e', b});
            else if (b[0] == '$') for (size_t k = 1; k < b.size() && b[k] != '-'; ++k) lit(f[i + 1 + k]);
            i = e;
        } else if (date) {
            const char l = char(c | 32);
            if (l == 'y' || l == 'm' || l == 'd' || l == 'h' || l == 's') {
                std::string s;
                while (i < f.size() && (f[i] | 32) == l) { s += l; ++i; }
                --i;
                t.push_back({'d', s});
            } else if (l == 'a' && (lower(f.substr(i, 5)) == "am/pm" || lower(f.substr(i, 3)) == "a/p")) {
                t.push_back({'a', f.substr(i, lower(f.substr(i, 5)) == "am/pm" ? 5 : 3)});
                i += t.back().s.size() - 1;
            } else if (c == '.' && i + 1 < f.size() && f[i + 1] == '0') {
                std::string s;
                while (i + 1 < f.size() && f[i + 1] == '0') { s += '0'; ++i; }
                t.push_back({'f', s});
            } else lit(c);
        } else if (c == '0' || c == '#' || c == '?') t.push_back({'n', std::string(1, c)});
        else if (c == '.' || c == ',' || c == '%' || c == '@') t.push_back({c, std::string(1, c)});
        else if (c == 'E' && i + 1 < f.size() && (f[i + 1] == '+' || f[i + 1] == '-')) t.push_back({'E', std::string(1, f[++i])});
        else lit(c);
    }
    return t;
}

static bool dateSection(const std::string& f) {
    bool q = false;
    for (size_t i = 0; i < f.size(); ++i) {
        const char c = f[i];
        if (c == '"') q = !q;
        else if (q) continue;
        else if (c == '\\' || c == '_' || c == '*') ++i;
        else if (c == '[') {
            const size_t e = f.find(']', i);
            if (e == f.npos) return false;
            if (e > i + 1 && std::string("hmsHMS").find(f[i + 1]) != std::string::npos && (e == i + 2 || f[i + 2] == f[i + 1])) return true;
            i = e;
        } else if (std::string("ymdhsYMDHS").find(c) != std::string::npos) return true;
    }
    return false;
}
bool isDateFormat(const std::string& f) { return !f.empty() && f != "General" && dateSection(sections(f)[0]); }

static std::string pad(int64_t v, size_t n) {
    std::string s = std::to_string(v);
    return s.size() < n ? std::string(n - s.size(), '0') + s : s;
}

static std::string formatDate(double v, const std::string& f, bool* red) {
    if (v < 0 || v >= 2958466) return "########";
    auto t = tokens(f, true, red);
    bool ampm = false;
    int frac = 0;
    for (auto& x : t) { ampm |= x.kind == 'a'; if (x.kind == 'f') frac = int(x.s.size()); }
    if (frac > 6) frac = 6;
    const double unit = 86400.0 * std::pow(10.0, frac);
    const double ticks = std::floor(v * unit + 0.5);
    const double day = std::floor(ticks / unit);
    const double p10 = std::pow(10.0, frac);
    const double rest = ticks - day * unit;
    const int64_t sec = int64_t(rest / p10), fr = int64_t(rest - double(sec) * p10);
    const Ymd d = dateFromSerial(day);
    const int64_t H = sec / 3600, M = sec / 60 % 60, S = sec % 60;
    std::string o;
    for (size_t i = 0; i < t.size(); ++i) {
        const auto& x = t[i];
        const size_t n = x.s.size();
        if (x.kind == 'l') o += x.s;
        else if (x.kind == 'a') { std::string a = H < 12 ? "AM" : "PM"; o += n == 3 ? a.substr(0, 1) : a; }
        else if (x.kind == 'f') o += "." + pad(fr, frac);
        else if (x.kind == 'e') {
            const double total = day * 86400 + double(sec);
            o += pad(int64_t(x.s[0] == 'h' ? total / 3600 : x.s[0] == 'm' ? total / 60 : total), n);
        } else if (x.kind == 'd') {
            bool minute = false;
            if (x.s[0] == 'm' && n <= 2) {  // "m" is minutes next to hours or seconds
                for (size_t k = i; k-- > 0;) if (t[k].kind == 'd' || t[k].kind == 'e') { minute = t[k].s[0] == 'h'; break; }
                for (size_t k = i + 1; !minute && k < t.size(); ++k) if (t[k].kind == 'd' || t[k].kind == 'e') { minute = t[k].s[0] == 's'; break; }
            }
            switch (x.s[0]) {
                case 'y': o += n <= 2 ? pad(d.y % 100, 2) : pad(d.y, 4); break;
                case 'm':
                    if (minute) o += pad(M, n);
                    else if (n <= 2) o += pad(d.m, n);
                    else o += n == 3 ? std::string(kMonths[d.m - 1], 3) : n == 5 ? std::string(kMonths[d.m - 1], 1) : kMonths[d.m - 1];
                    break;
                case 'd':
                    if (n <= 2) o += pad(d.d, n);
                    else { const char* w = kDays[weekdayOf(day) - 1]; o += n == 3 ? std::string(w, 3) : w; }
                    break;
                case 'h': o += pad(ampm ? (H % 12 ? H % 12 : 12) : H, n); break;
                case 's': o += pad(S, n); break;
            }
        }
    }
    return o;
}

// Rounds half away from zero at Excel's 15 digits, then writes `dec` decimals.
static std::string fixed(double a, int dec) {
    char buf[400];
    if (dec > 30) dec = 30;
    if (a < 1e15) {
        const double p = std::pow(10.0, dec);
        if (a * p < 1e15) {
            std::snprintf(buf, sizeof buf, "%.15g", a * p);
            const double r = std::floor(std::strtod(buf, nullptr) + 0.5);
            std::snprintf(buf, sizeof buf, "%.0f", r);
            std::string s = buf;
            if (dec == 0) return s;
            if (int(s.size()) <= dec) s.insert(0, dec + 1 - s.size(), '0');
            s.insert(s.size() - dec, ".");
            return s;
        }
    }
    std::snprintf(buf, sizeof buf, "%.*f", dec, a);
    return buf;
}

static std::string general(double n) {
    // Up to 11 characters, as Excel shows in a General cell.
    std::string s = numberToText(n);
    if (s.size() <= 11 + (n < 0)) return s;
    const double a = std::fabs(n);
    char buf[40];
    if (a >= 1e11 || (a < 1e-4 && a > 0)) {
        std::snprintf(buf, sizeof buf, "%.5E", n);
        s = buf;
        const size_t e = s.find('E');
        size_t end = e;
        while (s[end - 1] == '0') --end;
        if (s[end - 1] == '.') --end;
        return s.substr(0, end) + s.substr(e);
    }
    const int id = a < 1 ? 1 : int(std::floor(std::log10(a))) + 1;
    s = (n < 0 ? "-" : "") + fixed(a, std::max(0, 10 - id));
    if (s.find('.') != s.npos) { while (s.back() == '0') s.pop_back(); if (s.back() == '.') s.pop_back(); }
    return s;
}

// "# ?/?" and "# ?/8". Returns an empty string when the format isn't a fraction.
static std::string formatFraction(double v, const std::string& f, bool negSign) {
    static const std::string slot = "#?0";
    bool q = false;
    size_t bar = f.npos;
    for (size_t i = 0; i < f.size() && bar == f.npos; ++i) {
        if (f[i] == '\\' && !q) ++i;
        else if (f[i] == '"') q = !q;
        else if (f[i] == '/' && !q) bar = i;
    }
    if (bar == f.npos || !bar || slot.find(f[bar - 1]) == slot.npos) return {};
    size_t e = bar + 1;
    while (e < f.size() && (slot.find(f[e]) != slot.npos || (f[e] >= '1' && f[e] <= '9'))) ++e;
    if (e == bar + 1) return {};
    const std::string den = f.substr(bar + 1, e - bar - 1);
    size_t n = bar;
    while (n > 0 && slot.find(f[n - 1]) != slot.npos) --n;
    const bool whole = f.find_first_of(slot) < n;
    const double a = std::fabs(v);
    if (a >= 1e12) return general(v);
    double w = whole ? std::floor(a) : 0, x = a - w, bestN = 0, bestD = 1;
    if (const long fixedDen = std::strtol(den.c_str(), nullptr, 10); fixedDen > 0) { bestD = double(std::min(fixedDen, 99999l)); bestN = std::floor(x * bestD + 0.5); }
    else {
        const int most = den.size() > 2 ? 999 : den.size() > 1 ? 99 : 9;
        double err = 1e300;
        for (int d = 1; d <= most; ++d) {
            const double k = std::floor(x * d + 0.5), off = std::fabs(x - k / d);
            if (off < err - 1e-12) { err = off; bestN = k; bestD = d; }
        }
    }
    if (whole && bestN >= bestD) { w += 1; bestN = 0; }
    std::string o = negSign && v < 0 && (w || bestN) ? "-" : "";
    if (whole && (w || !bestN)) o += fixed(w, 0);
    if (!whole || bestN) o += (whole && w ? " " : "") + fixed(bestN, 0) + "/" + fixed(bestD, 0);
    return o;
}

static std::string formatNumber(double v, const std::string& f, bool negSign, bool* red) {
    if (f.find('/') != f.npos) if (const std::string s = formatFraction(v, f, negSign); !s.empty()) return s;
    auto t = tokens(f, false, red);
    int intSlots = 0, intZeros = 0, intPad = 0, dec = 0, decZeros = 0, decPad = 0, pct = 0, scale = 0, expZeros = 0;
    bool dot = false, group = false, exp = false, slots = false;
    char expSign = '+';
    size_t firstSlot = t.size(), last = 0;
    for (size_t i = 0; i < t.size(); ++i) {
        const char k = t[i].kind;
        if (k == 'n') {
            slots = true;
            if (firstSlot == t.size()) firstSlot = i;
            last = i;
            if (exp) ++expZeros;
            else if (dot) { ++dec; if (t[i].s == "0") decZeros = dec; if (t[i].s != "#") decPad = dec; }
            else { ++intSlots; if (t[i].s == "0") ++intZeros; if (t[i].s != "#") ++intPad; }
        } else if (k == '.') { if (!dot) dot = true; if (firstSlot == t.size()) firstSlot = i; last = i; }
        else if (k == '%') ++pct;
        else if (k == 'E') { exp = true; expSign = t[i].s[0]; }
        else if (k == ',') {
            bool after = false;
            for (size_t j = i + 1; j < t.size(); ++j) if (t[j].kind == 'n') { after = true; break; } else if (t[j].kind == '.') break;
            if (after && !dot) group = true; else if (slots) ++scale;
        }
    }
    double a = std::fabs(v);
    for (int i = 0; i < pct; ++i) a *= 100;
    for (int i = 0; i < scale; ++i) a /= 1000;
    std::string num, ex;
    if (exp) {
        int e = a == 0 ? 0 : int(std::floor(std::log10(a)));
        const int step = std::max(1, intSlots);
        if (step > 1) e = int(std::floor(double(e) / step)) * step;
        num = fixed(a / std::pow(10.0, e), dec);
        if (step == 1 && num.size() > 1 && num[0] == '1' && num[1] == '0') { ++e; num = fixed(a / std::pow(10.0, e), dec); }
        ex = "E" + std::string(e < 0 ? "-" : expSign == '+' ? "+" : "") + pad(std::abs(e), expZeros);
    } else num = fixed(a, dec);
    std::string ip = num.substr(0, num.find('.')), fp = dec ? num.substr(num.find('.') + 1) : "";
    const bool zero = (ip + fp).find_first_not_of('0') == std::string::npos;
    while (int(fp.size()) > decZeros && !fp.empty() && fp.back() == '0') fp.pop_back();
    if (ip == "0" && intZeros == 0) ip.clear();
    if (int(ip.size()) < intZeros) ip.insert(0, intZeros - ip.size(), '0');
    if (group) for (int i = int(ip.size()) - 3; i > 0; i -= 3) ip.insert(i, ",");
    if (int(ip.size()) < intPad) ip.insert(0, intPad - ip.size(), ' ');  // "?" holds its place with a space
    if (int(fp.size()) < decPad) fp.append(decPad - fp.size(), ' ');
    std::string o;
    if (negSign && v < 0 && !zero) o += '-';
    bool done = false;
    // Text between the digits, as in "000-00-0000": each slot takes a digit, counted from the right.
    bool split = false;
    if (!group && !exp && intSlots > 1)
        for (size_t i = firstSlot, seen = 0; i < t.size() && t[i].kind != '.' && int(seen) < intSlots; ++i) { if (t[i].kind == 'n') ++seen; else if (t[i].kind == 'l') split = true; }
    if (split) {
        int slot = 0;
        for (auto& x : t) {
            if (x.kind == 'l') o += x.s;
            else if (x.kind == '%') o += '%';
            else if (x.kind == '.' && !done) { o += "." + fp; done = true; }
            else if (x.kind == 'n' && slot < intSlots) {
                const int from = slot ? int(ip.size()) - intSlots + slot : 0, to = int(ip.size()) - intSlots + slot + 1;
                if (to > 0 && from >= 0) o += ip.substr(from, to - from);
                ++slot;
            }
        }
        return o;
    }
    for (size_t i = 0; i < t.size(); ++i) {
        const char k = t[i].kind;
        if (k == 'l') o += t[i].s;
        else if (k == '%') o += '%';
        else if (slots && !done && i == firstSlot) { o += ip + (dot ? "." : "") + fp + ex; done = true; }
    }
    (void)last;
    return o;
}

// Reads a test such as [>=1000] at the start of a section.
static bool condition(const std::string& s, double n, bool& holds, bool& negative) {
    for (size_t i = 0; i < s.size() && s[i] == '['; i = s.find(']', i) + 1) {
        const size_t e = s.find(']', i);
        if (e == s.npos) return false;
        size_t p = i + 1;
        std::string op;
        while (p < e && (s[p] == '<' || s[p] == '>' || s[p] == '=')) op += s[p++];
        if (op.empty()) continue;
        const double x = std::strtod(s.substr(p, e - p).c_str(), nullptr);
        negative = op[0] == '<' && op != "<>" && x <= 0;  // only for numbers below zero, so it writes its own minus
        holds = op == "<" ? n < x : op == ">" ? n > x : op == "<=" ? n <= x : op == ">=" ? n >= x : op == "<>" ? n != x : n == x;
        return true;
    }
    return false;
}

std::string formatValue(const Value& v, const std::string& fmt, bool* red) {
    if (red) *red = false;
    if (v.isBlank() || v.isBool() || v.isError() || isSealed(v)) return valueToText(v);
    const bool gen = fmt.empty() || lower(fmt) == "general" || fmt == "@";
    if (v.isText()) {
        if (gen) return v.str();
        const auto s = sections(fmt);
        const std::string& f = s.size() > 3 ? s[3] : s[0];
        if (s.size() <= 3 && f.find('@') == f.npos) return v.str();
        std::string o;
        for (auto& t : tokens(f, false, red)) o += t.kind == '@' ? v.str() : t.kind == 'l' ? t.s : "";
        return o;
    }
    const double n = v.num();
    if (gen) return general(n);
    const auto s = sections(fmt);
    const std::string* f = &s[0];
    bool sign = true;
    if (bool one = false, two = false, neg1 = false, neg2 = false; s.size() > 1 && condition(s[0], n, one, neg1)) {
        const bool second = condition(s[1], n, two, neg2);
        f = one ? &s[0] : s.size() < 3 || (second ? two : n < 0) ? &s[1] : &s[2];
        sign = !(f == &s[0] ? neg1 : f == &s[1] && neg2);
    } else if (n < 0 && s.size() > 1 && !s[1].empty()) { f = &s[1]; sign = false; }
    else if (n == 0 && s.size() > 2) f = &s[2];
    if (lower(*f) == "general") return general(sign ? n : -n);
    if (dateSection(*f)) return formatDate(n, *f, red);
    return formatNumber(n, *f, sign, red);
}

std::string changeDecimals(const std::string& fmt, int delta) {
    if (isDateFormat(fmt)) return fmt;
    std::string f = fmt.empty() || fmt == "General" || fmt == "@" ? "0" : fmt;
    std::string out;
    for (auto& s : sections(f)) {
        const size_t dot = s.find('.');
        if (dot != s.npos) {
            size_t e = dot + 1;
            while (e < s.size() && (s[e] == '0' || s[e] == '#')) ++e;
            if (delta > 0) { if (e - dot < 16) s.insert(e, "0"); }
            else if (e - dot <= 2) s.erase(dot, e - dot);
            else s.erase(e - 1, 1);
        } else if (delta > 0) {
            const size_t last = s.find_last_of("0#");
            if (last != s.npos) s.insert(last + 1, ".0");
        }
        out += (out.empty() ? "" : ";") + s;
    }
    return out;
}

// ---- reading typed text ----

static bool readInt(const std::string& s, size_t& i, int maxDigits, int& v, int* n = nullptr) {
    const size_t st = i;
    v = 0;
    while (i < s.size() && s[i] >= '0' && s[i] <= '9' && int(i - st) < maxDigits) v = v * 10 + (s[i++] - '0');
    if (n) *n = int(i - st);
    return i > st && !(i < s.size() && s[i] >= '0' && s[i] <= '9');
}
static std::optional<double> readTime(const std::string& in, std::string* fmt) {
    std::string s = lower(in);
    int h, m, sec = 0;
    size_t i = 0;
    int pm = -1;
    if (!readInt(s, i, 4, h) || i >= s.size() || s[i++] != ':' || !readInt(s, i, 2, m)) return {};
    bool hasSec = false;
    if (i < s.size() && s[i] == ':') { if (!readInt(s, ++i, 2, sec)) return {}; hasSec = true; }
    while (i < s.size() && s[i] == ' ') ++i;
    const std::string r = s.substr(i);
    if (r == "am" || r == "a") pm = 0; else if (r == "pm" || r == "p") pm = 1; else if (!r.empty()) return {};
    if (m > 59 || sec > 59 || (pm >= 0 && (h < 1 || h > 12))) return {};
    if (pm >= 0) h = h % 12 + 12 * pm;
    if (fmt) *fmt = pm >= 0 ? (hasSec ? "h:mm:ss AM/PM" : "h:mm AM/PM") : h > 23 ? "[h]:mm:ss" : hasSec ? "h:mm:ss" : "h:mm";
    return (h * 3600.0 + m * 60 + sec) / 86400;
}
static std::optional<double> readDate(const std::string& s, std::string* fmt) {
    int a, b, c, n;
    size_t i = 0;
    auto make = [&](int y, int m, int d, const char* f) -> std::optional<double> {
        if (y < 100) y += y < 30 ? 2000 : 1900;
        if (y < 1900 || y > 9999 || m < 1 || m > 12 || d < 1 || d > daysInMonth(y, m)) return {};
        if (fmt) *fmt = f;
        return serialFromDate(y, m, d);
    };
    if (readInt(s, i, 4, a, &n) && i < s.size() && (s[i] == '-' || s[i] == '/')) {
        const char sep = s[i++];
        if (!readInt(s, i, 2, b) || i >= s.size() || s[i++] != sep || !readInt(s, i, 4, c) || i != s.size()) return {};
        if (n == 4) return make(a, b, c, "yyyy-mm-dd");
        return make(c, a, b, "m/d/yyyy");
    }
    // Jan 14, 2027 or 14 Jan 2027
    std::vector<std::string> w(1);
    for (char ch : lower(s)) if (ch == ' ' || ch == ',' || ch == '-' || ch == '/') { if (!w.back().empty()) w.emplace_back(); } else w.back() += ch;
    if (w.back().empty()) w.pop_back();
    if (w.size() != 3) return {};
    for (int k = 0; k < 2; ++k)
        for (int m = 0; m < 12; ++m) {
            const std::string full = lower(kMonths[m]);
            if (w[k] != full && w[k] != full.substr(0, 3)) continue;
            size_t p = 0, q = 0;
            int d, y;
            const std::string& ds = w[1 - k];
            if (!readInt(ds, p, 2, d) || p != ds.size() || !readInt(w[2], q, 4, y) || q != w[2].size()) return {};
            return make(y, m + 1, d, k ? "d-mmm-yyyy" : "mmm d, yyyy");
        }
    return {};
}

std::optional<double> textToNumber(const std::string& text, std::string* fmt) {
    std::string s = trim(text);
    if (s.empty() || s.size() > 64) return {};
    // Plain numbers, with $ , % and brackets for negatives.
    std::string d;
    bool neg = false, money = false, pct = false, comma = false, ok = true, dot = false, exp = false;
    size_t i = 0, e = s.size();
    if (s[0] == '(' && s.back() == ')') { neg = true; ++i; --e; }
    if (i < e && (s[i] == '-' || s[i] == '+')) { if (neg) ok = false; neg |= s[i] == '-'; ++i; }
    if (i < e && s[i] == '$') { money = true; ++i; if (i < e && s[i] == '-' && !neg) { neg = true; ++i; } }
    if (e > i && s[e - 1] == '%') { pct = true; --e; while (e > i && s[e - 1] == ' ') --e; }
    int sinceComma = -1, decimals = 0;
    for (; ok && i < e; ++i) {
        const char c = s[i];
        if (c >= '0' && c <= '9') { d += c; if (sinceComma >= 0 && !dot) ++sinceComma; if (dot && !exp) ++decimals; }
        else if (c == ',' && !dot && !d.empty() && (sinceComma < 0 || sinceComma == 3)) { sinceComma = 0; comma = true; }
        else if (c == '.' && !dot && !exp) { if (comma && sinceComma != 3) ok = false; dot = true; d += c; }
        else if ((c == 'e' || c == 'E') && !exp && !d.empty() && i + 1 < e) {
            exp = true; dot = true; d += 'e';
            if (s[i + 1] == '+' || s[i + 1] == '-') { d += s[++i]; if (i + 1 >= e) ok = false; }
        } else ok = false;
    }
    if (comma && !dot && sinceComma != 3) ok = false;
    if (ok && !d.empty() && d.find_first_of("0123456789") != d.npos && d[0] != 'e') {
        double v = std::strtod(d.c_str(), nullptr);
        if (!std::isfinite(v)) return {};
        if (fmt) *fmt = pct ? (decimals ? "0.00%" : "0%") : money ? (decimals ? "$#,##0.00" : "$#,##0") : comma ? (decimals ? "#,##0.00" : "#,##0") : exp ? "0.00E+00" : "";
        if (pct) v /= 100;
        return neg ? -v : v;
    }
    if (auto t = readTime(s, fmt)) return t;
    if (auto t = readDate(s, fmt)) return t;
    for (size_t sp = s.find(' '); sp != s.npos; sp = s.find(' ', sp + 1)) {
        auto a = readDate(s.substr(0, sp), nullptr);
        auto b = a ? readTime(trim(s.substr(sp)), nullptr) : std::nullopt;
        if (a && b && *b < 1) { if (fmt) *fmt = "m/d/yyyy h:mm"; return *a + *b; }
    }
    return {};
}

Input parseInput(const std::string& text) {
    if (text.empty()) return {};
    if (text[0] == '\'') return {Value::text(text.substr(1)), {}};
    const std::string u = upper(trim(text));
    if (u == "TRUE" || u == "FALSE") return {Value::boolean(u == "TRUE"), {}};
    Err e;
    if (errFromText(u, e) && e < Err::Circ) return {Value::error(e), {}};
    std::string f;
    if (auto n = textToNumber(text, &f)) return {Value::number(*n), f};
    return {Value::text(text), {}};
}

std::string editText(const Value& v, const std::string& fmt) {
    if (v.isNumber()) {
        if (isDateFormat(fmt) && v.num() >= 0 && v.num() < 2958466) {
            const double n = v.num();
            const bool t = n != std::floor(n);
            return formatValue(v, n < 1 && t ? "h:mm:ss AM/PM" : t ? "m/d/yyyy h:mm:ss" : "m/d/yyyy");
        }
        if (fmt.find('%') != fmt.npos) return numberToText(v.num() * 100) + "%";
        const std::string t = numberToText(v.num());
        if (std::strtod(t.c_str(), nullptr) == v.num()) return t;
        char b[40];
        std::snprintf(b, sizeof b, "%.17g", v.num());
        return b;
    }
    if (v.isText() && fmt != "@" && !isSealed(v)) {
        // Text that would be read as something else keeps its apostrophe.
        const Input i = parseInput(v.str());
        if (!i.value.isText() || v.str()[0] == '\'' || v.str()[0] == '=') return "'" + v.str();
    }
    return valueToText(v);
}

}  // namespace cells
