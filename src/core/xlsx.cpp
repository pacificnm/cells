#include "xlsx.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <set>
#include <unordered_set>

#include "arrange.h"
#include "eval.h"
#include "format.h"
#include "xml.h"
#include "zip.h"

namespace cells {

using K = Expr::Kind;

namespace {

constexpr size_t kMaxItems = 5000;       // of each kind in the report
constexpr size_t kMaxFormula = 32768;

std::string plural(size_t n, const std::string& one, const std::string& many) {
    std::string s = formatValue(Value::number(double(n)), "#,##0");
    return s + " " + (n == 1 ? one : many);
}

// Text in Excel files writes odd characters as _x000D_.
std::string unescape(const std::string& s) {
    if (s.find("_x") == s.npos && s.find('\r') == s.npos) return s;
    std::string o;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '_' && i + 6 < s.size() && s[i + 1] == 'x' && s[i + 6] == '_' && s.find_first_not_of("0123456789abcdefABCDEF", i + 2) == i + 6) {
            const long c = std::strtol(s.substr(i + 2, 4).c_str(), nullptr, 16);
            if (c >= 32 || c == '\n' || c == '\t') { if (c < 0xD800 || c > 0xDFFF) o += toU8(std::u32string(1, char32_t(c))); }
            else if (c == '\r' && s.compare(i + 7, 1, "\n") != 0) o += '\n';
            i += 6;
        } else if (s[i] == '\r') { if (i + 1 >= s.size() || s[i + 1] != '\n') o += '\n'; }
        else o += s[i];
    }
    return o;
}

struct Rel { std::string type, target; bool external = false; };
using Rels = std::map<std::string, Rel>;

struct Table {
    int sheet = 0;
    Range all;
    int head = 1, totals = 0;
    std::vector<std::string> cols;  // in small letters
};

// Why a formula can't be kept.
struct Unsupported { std::string why; };

int channel(double v) { return std::clamp(int(v * 255 + 0.5), 0, 255); }
int tinted(int rgb, double tint) {
    if (tint == 0) return rgb;
    const double r = (rgb >> 16) / 255.0, g = (rgb >> 8 & 255) / 255.0, b = (rgb & 255) / 255.0;
    const double hi = std::max({r, g, b}), lo = std::min({r, g, b}), d = hi - lo;
    double l = (hi + lo) / 2, h = 0;
    const double s = d == 0 ? 0 : d / (1 - std::fabs(2 * l - 1));
    if (d != 0) h = hi == r ? std::fmod((g - b) / d + 6, 6) : hi == g ? (b - r) / d + 2 : (r - g) / d + 4;
    l = std::clamp(tint < 0 ? l * (1 + tint) : l * (1 - tint) + tint, 0.0, 1.0);
    const double c = (1 - std::fabs(2 * l - 1)) * s, x = c * (1 - std::fabs(std::fmod(h, 2) - 1)), m = l - c / 2;
    const double t[6][3] = {{c, x, 0}, {x, c, 0}, {0, c, x}, {0, x, c}, {x, 0, c}, {c, 0, x}};
    const double* p = t[std::clamp(int(h), 0, 5)];
    return channel(p[0] + m) << 16 | channel(p[1] + m) << 8 | channel(p[2] + m);
}

const char* builtinFormat(int id) {
    switch (id) {
        case 1: return "0"; case 2: return "0.00"; case 3: return "#,##0"; case 4: return "#,##0.00";
        case 5: return "$#,##0_);($#,##0)"; case 6: return "$#,##0_);[Red]($#,##0)"; case 7: return "$#,##0.00_);($#,##0.00)"; case 8: return "$#,##0.00_);[Red]($#,##0.00)";
        case 9: return "0%"; case 10: return "0.00%"; case 11: return "0.00E+00"; case 12: return "# ?/?"; case 13: return "# ?\?/?\?";
        case 14: return "m/d/yyyy"; case 15: return "d-mmm-yy"; case 16: return "d-mmm"; case 17: return "mmm-yy";
        case 18: return "h:mm AM/PM"; case 19: return "h:mm:ss AM/PM"; case 20: return "h:mm"; case 21: return "h:mm:ss"; case 22: return "m/d/yyyy h:mm";
        case 37: return "#,##0_);(#,##0)"; case 38: return "#,##0_);[Red](#,##0)"; case 39: return "#,##0.00_);(#,##0.00)"; case 40: return "#,##0.00_);[Red](#,##0.00)";
        case 41: return "_(* #,##0_);_(* (#,##0);_(* \"-\"_);_(@_)"; case 42: return "_($* #,##0_);_($* (#,##0);_($* \"-\"_);_(@_)";
        case 43: return "_(* #,##0.00_);_(* (#,##0.00);_(* \"-\"?\?_);_(@_)"; case 44: return "_($* #,##0.00_);_($* (#,##0.00);_($* \"-\"?\?_);_(@_)";
        case 45: return "mm:ss"; case 46: return "[h]:mm:ss"; case 47: return "mm:ss.0"; case 48: return "##0.0E+0"; case 49: return "@";
        default: return "";
    }
}
// A calendar date rather than a time or a length of time.
bool calendarFormat(const std::string& f) {
    if (!isDateFormat(f)) return false;
    bool q = false;
    for (size_t i = 0; i < f.size() && f[i] != ';'; ++i) {
        if (f[i] == '"') q = !q;
        else if (q) continue;
        else if (f[i] == '\\') ++i;
        else if (f[i] == '[') { i = f.find(']', i); if (i == f.npos) return false; }
        else if (std::strchr("yYdD", f[i])) return true;
    }
    return false;
}

struct Importer {
    Workbook& wb;
    ImportReport& rep;
    Zip zip;
    std::string error;

    struct Tab { std::string name, state, part; int id = 0; };
    std::vector<Tab> tabs;
    std::map<std::string, std::string> names;                       // defined names, small letters
    std::map<std::pair<int, std::string>, std::string> localNames;  // by position of their sheet
    std::map<std::string, Table> tables;
    std::vector<Value> strings;
    std::vector<int> theme;
    std::vector<Style> formats;           // the workbook's cell formats
    std::vector<std::array<int, 2>> styleIds;  // ours, for usual and for tall rows
    bool date1904 = false, trusted = true;
    std::map<std::string, int> missing;
    struct Block { int sheet; Range area; std::map<std::pair<int, int>, Value> values; };
    std::vector<Block> blocks;                     // formulas that fill several cells, with what Excel showed
    std::vector<std::pair<CellKey, Value>> shown;  // formulas, with the value Excel had
    std::map<int, int> marked;                     // by sheet: the row that a table or filter buttons say holds names
    int merged = 0, links = 0, condSheets = 0, checks = 0, filters = 0, locked = 0, sparks = 0;

    bool answers = false;

    Importer(Workbook& w, ImportReport& r) : wb(w), rep(r) {}
    bool fail(const char* m) { error = m; return false; }

    // ---- parts ----

    static std::string resolve(const std::string& base, const std::string& target) {
        if (!target.empty() && target[0] == '/') return target.substr(1);
        std::vector<std::string> v;
        const std::string all = base.substr(0, base.rfind('/') + 1) + target;
        for (size_t p = 0; p <= all.size();) {
            const size_t e = std::min(all.find('/', p), all.size());
            const std::string s = all.substr(p, e - p);
            if (s == "..") { if (!v.empty()) v.pop_back(); }
            else if (!s.empty() && s != ".") v.push_back(s);
            p = e + 1;
        }
        std::string o;
        for (auto& s : v) o += (o.empty() ? "" : "/") + s;
        return o;
    }
    Rels rels(const std::string& part) {
        const size_t cut = part.rfind('/') == part.npos ? 0 : part.rfind('/') + 1;
        std::string s;
        Rels out;
        if (!zip.read(part.substr(0, cut) + "_rels/" + part.substr(cut) + ".rels", s)) return out;
        Xml x(s);
        for (auto e = x.next(); e != Xml::Done; e = x.next())
            if (e == Xml::Start && x.name == "Relationship") {
                Rel r;
                r.type = x.str("Type");
                r.type = r.type.substr(r.type.rfind('/') + 1);
                r.external = x.str("TargetMode") == "External";
                r.target = r.external ? x.str("Target") : resolve(part, x.str("Target"));
                out[x.str("Id")] = r;
            }
        return out;
    }
    static std::string partOf(const Rels& r, const char* type) {
        for (auto& [id, x] : r) if (x.type == type && !x.external) return x.target;
        return {};
    }

    void readStrings(const std::string& part) {
        std::string s;
        if (part.empty() || !zip.read(part, s)) return;
        Xml x(s);
        std::string t;
        int quiet = 0;  // inside a pronunciation guide
        for (auto e = x.next(); e != Xml::Done; e = x.next()) {
            if (e == Xml::Start && x.name == "si") t.clear();
            else if (x.name == "rPh" && e != Xml::Text) quiet += e == Xml::Start ? 1 : -1;
            else if (e == Xml::Text && !quiet && !x.path.empty() && x.path.back() == "t") t += x.text();
            else if (e == Xml::End && x.name == "si") strings.push_back(Value::text(unescape(t)));
        }
    }
    void readTheme(const std::string& part) {
        std::string s;
        if (part.empty() || !zip.read(part, s)) return;
        Xml x(s);
        for (auto e = x.next(); e != Xml::Done; e = x.next())
            if (e == Xml::Start && x.path.size() > 2 && x.path[x.path.size() - 3] == "clrScheme") {
                const std::string v = x.name == "sysClr" ? x.str("lastClr") : x.str("val");
                theme.push_back(int(std::strtol(v.c_str(), nullptr, 16) & 0xFFFFFF));
            }
        // The file lists dark before light; cells count light first.
        if (theme.size() > 3) { std::swap(theme[0], theme[1]); std::swap(theme[2], theme[3]); }
    }
    std::vector<int> palette;
    int color(const Xml& x) const {
        if (x.flag("auto")) return -1;
        const double tint = std::clamp(x.num("tint", 0), -1.0, 1.0);
        if (auto v = x.attr("rgb")) {
            if (v->size() < 6) return -1;
            return tinted(int(std::strtol(v->substr(v->size() - 6).c_str(), nullptr, 16) & 0xFFFFFF), tint);
        }
        if (const int t = x.whole("theme", -1); t >= 0) return t < int(theme.size()) ? tinted(theme[t], tint) : -1;
        const int i = x.whole("indexed", -1);
        return i >= 0 && i < int(palette.size()) ? tinted(palette[i], tint) : -1;
    }
    void readStyles(const std::string& part) {
        static const int usual[] = {0x000000, 0xFFFFFF, 0xFF0000, 0x00FF00, 0x0000FF, 0xFFFF00, 0xFF00FF, 0x00FFFF,
            0x000000, 0xFFFFFF, 0xFF0000, 0x00FF00, 0x0000FF, 0xFFFF00, 0xFF00FF, 0x00FFFF, 0x800000, 0x008000, 0x000080, 0x808000, 0x800080, 0x008080, 0xC0C0C0, 0x808080,
            0x9999FF, 0x993366, 0xFFFFCC, 0xCCFFFF, 0x660066, 0xFF8080, 0x0066CC, 0xCCCCFF, 0x000080, 0xFF00FF, 0xFFFF00, 0x00FFFF, 0x800080, 0x800000, 0x008080, 0x0000FF,
            0x00CCFF, 0xCCFFFF, 0xCCFFCC, 0xFFFF99, 0x99CCFF, 0xFF99CC, 0xCC99FF, 0xFFCC99, 0x3366FF, 0x33CCCC, 0x99CC00, 0xFFCC00, 0xFF9900, 0xFF6600, 0x666699, 0x969696,
            0x003366, 0x339966, 0x003300, 0x333300, 0x993300, 0x993366, 0x333399, 0x333333};
        palette.assign(std::begin(usual), std::end(usual));
        std::string s;
        if (!part.empty() && zip.read(part, s)) {
            {   // A workbook's own palette comes last in the file but is needed first.
                Xml x(s);
                size_t n = 0;
                for (auto e = x.next(); e != Xml::Done; e = x.next())
                    if (e == Xml::Start && x.name == "rgbColor" && n < palette.size()) palette[n++] = int(std::strtol(x.str("rgb").c_str(), nullptr, 16) & 0xFFFFFF);
            }
            struct Font { std::string name; double size = 0; bool b = false, i = false, u = false, s = false; int color = -1; };
            std::vector<Font> fonts;
            std::vector<int> fills;
            std::vector<Borders> borders;
            std::map<int, std::string> codes;
            Line* edge = nullptr;
            Xml x(s);
            for (auto e = x.next(); e != Xml::Done; e = x.next()) {
                if (e != Xml::Start || x.path.size() < 3) continue;
                const auto top = x.path[1];
                const size_t depth = x.path.size();
                if (top == "numFmts") { if (x.name == "numFmt") codes[x.whole("numFmtId", 0)] = x.str("formatCode"); }
                else if (top == "fonts") {
                    if (depth == 3) { fonts.emplace_back(); continue; }
                    Font& f = fonts.back();
                    if (x.name == "name") f.name = x.str("val");
                    else if (x.name == "sz") f.size = x.num("val", 0);
                    else if (x.name == "b") f.b = x.flag("val", true);
                    else if (x.name == "i") f.i = x.flag("val", true);
                    else if (x.name == "strike") f.s = x.flag("val", true);
                    else if (x.name == "u") f.u = x.str("val") != "none";
                    else if (x.name == "color") f.color = x.whole("theme", -1) == 1 && !x.num("tint", 0) ? -1 : color(x);
                } else if (top == "fills") {
                    if (depth == 3) { fills.push_back(-1); solid = false; }
                    else if (x.name == "patternFill") { const auto t = x.str("patternType"); solid = !t.empty() && t != "none" && !(t == "gray125" && fills.size() == 2); }
                    else if (x.name == "fgColor") { if (solid) fills.back() = color(x); }
                    else if (x.name == "color" && fills.back() < 0) fills.back() = color(x);  // the first color of a blend
                } else if (top == "borders") {
                    if (depth == 3) { borders.emplace_back(); borders.back().down = x.flag("diagonalDown"); borders.back().up = x.flag("diagonalUp"); edge = nullptr; continue; }
                    Borders& b = borders.back();
                    if (depth == 4) {
                        edge = x.name == "top" ? &b.side[Top] : x.name == "right" || x.name == "end" ? &b.side[Right] : x.name == "bottom" ? &b.side[Bottom] : x.name == "left" || x.name == "start" ? &b.side[Left] : x.name == "diagonal" ? &b.diagonal : nullptr;
                        if (edge) edge->kind = lineKind(x.str("style"));
                    } else if (x.name == "color" && edge && *edge) edge->color = x.whole("theme", -1) == 1 && !x.num("tint", 0) ? -1 : color(x);
                } else if (top == "cellXfs") {
                    if (x.name == "xf") {
                        Style n;
                        const int fmt = x.whole("numFmtId", 0), font = x.whole("fontId", 0), fill = x.whole("fillId", 0), border = x.whole("borderId", 0);
                        n.format = codes.count(fmt) ? codes[fmt] : builtinFormat(fmt);
                        if (lower(n.format) == "general" || n.format.size() > 255) n.format.clear();
                        if (fill >= 0 && fill < int(fills.size())) n.fill = fills[fill];
                        if (border >= 0 && border < int(borders.size())) {
                            n.borders = borders[border];
                            if (!n.borders.crossed()) { n.borders.diagonal = {}; n.borders.down = n.borders.up = false; }
                            // Black is how most programs write the automatic color, which stays readable in the dark look
                            for (Line* l : {&n.borders.side[0], &n.borders.side[1], &n.borders.side[2], &n.borders.side[3], &n.borders.diagonal}) if (!l->color) l->color = -1;
                        }
                        if (font >= 0 && font < int(fonts.size())) {
                            const Font &f = fonts[font], &d = fonts[0];
                            static const std::set<std::string> plain = {"calibri", "aptos", "aptos narrow", "arial", "liberation sans", "helvetica", "helvetica neue"};
                            n.bold = f.b; n.italic = f.i; n.underline = f.u; n.strike = f.s; n.color = f.color;
                            // The workbook's everyday font becomes the everyday font here.
                            if (f.name != d.name || !plain.count(lower(d.name))) n.font = f.name;
                            if (f.size != d.size || d.size < 9 || d.size > 12) n.size = std::clamp(int(f.size + 0.5), 0, 400);
                        }
                        // Automatic text has to stay readable on the cell's own color, also in the dark look.
                        if (n.fill >= 0 && n.color < 0) n.color = 0;
                        else if (n.fill < 0 && n.color == 0) n.color = -1;
                        formats.push_back(n);
                    } else if (x.name == "alignment" && !formats.empty()) {
                        Style& n = formats.back();
                        const auto h = x.str("horizontal"), v = x.str("vertical");
                        n.align = h == "left" || h == "justify" || h == "fill" || h == "distributed" ? 1 : h == "center" || h == "centerContinuous" ? 2 : h == "right" ? 3 : 0;
                        n.valign = v == "top" ? 1 : v == "bottom" ? 2 : v.empty() ? 0 : 3;  // 3: middle, said out loud
                        n.wrap = x.flag("wrapText");
                    }
                }
            }
        }
        if (formats.empty()) formats.emplace_back();
        for (Style st : formats) {
            std::array<int, 2> id;
            const int v = st.valign;
            st.valign = v == 1 ? 1 : 0;
            id[0] = wb.internStyle(st);  // in an ordinary row, bottom and middle look the same
            st.valign = v == 1 ? 1 : v == 3 ? 0 : 2;
            id[1] = wb.internStyle(st);
            styleIds.push_back(id);
        }
    }
    bool solid = false;
    int styleId(int xf, bool tall) const { return xf >= 0 && xf < int(styleIds.size()) ? styleIds[xf][tall] : 0; }

    bool readWorkbook() {
        const Rels top = rels("");
        const std::string part = partOf(top, "officeDocument");
        std::string s;
        if (part.empty() || !zip.read(part, s)) {
            for (const char* p : {"xl/workbook.bin", "mimetype"}) if (zip.has(p))
                return fail(p[0] == 'x' ? "Cells can't read .xlsb workbooks. Open it in Excel, save it as an Excel Workbook (.xlsx), then import that."
                                        : "This isn't an Excel workbook. Save it as an Excel Workbook (.xlsx), then import that.");
            return fail("This file is damaged, or isn't an Excel workbook.");
        }
        if (part.size() > 4 && lower(part).rfind(".bin") == part.size() - 4)
            return fail("Cells can't read .xlsb workbooks. Open it in Excel, save it as an Excel Workbook (.xlsx), then import that.");
        const Rels r = rels(part);
        Xml x(s);
        std::string name, text;
        int scope = -1;
        int other = 0;
        for (auto e = x.next(); e != Xml::Done; e = x.next()) {
            if (e == Xml::Start) {
                if (x.name == "workbookPr") date1904 = x.flag("date1904");
                else if (x.name == "calcPr") trusted = !x.flag("fullCalcOnLoad");
                else if (x.name == "sheet" && x.in("sheets")) {
                    Tab t;
                    t.name = unescape(x.str("name"));
                    t.state = x.str("state");
                    const auto i = r.find(x.str("id"));
                    if (i != r.end() && i->second.type == "worksheet") t.part = i->second.target;
                    else ++other;
                    tabs.push_back(t);
                } else if (x.name == "definedName") { name = lower(x.str("name")); scope = x.whole("localSheetId", -1); text.clear(); }
            } else if (e == Xml::Text) { if (!x.path.empty() && x.path.back() == "definedName") text += x.text(); }
            else if (x.name == "definedName") { if (scope >= 0) localNames[{scope, name}] = text; else names[name] = text; }
        }
        if (x.broken) return fail("This workbook is damaged, so Cells couldn't read all of it.");
        std::string hidden;
        int hiddenCount = 0;
        for (auto& t : tabs) {
            if (t.part.empty()) continue;
            std::string why, n = t.name;
            if (!validSheetName(n, &why)) n.clear();
            t.id = wb.addSheet(n);
            ++rep.sheets;
            if (t.state == "hidden" || t.state == "veryHidden") { hidden += (hiddenCount++ ? ", " : "") + wb.sheetName(t.id); }
        }
        if (!rep.sheets) return fail("This workbook has no sheets that Cells can read.");
        if (hiddenCount) rep.notes.push_back((hiddenCount == 1 ? "This sheet was hidden in Excel and now shows: " : "These sheets were hidden in Excel and now show: ") + hidden + ".");
        if (other) rep.left.push_back(plural(other, "chart or macro sheet", "chart or macro sheets"));
        readTheme(partOf(r, "theme"));
        readStyles(partOf(r, "styles"));
        readStrings(partOf(r, "sharedStrings"));
        for (auto& t : tabs) if (t.id) for (auto& [id, q] : rels(t.part)) if (q.type == "table" && !q.external) readTable(q.target, t.id);
        return true;
    }
    static std::optional<Range> range(const std::string& s) {
        const auto v = findRefs(s);
        return v.size() == 1 && v[0].start == 0 && v[0].length == s.size() ? std::optional(v[0].range) : std::nullopt;
    }
    void readTable(const std::string& part, int sheet) {
        std::string s;
        if (!zip.read(part, s)) return;
        Xml x(s);
        Table t;
        std::string name;
        t.sheet = sheet;
        for (auto e = x.next(); e != Xml::Done; e = x.next()) {
            if (e != Xml::Start) continue;
            if (x.name == "table") {
                name = lower(x.str("displayName"));
                const auto g = range(x.str("ref"));
                if (!g) return;
                t.all = *g;
                t.head = x.whole("headerRowCount", 1);
                t.totals = x.whole("totalsRowCount", 0);
            } else if (x.name == "tableColumn") t.cols.push_back(lower(unescape(x.str("name"))));
        }
        if (!name.empty() && t.head >= 0 && t.totals >= 0) { tables[name] = t; if (t.head == 1) marked.try_emplace(sheet, t.all.r0); }
    }

    // ---- formulas ----

    // Turns what is between a table's square brackets into cells.
    std::string tableRef(const Table& t, const std::string& in, int own, int row) {
        std::vector<std::string> items;
        bool toRange = false, thisRow = false;
        std::string s = in;
        if (!s.empty() && s[0] == '@') { thisRow = true; s.erase(0, 1); }
        if (s.find('[') == 0) {
            for (size_t i = 0; i < s.size(); ++i) {
                if (s[i] == ':') { toRange = true; continue; }
                if (s[i] != '[') continue;
                std::string item;
                for (++i; i < s.size() && s[i] != ']'; ++i) { if (s[i] == '\'' && i + 1 < s.size()) item += s[i++]; item += s[i]; }
                items.push_back(item);
            }
        } else if (!s.empty()) items.push_back(s);
        bool all = false, data = false, head = false, totals = false;
        std::vector<int> cols;
        for (auto& i : items) {
            const std::string n = lower(i);
            if (n == "#all") all = true;
            else if (n == "#data") data = true;
            else if (n == "#headers") head = true;
            else if (n == "#totals") totals = true;
            else if (n == "#this row") thisRow = true;
            else {
                std::string plain;
                for (size_t k = 0; k < n.size(); ++k) { if (n[k] == '\'' && k + 1 < n.size()) ++k; plain += n[k]; }
                const auto c = std::find(t.cols.begin(), t.cols.end(), unescape(plain));
                if (c == t.cols.end()) throw Unsupported{"uses a table column that isn't there"};
                cols.push_back(int(c - t.cols.begin()));
            }
        }
        Range g = t.all;
        if (!cols.empty()) { g.c0 = t.all.c0 + std::min(cols.front(), cols.back()); g.c1 = t.all.c0 + std::max(cols.front(), cols.back()); }
        if (cols.size() > 2 || (cols.size() == 2 && !toRange)) throw Unsupported{"uses a table in a way Cells can't read"};
        const int first = t.all.r0 + t.head, last = t.all.r1 - t.totals;
        if (thisRow) {
            if (row < first || row > last) throw Unsupported{"uses a table row that isn't there"};
            g.r0 = g.r1 = row;
        } else if (!all) {
            if (!head && !totals) data = true;
            if ((head && !t.head) || (totals && !t.totals) || (head && totals && !data)) throw Unsupported{"uses a part of a table that isn't there"};
            g.r0 = head ? t.all.r0 : data ? first : last + 1;
            g.r1 = totals ? t.all.r1 : data ? last : first - 1;
        }
        if (g.r0 > g.r1) throw Unsupported{"uses an empty table"};
        auto end = [&](int r, int c) { return "$" + colName(c) + (thisRow ? "" : "$") + std::to_string(r + 1); };
        std::string o = t.sheet == own ? "" : quoteSheet(wb.sheetName(t.sheet)) + "!";
        o += end(g.r0, g.c0);
        if (g.r0 != g.r1 || g.c0 != g.c1) o += ":" + end(g.r1, g.c1);
        return o;
    }

    std::string named(const std::string& name, int tab, int own, int row, int col, int depth) {
        auto i = localNames.find({tab, name});
        const std::string* def = i != localNames.end() ? &i->second : nullptr;
        if (!def) if (auto j = names.find(name); j != names.end()) def = &j->second;
        if (!def) throw Unsupported{"uses a name that isn't in the workbook"};
        if (depth > 16) throw Unsupported{"uses names that point at each other"};
        const std::string text = translate(*def, tab, own, row, col, depth + 1);
        ParseResult p = parse(text);
        if (!p.expr) throw Unsupported{"uses the name " + name + ", which Cells can't read"};
        // Names count from cell A1, and wrap around at the edges of the sheet.
        const ExprPtr e = mapRefs(p.expr, [&](const ExprPtr& r) -> ExprPtr {
            auto n = std::make_shared<Expr>(*r);
            if (n->sheet == own) n->sheet = 0;
            auto move = [&](RefEnd& x) {
                if (!x.absRow && !r->wholeCols) x.row = (x.row + row) % kMaxRows;
                if (!x.absCol && !r->wholeRows) x.col = (x.col + col) % kMaxCols;
            };
            move(n->a);
            if (r->kind == K::Range) {
                move(n->b);
                if (n->a.row > n->b.row || n->a.col > n->b.col) return refError();
            }
            return n;
        });
        const std::string o = printFormula(e, [this](int id) { return wb.sheetName(id); });
        const bool simple = e->kind == K::Ref || e->kind == K::Range || e->kind == K::Number || e->kind == K::Text || e->kind == K::Paren || e->kind == K::Call;
        return simple ? o : "(" + o + ")";
    }
    ParseResult parse(const std::string& t) const { return parseFormula(t, [this](const std::string& n) { return wb.sheetByName(n); }); }

    static bool wordStart(char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_' || c == '\\' || (c & 0x80); }
    static bool word(char c) { return wordStart(c) || (c >= '0' && c <= '9') || c == '.' || c == '?'; }

    // `tab` is the sheet whose names count first, and `own` the id of the sheet the formula is on.
    // Rewrites the way Excel stores a formula into the way Cells reads one: names and table
    // columns become cells, and markers for newer functions go away.
    std::string translate(const std::string& s, int tab, int own, int row, int col, int depth = 0) {
        std::string o;
        std::set<std::string> unknown;
        auto isCol = [](std::string_view w) { return w.size() <= 3 && std::all_of(w.begin(), w.end(), [](char c) { return (c | 32) >= 'a' && (c | 32) <= 'z'; }); };
        for (size_t p = 0; p < s.size();) {
            if (o.size() > kMaxFormula) throw Unsupported{"is too long"};
            const char c = s[p];
            if (c == '"') {
                size_t e = p + 1;
                while (e < s.size() && (s[e] != '"' || (e + 1 < s.size() && s[e + 1] == '"'))) e += s[e] == '"' ? 2 : 1;
                e = std::min(e + 1, s.size());
                o += s.substr(p, e - p);
                p = e;
            } else if (c == '#') {
                size_t n = 0;
                for (int i = 0; i < kErrCount && !n; ++i) if (const std::string_view t = errText(Err(i)); s.compare(p, t.size(), t) == 0) n = t.size();
                if (!n) throw Unsupported{"uses a formula that fills several cells"};
                o += s.substr(p, n);
                p += n;
            } else if (c == '[') throw Unsupported{"uses another workbook"};
            else if (c == '\'' || wordStart(c)) {
                size_t e = p + 1;
                std::string w;
                if (c == '\'') {
                    for (; e < s.size(); ++e) { if (s[e] == '\'') { if (e + 1 < s.size() && s[e + 1] == '\'') ++e; else break; } w += s[e]; }
                    if (++e > s.size()) throw Unsupported{"couldn't be read"};
                    if (e >= s.size() || s[e] != '!') throw Unsupported{"couldn't be read"};
                } else { while (e < s.size() && word(s[e])) ++e; w = s.substr(p, e - p); }
                const char n = e < s.size() ? s[e] : 0;
                if (n == '!') {
                    if (w.find('[') != w.npos) throw Unsupported{"uses another workbook"};
                    int at = -1;
                    for (size_t i = 0; i < tabs.size(); ++i) if (lower(tabs[i].name) == lower(w)) at = int(i);
                    p = e + 1;
                    if (s.compare(p, 5, "#REF!") == 0) { o += "#REF!"; p += 5; continue; }
                    if (at < 0 || !tabs[at].id) throw Unsupported{w.find(':') != w.npos ? "adds up across several sheets at once" : "uses a sheet that isn't there"};
                    size_t q = p;
                    while (q < s.size() && (word(s[q]) || s[q] == '$')) ++q;
                    const std::string t = s.substr(p, q - p);
                    if (!t.empty() && wordStart(t[0]) && !looksLikeCell(t) && !(isCol(t) && q < s.size() && s[q] == ':')) { o += named(lower(t), at, own, row, col, depth); p = q; }
                    else { o += quoteSheet(wb.sheetName(tabs[at].id)) + "!" + t; p = q; }
                    continue;
                }
                if (c == '\'') throw Unsupported{"couldn't be read"};
                std::string u = upper(w);
                if (n == '(') {
                    for (const char* pre : {"_XLFN.", "_XLWS.", "_XLUDF."}) if (u.rfind(pre, 0) == 0) u.erase(0, std::strlen(pre));
                    if ((u == "TRUE" || u == "FALSE") && s.compare(e, 2, "()") == 0) { o += u; p = e + 2; continue; }
                    if (u.rfind("_XLPM.", 0) == 0) { o += w.substr(6); p = e; continue; }  // something made with LAMBDA
                    if (!findBuiltin(u) && !wb.engine().find(u)) unknown.insert(u);
                    o += u;
                } else if (n == '[') {
                    const auto t = tables.find(lower(w));
                    size_t q = e, level = 0;
                    for (; q < s.size(); ++q) {
                        if (s[q] == '\'') { ++q; continue; }
                        if (s[q] == '[') ++level;
                        else if (s[q] == ']' && --level == 0) break;
                    }
                    if (t == tables.end() || q >= s.size()) throw Unsupported{"uses a table Cells can't read"};
                    o += tableRef(t->second, s.substr(e + 1, q - e - 1), own, row);
                    e = q + 1;
                } else if (u.rfind("_XLPM.", 0) == 0) o += w.substr(6);  // a name from LET or LAMBDA
                else if (u == "TRUE" || u == "FALSE" || looksLikeCell(w) || (isCol(w) && (n == ':' || (p && s[p - 1] == ':')))) o += w;
                else if (const auto t = tables.find(lower(w)); t != tables.end()) o += tableRef(t->second, "", own, row);
                else if (!unknown.empty()) o += w;  // it can't be kept anyway, and the function is the better reason
                else o += named(lower(w), tab, own, row, col, depth);
                p = e;
            } else if (c == '$' || (c >= '0' && c <= '9')) {
                size_t e = p + 1;
                while (e < s.size() && (word(s[e]) || s[e] == '$')) ++e;
                o += s.substr(p, e - p);
                p = e;
            } else { o += c; ++p; }
        }
        if (!unknown.empty()) {
            std::string list;
            for (auto& f : unknown) { ++missing[f]; list += (list.empty() ? "" : ", ") + f; }
            throw Unsupported{"uses " + list};
        }
        return o;
    }

    void note(std::vector<ImportReport::Item>& v, size_t& count, int sheet, int r, int c, const std::string& f, const std::string& why) {
        if (++count <= kMaxItems) v.push_back({sheet, r, c, "=" + f, why});
    }

    // ---- sheets ----

    struct Shared { ExprPtr expr; std::string text, why; int row = 0, col = 0; };

    void shift1904(Value& v, const std::string& format) const {
        if (date1904 && v.isNumber() && v.num() >= 0 && calendarFormat(format)) v = Value::number(v.num() + 1462);
    }
    Value value(const std::string& type, const std::string& raw, bool present) const {
        if (type == "s") { const long i = std::strtol(raw.c_str(), nullptr, 10); return present && i >= 0 && i < long(strings.size()) ? strings[i] : Value(); }
        if (type == "str" || type == "inlineStr") return Value::text(unescape(raw));
        if (!present || raw.empty()) return {};
        if (type == "b") return Value::boolean(raw == "1" || raw == "true");
        if (type == "e") { Err e; return Value::error(errFromText(raw, e) ? e : Err::NA); }
        if (type == "d") {
            int y = 0, mo = 0, d = 0, h = 0, mi = 0;
            double sec = 0;
            if (std::sscanf(raw.c_str(), "%d-%d-%dT%d:%d:%lf", &y, &mo, &d, &h, &mi, &sec) < 3 || y < 1900 || y > 9999 || mo < 1 || mo > 12 || d < 1 || d > 31) return Value::text(raw);
            return Value::number(serialFromDate(y, mo, d) + (h * 3600 + mi * 60 + sec) / 86400);
        }
        char* e = nullptr;
        const double n = std::strtod(raw.c_str(), &e);
        return e && !*e ? Value::number(n) : Value::text(raw);
    }

    bool readSheet(int tab) {
        const int id = tabs[tab].id;
        std::string s;
        if (!zip.read(tabs[tab].part, s)) return fail("This workbook is damaged, or too large, so Cells couldn't read all of it.");
        Xml x(s);
        std::unordered_map<int, Shared> shared;
        std::vector<Range> merges;
        std::vector<size_t> open;  // blocks that later rows are part of
        std::vector<std::pair<int, int>> firstOfMerge;
        int row = -1, col = -1, xf = 0;
        bool tall = false, inCell = false, hasV = false, hasF = false, cond = false, valid = false;
        std::string type, v, f, fType, fRef;
        int fSi = -1;
        for (auto e = x.next(); e != Xml::Done; e = x.next()) {
            if (e == Xml::Text) {
                if (!inCell || x.path.empty()) continue;
                const auto n = x.path.back();
                if (n == "v") v += x.text();
                else if (n == "f") f += x.text();
                else if (n == "t" && std::find(x.path.begin(), x.path.end(), "rPh") == x.path.end()) { v += x.text(); hasV = true; }
                continue;
            }
            if (e == Xml::End) {
                if (x.name != "c" || !inCell) continue;
                inCell = false;
                if (row < 0 || row >= kMaxRows || col < 0 || col >= kMaxCols) continue;
                Cell cell;
                cell.style = styleId(xf, tall);
                cell.value = value(type, v, hasV);
                shift1904(cell.value, wb.style(cell.style).format);
                if (hasF) formula(cell, tab, row, col, f, fType, fRef, fSi, shared, open, type == "str" || !v.empty());
                else if (!open.empty()) {  // filled in by a formula in another cell
                    std::erase_if(open, [&](size_t i) { return blocks[i].area.r1 < row; });
                    for (size_t i : open) if (blocks[i].area.contains(row, col)) { blocks[i].values[{row, col}] = std::move(cell.value); cell.value = Value(); ++rep.cells; break; }
                }
                if (cell.formula) ++rep.formulas;
                if (cell.formula || !cell.value.isBlank()) ++rep.cells;
                if (!cell.empty()) wb.setCell(id, row, col, std::move(cell));
                continue;
            }
            const auto n = x.name;
            if (n == "c") {
                inCell = true; hasV = hasF = false;
                v.clear(); f.clear(); fType.clear(); fRef.clear(); fSi = -1;
                ++col;
                if (auto r = x.attr("r")) if (auto g = range(*r)) { row = g->r0; col = g->c0; }
                xf = x.whole("s", 0);
                type = x.str("t");
            } else if (n == "v" && inCell) hasV = true;
            else if (n == "f" && inCell) { hasF = true; fType = x.str("t"); fRef = x.str("ref"); fSi = x.whole("si", -1); }
            else if (n == "row") {
                row = x.whole("r", row + 2) - 1;
                col = -1;
                tall = false;
                if (row < 0 || row >= kMaxRows) continue;
                const double px = x.num("ht", 0) * 4 / 3;
                const bool custom = x.flag("customHeight");
                if (x.flag("hidden")) wb.setSize(id, true, row, row, 0);
                // Ordinary rows are 20 pixels in Excel and 28 here, so only rows that stand out keep their height.
                else if (px > 28 || (custom && px > 0 && px < 17)) wb.setSize(id, true, row, row, std::clamp(int(px + 0.5), 2, 546));
                tall = px > 34;
                if (x.flag("customFormat")) if (const int st = styleId(x.whole("s", 0), false)) wb.setLineStyle(id, true, row, row, st);
            } else if (n == "col") {
                const int a = std::max(1, x.whole("min", 1)) - 1, b = std::min(kMaxCols, x.whole("max", 1)) - 1;
                if (x.flag("hidden")) wb.setSize(id, false, a, b, 0);
                else if (const double w = x.num("width", 0); w > 0) wb.setSize(id, false, a, b, std::clamp(int(w * 7.4 + 0.5), 8, 1900));
                if (const int st = styleId(x.whole("style", 0), false)) wb.setLineStyle(id, false, a, b, st);
            } else if (n == "pane") {
                const auto st = x.str("state");
                if (st == "frozen" || st == "frozenSplit") wb.setFreeze(id, x.whole("ySplit", 0), x.whole("xSplit", 0));
            } else if (n == "mergeCell") { ++merged; if (auto g = range(x.str("ref"))) merges.push_back(*g); }
            else if (n == "hyperlink") ++links;
            else if (n == "conditionalFormatting") cond = true;
            else if (n == "dataValidation") valid = true;
            else if (n == "autoFilter") { ++filters; if (auto g = range(x.str("ref"))) marked[id] = g->r0; }
            else if (n == "sheetProtection") locked += x.flag("sheet");
            else if (n == "sparklineGroup") ++sparks;
        }
        if (x.broken) return fail("This workbook is damaged, so Cells couldn't read all of it.");
        condSheets += cond;
        checks += valid;
        // A centered title across merged cells would be cut off in its one narrow cell.
        for (auto& g : merges) {
            const Style& st = wb.styleAt(id, g.r0, g.c0);
            if (g.c1 > g.c0 && st.align == 2 && !wb.sheet(id)->at(g.r0, g.c0).empty()) {
                Cell c = wb.sheet(id)->at(g.r0, g.c0);
                Style l = st;
                l.align = 1;
                c.style = wb.internStyle(l);
                wb.setCell(id, g.r0, g.c0, c);
            }
        }
        return true;
    }

    void formula(Cell& cell, int tab, int row, int col, const std::string& f, const std::string& type, const std::string& ref, int si,
                 std::unordered_map<int, Shared>& shared, std::vector<size_t>& open, bool has) {
        const int id = tabs[tab].id;
        has = has && trusted;
        if (answers && has) return;
        std::string why, text = f;
        ExprPtr e;
        int dr = 0, dc = 0;  // from the cell that `text` was written for
        try {
            if (type == "shared" && f.empty()) {
                const auto i = shared.find(si);
                if (i == shared.end()) throw Unsupported{"couldn't be read"};
                text = i->second.text;
                dr = row - i->second.row;
                dc = col - i->second.col;
                if (!i->second.expr) {
                    if (i->second.why.rfind("uses ", 0) == 0) {  // count what it lacks once for every cell
                        const std::string list = i->second.why.substr(5);
                        for (size_t p = 0; p < list.size();) { const size_t q = std::min(list.find(", ", p), list.size()); if (auto m = missing.find(list.substr(p, q - p)); m != missing.end()) ++m->second; p = q + 2; }
                    }
                    throw Unsupported{i->second.why};
                }
                e = offsetRefs(i->second.expr, dr, dc);
                text = printFormula(e, [this](int s) { return wb.sheetName(s); });
            } else {
                if (type == "dataTable") throw Unsupported{"is part of an Excel data table"};
                ParseResult p = parse(translate(f, tab, id, row, col));
                if (!p.expr) throw Unsupported{"is written in a way Cells can't read"};
                e = p.expr;
                if (type == "array") if (auto g = range(ref); g && g->r0 == row && g->c0 == col && !(*g == Range{row, col, row, col})) { open.push_back(blocks.size()); blocks.push_back({id, *g, {}}); }
            }
        } catch (const Unsupported& u) { why = u.why; }
        if (type == "shared" && !f.empty()) shared[si] = {e, f, why, row, col};
        if (e) {
            cell.formula = e;
            if (has) shown.emplace_back(key(id, row, col), cell.value);
            return;
        }
        // The value Excel last showed stands in for the formula. Without one, the formula stays, and shows an error.
        if (!has) {
            if (const ParseResult p = parse(text); p.expr) cell.formula = offsetRefs(p.expr, dr, dc);
            else cell.value = Value::text("=" + text);
            if (trusted) why += "; the file has no saved value for it";
        }
        note(rep.fixed, rep.fixedCount, id, row, col, text, why);
    }

    // ---- checking the answers against Excel's ----

    static bool same(const Value& a, const Value& b) {
        if (a.isNumber() && b.isNumber()) return std::fabs(a.num() - b.num()) <= 1e-9 * std::max({std::fabs(a.num()), std::fabs(b.num()), 1e-3});
        if (a.type() == b.type()) return a.isError() ? a.err() == b.err() : a == b;
        auto empty = [](const Value& v) { return v.isBlank() || (v.isNumber() && v.num() == 0) || (v.isText() && v.str().empty()); };
        return a.isBlank() || b.isBlank() ? empty(a) && empty(b) : false;
    }
    // Older formulas work on one cell of a range: the one on their own row or column. Excel marks
    // the ones that fill several cells, so any other gets the @ that says so.
    static ExprPtr oneCell(const ExprPtr& e) {
        auto wrap = [](const ExprPtr& x) { auto n = std::make_shared<Expr>(); n->kind = K::Call; n->text = "SINGLE"; n->args = {x}; return ExprPtr(n); };
        if (e->kind == K::Range) return wrap(e);
        const bool op = e->kind == K::Binary || e->kind == K::Unary || e->kind == K::Percent || e->kind == K::Paren;
        if (!op && e->kind != K::Call) return e;
        const bool logic = e->text == "IF" || e->text == "IFERROR" || e->text == "IFNA";
        auto n = std::make_shared<Expr>(*e);
        for (size_t i = 0; i < n->args.size(); ++i) if (op || logic || takesOneValue(e->text, int(i))) n->args[i] = oneCell(n->args[i]);
        return n;
    }
    void single() {
        std::set<CellKey> several;
        for (auto& b : blocks) several.insert(key(b.sheet, b.area.r0, b.area.c0));
        for (bool whole : {false, true}) {
            std::vector<CellKey> todo;
            for (int id : wb.order()) for (auto& [at, s] : wb.sheet(id)->spills) if (const CellKey k = key(id, at.first, at.second); !several.count(k)) todo.push_back(k);
            if (todo.empty()) return;
            wb.begin();
            for (CellKey k : todo) {
                Cell c = wb.sheet(keySheet(k))->at(keyRow(k), keyCol(k));
                ExprPtr e = oneCell(c.formula);
                if (whole) { auto n = std::make_shared<Expr>(); n->kind = K::Call; n->text = "SINGLE"; n->args = {c.formula}; e = n; }
                c.formula = e;
                wb.setCell(keySheet(k), keyRow(k), keyCol(k), c);
            }
            wb.commit();
        }
    }
    // Where a formula doesn't fill the same cells with the same values, Excel's values stand in.
    void checkBlocks() {
        if (!trusted) return;
        for (int round = 0; round < 8; ++round) {
            bool changed = false;
            for (auto& b : blocks) {
                const Sheet& s = *wb.sheet(b.sheet);
                const Range g = b.area;
                const Cell first = s.at(g.r0, g.c0);
                if (!first.formula) continue;
                bool steady = true;
                visit(first.formula, [&](const Expr& e) { steady = steady && !(e.kind == K::Call && isUnsteady(e.text)); });
                const auto i = s.spills.find({g.r0, g.c0});
                bool ok = i != s.spills.end() && !i->second.blocked;
                if (ok && steady) {
                    ok = i->second.rows == g.r1 - g.r0 + 1 && i->second.cols == g.c1 - g.c0 + 1;
                    for (int r = g.r0; ok && r <= g.r1; ++r) for (int c = g.c0; ok && c <= g.c1; ++c) {
                        if (r == g.r0 && c == g.c0) continue;
                        const auto v = b.values.find({r, c});
                        ok = same(s.at(r, c).value, v == b.values.end() ? Value() : v->second);
                    }
                    for (auto& [k, v] : shown) if (ok && k == key(b.sheet, g.r0, g.c0)) ok = same(first.value, v);
                }
                if (ok) continue;
                changed = true;
                wb.begin();
                Cell c = first;
                note(rep.fixed, rep.fixedCount, b.sheet, g.r0, g.c0, wb.inputText(b.sheet, g.r0, g.c0).substr(1), "fills " + rangeName(g) + " with other answers in Cells");
                c.formula = nullptr;
                for (auto& [k, v] : shown) if (k == key(b.sheet, g.r0, g.c0)) c.value = v;
                wb.setCell(b.sheet, g.r0, g.c0, c);
                --rep.formulas;
                wb.commit();
                wb.begin();
                for (auto& [at, v] : b.values) { Cell x = wb.sheet(b.sheet)->at(at.first, at.second); x.value = v; x.spilled = false; wb.setCell(b.sheet, at.first, at.second, x); }
                wb.commit();
            }
            if (!changed) break;
        }
    }
    void check() {
        using Bad = std::unordered_map<int, std::map<int, std::vector<int>>>;  // sheet, column, sorted rows
        std::vector<size_t> bad;
        auto find = [&] {
            bad.clear();
            for (size_t i = 0; i < shown.size(); ++i) {
                const CellKey k = shown[i].first;
                const Cell& c = wb.sheet(keySheet(k))->at(keyRow(k), keyCol(k));
                if (c.formula && !same(c.value, shown[i].second)) bad.push_back(i);
            }
        };
        // The cells where a difference starts, leaving out those that only pass one along.
        auto roots = [&](const std::vector<size_t>& from) {
            Bad at;
            for (size_t i : from) at[keySheet(shown[i].first)][keyCol(shown[i].first)].push_back(keyRow(shown[i].first));
            for (auto& [s, cols] : at) for (auto& [c, rows] : cols) std::sort(rows.begin(), rows.end());
            std::vector<size_t> out;
            for (size_t i : from) {
                const CellKey k = shown[i].first;
                bool passed = false;
                visit(wb.sheet(keySheet(k))->at(keyRow(k), keyCol(k)).formula, [&](const Expr& e) {
                    if (passed || (e.kind != K::Ref && e.kind != K::Range)) return;
                    const auto s = at.find(e.sheet ? e.sheet : keySheet(k));
                    if (s == at.end()) return;
                    const Range g = e.range();
                    for (auto c = s->second.lower_bound(g.c0); !passed && c != s->second.end() && c->first <= g.c1; ++c) {
                        const auto r = std::lower_bound(c->second.begin(), c->second.end(), g.r0);
                        passed = r != c->second.end() && *r <= g.r1;
                    }
                });
                if (!passed) out.push_back(i);
            }
            return out;
        };
        auto text = [&](CellKey k) { return wb.inputText(keySheet(k), keyRow(k), keyCol(k)).substr(1); };
        auto shows = [](const Value& v) { return v.isBlank() ? std::string("nothing") : valueToText(v); };
        // Where Cells ends in an error and Excel didn't, Excel's value stands in.
        for (int round = 0; round < 8; ++round) {
            find();
            std::vector<size_t> err;
            for (size_t i : bad) {
                const CellKey k = shown[i].first;
                if (wb.valueAt(keySheet(k), keyRow(k), keyCol(k)).isError() && !shown[i].second.isError()) err.push_back(i);
            }
            if (err.empty()) break;
            std::vector<size_t> start = round < 7 ? roots(err) : err;
            if (start.empty()) start = err;  // a circle
            wb.begin();
            for (size_t i : start) {
                const CellKey k = shown[i].first;
                const int s = keySheet(k), r = keyRow(k), c = keyCol(k);
                const Value now = wb.valueAt(s, r, c);
                note(rep.fixed, rep.fixedCount, s, r, c, text(k), "gives " + shows(now) + " in Cells");
                Cell cell = wb.sheet(s)->at(r, c);
                cell.formula = nullptr;
                cell.value = shown[i].second;
                wb.setCell(s, r, c, cell);
                --rep.formulas;
            }
            wb.commit();
        }
        for (size_t i : roots(bad)) {
            const CellKey k = shown[i].first;
            const int s = keySheet(k), r = keyRow(k), c = keyCol(k);
            bool moves = false;
            visit(wb.sheet(s)->at(r, c).formula, [&](const Expr& e) { moves = moves || (e.kind == K::Call && isUnsteady(e.text)); });
            if (!moves) note(rep.differs, rep.differsCount, s, r, c, text(k), "Excel had " + shows(shown[i].second) + ", Cells gets " + shows(wb.valueAt(s, r, c)));
        }
    }

    void leftovers() {
        int charts = 0, pictures = 0, comments = 0, pivots = 0, macros = 0;
        zip.each([&](const std::string& n) {
            auto is = [&](const char* dir, const char* end) { return n.rfind(dir, 0) == 0 && n.size() > std::strlen(end) && n.compare(n.size() - std::strlen(end), n.npos, end) == 0; };
            charts += is("xl/charts/chart", ".xml");
            pictures += n.rfind("xl/media/", 0) == 0;
            comments += is("xl/comments", ".xml");
            pivots += is("xl/pivottables/pivottable", ".xml");
            macros += is("xl/", "vbaproject.bin");
        });
        auto add = [&](int n, const char* one, const char* many) { if (n) rep.left.push_back(plural(n, one, many)); };
        add(charts, "chart", "charts");
        add(pictures, "picture", "pictures");
        add(pivots, "pivot table (its last results are kept as plain cells)", "pivot tables (their last results are kept as plain cells)");
        add(int(tables.size()), "table's Excel look and buttons (its cells are all here)", "tables' Excel look and buttons (their cells are all here)");
        add(merged, "merged area (its text is in the first cell)", "merged areas (their text is in the first cell)");
        add(condSheets, "sheet's conditional formatting", "sheets' conditional formatting");
        add(checks, "sheet's data validation and drop-down lists", "sheets' data validation and drop-down lists");
        add(comments, "sheet's comments", "sheets' comments");
        add(links, "link to click (its text is kept)", "links to click (their text is kept)");
        add(filters, "filter button row (filtered rows stay hidden)", "filter button rows (filtered rows stay hidden)");
        add(sparks, "group of sparklines", "groups of sparklines");
        add(locked, "sheet's protection", "sheets' protection");
        if (macros) rep.left.push_back("Macros");
    }

    // Names at the top of a sheet go in the column headers. Where it could as well be data, the person decides later.
    void nameColumns() {
        for (int id : wb.order()) {
            const auto m = marked.find(id);
            const int top = wb.sheet(id)->used().r0;
            const NamesGuess g = guessNames(wb, id, m != marked.end() && m->second == top);
            if (!g.rows) continue;
            if (!g.sure) { wb.setNameRows(id, g.rows); continue; }
            std::string why;
            if (!wb.rowToTitles(id, top, &why)) { rep.notes.push_back(wb.sheetName(id) + ": the names in row " + std::to_string(top + 1) + " didn't become column titles. " + why); continue; }
            rep.titled.push_back(wb.sheetName(id));
            for (auto* l : {&rep.fixed, &rep.differs}) for (auto& i : *l) if (i.sheet == id) i.row -= g.rows;
        }
    }

    bool run(const std::string& path, bool titles) {
        if (!zip.open(path, &error)) {
            const std::string& d = zip.raw();
            if (d.compare(0, 4, "\xD0\xCF\x11\xE0") == 0) {
                std::string locked;
                for (char c : std::string("EncryptedPackage")) { locked += c; locked += '\0'; }
                return fail(d.find(locked) != d.npos ? "This workbook is protected with a password. Remove the password in Excel, then import it."
                                                     : "This is an older Excel file (.xls). Open it in Excel, save it as an Excel Workbook (.xlsx), then import that.");
            }
            return false;
        }
        wb.begin();
        bool ok = readWorkbook();
        for (size_t i = 0; ok && i < tabs.size(); ++i) if (tabs[i].id) ok = readSheet(int(i));
        wb.commit();
        if (!ok) return false;
        single();
        checkBlocks();
        check();
        leftovers();
        if (titles) nameColumns();
        rep.saved = trusted;
        for (auto& [f, n] : missing) rep.missing.emplace_back(f, n);
        std::stable_sort(rep.missing.begin(), rep.missing.end(), [](auto& a, auto& b) { return a.second > b.second; });
        if (!trusted && rep.formulas) rep.notes.push_back("The file has no saved answers, so Cells worked everything out and couldn't compare with Excel.");
        return true;
    }
};

}  // namespace

bool isExcelFile(const std::string& path) {
    const std::string p = lower(path);
    for (const char* e : {".xlsx", ".xlsm", ".xltx", ".xltm", ".xls", ".xlsb", ".xlt"})
        if (p.size() > std::strlen(e) && p.compare(p.size() - std::strlen(e), p.npos, e) == 0) return true;
    return false;
}

bool importExcel(const std::string& path, Workbook& wb, ImportReport& rep, std::string* error, bool titles, bool answers) {
    rep = {};
    Importer im(wb, rep);
    im.answers = answers;
    const bool columns = wb.rowColumns;
    wb.rowColumns = false;  // not until everything has its place
    const bool ok = im.run(path, titles);
    wb.rowColumns = columns;
    if (ok && columns) for (int id : std::vector<int>(wb.order())) wb.addRowColumns(id);
    if (ok) return true;
    if (error) *error = im.error;
    return false;
}

std::string ImportReport::text(const Workbook& wb) const {
    std::string o;
    auto list = [&](const std::vector<Item>& v, size_t count) {
        for (auto& i : v) o += "  " + quoteSheet(wb.sheetName(i.sheet)) + "!" + cellName(i.row, i.col) + "   " + i.formula + "   (" + i.detail + ")\n";
        if (count > v.size()) o += "  and " + std::to_string(count - v.size()) + " more\n";
    };
    if (fixedCount) {
        o += saved ? "Formulas that Cells can't work out. These cells hold the value Excel last showed, and won't update:\n"
                   : "Formulas that Cells can't work out. The file has no saved values for them, so these cells don't show an answer:\n";
        list(fixed, fixedCount);
        if (!missing.empty()) {
            o += "Functions Cells doesn't have yet: ";
            for (size_t i = 0; i < missing.size(); ++i) o += (i ? ", " : "") + missing[i].first + " (" + std::to_string(missing[i].second) + ")";
            o += "\n";
        }
        o += "\n";
    }
    if (differsCount) { o += "Formulas with a different answer than in Excel:\n"; list(differs, differsCount); o += "\n"; }
    if (!left.empty()) { o += "Not brought over:\n"; for (auto& l : left) o += "  " + l + "\n"; o += "\n"; }
    if (!titled.empty()) {
        o += "The row of names at the top became the column titles, and the rows below moved up, in: ";
        for (size_t i = 0; i < titled.size(); ++i) o += (i ? ", " : "") + titled[i];
        o += ".\n";
    }
    for (auto& n : notes) o += n + "\n";
    while (!o.empty() && o.back() == '\n') o.pop_back();
    return o;
}

}  // namespace cells
