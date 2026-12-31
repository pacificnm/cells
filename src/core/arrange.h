// Works out which rows of a sheet show, and in which order, from its filter and groups.
#pragma once
#include <set>
#include <string>
#include <vector>

#include "workbook.h"

namespace cells {

constexpr int kNoGroupColor = 0x8A94A0;  // for blank cells

struct GroupLine {
    int level = 0, col = 0, count = 0;
    std::string label;  // empty for blank cells
    std::string path;   // names this group within the sheet
    bool open = true;
    int color = 0;          // 0xRRGGBB
    bool picked = false;    // the person chose the color
};

// The sheet as lines from top to bottom. Each is a row or the heading of a group. The rows on
// top come first, then the ones that were arranged, then the empty rows after the data.
struct Arrangement {
    bool on = false;
    int header = 0, end = 0;     // rows from header up to end are the ones arranged
    std::vector<int> lines;      // for those: a row, or ~index into groups
    std::vector<int> at;         // the place in `lines` of row header + i, or -1
    std::vector<GroupLine> groups;
    int matching = 0, total = 0; // rows with something in them

    int lineOf(int row) const;   // -1: hidden
    int rowOf(int line) const;   // -1: the heading of a group
    const GroupLine* groupAt(int line) const;
    int lineCount() const { return kMaxRows - (end - header) + int(lines.size()); }
};
// Rows in `keep` show even if they don't match, and open the closed groups they are in.
Arrangement arrange(const Workbook& wb, int sheet, const std::set<int>& keep, std::set<std::string>& closed);

enum class ColumnKind { Text, Number, Date, Bool };
ColumnKind columnKind(const Workbook& wb, int sheet, int col);  // what most of its cells hold
std::vector<std::string> columnChoices(const Workbook& wb, int sheet, int col, size_t limit = 500);
std::string columnTitle(const Workbook& wb, int sheet, int col);  // or its name in Sheet::nameRows, or nothing
std::string columnLabel(const Workbook& wb, int sheet, int col);  // its title, or else its letter
int columnsInUse(const Workbook& wb, int sheet);
// Whether a sheet that comes from elsewhere starts with a row of names. `rows` counts from the top of the sheet, with the
// empty rows above it. Not sure: it could just as well be data. `marked` means that the file itself says there is one.
struct NamesGuess { int rows = 0; bool sure = false; };
NamesGuess guessNames(const Workbook& wb, int sheet, bool marked = false);
// The days that words such as "today", "3 days ago" or "the past week" mean.
bool dateWords(const std::string& words, double today, double& from, double& to);

}  // namespace cells
