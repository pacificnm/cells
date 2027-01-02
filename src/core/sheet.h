// One sheet's cells, sizes and styles. Copying a sheet is cheap: copies share blocks of
// cells until one of them changes, which is how undo and background saving work.
#pragma once
#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "border.h"
#include "coltype.h"
#include "form.h"
#include "formula.h"
#include "sync.h"
#include "value.h"
#include "view.h"

namespace cells {

struct Cell {
    Value value;
    ExprPtr formula;
    std::shared_ptr<const std::string> rich;  // the value's text with its formatting, if it has any; see coltype.h
    int style = 0;
    bool spilled = false;  // filled in by a formula in another cell; see Sheet::spills
    bool empty() const { return value.isBlank() && !formula && !style; }
    bool sameContent(const Cell& o) const { return formula == o.formula && (formula || value == o.value); }
    bool operator==(const Cell& o) const { return spilled == o.spilled && formula == o.formula && style == o.style && value == o.value && (rich == o.rich || (rich && o.rich && *rich == *o.rich)); }
};

// Who added a row and last changed it, and when. A row from before 0.20 has nothing until somebody changes it.
struct RowLog {
    using Name = std::shared_ptr<const std::string>;
    int64_t made = 0, changed = 0;  // seconds since 1970, UTC; 0: not known
    Name by, changedBy;
    bool empty() const { return !made && !changed && !by && !changedBy; }
    static bool same(const Name& a, const Name& b) { return a == b || (a && b && *a == *b); }
    bool operator==(const RowLog& o) const { return made == o.made && changed == o.changed && same(by, o.by) && same(changedBy, o.changedBy); }
};

struct Style {
    std::string font;    // empty: the default
    int size = 0;        // points, 0: the default
    bool bold = false, italic = false, underline = false, strike = false, wrap = false;
    int color = -1, fill = -1;  // 0xRRGGBB, -1: none
    Borders borders;
    int align = 0;              // 0 automatic, 1 left, 2 center, 3 right
    int valign = 0;             // 0 middle, 1 top, 2 bottom
    std::string format;         // number format, empty: General
    bool plain = false;         // for a cell without formatting in a row or column that has some
    bool operator==(const Style&) const = default;
};
std::string styleToJson(const Style& s);
Style styleFromJson(const std::string& json);

// What a formula with several answers fills, counted from its own cell.
struct Spill {
    int rows = 1, cols = 1;
    bool blocked = false;  // something is in the way, so it shows #SPILL! instead
};

// Which row or column is which, while others come, go and change places. Every row and column has a number that it keeps
// for as long as the workbook is open. It isn't saved, and each computer has its own numbers; see sharing.h.
struct Axis {
    struct Run { int64_t id = 0, count = 0; bool operator==(const Run&) const = default; };
    std::vector<Run> runs{{0, int64_t(1) << 40}};  // the last goes on past the end of the sheet
    int64_t idAt(int pos) const;
    int64_t find(int64_t id) const { int64_t p = 0; for (auto& r : runs) { if (id >= r.id && id < r.id + r.count) return p + id - r.id; p += r.count; } return -1; }  // -1: it isn't there any more
    std::vector<Run> cut(int at, int count) const;  // what is there
    void insert(int at, const std::vector<Run>& add);
    void erase(int at, int count);
    void move(int from, int count, int to);
    void reorder(int at, const std::vector<int>& from);  // the nth from `at` on becomes what was at from[n]
    static std::vector<Run> fresh(int count);
    bool operator==(const Axis&) const = default;
private:
    void split(int at, size_t& i);
    void join();
};
using AxisPtr = std::shared_ptr<const Axis>;

class Sheet {
public:
    static constexpr int kBlock = 128;
    using Block = std::array<Cell, kBlock>;

    AxisPtr rowIds = firstAxis(), colIds = firstAxis();
    static const AxisPtr& firstAxis();

    int id = 0;
    std::string name;
    std::map<int, int> rowSize, colSize;    // custom sizes in pixels at 100%; 0 is hidden
    std::map<int, int> rowStyle, colStyle;
    std::map<int, std::string> colTitle;    // shown in the header instead of the column's letter
    std::map<int, std::string> colAbout;    // what the column is for, in the person's words; see cleanAbout
    std::map<int, ColumnType> colType;
    int primary = 0;                        // the column that names each row, for links from other sheets
    int freezeRows = 0, freezeCols = 0;
    // Rows are all alike, and a column's name is its title. But files from before 0.11, and Excel files that aren't clear
    // about it, can have rows of names on top. These stay on top and don't count as data until the person says what they are.
    int nameRows = 0;
    std::vector<Form> forms;                // empty until somebody designs one; see defaultForm
    Sync sync;                              // the file that its rows come from, if they do
    View view;                              // which rows show, and how they are grouped
    std::map<std::pair<int, int>, Spill> spills;  // by the row and column of the formula

    const Cell& at(int r, int c) const;
    Cell& edit(int r, int c);
    void set(int r, int c, Cell v);

    int colCount() const { return int(cols_.size()); }
    int rowBound() const;               // no cells at or past this row
    int colRowBound(int c) const { return c < colCount() ? int(cols_[c].size()) * kBlock : 0; }
    Range used() const;                 // tight; r1 < 0 when empty (values and formulas only)
    const ColumnType* typeAt(int r, int c) const;  // nothing for nameRows, and nothing for a column that can hold anything
    const ColumnType* rulesAt(int r, int c) const; // the column's type if it has rules, also when it can hold anything
    bool rowUsed(int r) const;
    bool filledCol(int c) const { const auto i = colType.find(c); return i != colType.end() && i->second.filled(); }
    bool lookupCol(int c) const { const auto i = colType.find(c); return i != colType.end() && i->second.kind == Kind::Lookup; }
    bool rowHeld(int r) const;          // whether a person put something in the row
    const RowLog& logAt(int r) const;
    void setLog(int r, RowLog l);
    int logBound() const { return int(logs_.size()) * kBlock; }
    static void diffLogs(const Sheet& a, const Sheet& b, const std::function<void(int, const RowLog&)>& fn);  // rows that differ, as they are in b
    int styleAt(int r, int c) const;    // the cell's own style, or its row's or column's

    // Calls fn(r, c, cell) for every stored cell in the range, down each column in turn.
    template <class F> void each(const Range& g, F fn) const {
        for (int c = g.c0; c <= g.c1 && c < colCount(); ++c) {
            const auto& col = cols_[c];
            for (int b = g.r0 / kBlock; b <= g.r1 / kBlock && b < int(col.size()); ++b) {
                if (!col[b]) continue;
                const int lo = std::max(g.r0, b * kBlock), hi = std::min(g.r1, b * kBlock + kBlock - 1);
                for (int r = lo; r <= hi; ++r)
                    if (const Cell& x = (*col[b])[r - b * kBlock]; !x.empty()) fn(r, c, x);
            }
        }
    }
    // Calls fn(r, c, before, after) for cells that differ.
    static void diff(const Sheet& a, const Sheet& b, const std::function<void(int, int, const Cell&, const Cell&)>& fn);
    bool sameLayout(const Sheet& o) const;
    bool newLocks(const Sheet& before) const;  // whether a column became encrypted, or got another password
    // Moves cells, sizes and styles; not references. `ids`: for lines that come back, or else they are new.
    void shift(bool rows, int at, int count, const std::vector<Axis::Run>* ids = nullptr);
    void dropRows(const std::vector<std::pair<int, int>>& blocks);  // the same as shift() for each, from the bottom up: first row, count
    void moveCols(int from, int count, int to);  // the same, for columns that change places; see movedCol

private:
    std::vector<std::vector<std::shared_ptr<Block>>> cols_;
    using Logs = std::array<RowLog, kBlock>;
    std::vector<std::shared_ptr<Logs>> logs_;
};

}  // namespace cells
