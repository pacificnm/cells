// Steps through XML one tag at a time. Prefixes are dropped, so <x:row> reads as <row>.
#pragma once
#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "value.h"

namespace cells {

class Xml {
public:
    enum Event { Start, End, Text, Done };
    explicit Xml(std::string_view s) : s_(s) {}

    std::string_view name;            // for Start and End
    std::vector<std::string_view> path;  // the open tags, this one included

    Event next() {
        if (selfEnd_) { selfEnd_ = false; return End; }
        if (popNext_) { popNext_ = false; if (!path.empty()) path.pop_back(); }
        while (p_ < s_.size()) {
            if (s_[p_] != '<') {
                const size_t e = std::min(s_.find('<', p_), s_.size());
                raw_ = s_.substr(p_, e - p_);
                p_ = e;
                cdata_ = false;
                return Text;
            }
            if (s_.substr(p_, 9) == "<![CDATA[") {
                const size_t e = std::min(s_.find("]]>", p_ + 9), s_.size());
                raw_ = s_.substr(p_ + 9, e - p_ - 9);
                p_ = std::min(e + 3, s_.size());
                cdata_ = true;
                return Text;
            }
            if (s_.substr(p_, 4) == "<!--") { skip("-->"); continue; }
            if (p_ + 1 < s_.size() && (s_[p_ + 1] == '?' || s_[p_ + 1] == '!')) { skip(">"); continue; }
            const bool close = p_ + 1 < s_.size() && s_[p_ + 1] == '/';
            size_t i = p_ + 1 + close;
            const size_t n0 = i;
            while (i < s_.size() && !space(s_[i]) && s_[i] != '>' && s_[i] != '/') ++i;
            name = local(s_.substr(n0, i - n0));
            const size_t a0 = i;
            char q = 0;
            for (; i < s_.size() && (q || s_[i] != '>'); ++i) {  // a ">" may sit inside quotes
                if (q) { if (s_[i] == q) q = 0; }
                else if (s_[i] == '"' || s_[i] == '\'') q = s_[i];
            }
            if (i >= s_.size()) { p_ = i; broken = true; return Done; }
            p_ = i + 1;
            popNext_ = close || s_[i - 1] == '/';
            if (close) return End;
            selfEnd_ = popNext_;
            attrs_ = s_.substr(a0, i - a0 - (selfEnd_ && i > a0 ? 1 : 0));
            path.push_back(name);
            return Start;
        }
        broken = broken || !path.empty();
        return Done;
    }
    bool broken = false;  // it ended in the middle of something

    bool in(std::string_view parent) const { return path.size() > 1 && path[path.size() - 2] == parent; }
    std::string text() const { return cdata_ ? std::string(raw_) : decode(raw_); }
    std::optional<std::string> attr(std::string_view want) const {
        std::string_view v;
        return find(want, v) ? std::optional(decode(v)) : std::nullopt;
    }
    std::string str(std::string_view want) const { return attr(want).value_or(std::string()); }
    double num(std::string_view want, double def) const {
        std::string_view v;
        if (!find(want, v)) return def;
        const std::string t(v);
        char* e = nullptr;
        const double d = std::strtod(t.c_str(), &e);
        return e != t.c_str() && d > -1e300 && d < 1e300 ? d : def;
    }
    int whole(std::string_view want, int def) const { const double d = num(want, def); return d > -2e9 && d < 2e9 ? int(d) : def; }
    bool flag(std::string_view want, bool def = false) const {
        std::string_view v;
        return find(want, v) ? v == "1" || v == "true" || v == "on" : def;
    }

private:
    std::string_view s_, raw_, attrs_;
    size_t p_ = 0;
    bool selfEnd_ = false, popNext_ = false, cdata_ = false;

    static bool space(char c) { return c == ' ' || c == '\n' || c == '\t' || c == '\r'; }
    static std::string_view local(std::string_view n) { const size_t c = n.rfind(':'); return c == n.npos ? n : n.substr(c + 1); }
    void skip(std::string_view end) { const size_t e = s_.find(end, p_); p_ = e == s_.npos ? s_.size() : e + end.size(); }
    bool find(std::string_view want, std::string_view& out) const {
        for (size_t i = 0; i < attrs_.size();) {
            while (i < attrs_.size() && space(attrs_[i])) ++i;
            const size_t n = i;
            while (i < attrs_.size() && attrs_[i] != '=' && !space(attrs_[i])) ++i;
            const std::string_view nm = attrs_.substr(n, i - n);
            while (i < attrs_.size() && attrs_[i] != '"' && attrs_[i] != '\'') ++i;
            if (i >= attrs_.size()) return false;
            const size_t e = attrs_.find(attrs_[i], i + 1);
            if (e == attrs_.npos) return false;
            if (local(nm) == want && nm.substr(0, 6) != "xmlns:") { out = attrs_.substr(i + 1, e - i - 1); return true; }
            i = e + 1;
        }
        return false;
    }
    static std::string decode(std::string_view v) {
        if (v.find('&') == v.npos) return std::string(v);
        std::string o;
        for (size_t i = 0; i < v.size(); ++i) {
            const size_t e = v[i] == '&' ? v.find(';', i) : v.npos;
            if (e == v.npos || e - i > 12) { o += v[i]; continue; }
            const std::string_view n = v.substr(i + 1, e - i - 1);
            if (n == "amp") o += '&';
            else if (n == "lt") o += '<';
            else if (n == "gt") o += '>';
            else if (n == "quot") o += '"';
            else if (n == "apos") o += '\'';
            else if (n.size() > 1 && n[0] == '#') {
                const bool hex = n[1] == 'x' || n[1] == 'X';
                const long c = std::strtol(std::string(n.substr(hex ? 2 : 1)).c_str(), nullptr, hex ? 16 : 10);
                if (c > 0 && c < 0x110000 && (c < 0xD800 || c > 0xDFFF)) o += toU8(std::u32string(1, char32_t(c)));
            } else { o += v[i]; continue; }
            i = e;
        }
        return o;
    }
};

}  // namespace cells
