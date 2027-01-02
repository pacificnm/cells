// Forms: a page of questions about a sheet's columns. Filling one in adds a row to the sheet.
#pragma once
#include <algorithm>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "coltype.h"
#include "value.h"
#include "view.h"

namespace cells {

struct Expr;

class Workbook;
class Sheet;

constexpr int kMaxForms = 50, kMaxFormItems = 500, kMaxBeside = 4;
constexpr size_t kMaxPicture = 8 << 20;

// Items that stand on lines, on a form or on a page of an interface. An item that is `beside` is on the line of the one before
// it; a section has a line of its own.
template <class T> void takeItem(std::vector<T>& items, int i) {
    // What stood beside it starts the line now
    if (i + 1 < int(items.size()) && !items[i].beside) items[i + 1].beside = false;
    items.erase(items.begin() + i);
}
template <class T> int moveItem(std::vector<T>& items, int i, int to, bool beside) {  // to: the place before which it goes. Returns its new one
    T q = items[i];
    takeItem(items, i);
    if (to > i) --to;
    to = std::clamp(to, 0, int(items.size()));
    q.beside = beside && !q.isSection() && to > 0 && !items[to - 1].isSection();
    if (to < int(items.size()) && !q.beside) items[to].beside = false;
    items.insert(items.begin() + to, q);
    return to;
}
// The place to move an item to, for a whole line up or down
template <class T> int nextPlace(const std::vector<T>& items, int i, bool down) {
    const int n = int(items.size());
    if (!down) {
        if (!items[i].beside && i > 0) --i;
        while (i > 0 && items[i].beside) --i;
        return i;
    }
    if (++i < n && !items[i].beside) ++i;
    while (i < n && items[i].beside) ++i;
    return i;
}

struct FormItem {  // a question, or the heading of a section, which has the questions after it
    bool section = false;
    int col = 0;             // the question's column
    std::string title;       // empty: the column's own title
    std::string help;        // small text under it. Empty: the column's description
    bool beside = false;     // on the same line as the question before it
    int size = 1;            // of the line: 0 small, 1 medium, 2 large
    bool list = false;       // options are all in sight instead of in a drop-down
    std::vector<std::string> only;  // the options that can be chosen. Empty: all of them
    std::string start;       // filled in from the beginning
    bool locked = false;     // and can't be changed
    bool filtered = false;   // links: only the rows that the other sheet's filter shows
    bool adding = false;     // links: people can add a row there, with that sheet's form
    int color = -1;          // sections: 0xRRGGBB behind it, or none
    bool side = false;       // sections: names of questions to the left of the answers instead of above
    View when;               // shows only when the answers before it match; just the conditions are used
    bool isSection() const { return section; }
    bool operator==(const FormItem&) const = default;
};
using Picture = std::shared_ptr<const std::string>;  // a PNG or JPEG file
struct Form {
    std::string name = "Form";
    std::string title;
    std::string about;       // formatted text; see coltype.h
    std::string button;      // on the button that sends it. Empty: Submit
    std::string thanks;      // shown afterwards. Empty: the usual words
    Picture cover, logo;
    std::vector<FormItem> items;
    void remap(const std::function<int(int)>& fn);  // new numbers for columns; -1: it is gone
    void rename(int col, const std::map<std::string, std::string>& names);  // options, by their old names in small letters
    void take(int i);                               // removes an item
    int move(int i, int to, bool beside);           // to: the place before which it goes. Returns its new one
    bool operator==(const Form& o) const;
};
void remapForms(std::vector<Form>& forms, const std::function<int(int)>& fn);

struct Answer {
    std::string text, rich;
    bool operator==(const Answer&) const = default;
};
using Answers = std::map<int, Answer>;  // by column

std::shared_ptr<const Expr> continuedFormula(const Workbook& wb, const Sheet& s, int col, int row);  // that of the rows above, for a new row; null if they have none
int nextRow(const Sheet& s);  // the first one after everything in the sheet
ColumnType formType(const Workbook& wb, int sheet, int col);  // the column's type, or what its cells look like
bool worksItOut(const Workbook& wb, int sheet, int col);      // a formula does, so a form doesn't ask
Form defaultForm(const Workbook& wb, int sheet);              // asks about every column
std::string questionTitle(const Workbook& wb, int sheet, const FormItem& q);
std::string questionHelp(const Workbook& wb, int sheet, const FormItem& q);  // its own, or else the column's description
Value answerValue(const Workbook& wb, int sheet, int col, const Answer& a);
std::vector<int> columnsBefore(const Form& f, int item);  // whose answers its conditions can use
std::vector<char> shownItems(const Workbook& wb, int sheet, const Form& f, const Answers& a);
// What is wrong with an answer, as a sentence. Nothing if it can go into the sheet.
std::optional<std::string> problem(const Workbook& wb, int sheet, const FormItem& q, const Answer& a);
// Adds the row, one undo step, and returns its number, or -1 if there is no room. Formulas in the row above continue.
int submitForm(Workbook& wb, int sheet, const Form& f, const Answers& a);

}  // namespace cells
