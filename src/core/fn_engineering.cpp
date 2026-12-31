// Number systems, bits, units and complex numbers.
#include <complex>
#include <numbers>

#include "evalcore.h"

namespace cells::ev {

using Cx = std::complex<double>;

// ---- number systems. Negative numbers use ten digits, counting down from the top ----

static double readBase(const std::string& text, int base) {
    const std::string s = upper(trim(text));
    if (s.size() > 10) stop(Err::Num);
    double n = 0;
    for (char c : s) {
        const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : 99;
        if (d >= base) stop(Err::Num);
        n = n * base + d;
    }
    const double all = std::pow(base, 10);
    return s.size() == 10 && n >= all / 2 ? n - all : n;
}
static Op writeBase(Args& a, double n, int base) {
    n = std::trunc(n);
    const double all = std::pow(base, 10);
    if (n < -all / 2 || n >= all / 2) stop(Err::Num);
    const bool neg = n < 0;
    if (neg) n += all;
    std::string o;
    do { o.insert(o.begin(), "0123456789ABCDEF"[int(std::fmod(n, base))]); n = std::floor(n / base); } while (n > 0);
    if (a.given(1) && !neg) {
        const int len = a.whole(1);
        if (len < int(o.size()) || len > 10) stop(Err::Num);
        o.insert(0, len - o.size(), '0');
    }
    return Value::text(o);
}
template <int From, int To> static Op rebase(Args& a) {
    const double n = From == 10 ? a.num(0) : readBase(a.str(0), From);
    return To == 10 ? Op(Value::number(n)) : writeBase(a, n, To);
}
static uint64_t bits(double x) { if (x < 0 || x != std::floor(x) || x >= 281474976710656.0) stop(Err::Num); return uint64_t(x); }
static double shifted(double n, double by) {
    if (std::fabs(by) > 53) stop(Err::Num);
    const double r = std::floor(double(bits(n)) * std::pow(2, std::trunc(by)));
    if (r >= 281474976710656.0) stop(Err::Num);
    return r;
}

// ---- complex numbers, written as text such as 3+4i ----

struct Named { Cx z; char unit = 0; };
static Named readCx(const Value& v) {
    if (v.isError()) throw Stop{v};
    if (v.isBool()) stop(Err::Value);
    if (!v.isText()) return {Cx(v.num(), 0)};
    const std::string s = v.str();
    const char* p = s.c_str();
    double re = 0, im = 0;
    char unit = 0;
    if (s.empty() || s.find_first_not_of("0123456789.+-eEij") != s.npos) stop(Err::Num);
    for (bool first = true; *p; first = false) {
        const char* from = p;
        double sign = 1;
        if (*p == '+' || *p == '-') sign = *p++ == '-' ? -1 : 1;
        else if (!first) stop(Err::Num);
        double n = 1;
        if (*p == 'i' || *p == 'j') { if (unit) stop(Err::Num); unit = *p++; im = sign; continue; }
        if (*p == '+' || *p == '-') stop(Err::Num);
        char* e;
        n = std::strtod(p, &e);
        if (e == p) stop(Err::Num);
        p = e;
        if (*p == 'i' || *p == 'j') { if (unit) stop(Err::Num); unit = *p++; im = sign * n; }
        else { if (from != s.c_str()) stop(Err::Num); re = sign * n; }
    }
    return {Cx(re, im), unit};
}
static Value writeCx(Cx z, char unit) {
    if (!std::isfinite(z.real()) || !std::isfinite(z.imag())) stop(Err::Num);
    const double re = z.real() == 0 ? 0 : z.real(), im = z.imag();
    if (im == 0) return Value::text(numberToText(re));
    std::string o = re != 0 ? numberToText(re) : "";
    if (!o.empty() && im > 0) o += '+';
    if (im == -1) o += '-';
    else if (im != 1) o += numberToText(im);
    return Value::text(o + (unit ? unit : 'i'));
}
template <class F> static Op cx(Args& a, F f) {
    const Named n = readCx(a.val(0));
    return writeCx(f(n.z), n.unit);
}
static Cx upside(Cx z) { if (z == Cx(0)) stop(Err::Num); return 1.0 / z; }
static Op joined(Args& a, bool product) {
    Cx r = product ? 1 : 0;
    char unit = 0;
    bool any = false;
    for (int i = 0; i < a.size(); ++i)
        a.ev.each(a.op(i), [&](int, int, const Value& v) {
            const Named n = readCx(v);
            if (n.unit) { if (unit && unit != n.unit) stop(Err::Value); unit = n.unit; }
            r = product ? r * n.z : r + n.z;
            any = true;
        });
    return writeCx(any ? r : 0, unit);
}

// ---- units ----

struct Unit { const char* name; int kind; double size; int prefix = 0; };  // prefix: 1 k, m and so on, 2 also ki and Mi
static const Unit kUnits[] = {
    {"g", 0, 1, 1}, {"sg", 0, 14593.9029372064}, {"lbm", 0, 453.59237}, {"u", 0, 1.660538782e-24, 1}, {"ozm", 0, 28.349523125}, {"grain", 0, 0.06479891},
    {"cwt", 0, 45359.237}, {"shweight", 0, 45359.237}, {"uk_cwt", 0, 50802.34544}, {"lcwt", 0, 50802.34544}, {"hweight", 0, 50802.34544}, {"stone", 0, 6350.29318}, {"ton", 0, 907184.74}, {"uk_ton", 0, 1016046.9088}, {"LTON", 0, 1016046.9088}, {"brton", 0, 1016046.9088},
    {"m", 1, 1, 1}, {"mi", 1, 1609.344}, {"Nmi", 1, 1852}, {"in", 1, 0.0254}, {"ft", 1, 0.3048}, {"yd", 1, 0.9144}, {"ang", 1, 1e-10, 1}, {"ell", 1, 1.143}, {"ly", 1, 9460730472580800.0, 1},
    {"parsec", 1, 3.08567758128155e16, 1}, {"pc", 1, 3.08567758128155e16, 1}, {"Picapt", 1, 0.0254 / 72}, {"Pica", 1, 0.0254 / 72}, {"pica", 1, 0.0254 / 6}, {"survey_mi", 1, 1609.34721869444},
    {"yr", 2, 31557600}, {"day", 2, 86400}, {"d", 2, 86400}, {"hr", 2, 3600}, {"mn", 2, 60}, {"min", 2, 60}, {"sec", 2, 1, 1}, {"s", 2, 1, 1},
    {"Pa", 3, 1, 1}, {"p", 3, 1, 1}, {"atm", 3, 101325, 1}, {"at", 3, 101325, 1}, {"mmHg", 3, 133.322, 1}, {"psi", 3, 6894.75729316836}, {"Torr", 3, 101325.0 / 760},
    {"N", 4, 1, 1}, {"dyn", 4, 1e-5, 1}, {"dy", 4, 1e-5, 1}, {"lbf", 4, 4.4482216152605}, {"pond", 4, 0.00980665, 1},
    {"J", 5, 1, 1}, {"e", 5, 1e-7, 1}, {"c", 5, 4.184, 1}, {"cal", 5, 4.1868, 1}, {"eV", 5, 1.602176487e-19, 1}, {"ev", 5, 1.602176487e-19, 1}, {"HPh", 5, 2684519.53769617}, {"hh", 5, 2684519.53769617}, {"Wh", 5, 3600, 1}, {"wh", 5, 3600, 1}, {"flb", 5, 1.3558179483314}, {"BTU", 5, 1055.05585262}, {"btu", 5, 1055.05585262},
    {"HP", 6, 745.69987158227}, {"h", 6, 745.69987158227}, {"PS", 6, 735.49875}, {"W", 6, 1, 1}, {"w", 6, 1, 1},
    {"T", 7, 1, 1}, {"ga", 7, 1e-4, 1},
    {"C", 8, 0}, {"cel", 8, 0}, {"F", 8, 1}, {"fah", 8, 1}, {"K", 8, 2}, {"kel", 8, 2}, {"Rank", 8, 3}, {"Reau", 8, 4},
    {"tsp", 9, 4.92892159375e-6}, {"tspm", 9, 5e-6}, {"tbs", 9, 1.478676478125e-5}, {"oz", 9, 2.95735295625e-5}, {"cup", 9, 2.365882365e-4}, {"pt", 9, 4.73176473e-4}, {"us_pt", 9, 4.73176473e-4}, {"uk_pt", 9, 5.6826125e-4},
    {"qt", 9, 9.46352946e-4}, {"uk_qt", 9, 1.1365225e-3}, {"gal", 9, 3.785411784e-3}, {"uk_gal", 9, 4.54609e-3}, {"l", 9, 1e-3, 1}, {"L", 9, 1e-3, 1}, {"lt", 9, 1e-3, 1}, {"ang3", 9, 1e-30, 1}, {"barrel", 9, 0.158987294928}, {"bushel", 9, 0.03523907016688},
    {"ft3", 9, 0.028316846592}, {"in3", 9, 1.6387064e-5}, {"m3", 9, 1, 3}, {"mi3", 9, 4168181825.44058}, {"yd3", 9, 0.764554857984}, {"Nmi3", 9, 6352182208.0}, {"GRT", 9, 2.8316846592}, {"regton", 9, 2.8316846592}, {"MTON", 9, 1.13267386368},
    {"uk_acre", 10, 4046.8564224}, {"us_acre", 10, 4046.87260987425}, {"ar", 10, 100, 1}, {"ha", 10, 10000}, {"ft2", 10, 0.09290304}, {"in2", 10, 0.00064516}, {"m2", 10, 1, 4}, {"mi2", 10, 2589988.110336}, {"Nmi2", 10, 3429904}, {"yd2", 10, 0.83612736}, {"Morgen", 10, 2500},
    {"bit", 11, 1, 2}, {"byte", 11, 8, 2},
    {"admkn", 12, 0.514773333333333}, {"kn", 12, 1852.0 / 3600}, {"m/h", 12, 1.0 / 3600, 1}, {"m/hr", 12, 1.0 / 3600, 1}, {"m/s", 12, 1, 1}, {"m/sec", 12, 1, 1}, {"mph", 12, 0.44704},
};
static bool findUnit(const std::string& s, int& kind, double& size) {
    for (auto& u : kUnits) if (s == u.name) { kind = u.kind; size = u.size; return true; }
    static const std::pair<const char*, double> big[] = {{"Yi", 80}, {"Zi", 70}, {"Ei", 60}, {"Pi", 50}, {"Ti", 40}, {"Gi", 30}, {"Mi", 20}, {"ki", 10}};
    static const std::pair<const char*, double> tens[] = {{"da", 1}, {"Y", 24}, {"Z", 21}, {"E", 18}, {"P", 15}, {"T", 12}, {"G", 9}, {"M", 6}, {"k", 3}, {"h", 2}, {"e", 1}, {"d", -1}, {"c", -2}, {"m", -3}, {"u", -6}, {"n", -9}, {"p", -12}, {"f", -15}, {"a", -18}, {"z", -21}, {"y", -24}};
    for (auto& u : kUnits) {
        if (!u.prefix) continue;
        const std::string n = u.name;
        if (s.size() <= n.size() || s.compare(s.size() - n.size(), n.size(), n) != 0) continue;
        const std::string pre = s.substr(0, s.size() - n.size());
        kind = u.kind;
        if (u.prefix == 2) for (auto [p, e] : big) if (pre == p) { size = u.size * std::pow(2, e); return true; }
        for (auto [p, e] : tens) if (pre == p) { size = u.size * std::pow(10, e * (u.prefix == 3 ? 3 : u.prefix == 4 ? 2 : 1)); return true; }
    }
    return false;
}
static Op convert(Args& a) {
    double x = a.num(0);
    int k1, k2;
    double s1, s2;
    if (!findUnit(a.str(1), k1, s1) || !findUnit(a.str(2), k2, s2) || k1 != k2) stop(Err::NA);
    if (k1 != 8) return Value::number(s1 == s2 ? x : x * s1 / s2);
    if (s1 == s2) return Value::number(x);
    switch (int(s1)) { case 1: x = (x - 32) / 1.8; break; case 2: x -= 273.15; break; case 3: x = x / 1.8 - 273.15; break; case 4: x *= 1.25; break; }
    switch (int(s2)) { case 1: x = x * 1.8 + 32; break; case 2: x += 273.15; break; case 3: x = (x + 273.15) * 1.8; break; case 4: x /= 1.25; break; }
    return Value::number(roundTo(x, 13 - int(std::ceil(std::log10(std::fabs(x) + 1))), 0));
}

// The Bessel functions, from integrals that a plain sum works out to full precision.
static double bessel(char kind, double x, int n) {
    if (kind == 'J' || kind == 'I') {
        const int steps = std::min(200000, 200 + 4 * (n + int(std::min(std::fabs(x), 40000.0))));
        double s = 0;
        for (int i = 0; i < steps; ++i) {
            const double t = 2 * std::numbers::pi * i / steps;
            s += kind == 'J' ? std::cos(n * t - x * std::sin(t)) : std::exp(x * std::cos(t)) * std::cos(n * t);
        }
        return s / steps;
    }
    if (kind == 'K') {
        double s = std::exp(-x) / 2;
        const double h = 0.01;
        for (int i = 1; i < 100000; ++i) { const double t = i * h, d = 0.5 * (std::exp(n * t - x * std::cosh(t)) + std::exp(-n * t - x * std::cosh(t))); s += d; if (x * std::cosh(t) - n * t > 745 && t > 1) break; }
        return s * h;
    }
#ifdef _WIN32
    return _yn(n, x);
#else
    return ::yn(n, x);
#endif
}
template <char Kind> static Op besselFn(Args& a) {
    const double x = a.num(0);
    const int n = a.whole(1);
    if (n < 0 || n > 10000 || std::fabs(x) > 40000 || ((Kind == 'K' || Kind == 'Y') && x <= 0)) stop(Err::Num);
    return Value::number(bessel(Kind, x, n));
}

void addEngineering(Entries& t) {
    static const char *N = "Number systems", *C = "Complex numbers", *U = "Engineering";
    auto base = [&](const char* name, const char* args, const char* help, Fn f, int max) { t.push_back({{name, N, args, help, 1, max}, f, "s"}); };
    base("BIN2DEC", "text", "Binary to an ordinary number", rebase<2, 10>, 1);
    base("BIN2HEX", "text, [digits]", "Binary to hexadecimal", rebase<2, 16>, 2);
    base("BIN2OCT", "text, [digits]", "Binary to octal", rebase<2, 8>, 2);
    base("DEC2BIN", "number, [digits]", "A number in binary", rebase<10, 2>, 2);
    base("DEC2HEX", "number, [digits]", "A number in hexadecimal", rebase<10, 16>, 2);
    base("DEC2OCT", "number, [digits]", "A number in octal", rebase<10, 8>, 2);
    base("HEX2BIN", "text, [digits]", "Hexadecimal to binary", rebase<16, 2>, 2);
    base("HEX2DEC", "text", "Hexadecimal to an ordinary number", rebase<16, 10>, 1);
    base("HEX2OCT", "text, [digits]", "Hexadecimal to octal", rebase<16, 8>, 2);
    base("OCT2BIN", "text, [digits]", "Octal to binary", rebase<8, 2>, 2);
    base("OCT2DEC", "text", "Octal to an ordinary number", rebase<8, 10>, 1);
    base("OCT2HEX", "text, [digits]", "Octal to hexadecimal", rebase<8, 16>, 2);
    auto im = [&](const char* name, const char* help, Fn f) { t.push_back({{name, C, "number", help, 1, 1}, f, "s"}); };
    im("IMABS", "The size of a complex number", [](Args& a) -> Op { return Value::number(std::abs(readCx(a.val(0)).z)); });
    im("IMAGINARY", "The imaginary part", [](Args& a) -> Op { return Value::number(readCx(a.val(0)).z.imag()); });
    im("IMREAL", "The real part", [](Args& a) -> Op { return Value::number(readCx(a.val(0)).z.real()); });
    im("IMARGUMENT", "The angle, in radians", [](Args& a) -> Op { const Cx z = readCx(a.val(0)).z; if (z == Cx(0)) stop(Err::Div0); return Value::number(std::arg(z)); });
    im("IMCONJUGATE", "The conjugate", [](Args& a) -> Op { return cx(a, [](Cx z) { return std::conj(z); }); });
    im("IMSQRT", "The square root", [](Args& a) -> Op { return cx(a, [](Cx z) { return std::sqrt(z); }); });
    im("IMEXP", "e raised to a power", [](Args& a) -> Op { return cx(a, [](Cx z) { return std::exp(z); }); });
    im("IMLN", "The natural logarithm", [](Args& a) -> Op { return cx(a, [](Cx z) { upside(z); return std::log(z); }); });
    im("IMLOG10", "The base 10 logarithm", [](Args& a) -> Op { return cx(a, [](Cx z) { upside(z); return std::log(z) / std::log(10.0); }); });
    im("IMLOG2", "The base 2 logarithm", [](Args& a) -> Op { return cx(a, [](Cx z) { upside(z); return std::log(z) / std::log(2.0); }); });
    im("IMSIN", "The sine", [](Args& a) -> Op { return cx(a, [](Cx z) { return std::sin(z); }); });
    im("IMCOS", "The cosine", [](Args& a) -> Op { return cx(a, [](Cx z) { return std::cos(z); }); });
    im("IMTAN", "The tangent", [](Args& a) -> Op { return cx(a, [](Cx z) { return std::tan(z); }); });
    im("IMSINH", "The hyperbolic sine", [](Args& a) -> Op { return cx(a, [](Cx z) { return std::sinh(z); }); });
    im("IMCOSH", "The hyperbolic cosine", [](Args& a) -> Op { return cx(a, [](Cx z) { return std::cosh(z); }); });
    im("IMSEC", "The secant", [](Args& a) -> Op { return cx(a, [](Cx z) { return upside(std::cos(z)); }); });
    im("IMCSC", "The cosecant", [](Args& a) -> Op { return cx(a, [](Cx z) { return upside(std::sin(z)); }); });
    im("IMCOT", "The cotangent", [](Args& a) -> Op { return cx(a, [](Cx z) { return upside(std::tan(z)); }); });
    im("IMSECH", "The hyperbolic secant", [](Args& a) -> Op { return cx(a, [](Cx z) { return upside(std::cosh(z)); }); });
    im("IMCSCH", "The hyperbolic cosecant", [](Args& a) -> Op { return cx(a, [](Cx z) { return upside(std::sinh(z)); }); });

    const Entries more = {
        {{"COMPLEX", C, "real, imaginary, [letter]", "Makes a complex number, such as 3+4i", 2, 3}, [](Args& a) -> Op {
            const std::string u = a.given(2) ? a.str(2) : "i";
            if (u != "i" && u != "j" && !u.empty()) stop(Err::Value);
            return writeCx({a.num(0), a.num(1)}, u.empty() ? 'i' : u[0]);
        }, "s"},
        {{"IMSUM", C, "number1, …", "Adds complex numbers", 1, -1}, [](Args& a) -> Op { return joined(a, false); }},
        {{"IMPRODUCT", C, "number1, …", "Multiplies complex numbers", 1, -1}, [](Args& a) -> Op { return joined(a, true); }},
        {{"IMSUB", C, "number1, number2", "Subtracts complex numbers", 2, 2}, [](Args& a) -> Op { const Named x = readCx(a.val(0)), y = readCx(a.val(1)); if (x.unit && y.unit && x.unit != y.unit) stop(Err::Value); return writeCx(x.z - y.z, x.unit ? x.unit : y.unit); }, "s"},
        {{"IMDIV", C, "number1, number2", "Divides complex numbers", 2, 2}, [](Args& a) -> Op {
            const Named x = readCx(a.val(0)), y = readCx(a.val(1));
            const double d = std::norm(y.z);
            if (x.unit && y.unit && x.unit != y.unit) stop(Err::Value);
            if (d == 0) stop(Err::Num);
            const Cx n = x.z * std::conj(y.z);
            return writeCx({n.real() / d, n.imag() / d}, x.unit ? x.unit : y.unit);
        }, "s"},
        {{"IMPOWER", C, "number, power", "Raises a complex number to a power", 2, 2}, [](Args& a) -> Op {
            const double n = a.num(1);
            return cx(a, [&](Cx z) { if (z == Cx(0)) { if (n <= 0) stop(Err::Num); return z; } return std::polar(std::pow(std::abs(z), n), std::arg(z) * n); });
        }, "s"},

        {{"BITAND", N, "number1, number2", "The bits that both have", 2, 2}, [](Args& a) -> Op { return Value::number(double(bits(a.num(0)) & bits(a.num(1)))); }, "s"},
        {{"BITOR", N, "number1, number2", "The bits that either has", 2, 2}, [](Args& a) -> Op { return Value::number(double(bits(a.num(0)) | bits(a.num(1)))); }, "s"},
        {{"BITXOR", N, "number1, number2", "The bits that only one has", 2, 2}, [](Args& a) -> Op { return Value::number(double(bits(a.num(0)) ^ bits(a.num(1)))); }, "s"},
        {{"BITLSHIFT", N, "number, places", "Moves bits to the left", 2, 2}, [](Args& a) -> Op { return Value::number(shifted(a.num(0), a.num(1))); }, "s"},
        {{"BITRSHIFT", N, "number, places", "Moves bits to the right", 2, 2}, [](Args& a) -> Op { return Value::number(shifted(a.num(0), -a.num(1))); }, "s"},

        {{"CONVERT", U, "number, from, to", "Changes units, such as \"mi\" to \"km\"", 3, 3}, convert, "s"},
        {{"DELTA", U, "number1, [number2]", "1 if two numbers are equal, otherwise 0", 1, 2}, [](Args& a) -> Op { return Value::number(a.num(0) == a.num(1, 0)); }, "s"},
        {{"GESTEP", U, "number, [step]", "1 if a number is at least the step, otherwise 0", 1, 2}, [](Args& a) -> Op { return Value::number(a.num(0) >= a.num(1, 0)); }, "s"},
        {{"ERF", U, "low, [high]", "The error function", 1, 2}, [](Args& a) -> Op { const double x = std::erf(a.num(0)); return Value::number(a.given(1) ? std::erf(a.num(1)) - x : x); }, "s"},
        {{"ERF.PRECISE", U, "number", "The error function", 1, 1}, [](Args& a) -> Op { return Value::number(std::erf(a.num(0))); }, "s"},
        {{"ERFC", U, "number", "1 minus the error function", 1, 1}, [](Args& a) -> Op { return Value::number(std::erfc(a.num(0))); }, "s"},
        {{"BESSELI", U, "x, order", "The modified Bessel function In(x)", 2, 2}, besselFn<'I'>, "s"},
        {{"BESSELJ", U, "x, order", "The Bessel function Jn(x)", 2, 2}, besselFn<'J'>, "s"},
        {{"BESSELK", U, "x, order", "The modified Bessel function Kn(x)", 2, 2}, besselFn<'K'>, "s"},
        {{"BESSELY", U, "x, order", "The Bessel function Yn(x)", 2, 2}, besselFn<'Y'>, "s"},
    };
    t.insert(t.end(), more.begin(), more.end());
    alias(t, {{"ERFC.PRECISE", "ERFC"}});
}

}  // namespace cells::ev
