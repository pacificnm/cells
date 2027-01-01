// Writes a small Excel file, as another program would: for tests.
#pragma once
#include <zlib.h>

#include <cstdint>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

#include "sheet.h"

using Table = std::vector<std::vector<std::string>>;  // "#" before a number, "@" before a date's day number, "=" before formula|answer
inline std::string tinyXlsx(const std::vector<std::pair<std::string, Table>>& tabs) {
    std::vector<std::pair<std::string, std::string>> files;
    const std::string xml = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>", ns = "http://schemas.openxmlformats.org/", main = "xmlns=\"" + ns + "spreadsheetml/2006/main\"", rel = ns + "officeDocument/2006/relationships";
    auto esc = [](const std::string& s) { std::string o; for (char c : s) o += c == '&' ? "&amp;" : c == '<' ? "&lt;" : std::string(1, c); return o; };
    std::string types, sheets, rels;
    for (size_t i = 0; i < tabs.size(); ++i) {
        const std::string n = std::to_string(i + 1);
        types += "<Override PartName=\"/xl/worksheets/sheet" + n + ".xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.worksheet+xml\"/>";
        sheets += "<sheet name=\"" + esc(tabs[i].first) + "\" sheetId=\"" + n + "\" r:id=\"r" + n + "\"/>";
        rels += "<Relationship Id=\"r" + n + "\" Type=\"" + rel + "/worksheet\" Target=\"worksheets/sheet" + n + ".xml\"/>";
        std::string d;
        for (size_t r = 0; r < tabs[i].second.size(); ++r) {
            d += "<row r=\"" + std::to_string(r + 1) + "\">";
            for (size_t c = 0; c < tabs[i].second[r].size(); ++c) {
                const std::string& v = tabs[i].second[r][c];
                if (v.empty()) continue;
                const std::string at = " r=\"" + cells::colName(int(c)) + std::to_string(r + 1) + "\"";
                if (v[0] == '#') d += "<c" + at + "><v>" + v.substr(1) + "</v></c>";
                else if (v[0] == '@') d += "<c" + at + " s=\"1\"><v>" + v.substr(1) + "</v></c>";
                else if (v[0] == '=') d += "<c" + at + "><f>" + esc(v.substr(1, v.find('|') - 1)) + "</f><v>" + v.substr(v.find('|') + 1) + "</v></c>";
                else d += "<c" + at + " t=\"inlineStr\"><is><t>" + esc(v) + "</t></is></c>";
            }
            d += "</row>";
        }
        files.emplace_back("xl/worksheets/sheet" + n + ".xml", xml + "<worksheet " + main + "><sheetData>" + d + "</sheetData></worksheet>");
    }
    files.emplace_back("[Content_Types].xml", xml + "<Types xmlns=\"" + ns + "package/2006/content-types\"><Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/><Default Extension=\"xml\" ContentType=\"application/xml\"/><Override PartName=\"/xl/workbook.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.sheet.main+xml\"/>" + types + "</Types>");
    files.emplace_back("_rels/.rels", xml + "<Relationships xmlns=\"" + ns + "package/2006/relationships\"><Relationship Id=\"a\" Type=\"" + rel + "/officeDocument\" Target=\"xl/workbook.xml\"/></Relationships>");
    files.emplace_back("xl/workbook.xml", xml + "<workbook " + main + " xmlns:r=\"" + rel + "\"><sheets>" + sheets + "</sheets></workbook>");
    files.emplace_back("xl/_rels/workbook.xml.rels", xml + "<Relationships xmlns=\"" + ns + "package/2006/relationships\">" + rels + "<Relationship Id=\"s\" Type=\"" + rel + "/styles\" Target=\"styles.xml\"/></Relationships>");
    files.emplace_back("xl/styles.xml", xml + "<styleSheet " + main + "><fonts count=\"1\"><font/></fonts><fills count=\"1\"><fill/></fills><borders count=\"1\"><border/></borders><cellXfs count=\"2\"><xf numFmtId=\"0\"/><xf numFmtId=\"14\" applyNumberFormat=\"1\"/></cellXfs></styleSheet>");
    std::string out, dir;
    auto le = [](std::string& o, uint64_t v, int n) { while (n--) { o += char(v & 255); v >>= 8; } };
    for (auto& [name, data] : files) {
        const auto crc = crc32(0, reinterpret_cast<const Bytef*>(data.data()), uInt(data.size()));
        const size_t at = out.size();
        auto head = [&](std::string& o) { le(o, 20, 2); le(o, 0, 2); le(o, 0, 2); le(o, 0, 4); le(o, crc, 4); le(o, data.size(), 4); le(o, data.size(), 4); le(o, name.size(), 2); le(o, 0, 2); };
        le(out, 0x04034b50, 4); head(out); out += name + data;
        le(dir, 0x02014b50, 4); le(dir, 20, 2); head(dir); le(dir, 0, 2); le(dir, 0, 2); le(dir, 0, 2); le(dir, 0, 4); le(dir, at, 4); dir += name;
    }
    const size_t at = out.size();
    out += dir;
    le(out, 0x06054b50, 4); le(out, 0, 4); le(out, files.size(), 2); le(out, files.size(), 2); le(out, dir.size(), 4); le(out, at, 4); le(out, 0, 2);
    return out;
}
inline void writeXlsx(const std::string& path, const std::vector<std::pair<std::string, Table>>& tabs) { std::ofstream(cells::toPath(path), std::ios::binary) << tinyXlsx(tabs); }
