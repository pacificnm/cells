// Text functions beyond the basic ones in eval.cpp.
#include "evalcore.h"

namespace cells::ev {

// Windows-1252, which CHAR and CODE use.
static const char32_t kHigh[32] = {0x20AC, 0x81, 0x201A, 0x192, 0x201E, 0x2026, 0x2020, 0x2021, 0x2C6, 0x2030, 0x160, 0x2039, 0x152, 0x8D, 0x17D, 0x8F,
                                   0x90, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x2DC, 0x2122, 0x161, 0x203A, 0x153, 0x9D, 0x17E, 0x178};
static std::string fromCode(char32_t c) { return toU8(std::u32string(1, c)); }
static bool letter(char32_t c) { const std::string s = fromCode(c); return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c > 127 && (upper(s) != s || lower(s) != s)); }

static std::string fixed(double x, int digits, bool commas) {
    x = roundTo(x, digits, 0);
    std::string f = commas ? "#,##0" : "0";
    if (digits > 0) f += "." + std::string(std::min(digits, 127), '0');
    return formatValue(Value::number(x), f);
}

// The places where any of the separators is, as (start, length).
struct Cut { size_t at, len; };
static std::vector<Cut> cuts(const std::u32string& s, const std::vector<std::u32string>& by, bool ignoreCase) {
    const std::u32string in = ignoreCase ? toU32(lower(toU8(s))) : s;
    std::vector<Cut> out;
    if (in.size() != s.size()) return cuts(s, by, false);
    for (size_t i = 0; i < in.size();) {
        size_t best = 0;
        for (auto& d : by) {
            const std::u32string w = ignoreCase ? toU32(lower(toU8(d))) : d;
            if (!w.empty() && w.size() > best && in.compare(i, w.size(), w) == 0) best = w.size();
        }
        if (best) { out.push_back({i, best}); i += best; } else ++i;
    }
    return out;
}
static std::vector<std::u32string> separators(Args& a, int i) {
    std::vector<std::u32string> v;
    for (auto& x : a.ev.grid(a.op(i)).v) v.push_back(toU32(toStr(x)));
    return v;
}
static Op around(Args& a, bool before) {
    const std::u32string s = toU32(a.str(0));
    const auto by = separators(a, 1);
    const int n = a.whole(2, 1);
    const bool ic = a.whole(3, 0) == 1, end = a.whole(4, 0) == 1;
    if (n == 0 || std::abs(double(n)) > double(s.size()) + 1) { if (n == 0 || !a.given(5)) stop(n == 0 ? Err::Value : Err::NA); return a.op(5); }
    for (auto& d : by) if (d.empty()) return Value::text(before == (n > 0) ? "" : toU8(s));
    auto c = cuts(s, by, ic);
    if (end) { if (n > 0) c.push_back({s.size(), 0}); else c.insert(c.begin(), {0, 0}); }
    const int k = n > 0 ? n - 1 : int(c.size()) + n;
    if (k < 0 || k >= int(c.size())) { if (a.given(5)) return a.op(5); stop(Err::NA); }
    return Value::text(toU8(before ? s.substr(0, c[k].at) : s.substr(c[k].at + c[k].len)));
}
static std::vector<std::u32string> split(const std::u32string& s, const std::vector<std::u32string>& by, bool skip, bool ic) {
    std::vector<std::u32string> out;
    size_t p = 0;
    auto add = [&](size_t e) { if (!skip || e > p) out.push_back(s.substr(p, e - p)); };
    for (auto [at, len] : cuts(s, by, ic)) { add(at); p = at + len; }
    add(s.size());
    return out;
}
static Op textSplit(Args& a) {
    const std::u32string s = toU32(a.str(0));
    if (!a.given(1) && !a.given(2)) stop(Err::Value);
    const auto cols = a.given(1) ? separators(a, 1) : std::vector<std::u32string>(), rows = a.given(2) ? separators(a, 2) : std::vector<std::u32string>();
    for (auto* l : {&cols, &rows}) for (auto& d : *l) if (d.empty()) stop(Err::Value);
    const bool skip = a.truth(3, false), ic = a.whole(4, 0) == 1;
    const Value pad = a.given(5) ? a.val(5) : Value::error(Err::NA);
    std::vector<std::vector<std::u32string>> all;
    size_t w = 0;
    for (auto& r : split(s, rows, skip, ic)) { all.push_back(split(r, cols, skip, ic)); w = std::max(w, all.back().size()); }
    Matrix m(int(all.size()), int(w));
    for (size_t i = 0; i < all.size(); ++i) for (size_t j = 0; j < w; ++j) m.at(int(i), int(j)) = j < all[i].size() ? Value::text(toU8(all[i][j])) : pad;
    return block(std::move(m));
}
static std::string plain(const Value& v, bool strict) {
    if (v.isError()) return errText(v.err());
    if (!strict || !v.isText()) return valueToText(v);
    std::string o = "\"";
    for (char c : v.str()) { o += c; if (c == '"') o += c; }
    return o + "\"";
}

void addText(Entries& t) {
    static const char* T = "Text";
    const Entries more = {
        {{"CONCATENATE", T, "text1, …", "Joins text together", 1, -1}, [](Args& a) -> Op { std::string o; for (int i = 0; i < a.size(); ++i) { o += a.str(i); if (o.size() > 200000) stop(Err::Value); } return textValue(std::move(o)); }, "s"},
        {{"PROPER", T, "text", "Starts each word with a capital", 1, 1}, [](Args& a) -> Op {
            std::string o;
            bool in = false;
            for (char32_t c : toU32(a.str(0))) { const std::string s = fromCode(c); o += in ? lower(s) : upper(s); in = letter(c); }
            return Value::text(o);
        }, "s"},
        {{"REPT", T, "text, times", "Repeats text", 2, 2}, [](Args& a) -> Op {
            const std::string s = a.str(0);
            const int n = a.whole(1);
            if (n < 0 || double(n) * double(s.size()) > 131068) stop(Err::Value);
            std::string o;
            for (int i = 0; i < n && !s.empty(); ++i) o += s;
            return textValue(std::move(o));
        }, "s"},
        {{"REPLACE", T, "text, start, count, new", "Replaces characters by their place", 4, 4}, [](Args& a) -> Op {
            const std::u32string s = toU32(a.str(0));
            const int st = a.whole(1), n = a.whole(2);
            if (st < 1 || n < 0) stop(Err::Value);
            const size_t p = std::min(size_t(st - 1), s.size()), e = std::min(p + size_t(n), s.size());
            return textValue(toU8(s.substr(0, p)) + a.str(3) + toU8(s.substr(e)));
        }, "s"},
        {{"EXACT", T, "text1, text2", "TRUE if both are the same, matching capitals", 2, 2}, [](Args& a) -> Op { return Value::boolean(a.str(0) == a.str(1)); }, "s"},
        {{"CHAR", T, "number", "The character with a code from 1 to 255", 1, 1}, [](Args& a) -> Op { const int n = a.whole(0); if (n < 1 || n > 255) stop(Err::Value); return Value::text(fromCode(n >= 128 && n < 160 ? kHigh[n - 128] : char32_t(n))); }, "s"},
        {{"CODE", T, "text", "The code of the first character", 1, 1}, [](Args& a) -> Op {
            const std::u32string s = toU32(a.str(0));
            if (s.empty()) stop(Err::Value);
            for (int i = 0; i < 32; ++i) if (kHigh[i] == s[0]) return Value::number(128 + i);
            return Value::number(s[0] < 256 ? double(s[0]) : 63);
        }, "s"},
        {{"UNICHAR", T, "number", "The character with a Unicode number", 1, 1}, [](Args& a) -> Op { const int n = a.whole(0); if (n < 1 || n > 0x10FFFF || (n >= 0xD800 && n < 0xE000)) stop(Err::Value); return Value::text(fromCode(char32_t(n))); }, "s"},
        {{"UNICODE", T, "text", "The Unicode number of the first character", 1, 1}, [](Args& a) -> Op { const std::u32string s = toU32(a.str(0)); if (s.empty()) stop(Err::Value); return Value::number(double(s[0])); }, "s"},
        {{"CLEAN", T, "text", "Removes characters that can't be seen, such as line breaks", 1, 1}, [](Args& a) -> Op { std::string o; for (char c : a.str(0)) if (static_cast<unsigned char>(c) >= 32) o += c; return Value::text(o); }, "s"},
        {{"T", T, "value", "The value if it's text, or nothing", 1, 1}, [](Args& a) -> Op { const Value v = a.ev.at(a.op(0), 0, 0); return v.isError() || v.isText() ? v : Value::text(""); }},
        {{"FIXED", T, "number, [digits], [no_commas]", "Rounds a number and writes it as text", 1, 3}, [](Args& a) -> Op { const int d = a.whole(1, 2); if (d > 127) stop(Err::Value); return Value::text(fixed(a.num(0), d, !a.truth(2, false))); }, "s"},
        {{"DOLLAR", T, "number, [digits]", "Writes a number as money", 1, 2}, [](Args& a) -> Op {
            const int d = a.whole(1, 2);
            if (d > 127) stop(Err::Value);
            const double x = roundTo(a.num(0), d, 0);
            return Value::text(x < 0 ? "($" + fixed(-x, d, true) + ")" : "$" + fixed(x, d, true));
        }, "s"},
        {{"NUMBERVALUE", T, "text, [decimal_mark], [group_mark]", "Turns text into a number, with the marks you say", 1, 3}, [](Args& a) -> Op {
            const std::u32string dec = toU32(a.given(1) ? a.str(1) : "."), grp = toU32(a.given(2) ? a.str(2) : ",");
            if (dec.empty() || grp.empty()) stop(Err::Value);
            std::string o;
            bool seen = false;
            int percent = 0;
            for (char32_t c : toU32(a.str(0))) {
                if (c == ' ' || c == 0xA0) continue;
                if (c == dec[0]) { if (seen) stop(Err::Value); seen = true; o += '.'; }
                else if (c == grp[0]) { if (seen) stop(Err::Value); }
                else if (c == '%') ++percent;
                else { if (percent) stop(Err::Value); o += fromCode(c); }
            }
            if (o.empty()) return Value::number(0);
            const auto n = textToNumber(o);
            if (!n) stop(Err::Value);
            return Value::number(*n / std::pow(100, percent));
        }, "s"},
        {{"TEXTBEFORE", T, "text, separator, [which], [ignore_case], [match_end], [if_none]", "The text before a separator", 2, 6}, [](Args& a) -> Op { return around(a, true); }, "s-ssss"},
        {{"TEXTAFTER", T, "text, separator, [which], [ignore_case], [match_end], [if_none]", "The text after a separator", 2, 6}, [](Args& a) -> Op { return around(a, false); }, "s-ssss"},
        {{"TEXTSPLIT", T, "text, column_separator, [row_separator], [skip_empty], [ignore_case], [fill_with]", "Splits text into cells", 2, 6}, textSplit},
        {{"VALUETOTEXT", T, "value, [exact]", "Writes a value as text", 1, 2}, [](Args& a) -> Op { return Value::text(plain(a.val(0), a.whole(1, 0) == 1)); }, "s"},
        {{"ARRAYTOTEXT", T, "range, [exact]", "Writes a range as text", 1, 2}, [](Args& a) -> Op {
            const Matrix m = a.ev.grid(a.op(0));
            const bool strict = a.whole(1, 0) == 1;
            std::string o = strict ? "{" : "";
            for (int i = 0; i < m.rows; ++i) for (int j = 0; j < m.cols; ++j) { if (i || j) o += strict ? j ? "," : ";" : ", "; o += plain(m.at(i, j), strict); if (o.size() > 200000) stop(Err::Value); }
            return textValue(strict ? o + "}" : o);
        }},
        {{"ENCODEURL", T, "text", "Makes text safe to use in a web address", 1, 1}, [](Args& a) -> Op {
            std::string o;
            for (unsigned char c : a.str(0)) {
                if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '-' || c == '_' || c == '.' || c == '~') o += char(c);
                else { char b[4]; std::snprintf(b, sizeof b, "%%%02X", c); o += b; }
            }
            return textValue(std::move(o));
        }, "s"},
    };
    t.insert(t.end(), more.begin(), more.end());
    alias(t, {{"LENB", "LEN"}, {"LEFTB", "LEFT"}, {"RIGHTB", "RIGHT"}, {"MIDB", "MID"}, {"FINDB", "FIND"}, {"SEARCHB", "SEARCH"}, {"REPLACEB", "REPLACE"}});
}

}  // namespace cells::ev
