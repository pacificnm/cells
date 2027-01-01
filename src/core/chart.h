// The chart engine: what a chart shows, and working out its numbers from the rows of a sheet. Drawing is up to the app.
#pragma once
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "view.h"

namespace cells {

class Workbook;

enum class ChartKind : uint8_t { Number, Column, Bar, Line, Area, Pie, Donut, Scatter };
constexpr int kChartKinds = 8;
const char* chartKindName(ChartKind k);  // as saved in the file
bool chartKindFromName(const std::string& s, ChartKind& out);

enum class DateStep : uint8_t { Auto, Day, Week, Month, Quarter, Year };  // dates that are this close count as one
enum class Stack : uint8_t { Beside, Stacked, Share };                    // Share: every bar is 100%
enum class ChartOrder : uint8_t { Label, LabelDown, Value, ValueDown };
constexpr int kDateSteps = 6, kStacks = 3, kChartOrders = 4;

constexpr int kMaxMeasures = 4;
constexpr int kSeriesColors = 8;    // never more colors than this in one chart; the rest becomes "Other"
constexpr int kMaxCategories = 200;
constexpr int kMaxSteps = 2000;     // of time
constexpr int kMaxPoints = 50000;

struct Measure {
    Calc calc = Calc::None;  // None counts the rows
    int col = -1;
    bool operator==(const Measure&) const = default;
};
struct Chart {
    ChartKind kind = ChartKind::Column;
    int sheet = 0;
    View filter;                         // only its conditions are used
    int by = -1;                         // the column with the categories. Scatter: the numbers across
    DateStep step = DateStep::Auto;
    std::vector<Measure> measures = {{}};  // the first is always there. Scatter: its column has the numbers up
    int split = -1;                      // a color for each value in this column; then only the first measure counts
    Stack stack = Stack::Stacked;
    ChartOrder order = ChartOrder::Label;
    int most = 12;                       // categories; the smallest go together as "Other". 0: no limit
    bool tint = false;                   // bars take the color of their select option
    bool numbers = true;                 // written at the marks where there is room
    int color = 0;                       // of the first series, 0 to kSeriesColors - 1
    std::string target;                  // a number to compare with, as typed
    int wide = 6, tall = 1;              // twelfths of the page; 0 small to 2 large
    bool operator==(const Chart&) const = default;

    bool pie() const { return kind == ChartKind::Pie || kind == ChartKind::Donut; }
    bool bars() const { return kind == ChartKind::Column || kind == ChartKind::Bar; }
    bool lines() const { return kind == ChartKind::Line || kind == ChartKind::Area; }
    void tidy();
    void remap(const std::function<int(int)>& fn);  // new numbers for columns; -1: it is gone
};
std::string measuresText(const std::vector<Measure>& m);  // as saved in the file
std::vector<Measure> measuresFrom(const std::string& s);

// Nothing to show for a place is NaN.
struct ChartSeries {
    std::string name, format;
    int slot = -1, rgb = -1;  // its color: a place in the palette, or one of the person's own. Neither: gray
    std::vector<double> y;    // for each category
    std::vector<std::vector<int>> rows;  // that each number comes from
    struct Point { double x = 0, y = 0; int row = 0; };
    std::vector<Point> points;  // scatter
};
struct ChartData {
    std::string problem;              // why there is nothing to draw
    std::vector<std::string> labels;  // of the categories
    std::vector<std::string> ticks;   // the same, as short as can be
    struct Color { int slot = -1, rgb = -1; };
    std::vector<Color> colors;        // of the categories, for pies and tinted bars
    std::vector<ChartSeries> series;
    bool dates = false;               // the categories follow each other in time
    std::string up, across, acrossFormat;  // scatter: what the numbers are
    std::optional<double> target;
    std::string value;                // a number, as text
    std::vector<std::string> notes;   // what was left out
    bool empty() const { return labels.empty() && value.empty() && (series.empty() || series[0].points.empty()); }
};
ChartData chartData(const Workbook& wb, const Chart& c);

std::string measureName(const Workbook& wb, int sheet, const Measure& m);
std::string chartTitle(const Workbook& wb, const Chart& c);  // for a chart without a title of its own
std::vector<Calc> chartCalcs(const Workbook& wb, int sheet, int col, ChartKind k);  // that give something to draw
Chart newChart(const Workbook& wb, int sheet, ChartKind k);  // with the columns that suit it best
std::vector<Chart> starterCharts(const Workbook& wb, int sheet);  // for a new dashboard

// Round numbers for an axis that holds both ends. `count` is about how many there is room for.
std::vector<double> axisTicks(double low, double high, int count, bool whole = false);
std::string axisText(double v, const std::string& format, double step, double largest);  // such as $20K

}  // namespace cells
