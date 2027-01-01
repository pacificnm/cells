// The different values of a column, each once: what charts and reports put in groups.
#pragma once
#include <limits>
#include <string>
#include <vector>

#include "arrange.h"
#include "chart.h"
#include "value.h"

namespace cells::keyed {

constexpr double kNone = std::numeric_limits<double>::quiet_NaN();
struct Key { std::string label, tick; Value order; int rgb = -1; bool blank = false; };
struct Keys {
    std::vector<Key> keys;
    std::vector<int> first, list;  // the keys of the nth row are list[first[n]] up to list[first[n + 1]]
    int without = 0;               // rows that have none
    bool dates = false, coarser = false, ranges = false;  // dates and ranges follow each other, also where there are no rows
};
Keys keysOf(const Workbook& wb, const Sheet& s, const std::vector<int>& rows, int col, DateStep step);
Keys keysOf(const std::vector<Value>& values, ColumnKind kind, const std::string& format, DateStep step);  // one value for each row
Keys binKeys(const std::vector<double>& x, const std::string& format, double size);  // size 0: what suits them. NaN: no number
bool before(const Key& a, const Key& b);
// A value keeps its color when a filter takes others away, so its place among all the values of the column counts.
std::vector<ChartData::Color> colorsFor(const Workbook& wb, int sheet, int col, const std::vector<const Key*>& keys, bool dates);
std::string many(int n, const char* one, const char* more);

}  // namespace cells::keyed
