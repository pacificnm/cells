// Interfaces: pages that show a sheet's rows in other ways than a grid. A page keeps no cells of its own.
#pragma once
#include <functional>
#include <string>
#include <vector>

#include "chart.h"
#include "form.h"
#include "report.h"
#include "view.h"

namespace cells {

constexpr int kMaxInterfaces = 50, kMaxPages = 50;  // pages in one interface
constexpr int kMaxPageItems = 1000;

enum class PageKind : uint8_t { Overview, Calendar, Cards, Details, Dashboard };
constexpr int kPageKinds = 5;
constexpr int kMaxCharts = 60;  // on one page
const char* pageKindName(PageKind k);  // as saved in the file
bool pageKindFromName(const std::string& s, PageKind& out);

enum class Span : uint8_t { Month, TwoWeeks, Week, ThreeDays, Day };  // what a calendar shows at a time
constexpr int kSpans = 5;

struct PageItem {
    // Field and Section are for pages with rows. Group, Words, PageLink and WebLink are for overviews; a group has the
    // links after it. Dashboards have Words, Show, which is a report sheet, and Plot, a chart from before there were any.
    enum Type : uint8_t { Field, Section, Group, Words, PageLink, WebLink, Plot, Show };
    Type type = Field;
    int col = 0;         // of a field
    int page = 0;        // of a link to a page
    std::string title;   // links to pages: empty, they use the page's name. Fields: empty, they use the column's title
    std::string text;    // small text under it. Fields: empty, they have the column's description
    std::string url;
    bool side = false;   // groups: in the column at the right. Sections: names of fields to the left of the values
    Chart chart{};       // of a Plot
    int report = 0, wide = 6, tall = 1;  // of a Show: its report sheet, twelfths of the page, and 0 small to 2 large
    int color = -1;      // sections, groups and words: 0xRRGGBB behind them and what follows, or none
    // On details pages, as in a form
    bool beside = false; // fields: on the same line as the one before
    int size = 1;        // of the line: 0 small, 1 medium, 2 large
    bool locked = false; // can't be changed here
    View when;           // fields and sections: only for rows that match. Just the conditions are used
    bool isSection() const { return type == Section; }
    bool heads() const { return type == Section || type == Group || type == Words; }  // starts a part of the page
    bool operator==(const PageItem&) const = default;
};
constexpr int kItemTypes = 8;

struct Page {
    int id = 0;
    PageKind kind = PageKind::Overview;
    std::string name;
    std::string about;     // formatted text; see coltype.h
    bool hidden = false;   // only seen while editing
    int sheet = 0;         // whose rows it shows; not for overviews. Dashboards: where new charts start
    View filter;           // only its conditions are used
    int sortCol = -1;
    bool descending = false;
    int dateCol = -1, endCol = -1;  // calendars
    Span span = Span::Month;
    int colorCol = -1;     // a single select column
    int size = 1;          // of cards: 0 small, 1 medium, 2 large
    int underCol = -1;     // details: shown under the name in the list
    bool opens = true;     // a click on a row shows its details
    int details = 0;       // laid out as on this page. 0: every column
    bool edits = true, adds = true, searches = true;  // what people can do
    Picture cover, logo;   // overviews
    std::vector<PageItem> items;
    std::vector<BoardFilter> filters;  // dashboards: for all their report sheets
    bool operator==(const Page& o) const;
    void remap(int sheet, const std::function<int(int)>& fn);  // new numbers for columns of a sheet; -1: it is gone
};
struct Interface {
    int id = 0;
    std::string name;
    std::vector<Page> pages;
    bool operator==(const Interface&) const = default;
};
using Interfaces = std::vector<Interface>;

const Page* findPage(const Interfaces& all, int id, int* place = nullptr);  // place: of its interface
// A number for something new, where the highest so far is `most`. While a workbook is shared, two people can make something
// at the same moment, so these are picked at random.
extern bool sharedIds;
int newId(int most);
int freePageId(const Interfaces& all);
int freeInterfaceId(const Interfaces& all);
void tidyInterfaces(Interfaces& all);  // limits, names, and links to pages that are gone
void renameOptions(View& v, int col, const std::map<std::string, std::string>& names);

// Whether each item shows for a row. What is in a section goes with it.
std::vector<char> shownFields(const Workbook& wb, int sheet, int row, const std::vector<PageItem>& items);
// Puts fields next to each other, so many on a line, and long texts on lines of their own
void pairFields(const Workbook& wb, Page& p, int across);

// A page with a layout that suits the sheet: the first date column for a calendar, and so on.
Page newPage(const Workbook& wb, PageKind kind, int sheet);
// What a new page starts with: a dashboard the sheet's report sheets, or some new ones that are added to `reports`; an
// overview links to the other pages under this heading.
void startBoard(const Workbook& wb, Page& p, Reports& reports);
std::vector<int> boardReports(const Page& p);  // the report sheets on it
void startOverview(Page& p, const std::vector<Page>& others, const std::string& heading);
void linkPage(Interface& f, int page);  // on its first overview, after the last link that isn't in the column at the right
std::vector<int> pageColumns(const Workbook& wb, int sheet);  // in use and not hidden, without the primary one
std::string rowName(const Workbook& wb, int sheet, int row);  // what its primary column shows
// The rows a page shows, in order. With `search`, only those with the text in some column.
std::vector<int> pageRows(const Workbook& wb, const Page& p, const std::string& search = {});

// Calendars. Days are Excel's day numbers.
struct DayEntry {
    int row = 0;
    int from = 0, to = 0;
    double time = -1;  // of the start, as part of a day; -1: none
};
std::vector<DayEntry> dayEntries(const Workbook& wb, const Page& p, const std::vector<int>& rows);  // rows without a date are left out
// Whether a row can be moved to another day, and doing it. The end moves along.
bool canMove(const Workbook& wb, const Page& p, int row);
void moveDays(Workbook& wb, const Page& p, int row, int days);

bool canEdit(const Workbook& wb, int sheet, int row, int col);  // no formula works it out
// Puts what someone typed in a cell. It is never a formula.
void setField(Workbook& wb, int sheet, int row, int col, const Answer& a);

}  // namespace cells
