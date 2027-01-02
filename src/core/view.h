// How a sheet's rows are shown: which ones match a filter, how they are grouped, and in which order.
// Nothing here moves or changes a cell.
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace cells {

enum class Match : uint8_t { Contains, NotContains, Is, IsNot, AnyOf, NoneOf, Greater, Less, AtLeast, AtMost, Within, Empty, NotEmpty };
constexpr int kMatchCount = 13;
const char* matchName(Match m);  // as saved in the file
bool matchFromName(const std::string& s, Match& out);
inline bool needsValue(Match m) { return m != Match::Empty && m != Match::NotEmpty; }

struct Condition {
    int col = 0;
    Match op = Match::Contains;
    std::string value;  // AnyOf and NoneOf: one per line. Dates can be words, such as "today"
    // Until it has its value, a condition leaves every row alone.
    bool complete() const { return !needsValue(op) || value.find_first_not_of(" \t\n") != std::string::npos; }
    bool operator==(const Condition&) const = default;
};
struct ConditionSet {  // several conditions that count as one
    bool all = false;
    std::vector<Condition> conditions;
    bool operator==(const ConditionSet&) const = default;
};
struct GroupBy {
    int col = 0;
    bool descending = false;
    bool operator==(const GroupBy&) const = default;
};
constexpr int kMaxGroupBy = 3;
struct SortBy {  // the first one counts most, the others decide between rows that are the same so far
    int col = 0;
    bool descending = false;
    bool operator==(const SortBy&) const = default;
};
constexpr int kMaxSortBy = 10;
struct GroupColor {  // chosen by the person; other groups get theirs on their own
    int col = 0;
    std::string value;  // as the cells show it, in small letters. Empty for blank cells
    int color = 0;      // 0xRRGGBB
    bool operator==(const GroupColor&) const = default;
};

// What the summary row of each group works out for a column.
enum class Calc : uint8_t { None, Sum, Average, Median, Min, Max, Spread, Deviation, Filled, Blank, Unique, PercentFilled, PercentBlank, Checked, Unchecked, PercentChecked };
constexpr int kCalcCount = 16;
const char* calcName(Calc c);  // as saved in the file
bool calcFromName(const std::string& s, Calc& out);
enum class ColumnKind { Text, Number, Date, Bool };  // what most cells of a column hold
struct Summary {
    int col = 0;
    Calc calc = Calc::None;
    bool operator==(const Summary&) const = default;
};

struct View {
    bool all = true;  // every condition has to match, or any of them
    std::vector<Condition> conditions;
    std::vector<ConditionSet> sets;
    std::vector<GroupBy> groupBy;
    std::vector<GroupColor> colors;  // kept when grouping stops, for the next time
    std::vector<Summary> summaries;  // one for a column at most; kept as well
    bool summaryRow = true;          // every group ends with a row for them
    std::vector<SortBy> sortBy;      // the order of the rows, inside each group if there are any
    bool empty() const { return conditions.empty() && sets.empty() && groupBy.empty() && sortBy.empty(); }
    bool filters() const;  // some condition is complete
    std::vector<int> filterCols() const;  // of complete conditions, each once
    void setColor(int col, const std::string& label, int color);  // -1: automatic again
    Calc summary(int col) const;
    void setSummary(int col, Calc c);
    // Gives each column its new number. Rules for a column that gets -1 go away.
    void remap(const std::function<int(int)>& fn);
    bool operator==(const View&) const = default;
};

}  // namespace cells
