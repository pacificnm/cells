// Just enough JSON for style records: one flat object of strings, numbers and booleans.
#pragma once
#include <cstdio>
#include <map>
#include <string>

namespace cells {

inline std::string jsonString(const std::string& s) {
    std::string o = "\"";
    for (unsigned char c : s) {
        if (c == '"' || c == '\\') { o += '\\'; o += char(c); }
        else if (c < 32) { char b[8]; std::snprintf(b, sizeof b, "\\u%04x", c); o += b; }
        else o += char(c);
    }
    return o + "\"";
}
// Returns what it could read; anything malformed ends the parse.
inline std::map<std::string, std::string> parseFlatJson(const std::string& s) {
    std::map<std::string, std::string> m;
    size_t p = 0;
    auto ws = [&] { while (p < s.size() && (s[p] == ' ' || s[p] == '\n' || s[p] == '\t' || s[p] == '\r')) ++p; };
    auto str = [&](std::string& o) {
        if (p >= s.size() || s[p] != '"') return false;
        for (++p; p < s.size() && s[p] != '"'; ++p) {
            if (s[p] != '\\') { o += s[p]; continue; }
            if (++p >= s.size()) return false;
            if (s[p] == 'n') o += '\n';
            else if (s[p] == 't') o += '\t';
            else if (s[p] == 'u') { if (p + 4 >= s.size()) return false; o += char(std::strtol(s.substr(p + 1, 4).c_str(), nullptr, 16)); p += 4; }
            else o += s[p];
        }
        return p++ < s.size();
    };
    ws();
    if (p >= s.size() || s[p++] != '{') return m;
    for (;;) {
        std::string k, v;
        ws();
        if (!str(k)) return m;
        ws();
        if (p >= s.size() || s[p++] != ':') return m;
        ws();
        if (p < s.size() && s[p] == '"') { if (!str(v)) return m; }
        else while (p < s.size() && s[p] != ',' && s[p] != '}' && s[p] != ' ') v += s[p++];
        m[k] = v;
        ws();
        if (p >= s.size() || s[p++] != ',') return m;
    }
}

}  // namespace cells
