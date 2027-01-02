// Reports: sheets that each hold one visual, built by putting the fields of a sheet on shelves. This works out what a
// report sheet shows; drawing is up to the app.
#pragma once
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "chart.h"
#include "view.h"

namespace cells {

constexpr int kMaxReports = 300, kMaxCalcFields = 300;
constexpr int kMaxShelf = 8;       // fields on one shelf
constexpr int kMaxHeads = 1000;    // headings in one direction
constexpr int kMaxMarks = 20000;

// A field that a formula works out. Columns are in the formula as [#3] and other calculated fields as [@2], so that they
// can change their names; people see and write [Price].
struct CalcField {
    int id = 0, sheet = 0;
    std::string name, formula;
    std::string format;  // of the numbers; empty: what suits them
    bool operator==(const CalcField&) const = default;
};

// A field where it is used: a column, a calculated field, or neither, which is the rows themselves.
struct Pill {
    int col = -1, field = 0;
    bool total = false;             // a number for each mark. Otherwise every value has a place or a color of its own
    Calc calc = Calc::None;         // of a total. None counts the rows; calculated fields that are totals already have none
    DateStep step = DateStep::Auto; // dates
    bool ranges = false;            // numbers that are close count as one
    ChartOrder order = ChartOrder::Label;
    int most = 0;                   // only so many values, those with the largest numbers. 0: all
    bool operator==(const Pill&) const = default;
    bool same(const Pill& o) const { return col == o.col && field == o.field && total == o.total && (total ? calc == o.calc : step == o.step && ranges == o.ranges); }
    bool rows() const { return col < 0 && !field; }
};
struct Report;
struct ReportFilter {
    Pill field;                       // a total leaves out marks, anything else rows
    std::vector<std::string> values;  // as shown. None: all of them
    bool exclude = false;             // all but those
    std::string least, most;          // numbers and dates, as typed
    bool shown = false;               // people can change it on a dashboard
    bool active() const { return !values.empty() || !least.empty() || !most.empty(); }
    bool operator==(const ReportFilter&) const = default;
};
// A filter of a whole dashboard. Its report sheets can come from several data sheets, so it knows which field to use in each.
constexpr int kMaxBoardFilters = 20;
struct BoardFilter {
    struct Use {
        int sheet = 0, col = -1, field = 0;  // a column or a calculated field of a data sheet
        bool operator==(const Use&) const = default;
        Pill pill() const { Pill p; p.col = col; p.field = field; return p; }
    };
    int id = 0;
    std::string name;       // empty: the name of the first field
    std::vector<Use> uses;  // one for each data sheet at most. Report sheets of other data don't follow it
    std::vector<int> skips; // report sheets that don't follow it either
    std::vector<std::string> values;  // what it starts with, as in ReportFilter
    bool exclude = false;
    std::string least, most;
    const Use* use(int sheet) const { for (auto& u : uses) if (u.sheet == sheet) return &u; return nullptr; }
    bool reaches(const Report& r) const;
    ReportFilter filter(const Use& u) const;  // for the report sheets of one data sheet
    void set(const ReportFilter& f) { values = f.values; exclude = f.exclude; least = f.least; most = f.most; }
    bool operator==(const BoardFilter&) const = default;
};
enum class MarkKind : uint8_t { Auto, Bar, Line, Area, Square, Circle, Text, Pie };
constexpr int kMarkKinds = 8;
const char* markName(MarkKind k);  // as saved in the file
bool markFromName(const std::string& s, MarkKind& out);

enum class Shelf : uint8_t { Across, Down, Color, Size, Label, Detail, Tip, Filters };
constexpr int kShelves = 8;
const char* shelfName(Shelf s);  // as saved in the file

struct Report {
    int id = 0, sheet = 0;
    std::string name;   // empty: what it shows, in words
    std::string about;  // under the name
    MarkKind mark = MarkKind::Auto;
    std::vector<Pill> across, down, color, size, label, detail, tip;  // color and size have one at most
    std::vector<ReportFilter> filters;
    Stack stack = Stack::Stacked;
    bool numbers = true;  // written at the marks where there is room
    int tone = 0;         // the color when none is on Color, 0 to kSeriesColors - 1
    std::string target;   // a number to compare with, as typed
    bool operator==(const Report&) const = default;
    std::vector<Pill>* pills(Shelf s);  // null for Filters
    const std::vector<Pill>* pills(Shelf s) const { return const_cast<Report*>(this)->pills(s); }
    bool empty() const { return across.empty() && down.empty() && color.empty() && size.empty() && label.empty() && detail.empty(); }
};
struct Reports {
    std::vector<CalcField> fields;
    std::vector<Report> sheets;
    bool operator==(const Reports&) const = default;
    const Report* find(int id) const { for (auto& r : sheets) if (r.id == id) return &r; return nullptr; }
    const CalcField* field(int id) const { for (auto& f : fields) if (f.id == id) return &f; return nullptr; }
    int freeId() const;
    int freeFieldId() const;
    void tidy();
    void remap(int sheet, const std::function<int(int)>& fn);  // new numbers for columns; -1: it is gone
    void renameOptions(int sheet, int col, const std::map<std::string, std::string>& names);
};

// ---- calculated fields ----

std::string fieldName(const Workbook& wb, int sheet, int col);  // as in [brackets]: different for every column
std::string showFormula(const Workbook& wb, int sheet, const std::string& stored);
std::string storeFormula(const Workbook& wb, int sheet, const std::string& typed, std::string* why);  // why: a field there isn't
struct FieldInfo {
    std::string error;       // why it can't be worked out
    bool total = false;      // it works on many rows, as SUM([Price]) does
    bool adds = false;       // the parts add up to the whole
    ColumnKind kind = ColumnKind::Number;
    std::string format;
    std::string sample;      // an answer, as text
};
FieldInfo fieldInfo(const Workbook& wb, const CalcField& f);

// ---- fields on shelves ----

ColumnKind pillKind(const Workbook& wb, int sheet, const Pill& p);  // of its values, before any total
std::string pillName(const Workbook& wb, int sheet, const Pill& p);
Pill columnPill(const Workbook& wb, int sheet, int col, int field = 0);  // used the way that suits it: numbers as totals
bool isMeasure(const Workbook& wb, int sheet, int col, int field = 0);
std::vector<int> reportColumns(const Workbook& wb, int sheet);           // the columns to choose from
void addPill(const Workbook& wb, Report& r, const Pill& p);              // where it suits
std::vector<std::string> pillValues(const Workbook& wb, int sheet, const Pill& p, size_t limit = 2000);  // to filter by
std::string filterText(const Workbook& wb, int sheet, const ReportFilter& f);  // what it does, in words
std::string filterText(const std::string& name, const ReportFilter& f);
std::string badLimit(const Workbook& wb, int sheet, const ReportFilter& f);    // what is wrong with the limits; empty if nothing is

// Ready-made ways to show the same fields
enum class Visual : uint8_t { Table, Highlight, HeatMap, Bars, Stacked, Beside, Lines, Area, Pie, Scatter, Tree, Bubbles, Histogram };
constexpr int kVisuals = 13;
bool canShow(const Workbook& wb, const Report& r, Visual v);
void showAs(const Workbook& wb, Report& r, Visual v);

std::string reportTitle(const Workbook& wb, const Report& r);  // its name, or what it shows
std::optional<Report> reportFrom(const Workbook& wb, const Chart& c, const std::string& title, const std::string& text);  // none if its filter can't be a report's
std::vector<std::pair<Report, std::pair<int, int>>> starterReports(const Workbook& wb, int sheet);  // with their width and height

// ---- what a report sheet shows ----

struct ReportAxis { std::string name, format; bool adds = false; };
struct ReportMark {
    int across = 0, down = 0;    // its headings
    int color = -1;              // in ReportData::colors
    int line = 0;                // marks with the same number belong to one line
    double shade = 0, size = 0;  // nothing is NaN
    std::vector<double> x, y;    // for each of the axes
    std::vector<std::string> label, details, tips;
    std::vector<int> rows;
};
struct ReportData {
    std::string problem;                                // why there is nothing to draw
    std::vector<std::string> notes;                     // what was left out
    MarkKind mark = MarkKind::Bar;                      // never Auto
    std::vector<std::string> acrossNames, downNames;    // of the fields that are headings
    struct Head { std::vector<std::string> labels; std::vector<std::string> ticks; };
    std::vector<Head> across, down;                     // at least one
    bool acrossFollows = false, downFollows = false;    // the last heading is dates or ranges
    std::vector<ReportAxis> xs, ys;
    bool written = false;                               // the numbers of the axes are written, as in a table, not drawn
    struct Color { std::string name; int slot = -1, rgb = -1; };
    std::vector<Color> colors;
    std::string colorName, shadeFormat, sizeName, sizeFormat;
    bool shaded = false, sized = false;
    double shadeLow = 0, shadeHigh = 0, sizeLow = 0, sizeHigh = 0;
    std::vector<std::string> labelNames, detailNames, tipNames;
    std::vector<ReportMark> marks;
    std::optional<double> target;
    bool empty() const { return marks.empty(); }
    bool number() const { return mark == MarkKind::Text && marks.size() == 1 && acrossNames.empty() && downNames.empty(); }  // nothing but a number
    std::vector<std::pair<std::string, std::string>> about(const ReportMark& m) const;  // all there is to say: names and values
    std::vector<std::vector<std::string>> table(bool plain) const;  // the names first. plain: numbers without their format
};
// `more` are filters that somebody set on the dashboard; they take the place of those on the same field.
ReportData reportData(const Workbook& wb, const Report& r, const std::vector<ReportFilter>& more = {});


// ---- filters of a whole dashboard ----

bool usable(const Workbook& wb, const BoardFilter::Use& u);  // its sheet and field are there, and the field isn't a total
std::string boardFilterName(const Workbook& wb, const BoardFilter& f);
// Dates and numbers are filtered from one to another, the rest by their values. Fields go together if this is the same.
ColumnKind filterKind(const Workbook& wb, const BoardFilter::Use& u);  // Date, Number or Text
std::vector<BoardFilter::Use> filterFields(const Workbook& wb, int sheet);  // to choose from
// The fields that go with this one in the other data sheets of these report sheets: those of the same name, or else the
// dates that the report sheets use
std::vector<BoardFilter::Use> matchingFields(const Workbook& wb, const std::vector<int>& reports, const BoardFilter::Use& first);
std::vector<std::string> boardFilterValues(const Workbook& wb, const BoardFilter& f);  // of all its fields
// The report sheet with the filters of its dashboard. They take the place of its own ones on the same field that people
// could change; its other filters still count.
Report onBoard(const Workbook& wb, Report r, const std::vector<BoardFilter>& filters);

}  // namespace cells
