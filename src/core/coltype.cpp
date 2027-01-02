#include "coltype.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "arrange.h"
#include "eval.h"
#include "format.h"
#include "json.h"

namespace cells {

static const char* const kNames[kKindCount] = {"any", "text", "select", "multi_select", "long_text", "date", "checkbox", "phone", "email", "url", "currency", "percent", "whole_number", "decimal", "link", "encrypted", "created", "created_by", "last_modified", "modified_by", "lookup"};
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
std::string ColumnType::settings() const {
    if (kind == Kind::Lookup) return std::to_string(target) + "," + std::to_string(via) + "," + std::to_string(show);
    return kind == Kind::Link ? std::to_string(target) + (many ? ",many" : "") : format;
}
void ColumnType::setSettings(const std::string& s) {
    if (kind == Kind::Lookup) {
        if (std::sscanf(s.c_str(), "%d,%d,%d", &target, &via, &show) != 3) target = 0, via = show = -1;
        target = std::max(0, target); via = std::clamp(via, -1, kMaxCols - 1); show = std::clamp(show, -1, kMaxCols - 1);
        return;
    }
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
std::string cleanAbout(const std::string& text) {
    std::u32string t;
    for (char32_t c : toU32(text)) if (c == '\n' || (c >= 32 && c != 127)) t += c; else if (c == '\t') t += ' ';
    std::string s = trim(toU8(t));
    if (t = toU32(s); t.size() > size_t(kMaxAbout)) { t.resize(kMaxAbout); s = trim(toU8(t)); }
    return s;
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
    if (v.isBlank() || v.isError() || kind == Kind::Any || filled()) return v;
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
    if (kind == Kind::Any || filled()) return parseInput(typed).value;
    const std::string t = typed[0] == '\'' ? typed.substr(1) : typed;
    if (t.empty()) return {};
    const Value v = convert(Value::text(t), t);
    if (kind == Kind::Percent && v.isNumber() && t.find('%') == t.npos) return Value::number(v.num() / 100);  // 45 means 45%
    return v;
}
bool ColumnType::fits(const Value& v) const {
    if (v.isBlank() || kind == Kind::Any || filled()) return true;
    if (v.isError()) return false;
    if (looks() && rules.loose) return true;
    switch (kind) {
        case Kind::Date: return v.isNumber() && v.num() >= 1 && v.num() < 2958466;
        case Kind::Checkbox: return v.isBool();
        case Kind::Currency: case Kind::Percent: case Kind::Decimal: return v.isNumber();
        case Kind::Whole: return v.isNumber() && std::abs(v.num() - std::round(v.num())) <= 1e-9 * std::max(1.0, std::abs(v.num()));
        case Kind::Text: case Kind::LongText: case Kind::Link: case Kind::Encrypted: return true;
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

// ---- rules ----

Limits ColumnType::limits() const {
    if (kind == Kind::Any || numeric()) return Limits::Numbers;
    if (kind == Kind::Date) return Limits::Dates;
    if (kind == Kind::Text || kind == Kind::LongText) return Limits::Characters;
    if (kind == Kind::Phone) return Limits::Digits;
    return kind == Kind::MultiSelect || (kind == Kind::Link && many) ? Limits::Choices : Limits::None;
}
std::optional<double> ColumnType::limit(const std::string& s) const {
    const Limits l = limits();
    if (l == Limits::None || trim(s).empty()) return {};
    const Value v = l == Limits::Numbers || l == Limits::Dates ? read(trim(s)) : parseInput(trim(s)).value;
    if (!v.isNumber() || (l == Limits::Dates && !fits(v))) return {};
    if (l != Limits::Numbers && l != Limits::Dates && (v.num() < 0 || v.num() > 1e6 || v.num() != std::floor(v.num()))) return {};
    return v.num();
}
static std::vector<std::string> splitDomains(const std::string& s) {
    std::vector<std::string> out;
    std::string at;
    for (char c : s + ",") {
        if (c != ',' && c != ';' && c != ' ' && c != '\n' && c != '\t') { at += c; continue; }
        if (const size_t p = at.find("://"); p != at.npos) at.erase(0, p + 3);
        while (!at.empty() && (at[0] == '@' || at[0] == '.' || at[0] == '*')) at.erase(0, 1);
        while (!at.empty() && at.back() == '/') at.pop_back();
        if (!at.empty() && out.size() < 100) out.push_back(lower(at));
        at.clear();
    }
    return out;
}
std::string ColumnType::badRules() const {
    const Limits l = limits();
    const auto lo = limit(rules.least), hi = limit(rules.most);
    for (auto& [s, n] : {std::pair(rules.least, lo), std::pair(rules.most, hi)}) if (!trim(s).empty() && !n)
        return s + (l == Limits::Dates ? " isn't a date." : l == Limits::Numbers ? " isn't a number." : " isn't a whole number that can be used here.");
    if (lo && hi && *lo > *hi) return l == Limits::Dates ? "The earliest date is after the latest." : l == Limits::Numbers ? "The smallest is larger than the largest." : "The fewest is more than the most.";
    if (l == Limits::Digits && !rules.loose && ((hi && *hi < 7) || (lo && *lo > 15))) return "Phone numbers have 7 to 15 digits.";
    for (auto& d : splitDomains(rules.domains)) if (linkOf(Kind::Email, "a@" + d).empty()) return d + " isn't a domain, such as example.com.";
    return {};
}
static std::string many_(double n, const char* one, const char* more) { return std::to_string(int(n)) + " " + (n == 1 ? one : more); }
std::string ColumnType::rulesText() const {
    std::string o;
    auto add = [&](const std::string& s) { o += (o.empty() ? "" : " ") + s + "."; };
    if (rules.required) add(kind == Kind::Checkbox ? "Has to be checked" : "Required");
    if (looks() && rules.loose) add(std::string("Doesn't have to look like ") + (kind == Kind::Email ? "an email address" : kind == Kind::Url ? "a web address" : "a phone number"));
    const auto lo = limit(rules.least), hi = limit(rules.most);
    auto typed = [&](const std::string& s) { const std::string t = trim(s); return kind == Kind::Percent && t.find('%') == t.npos ? t + "%" : t; };
    switch (const Limits l = limits(); l) {
        case Limits::None: break;
        case Limits::Numbers: if (lo) add("Smallest: " + typed(rules.least)); if (hi) add("Largest: " + typed(rules.most)); break;
        case Limits::Dates: if (lo) add("Earliest: " + typed(rules.least)); if (hi) add("Latest: " + typed(rules.most)); break;
        default: {
            const char *one = l == Limits::Characters ? "character" : l == Limits::Digits ? "digit" : "choice", *more = l == Limits::Characters ? "characters" : l == Limits::Digits ? "digits" : "choices";
            if (lo && *lo > 0) add("At least " + many_(*lo, one, more));
            if (hi) add("At most " + many_(*hi, one, more));
        }
    }
    if (const auto d = splitDomains(rules.domains); !d.empty()) add("Only " + join(d));
    return o;
}
std::string ColumnType::ruleSettings() const {
    if (rules.empty()) return {};
    std::string o = "{";
    auto s = [&](const char* k, const std::string& v) { if (!v.empty()) o += (o.size() > 1 ? "," : "") + ("\"" + std::string(k) + "\":") + jsonString(v); };
    s("required", rules.required ? "yes" : ""); s("loose", rules.loose ? "yes" : ""); s("least", rules.least); s("most", rules.most); s("domains", rules.domains);
    return o + "}";
}
void ColumnType::setRules(std::map<std::string, std::string> m) { rules = {m["required"] == "yes", m["loose"] == "yes", m["least"], m["most"], m["domains"]}; }
void ColumnType::takeRules(const ColumnType& from) {
    rules = from.rules;
    if (from.kind != kind) rules.loose = false;
    if (from.limits() != limits() || (from.kind == Kind::Percent) != (kind == Kind::Percent)) rules.least.clear(), rules.most.clear();
    if (kind != Kind::Email && kind != Kind::Url) rules.domains.clear();
}
std::optional<std::string> ColumnType::breaks(const Value& v, int choices) const {
    if (rules.empty() || v.isError()) return {};
    if (v.isBlank() || (v.isText() && trim(v.str()).empty()) || (kind == Kind::Checkbox && v.isBool() && !v.boolean())) {
        if (!rules.required) return {};
        return kind == Kind::Checkbox ? "This has to be checked." : "This needs an answer.";
    }
    const Limits l = limits();
    const auto lo = limit(rules.least), hi = limit(rules.most);
    auto typed = [&](const std::string& s) { const std::string t = trim(s); return kind == Kind::Percent && t.find('%') == t.npos ? t + "%" : t; };
    if (l == Limits::Numbers || l == Limits::Dates) {
        if (!v.isNumber()) return {};
        const bool date = l == Limits::Dates;
        if (lo && v.num() < *lo) return (date ? "The earliest is " : "The smallest is ") + typed(rules.least) + ".";
        // The last day counts to its end
        if (hi && (date && *hi == std::floor(*hi) ? std::floor(v.num()) : v.num()) > *hi) return (date ? "The latest is " : "The largest is ") + typed(rules.most) + ".";
        return {};
    }
    const std::string text = valueToText(v);
    if (l != Limits::None && (lo || hi)) {
        double n = choices;
        if (l == Limits::Characters) n = double(toU32(text).size());
        if (l == Limits::Digits) {
            std::string d, ext;
            bool plus = false;
            if (!splitPhone(text, d, plus, ext)) d = std::string(std::count_if(text.begin(), text.end(), [](char c) { return c >= '0' && c <= '9'; }), '0');
            n = double(d.size());
        }
        const char *one = l == Limits::Characters ? "character" : l == Limits::Digits ? "digit" : "choice", *more = l == Limits::Characters ? "characters" : l == Limits::Digits ? "digits" : "choices";
        if (lo && n < *lo) return "This needs at least " + many_(*lo, one, more) + ".";
        if (hi && n > *hi) return "This can have " + many_(*hi, one, more) + " at most. It has " + std::to_string(int(n)) + ".";
    }
    if (const auto all = splitDomains(rules.domains); !all.empty() && (kind == Kind::Email || kind == Kind::Url)) {
        std::string h = lower(linkOf(kind, text));
        if (kind == Kind::Email) h.erase(0, std::min(h.size(), h.find('@') + 1));
        else { h.erase(0, std::min(h.size(), h.find("://") + 3)); h = h.substr(0, h.find_first_of("/?#:")); }
        const auto in = [&](const std::string& d) { return h == d || (h.size() > d.size() && h.compare(h.size() - d.size(), d.size(), d) == 0 && h[h.size() - d.size() - 1] == '.'); };
        if (h.empty() || std::none_of(all.begin(), all.end(), in)) return "This has to be at " + join(all) + ".";
    }
    return {};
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
    if (kind != Kind::Link) { if (kind != Kind::Lookup) target = 0, via = show = -1; many = false; } else via = show = -1;
    if (numeric()) setLook(look()); else if (!dated() && kind != Kind::Phone && kind != Kind::Encrypted) format.clear();
    if (filled()) { rules = {}; if (dated() && !isDateFormat(format)) format = "m/d/yyyy h:mm AM/PM"; }
    if (kind == Kind::Date && !isDateFormat(format)) format = "m/d/yyyy";
    if (!looks()) rules.loose = false;
    if (kind != Kind::Email && kind != Kind::Url) rules.domains.clear();
    if (!rules.domains.empty()) rules.domains = join(splitDomains(rules.domains));
    if (limits() == Limits::None) rules.least.clear(), rules.most.clear();
    rules.least = trim(rules.least);
    rules.most = trim(rules.most);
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
