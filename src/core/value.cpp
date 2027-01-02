#include "value.h"

#include "vault.h"

#include <cmath>
#include <cstdio>
#include <cwctype>

namespace cells {

static const char* const kErr[] = {"#NULL!", "#DIV/0!", "#VALUE!", "#REF!", "#NAME?",
                                   "#NUM!",  "#N/A",    "#CIRC!",  "#ERROR!", "#SPILL!", "#CALC!"};

const char* errText(Err e) { return kErr[static_cast<int>(e)]; }

bool errFromText(std::string_view s, Err& out) {
    for (int i = 0; i < kErrCount; ++i)
        if (s == kErr[i]) { out = static_cast<Err>(i); return true; }
    return false;
}

Value Value::number(double n) {
    if (!std::isfinite(n)) return error(Err::Num);
    Value v;
    v.type_ = Type::Number;
    v.num_ = n == 0 ? 0 : n;  // no negative zero
    return v;
}
Value Value::text(std::string s) {
    Value v;
    v.type_ = Type::Text;
    v.str_ = std::make_shared<const std::string>(std::move(s));
    return v;
}
Value Value::boolean(bool b) {
    Value v;
    v.type_ = Type::Bool;
    v.num_ = b;
    return v;
}
Value Value::error(Err e, std::string message) {
    Value v;
    v.type_ = Type::Error;
    v.err_ = e;
    if (!message.empty()) v.str_ = std::make_shared<const std::string>(std::move(message));
    return v;
}
const std::string& Value::str() const {
    static const std::string empty;
    return str_ ? *str_ : empty;
}
bool Value::operator==(const Value& o) const {
    if (type_ != o.type_) return false;
    switch (type_) {
        case Type::Blank: return true;
        case Type::Text: return str_ == o.str_ || str() == o.str();
        case Type::Error: return err_ == o.err_ && str() == o.str();
        default: return num_ == o.num_;
    }
}

std::string numberToText(double n) {
    char buf[40];
    const double a = std::fabs(n);
    if (a != 0 && (a >= 1e21 || a < 1e-9)) {
        std::snprintf(buf, sizeof buf, "%.14E", n);
        std::string s = buf;
        const size_t e = s.find('E');
        size_t end = e;
        while (end > 0 && s[end - 1] == '0') --end;
        if (end > 0 && s[end - 1] == '.') --end;
        return s.substr(0, end) + s.substr(e);
    }
    if (a >= 1e15) {
        std::snprintf(buf, sizeof buf, "%.14e", n);
        std::snprintf(buf, sizeof buf, "%.0f", std::strtod(buf, nullptr));
        return buf;
    }
    std::snprintf(buf, sizeof buf, "%.15g", n);
    std::string s = buf;
    if (s.find('e') == std::string::npos) return s;
    // Small numbers: write them out in full rather than as an exponent.
    const int digits = 15 - 1 - static_cast<int>(std::floor(std::log10(a)));
    std::snprintf(buf, sizeof buf, "%.*f", digits, n);
    s = buf;
    while (s.back() == '0') s.pop_back();
    if (s.back() == '.') s.pop_back();
    return s;
}

std::string valueToText(const Value& v) {
    switch (v.type()) {
        case Value::Type::Number: return numberToText(v.num());
        case Value::Type::Text: return masked(v).str();
        case Value::Type::Bool: return v.boolean() ? "TRUE" : "FALSE";
        case Value::Type::Error: return errText(v.err());
        default: return {};
    }
}

std::u32string toU32(std::string_view s) {
    std::u32string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = s[i];
        int n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 0;
        if (n == 0 || i + n > s.size()) { out += U'\uFFFD'; ++i; continue; }
        char32_t cp = n == 1 ? c : c & (0xFF >> (n + 1));
        bool ok = true;
        for (int k = 1; k < n; ++k) {
            if ((static_cast<unsigned char>(s[i + k]) & 0xC0) != 0x80) { ok = false; break; }
            cp = (cp << 6) | (s[i + k] & 0x3F);
        }
        if (!ok) { out += U'\uFFFD'; ++i; continue; }
        out += cp;
        i += n;
    }
    return out;
}
std::string toU8(std::u32string_view s) {
    std::string o;
    for (char32_t c : s) {
        if (c < 0x80) o += char(c);
        else if (c < 0x800) { o += char(0xC0 | c >> 6); o += char(0x80 | (c & 63)); }
        else if (c < 0x10000) { o += char(0xE0 | c >> 12); o += char(0x80 | (c >> 6 & 63)); o += char(0x80 | (c & 63)); }
        else { o += char(0xF0 | c >> 18); o += char(0x80 | (c >> 12 & 63)); o += char(0x80 | (c >> 6 & 63)); o += char(0x80 | (c & 63)); }
    }
    return o;
}

static bool ascii(std::string_view s) {
    for (unsigned char c : s) if (c >= 0x80) return false;
    return true;
}
// Case mapping that doesn't depend on the system locale: Latin-1, Latin Extended-A, Greek, Cyrillic.
static char32_t up(char32_t c) {
    if (c < 0x80) return c >= 'a' && c <= 'z' ? c - 32 : c;
    if ((c >= 0xE0 && c <= 0xFE && c != 0xF7) || (c >= 0x3B1 && c <= 0x3C9 && c != 0x3C2) || (c >= 0x430 && c <= 0x44F)) return c - 32;
    if (c >= 0x450 && c <= 0x45F) return c - 80;
    if ((c >= 0x100 && c <= 0x137) || (c >= 0x14A && c <= 0x177)) return c & ~char32_t(1);
    if ((c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17E)) return c % 2 == 0 ? c - 1 : c;
    return c;
}
static char32_t low(char32_t c) {
    if (c < 0x80) return c >= 'A' && c <= 'Z' ? c + 32 : c;
    if ((c >= 0xC0 && c <= 0xDE && c != 0xD7) || (c >= 0x391 && c <= 0x3A9) || (c >= 0x410 && c <= 0x42F)) return c + 32;
    if (c >= 0x400 && c <= 0x40F) return c + 80;
    if ((c >= 0x100 && c <= 0x137) || (c >= 0x14A && c <= 0x177)) return c | 1;
    if ((c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17E)) return c % 2 == 1 ? c + 1 : c;
    return c;
}
std::string upper(std::string_view s) {
    if (ascii(s)) { std::string o(s); for (char& c : o) if (c >= 'a' && c <= 'z') c -= 32; return o; }
    auto u = toU32(s);
    for (auto& c : u) c = up(c);
    return toU8(u);
}
std::string lower(std::string_view s) {
    if (ascii(s)) { std::string o(s); for (char& c : o) if (c >= 'A' && c <= 'Z') c += 32; return o; }
    auto u = toU32(s);
    for (auto& c : u) c = low(c);
    return toU8(u);
}
std::string trim(std::string_view s) {
    const auto a = s.find_first_not_of(" \t\r\n");
    if (a == s.npos) return {};
    return std::string(s.substr(a, s.find_last_not_of(" \t\r\n") - a + 1));
}

}  // namespace cells
