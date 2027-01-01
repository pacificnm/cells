// Formula text, the tree it is parsed into, and the ways that tree changes.
#pragma once
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "value.h"

namespace cells {

constexpr int kMaxRows = 1048576;
constexpr int kMaxCols = 16384;

struct Range {
    int r0 = 0, c0 = 0, r1 = 0, c1 = 0;
    bool contains(int r, int c) const { return r >= r0 && r <= r1 && c >= c0 && c <= c1; }
    bool contains(const Range& o) const { return o.r0 >= r0 && o.r1 <= r1 && o.c0 >= c0 && o.c1 <= c1; }
    bool operator==(const Range&) const = default;
};

std::string colName(int col);
std::string cellName(int row, int col);
std::string rangeName(const Range& r);

struct RefEnd {
    int row = 0, col = 0;
    bool absRow = false, absCol = false;
};

struct Expr;
using ExprPtr = std::shared_ptr<const Expr>;

struct Expr {
    enum class Kind : uint8_t { Number, Text, Bool, Error, Ref, Range, Unary, Percent, Binary, Call, Paren, Missing, Array, Name };
    Kind kind = Kind::Missing;
    double num = 0;           // Number, Bool, Error; how many columns an Array has
    std::string text;         // Text, an upper-case function name, or a name from LET or LAMBDA
    char op = 0;              // + - * / ^ & = < > and L (<=) G (>=) N (<>)
    int sheet = 0;            // Ref and Range: 0 is the formula's own sheet
    RefEnd a, b;              // Ref uses a. Range uses both, in order.
    bool wholeCols = false, wholeRows = false;
    std::vector<ExprPtr> args;
    Range range() const { return kind == Kind::Ref ? Range{a.row, a.col, a.row, a.col} : Range{a.row, a.col, b.row, b.col}; }
};

// Looks up a sheet by name (0 if there is none), and a name by id (empty if it was deleted).
using SheetId = std::function<int(const std::string&)>;
using SheetName = std::function<std::string(int)>;

struct ParseResult {
    ExprPtr expr;       // null when there is a mistake
    std::string error;  // a sentence for the person
    int errorPos = 0;
};

// `text` has no leading "=". With `stored`, sheets are written as {id}! instead of by name.
ParseResult parseFormula(std::string_view text, const SheetId& sheets, bool stored = false);
std::string printFormula(const ExprPtr& e, const SheetName& names, bool stored = false);

// Rebuilds the tree with every Ref and Range passed through `fn`.
ExprPtr mapRefs(const ExprPtr& e, const std::function<ExprPtr(const ExprPtr&)>& fn);
void visit(const ExprPtr& e, const std::function<void(const Expr&)>& fn);
ExprPtr refError();

// For copying a formula to another cell.
ExprPtr offsetRefs(const ExprPtr& e, int dr, int dc);
// For inserting (count > 0) or deleting (count < 0) rows or columns at `at` on `sheet`.
ExprPtr shiftRefs(const ExprPtr& e, int sheet, int ownSheet, bool rows, int at, int count);
// The number a column gets when `count` columns from `from` on move, so that the first of them becomes number `to`.
inline int movedCol(int c, int from, int count, int to) {
    if (c >= from && c < from + count) return c + to - from;
    if (to > from && c >= from + count && c < to + count) return c - count;
    if (to < from && c >= to && c < from) return c + count;
    return c;
}
// For moving columns. A range keeps its columns while they stay next to each other. If the move pulls them apart, it follows
// those that weren't moved.
ExprPtr moveRefs(const ExprPtr& e, int sheet, int ownSheet, int from, int count, int to);

// Where the references are in formula text being typed, for coloring.
struct RefSpan { size_t start, length; std::string sheet; Range range; };
std::vector<RefSpan> findRefs(std::string_view text);

bool validSheetName(const std::string& name, std::string* why = nullptr);
bool looksLikeCell(std::string_view s);
std::string quoteSheet(const std::string& name);

}  // namespace cells
