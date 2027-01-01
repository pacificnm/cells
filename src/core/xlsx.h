// Brings an Excel workbook (.xlsx, .xlsm, .xltx or .xltm) into a new Cells workbook.
#pragma once
#include <string>
#include <vector>

#include "workbook.h"

namespace cells {

struct ImportReport {
    int sheets = 0;
    size_t cells = 0, formulas = 0;  // cells that hold something, and how many of those are live formulas

    struct Item { int sheet = 0, row = 0, col = 0; std::string formula, detail; };
    bool saved = true;  // the file holds the answers Excel had
    size_t fixedCount = 0, differsCount = 0;
    std::vector<Item> fixed;    // formulas Cells can't work out: they hold the value Excel last showed
    std::vector<Item> differs;  // formulas whose answer isn't the one Excel had
    std::vector<std::pair<std::string, int>> missing;  // functions Cells doesn't have, and how many formulas used each
    std::vector<std::string> left;  // what Cells has no place for, such as "2 charts"
    std::vector<std::string> notes; // whole sentences
    std::vector<std::string> titled; // sheets whose row of names became the column titles

    bool clean() const { return !fixedCount && !differsCount && left.empty() && notes.empty(); }
    std::string text(const Workbook& wb) const;  // everything above, to read or copy
};

bool isExcelFile(const std::string& path);  // by its name, including kinds that can't be imported
// `wb` has to be new, with no file yet. On failure it is left unusable and *error says why.
// With `titles`, a row of names at the top of a sheet becomes its column titles. With `answers`, formulas are only the
// answers that the file has for them.
bool importExcel(const std::string& path, Workbook& wb, ImportReport& report, std::string* error, bool titles = true, bool answers = false);

}  // namespace cells
