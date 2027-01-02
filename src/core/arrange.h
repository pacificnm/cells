// Works out which rows of a sheet show, and in which order, from its filter, groups and sort.
#pragma once
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "workbook.h"

namespace cells {

constexpr int kNoGroupColor = 0x8A94A0;  // for blank cells

constexpr int kSummaryLine = 1 << 22;    // more than there can be groups

struct GroupLine {
    int level = 0, col = 0, count = 0;
    int first = 0;      // its rows are `count` places in Arrangement::order, from here
    std::string label;  // empty for blank cells
    std::string path;   // names this group within the sheet
    bool open = true;
    int color = 0;          // 0xRRGGBB
    bool picked = false;    // the person chose the color
};

// The sheet as lines from top to bottom. Each is a row, or the heading or the summary row of
// a group. The rows on top come first, then the ones that were arranged, then the empty rows after the data.
struct Arrangement {
    bool on = false;
    int header = 0, end = 0;     // rows from header up to end are the ones arranged
    // For those: a row, or ~n for a group. From kSummaryLine up, n is its summary row
    std::vector<int> lines;
    std::vector<int> order;      // the arranged rows by group, with those in closed groups
    std::vector<int> at;         // the place in `lines` of row header + i, or -1
    std::vector<GroupLine> groups;
    int matching = 0, total = 0; // rows with something in them

    int lineOf(int row) const;   // -1: hidden
    int rowOf(int line) const;   // -1: the heading or summary row of a group
    const GroupLine* groupAt(int line) const;    // whose heading this is
    const GroupLine* summaryAt(int line) const;  // whose summary row this is
    int lineCount() const { return kMaxRows - (end - header) + int(lines.size()); }
};
// Rows in `keep` show even if they don't match, and open the closed groups they are in.
Arrangement arrange(const Workbook& wb, int sheet, const std::set<int>& keep, std::set<std::string>& closed);

// The rows that hold something and match the conditions of this view, top to bottom.
std::vector<int> matchingRows(const Workbook& wb, int sheet, const View& v);

// The names a link column can choose from: the rows that the other sheet's filter shows, and those the cell
// (with `now` in it) already links to. A row can't link to itself: `sheet` and `row` say which one it is.
std::vector<std::string> linkChoices(const Workbook& wb, const ColumnType& t, const std::string& now = {}, int sheet = -1, int row = -1);

// Whether a row with these values, by column, would match the conditions of a view of this sheet.
bool meets(const Workbook& wb, int sheet, const View& v, const std::map<int, Value>& row);

// The summary of a column over some rows, as text. Empty when there is nothing to work it out from.
struct CalcResult { std::optional<double> value; std::string format, error; };  // error: as the cell with the mistake shows it
CalcResult calculate(const Workbook& wb, int sheet, const int* rows, int count, int col, Calc calc);
double statistic(std::vector<double>& x, Calc calc);  // Sum to Deviation, of at least one number; puts them in another order
struct SummaryText { std::string text; bool red = false, error = false; };
SummaryText summarize(const Workbook& wb, int sheet, const int* rows, int count, int col, Calc calc);

const Value& heldAt(const Sheet& s, int row, int col);  // an empty check box is FALSE
std::string oneLine(std::string text);

const std::vector<Calc>& calcsFor(ColumnKind k);  // the ones that make sense, without None
ColumnKind columnKind(const Workbook& wb, int sheet, int col);  // what most of its cells hold
std::vector<std::string> columnChoices(const Workbook& wb, int sheet, int col, size_t limit = 500);
std::string columnTitle(const Workbook& wb, int sheet, int col);  // or its name in Sheet::nameRows, or nothing
std::string columnLabel(const Workbook& wb, int sheet, int col);  // its title, or else its letter
std::string columnAbout(const Workbook& wb, int sheet, int col);  // its description, or nothing
int columnsInUse(const Workbook& wb, int sheet);
bool anyColumns(const Workbook& wb, int sheet);  // whether there are any besides those that Cells fills in
// Whether a sheet that comes from elsewhere starts with a row of names. `rows` counts from the top of the sheet, with the
// empty rows above it. Not sure: it could just as well be data. `marked` means that the file itself says there is one.
struct NamesGuess { int rows = 0; bool sure = false; };
NamesGuess guessNames(const Workbook& wb, int sheet, bool marked = false);
// The days that words such as "today", "3 days ago" or "the past week" mean.
bool dateWords(const std::string& words, double today, double& from, double& to);

}  // namespace cells
