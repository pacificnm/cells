#include "coltype.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "arrange.h"
#include "eval.h"
#include "format.h"

namespace cells {

static const char* const kNames[kKindCount] = {"any", "text", "select", "multi_select", "long_text", "date", "checkbox", "phone", "email", "url", "currency", "percent", "whole_number", "decimal", "link"};
const char* kindName(Kind k) { return kNames[int(k)]; }
bool kindFromName(const std::string& s, Kind& out) {
    for (int i = 0; i < kKindCount; ++i) if (s == kNames[i]) { out = Kind(i); return true; }
    return false;
}

// ---- numbers ----

NumberLook ColumnType::look() const {
    NumberLook l;
    l.commas = kind == Kind::Currency;
    if (kind != Kind::Currency) l.symbol.clear();
    if (kind == Kind::Percent) l.decimals = 0;
    const std::string f = format.substr(0, format.find(';', format.find('"') == format.npos ? 0 : std::min(format.find('"', format.find('"') + 1), format.size())));
    const size_t digit = f.find_last_of("0#");
    if (digit == f.npos || isDateFormat(format)) { if (kind == Kind::Whole) l.decimals = 0; return l; }
    size_t dot = digit;
    while (dot && (f[dot] == '0' || f[dot] == '#')) --dot;
    l.decimals = f[dot] == '.' ? int(std::min<size_t>(digit - dot, 10)) : 0;
    l.commas = f.find("#,") != f.npos;
    if (kind == Kind::Currency) {
        if (const size_t a = f.find('"'); a != f.npos) l.symbol = f.substr(a + 1, std::min(f.find('"', a + 1), f.size()) - a - 1);
        else if (const size_t b = f.find("[$"); b != f.npos) l.symbol = f.substr(b + 2, std::min(f.find_first_of("-]", b), f.size()) - b - 2);
        else for (auto* s : {"$", "\u20AC", "\u00A3", "\u00A5", "\u20B9"}) if (f.find(s) != f.npos) { l.symbol = s; break; }
        const bool red = lower(format).find("[red]") != format.npos, round = format.find('(') != format.npos;
        l.negative = red ? (round ? Negative::RedBrackets : Negative::RedMinus) : round ? Negative::Brackets : Negative::Minus;
    }
    l.symbol = trim(l.symbol);
    if (kind == Kind::Whole) l.decimals = 0;
    return l;
}
void ColumnType::setLook(const NumberLook& l) {
    const int d = kind == Kind::Whole ? 0 : std::clamp(l.decimals, 0, 10);
    std::string n = l.commas ? "#,##0" : "0";
    if (d) n += "." + std::string(d, '0');
    if (kind == Kind::Percent) n += "%";
    if (kind == Kind::Currency) {
        std::u32string s = toU32(trim(l.symbol)), clean;
        for (char32_t c : s) if (c >= 32 && c != '"' && c != ';' && c != '(' && clean.size() < 8) clean += c;
        if (const std::string sign = toU8(clean); !sign.empty()) n = "\"" + sign + (std::isalpha(static_cast<unsigned char>(sign.back())) && clean.size() > 1 ? " " : "") + "\"" + n;
        else n = "\"\"" + n;
        const bool red = l.negative == Negative::RedMinus || l.negative == Negative::RedBrackets, round = l.negative == Negative::Brackets || l.negative == Negative::RedBrackets;
        if (red || round) n += std::string(";") + (red ? "[Red]" : "") + (round ? "(" + n + ")" : "-" + n);
    }
    format = n;
}
// What a column of numbers makes of a text. Days and times aren't numbers here.
static std::optional<double> readNumber(const std::string& text, const std::string& symbol) {
    std::string t = trim(text), f;
    if (const auto n = textToNumber(t, &f)) return isDateFormat(f) ? std::nullopt : n;
    bool hit = false;
    for (const std::string& s : {trim(symbol), std::string("$"), std::string("\u20AC"), std::string("\u00A3"), std::string("\u00A5"), std::string("\u20B9")})
        if (const size_t p = s.empty() ? t.npos : t.find(s); p != t.npos) { t.erase(p, s.size()); hit = true; break; }
    if (!hit) return {};
    std::erase(t, ' ');
    const auto n = textToNumber(t, &f);
    return n && !isDateFormat(f) ? n : std::nullopt;
}
std::string ColumnType::settings() const { return kind == Kind::Link ? std::to_string(target) + (many ? ",many" : "") : format; }
void ColumnType::setSettings(const std::string& s) {
    if (kind != Kind::Link) { format = s; return; }
    target = std::max(0, std::atoi(s.c_str()));
    many = s.find(",many") != s.npos;
}

int ColumnType::option(const std::string& name) const {
    const std::string n = lower(trim(name));
    for (size_t i = 0; i < options.size(); ++i) if (lower(options[i].name) == n) return int(i);
    return -1;
}
int ColumnType::nextColor() const {  // the one used least so far
    int best = kGroupColors[0], least = 1 << 30;
    for (int c : kGroupColors) {
        const int n = int(std::count_if(options.begin(), options.end(), [c](auto& o) { return o.color == c; }));
        if (n < least) { least = n; best = c; }
    }
    return best;
}
std::vector<std::string> ColumnType::parts(const std::string& text) const {
    std::vector<std::string> out;
    if (kind != Kind::MultiSelect) { if (const std::string t = trim(text); !t.empty()) out.push_back(t); return out; }
    std::string t = text;
    for (char& c : t) if (c == '\n' || c == '\r') c = ',';
    const std::string low = lower(t);
    const bool same = low.size() == t.size();
    for (size_t p = 0; p < t.size();) {
        if (t[p] == ',' || t[p] == ' ') { ++p; continue; }
        size_t len = 0;
        if (same) for (auto& o : options) {  // the longest option that ends at a comma
            const std::string n = lower(o.name);
            size_t e = p + n.size();
            if (n.size() <= len || low.compare(p, n.size(), n) != 0) continue;
            while (e < t.size() && t[e] == ' ') ++e;
            if (e >= t.size() || t[e] == ',') len = n.size();
        }
        if (!len) len = std::min(t.find(',', p), t.size()) - p;
        std::string name = trim(t.substr(p, len));
        if (const int i = option(name); i >= 0) name = options[i].name;
        if (!name.empty() && std::none_of(out.begin(), out.end(), [&](auto& x) { return lower(x) == lower(name); })) out.push_back(name);
        p += len;
    }
    return out;
}
std::string ColumnType::join(const std::vector<std::string>& parts) {
    std::string o;
    for (auto& p : parts) o += (o.empty() ? "" : ", ") + p;
    return o;
}

// ---- phone numbers and links ----

static bool splitPhone(const std::string& text, std::string& digits, bool& plus, std::string& ext) {
    std::string s = lower(trim(text));
    if (s.rfind("tel:", 0) == 0) s.erase(0, 4);
    if (const size_t x = s.find_first_of("x#e"); x != s.npos && x) {  // "x12", "ext. 12" or "#12" at the end
        size_t p = x;
        if (s.compare(p, 9, "extension") == 0) p += 9; else if (s.compare(p, 3, "ext") == 0) p += 3; else if (s[p] != 'e') ++p; else return false;
        while (p < s.size() && (s[p] == '.' || s[p] == ' ' || s[p] == ':')) ++p;
        ext = s.substr(p);
        if (ext.empty() || ext.size() > 8 || ext.find_first_not_of("0123456789") != ext.npos) return false;
        s.erase(x);
    }
    for (size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (c >= '0' && c <= '9') digits += c;
        else if (c == '+' && digits.empty() && !plus) plus = true;
        else if (!std::strchr(" ()-./", c)) return false;
    }
    return !digits.empty();
}
std::string tidyPhone(const std::string& text, const std::string& format) {
    const std::string as = trim(text);
    std::string d, ext;
    bool plus = false;
    if (format.empty() || !splitPhone(text, d, plus, ext)) return as;
    std::string o;
    if (d.size() == 11 && d[0] == '1') { o = "+1 "; d.erase(0, 1); }
    else if (plus) return as;
    if (d.size() == 7) o = d.substr(0, 3) + (format.find('.') != format.npos ? "." : "-") + d.substr(3);
    else if (d.size() == 10 && d[0] >= '2') { size_t k = 0; for (char c : format) o += c == '#' && k < d.size() ? d[k++] : c; }
    else return as;
    return ext.empty() ? o : o + " x" + ext;
}
std::string linkOf(Kind k, const std::string& text) {
    std::string s = trim(text);
    if (s.empty() || s.size() > 4000) return {};
    for (unsigned char c : s) if (c <= ' ' || c == '"' || c == '<' || c == '>' || c == '\\') return {};
    auto host = [](const std::string& h) {
        if (h.empty() || h.front() == '.' || h.back() == '.' || h.front() == '-' || h.find("..") != h.npos) return false;
        for (unsigned char c : h) if (!(c >= 128 || std::isalnum(c) || c == '.' || c == '-')) return false;
        return h == "localhost" || (h.find('.') != h.npos && h.size() - h.rfind('.') > 2) || h.find_first_not_of("0123456789.") == h.npos;
    };
    if (k == Kind::Email) {
        if (lower(s).rfind("mailto:", 0) == 0) s.erase(0, 7);
        const size_t at = s.find('@');
        if (!at || at == s.npos || s.find_first_of("@,;:?&/()", at + 1) != s.npos || s.find_first_of(",;:?&/()%") < at || !host(s.substr(at + 1))) return {};
        return "mailto:" + s;
    }
    if (k != Kind::Url) return {};
    size_t p = 0;
    const std::string low = lower(s);
    if (const size_t e = low.find("://"); e != low.npos && e < low.find_first_of("/?#")) {  // only addresses a browser is meant to open
        if (low.compare(0, e, "http") != 0 && low.compare(0, e, "https") != 0) return {};
        p = e + 3;
    }
    std::string h = s.substr(p, s.find_first_of("/?#", p) - p);
    if (const size_t c = h.find(':'); c != h.npos) {
        if (c + 1 == h.size() || h.size() - c > 6 || h.find_first_not_of("0123456789", c + 1) != h.npos) return {};
        h.erase(c);
    }
    if (!host(h)) return {};
    return p ? s : "https://" + s;
}

// ---- values ----

static std::optional<double> readDay(const std::string& text) {
    std::string f;
    const std::string t = trim(text);
    if (const auto n = textToNumber(t, &f); n && isDateFormat(f) && *n >= 1) return n;
    double a, b;
    const double today = std::floor(nowSerial());
    if (dateWords(t, today, a, b) && a == b) return a;
    // "1/5" means this year
    if (const size_t s = t.find('/'); s != t.npos && s && t.find('/', s + 1) == t.npos && t.find_first_not_of("0123456789/") == t.npos)
        if (const auto n = textToNumber(t + "/" + std::to_string(dateFromSerial(today).y), &f); n && isDateFormat(f)) return n;
    return {};
}
static std::optional<bool> readTick(const std::string& text) {
    const std::string t = lower(trim(text));
    for (auto* y : {"true", "yes", "y", "x", "1", "on", "checked", "done", "\u2713", "\u2714", "\u2611", "\u2705", "[x]"}) if (t == y) return true;
    for (auto* n : {"false", "no", "n", "0", "off", "unchecked", "\u2610", "[ ]", "[]"}) if (t == n) return false;
    return {};
}
Value ColumnType::convert(const Value& v, const std::string& shown) const {
    if (v.isBlank() || v.isError() || kind == Kind::Any) return v;
    if (kind == Kind::Date) {
        if (v.isText()) if (const auto d = readDay(v.str())) return Value::number(*d);
        return v;
    }
    if (kind == Kind::Checkbox) {
        if (v.isNumber() && (v.num() == 0 || v.num() == 1)) return Value::boolean(v.num() == 1);
        if (v.isText()) if (const auto t = readTick(v.str())) return Value::boolean(*t);
        return v;
    }
    if (numeric()) {
        if (v.isText()) if (const auto n = readNumber(v.str(), look().symbol)) return Value::number(*n);
        return v;
    }
    const std::string s = v.isText() ? v.str() : kind == Kind::Phone && v.isNumber() ? numberToText(v.num()) : shown;
    auto text = [](std::string t) { return t.empty() ? Value() : Value::text(std::move(t)); };
    switch (kind) {
        case Kind::Select: { const int i = option(s); return i >= 0 ? Value::text(options[i].name) : text(trim(s)); }
        case Kind::MultiSelect: return text(join(parts(s)));
        case Kind::Phone: return text(tidyPhone(s, format));
        case Kind::Email: { std::string t = trim(s); if (lower(t).rfind("mailto:", 0) == 0) t.erase(0, 7); return text(t); }
        case Kind::Url: case Kind::Link: return text(trim(s));
        case Kind::Text: {  // one line: a line break becomes a space
            std::string o;
            for (char c : s) if (c != '\n' && c != '\r') o += c; else if (!o.empty() && o.back() != ' ') o += ' ';
            return text(o);
        }
        default: return text(s);
    }
}
Value ColumnType::read(const std::string& typed) const {
    if (typed.empty()) return {};
    if (kind == Kind::Any) return parseInput(typed).value;
    const std::string t = typed[0] == '\'' ? typed.substr(1) : typed;
    if (t.empty()) return {};
    const Value v = convert(Value::text(t), t);
    if (kind == Kind::Percent && v.isNumber() && t.find('%') == t.npos) return Value::number(v.num() / 100);  // 45 means 45%
    return v;
}
bool ColumnType::fits(const Value& v) const {
    if (v.isBlank() || kind == Kind::Any) return true;
    if (v.isError()) return false;
    switch (kind) {
        case Kind::Date: return v.isNumber() && v.num() >= 1 && v.num() < 2958466;
        case Kind::Checkbox: return v.isBool();
        case Kind::Currency: case Kind::Percent: case Kind::Decimal: return v.isNumber();
        case Kind::Whole: return v.isNumber() && std::abs(v.num() - std::round(v.num())) <= 1e-9 * std::max(1.0, std::abs(v.num()));
        case Kind::Text: case Kind::LongText: case Kind::Link: return true;
        case Kind::Select: return option(valueToText(v)) >= 0;
        case Kind::MultiSelect: for (auto& p : parts(valueToText(v))) if (option(p) < 0) return false; return true;
        case Kind::Phone: {
            std::string d, ext;
            bool plus = false;
            return splitPhone(valueToText(v), d, plus, ext) && d.size() >= 7 && d.size() <= 15;
        }
        default: return !linkOf(kind, valueToText(v)).empty();
    }
}
Value ColumnType::order(const Value& v) const {
    if (kind == Kind::Checkbox && v.isBlank()) return Value::boolean(false);
    if (picks() && v.isText()) if (const auto p = parts(v.str()); !p.empty()) if (const int i = option(p[0]); i >= 0) {
        // Cells with several options go by the first one, then the next. Five decide.
        double n = 0, unit = 1;
        for (size_t k = 0; k < p.size() && k < 5; ++k, unit /= 1001) n += (option(p[k]) + 1) * unit;
        return Value::number(n);
    }
    return v;
}
void ColumnType::tidy() {
    if (!picks()) options.clear();
    if (kind != Kind::Link) { target = 0; many = false; }
    if (numeric()) setLook(look()); else if (kind != Kind::Date && kind != Kind::Phone) format.clear();
    if (kind == Kind::Date && !isDateFormat(format)) format = "m/d/yyyy";
    std::vector<Option> all = std::move(options);
    options.clear();
    for (auto& o : all) {
        std::u32string t = toU32(o.name);
        for (auto& c : t) if (c < 32) c = ' ';
        if (t.size() > 200) t.resize(200);
        const std::string n = trim(toU8(t));
        if (!n.empty() && option(n) < 0 && options.size() < 1000) options.push_back({n, o.color & 0xFFFFFF});
    }
}

// ---- formatted text ----

std::string richEscape(const std::string& t) {
    std::string o;
    for (char c : t) if (c == '&') o += "&amp;"; else if (c == '<') o += "&lt;"; else if (c == '>') o += "&gt;"; else if (c == '"') o += "&quot;"; else if (c == '\n') o += "<br>"; else o += c;
    return o;
}
static std::string unescape(const std::string& s) {
    std::string o;
    for (size_t i = 0; i < s.size(); ++i) {
        bool hit = false;
        if (s[i] == '&') for (auto [k, c] : {std::pair("&amp;", '&'), std::pair("&lt;", '<'), std::pair("&gt;", '>'), std::pair("&quot;", '"')})
            if (s.compare(i, std::strlen(k), k) == 0) { o += c; i += std::strlen(k) - 1; hit = true; break; }
        if (!hit) o += s[i];
    }
    return o;
}
std::string richToPlain(const std::string& r) {
    std::string o;
    for (size_t p = 0; p < r.size();) {
        const size_t a = std::min(r.find('<', p), r.size());
        o += unescape(r.substr(p, a - p));
        if (a >= r.size()) break;
        const size_t e = std::min(r.find('>', a), r.size());
        const std::string tag = r.substr(a + 1, e - a - 1);
        if (tag == "br" || tag == "/p" || tag == "/h2" || tag == "/li") o += '\n';
        p = e + 1;
    }
    if (!o.empty() && o.back() == '\n') o.pop_back();
    return o;
}
std::string richReplace(const std::string& r, const std::string& from, const std::string& to, bool matchCase) {
    auto change = [&](const std::string& t) {
        const std::string hay = matchCase ? t : lower(t), what = matchCase ? from : lower(from);
        if (hay.size() != t.size() || what.empty()) return t;
        std::string o;
        size_t p = 0;
        for (size_t q; (q = hay.find(what, p)) != hay.npos; p = q + what.size()) o += t.substr(p, q - p) + to;
        return o + t.substr(p);
    };
    std::string o;
    for (size_t p = 0; p < r.size();) {
        const size_t a = std::min(r.find('<', p), r.size());
        o += richEscape(change(unescape(r.substr(p, a - p))));
        const size_t e = std::min(r.find('>', a), r.size());
        if (a < r.size()) o += r.substr(a, e - a + 1);
        p = std::max(a, e) + 1;
    }
    return richToPlain(o) == change(richToPlain(r)) ? o : std::string();
}

}  // namespace cells
