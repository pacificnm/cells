// The assistant's tools for what is made from sheets: forms, interfaces, reports and custom functions.
#include <QJsonDocument>
#include <algorithm>
#include <cmath>
#include <set>

#include "aischema.h"
#include "aitools.h"
#include "arrange.h"
#include "eval.h"
#include "format.h"
#include "reportview.h"
#include "theme.h"

using namespace cells;

static const QStringList kSizes{"small", "medium", "large"}, kSpanNames{"month", "two_weeks", "week", "three_days", "day"}, kSteps{"automatic", "day", "week", "month", "quarter", "year"},
    kOrders{"a_to_z", "z_to_a", "smallest_first", "largest_first"}, kStackNames{"side_by_side", "stacked", "percent"},
    kVisualNames{"table", "highlight_table", "heat_map", "bars", "stacked_bars", "side_by_side_bars", "lines", "area", "pie", "scatter", "tree_map", "bubbles", "histogram"},
    kPageItems{"field", "section", "group", "text", "page_link", "web_link", "chart", "report"};  // by PageItem::Type
static QStringList pageKinds() { QStringList l; for (int i = 0; i < kPageKinds; ++i) l << pageKindName(PageKind(i)); return l; }
static QStringList marks() { QStringList l; for (int i = 0; i < kMarkKinds; ++i) l << markName(MarkKind(i)); return l; }
// The places for fields, as people see them, by Shelf
static const QStringList kShelfKeys{"columns", "rows", "color", "size", "label", "detail", "tooltip"};

QJsonArray AiTools::design() {
    const QJsonObject sheet = ::text("Sheet name. Leave out for the sheet that is open.");
    const QJsonObject when = object({{"match", oneOf({"all", "any"}, "Whether every condition has to match or any of them.")}, {"filters", conditions("The conditions.")}}, {"filters"});
    auto shownWhen = [&](const char* about) { QJsonObject o = when; o["description"] = about; return o; };
    const QJsonObject use = object({{"field", ::text("A column letter, the name of a calculated field, or rows for the number of rows.")},
                                    {"use", oneOf({"group", "total"}, "group: a place or color for each value. total: a number worked out from many rows. Left out: numbers are totals, the rest groups.")},
                                    {"calculation", oneOf(calcs(), "Of a total. sum if left out.")}, {"date_step", oneOf(kSteps, "For dates: how much time counts as one.")},
                                    {"ranges", flag("Groups numbers that are close, as in a histogram.")}, {"sort", oneOf(kOrders, "The order of the groups: by name, or by their number.")},
                                    {"top", whole("Only this many groups, those with the largest numbers. 0 for all.")},
                                    {"place", oneOf(kShelfKeys, "Only to lay it out yourself, as in Tableau. Then every field has a place. columns and rows: groups become headings there, totals an axis. color and size: one each, and size is a total. label: written at the marks. detail: splits the marks without showing it. tooltip: shown when pointing at a mark.")}}, {"field"});
    return {
        tool("read_design", "Shows how a form, a page of an interface, a report, a calculated field or a custom function is made, with the same words as the tools that save them. For a report also the numbers that it shows. For view: the filter, groups and frozen rows of a sheet.",
             {{"kind", oneOf({"form", "page", "report", "calculated_field", "function", "view"}, "What to read.")}, {"name", ::text("Its name. Not for view.")}, {"sheet", ::text("For form, view and calculated_field. Leave out for the sheet that is open.")}, {"interface", ::text("For page, if several interfaces have one with this name.")}}, {"kind"}),
        tool("save_form", "Makes a form for a sheet, or changes one. Each answer that somebody sends adds a row to the sheet. Questions take their type, options and rules from the columns, so set those with set_column. Leave out what should stay as it is.",
             {{"sheet", sheet}, {"form", ::text("The name of the form to change. Leave out to make a new one.")}, {"name", ::text("Its name, or its new name.")}, {"title", ::text("The heading on the form.")},
              {"about", ::text("Words under the heading. Lines that start with - become a list.")}, {"button", ::text("The words on the button that sends it.")}, {"thanks", ::text("What it says afterwards.")},
              {"items", listOf(object({{"type", oneOf({"question", "section"}, "A section is a heading for the questions after it.")}, {"column", ::text("For a question: the column letter.")}, {"title", ::text("Other words than the column's title. A section needs one.")},
                  {"help", ::text("Small text under it.")}, {"beside", flag("On the same line as the question before it. Four on a line at most.")}, {"size", oneOf(kSizes, "How large the question is.")},
                  {"list", flag("For selects: show all options instead of a drop-down.")}, {"only_options", listOf({{"type", "string"}}, "For selects: the only options that can be chosen here.")}, {"start", ::text("An answer that is filled in from the beginning.")},
                  {"locked", flag("The answer that is filled in can't be changed.")}, {"can_add_rows", flag("For links: people can add a row to the other sheet.")},
                  {"color", ::text("For a section: the background, such as #E8F0FE, or none.")}, {"names_left", flag("For a section: names to the left of the answers.")}, {"shown_when", shownWhen("Show it only if earlier answers match.")}}, {"type"}),
                  "Every question and section, from top to bottom. Replaces the ones there are. Left out on a new form: a question for each column.")}}, {}),
        tool("save_page", "Makes a page in an interface, or changes one. Interfaces show the rows of sheets to people in other ways than a grid: overview has texts and links to pages, calendar puts rows on their dates, cards shows a card for each row, details has a list of rows and everything about the one that is picked, dashboard shows reports side by side. An interface that isn't there yet is made. Leave out what should stay as it is.",
             {{"interface", ::text("The name of the interface. Needed for a new page.")}, {"page", ::text("The name of the page to change. Leave out to make a new one.")}, {"name", ::text("Its name, or its new name.")}, {"kind", oneOf(pageKinds(), "For a new page.")},
              {"sheet", ::text("For a new page: whose rows it shows. For a dashboard, whose reports it starts with. Leave out for the sheet that is open.")}, {"about", ::text("Words at the top. Lines that start with - become a list.")}, {"hidden", flag("Only seen while editing.")},
              {"link_from_overview", flag("For a new page: also put a link to it on the overview of the interface.")},
              {"match", oneOf({"all", "any"}, "Whether a row has to match every filter or any of them.")}, {"filters", conditions("Which rows show. [] for all. Apart from the sheet's own filter.")}, {"filter_groups", groupsOfConditions()},
              {"sort_column", ::text("Column letter. \"\" for the order of the sheet.")}, {"descending", flag("Largest or Z first.")},
              {"date_column", ::text("For calendar: the column with the date, or the first day.")}, {"end_column", ::text("For calendar: the column with the last day. \"\" for none.")}, {"span", oneOf(kSpanNames, "For calendar: what shows at a time.")},
              {"color_column", ::text("For calendar and cards: a select column that colors the rows. \"\" for none.")}, {"card_size", oneOf(kSizes, "For cards.")}, {"under_column", ::text("For details: the column shown under each name in the list. \"\" for none.")},
              {"opens_details", flag("For calendar and cards: a click on a row shows all about it.")}, {"details_page", ::text("For calendar and cards: a details page of the same sheet to lay that out like. \"\" for every column.")},
              {"can_edit", flag("People can change rows here.")}, {"can_add", flag("People can add rows here, with the sheet's form.")}, {"can_search", flag("There is a search box.")},
              {"items", listOf(object({{"type", oneOf(kPageItems, "calendar, cards and details have field, and details also section. overview has group (a heading for the links after it), text, page_link and web_link. dashboard has report and text. chart is only for charts from older versions that are there already.")},
                  {"column", ::text("For field: the column letter. The primary column always shows as the name, so leave it out.")}, {"report", ::text("For report: its name.")}, {"page", ::text("For page_link: the name of a page in this interface.")}, {"url", ::text("For web_link.")},
                  {"title", ::text("The heading or words. For field and page_link only if they should differ from the usual name.")}, {"text", ::text("Small text under it.")}, {"color", ::text("For section, group and text: the background of this part, such as #E8F0FE, or none.")},
                  {"right_side", flag("For group: in a column at the right.")}, {"names_left", flag("For section: names to the left of the values.")}, {"beside", flag("For field on details: on the same line as the one before. Four on a line at most.")}, {"size", oneOf(kSizes, "For field on details.")},
                  {"locked", flag("For field on details: can't be changed here.")}, {"shown_when", shownWhen("For field and section on details: show it only for rows that match.")},
                  {"width", whole("For report: 3 to 12, in twelfths of the page. 3 suits a single number, 6 is half.")}, {"height", oneOf(kSizes, "For report. small suits a single number.")}}, {"type"}),
                  "Everything on the page, in order. Replaces what is there. Left out on a new page: what suits the sheet.")},
              {"dashboard_filters", listOf(object({{"name", ::text("The words on its button, such as Dates. Left out: the name of its first column.")},
                  {"columns", listOf(object({{"sheet", ::text("Sheet name.")}, {"field", ::text("A column letter or the name of a calculated field of that sheet.")}}, {"sheet", "field"}), "The column to use in each data sheet, such as Paid in one and Due in another. All of them hold dates, or numbers, or other values. Reports of sheets that aren't here don't follow the filter.")},
                  {"except_reports", listOf({{"type", "string"}}, "Names of reports that don't follow it either.")}, {"values", listOf({{"type", "string"}}, "What it starts with: only rows with one of these. Not for dates and numbers.")}, {"exclude", flag("All but those values.")},
                  {"min", ::text("What it starts with: the smallest number or first date. Dates can be words such as this month or 30 days ago.")}, {"max", ::text("The largest number or last date. For one month, give this month as min and max.")}}, {"columns"}),
                  "For dashboard: buttons at the top that each filter several reports at once, also those of different sheets. People can change them while they look at it. Without values, min and max it starts with everything. Replaces the ones there are.")}}, {}),
        tool("save_report", "Makes a report, or changes one. Each report shows one visual of a sheet's rows, such as a number, a table, bars or lines. Give fields and a visual, and Cells puts the fields where they belong. For bars with the hours of each owner: fields [{\"field\":\"C\"},{\"field\":\"D\"}] and visual bars, if C is the owner and D the hours. For finer control, give each field a place, and a mark instead of a visual. Returns the numbers that it shows. Leave out what should stay as it is.",
             {{"report", ::text("The name of the report to change. Leave out to make a new one.")}, {"sheet", ::text("For a new report: whose rows it uses. Leave out for the sheet that is open.")}, {"name", ::text("Its name, or its new name.")}, {"about", ::text("Small text under the name.")},
              {"fields", listOf(use, "What to show, such as one field to group by and one total. A total alone is a single number. Replaces all fields, so for a report that is there, send the ones from read_design.")}, {"visual", oneOf(kVisualNames, "How to show it. stacked_bars and side_by_side_bars need two groups, lines and area need dates, scatter needs two totals, histogram needs a number.")},
              {"mark", oneOf(marks(), "How each number is drawn.")}, {"stack", oneOf(kStackNames, "For bars and areas with a color.")},
              {"filters", listOf(object({{"field", ::text("A column letter or the name of a calculated field.")}, {"calculation", oneOf(calcs(), "To filter by a total of each mark instead of by rows.")}, {"values", listOf({{"type", "string"}}, "Only rows with one of these, as the cells show them.")},
                  {"exclude", flag("All but those values.")}, {"min", ::text("The smallest number or first date. Dates can be words such as 30 days ago.")}, {"max", ::text("The largest number or last date.")}, {"on_dashboard", flag("People can change it on a dashboard. To filter several reports at once, use dashboard_filters of save_page instead.")}}, {"field"}),
                  "Which rows count. Replaces the filters there are.")},
              {"show_numbers", flag("Write the numbers at the marks.")}, {"target", ::text("A number to compare with. \"\" for none.")}, {"color_number", whole("The color when no field is on color, 1 to 8.")},
              {"dashboard", ::text("The name of a dashboard page to add it to, after what is there.")}}, {"fields"}),
        tool("save_calculated_field", "Makes a field for reports that a formula works out, or changes one. It adds nothing to the sheet.",
             {{"sheet", sheet}, {"field", ::text("The name of the field to change. Leave out to make a new one.")}, {"name", ::text("Its name, or its new name.")},
              {"formula", ::text("An Excel formula with column titles in brackets. [Price]*[Count] gives an answer for each row, SUM([Price])/SUM([Count]) a total for each mark.")}, {"number_format", ::text("An Excel number format, such as 0.0% or $#,##0. \"\" for the usual one.")}}, {}),
        tool("save_function", "Makes a custom function for formulas in this workbook, written in JavaScript, or replaces the one with the same name. Only for what formulas can't do. It gets no files, network or cells other than its arguments. The source calls cells.defineFunction({ name: \"DOUBLE\", description: \"Twice a number\", params: [{ name: \"value\", type: \"number\" }], run(value) { return value * 2; } }). Types are number, text, boolean, range (a list of rows) and any. A param can have a default.",
             {{"source", ::text("The JavaScript, with one call to cells.defineFunction.")}}, {"source"}),
        tool("change_item", "Renames, copies, moves or deletes a form, interface, page, report, calculated field or custom function.",
             {{"action", oneOf({"rename", "copy", "move", "delete"}, "What to do. Forms, pages and reports can be copied and moved, interfaces moved.")}, {"kind", oneOf({"form", "interface", "page", "report", "calculated_field", "function"}, "What it is.")}, {"name", ::text("Its name.")},
              {"sheet", ::text("For form and calculated_field. Leave out for the sheet that is open.")}, {"interface", ::text("For page, if several interfaces have one with this name.")}, {"new_name", ::text("For rename and copy.")}, {"position", whole("For move: 1 is the first.")}}, {"action", "kind", "name"}),
        tool("open", "Shows the person a sheet, a form to fill in, a page of an interface, or a report.",
             {{"kind", oneOf({"sheet", "form", "page", "report"}, "What to show.")}, {"name", ::text("Its name. Not for form if the sheet has one.")}, {"sheet", ::text("For form: its sheet.")}, {"interface", ::text("For page, if several interfaces have one with this name.")}}, {"kind"}),
    };
}

// ---- finding things by their names ----

static bool alike(const QString& a, const std::string& b) { return !a.trimmed().compare(qs(b).trimmed(), Qt::CaseInsensitive); }
static QString listed(const QStringList& l) { return l.isEmpty() ? QString("There are none yet.") : "There are: " + l.join(", ") + "."; }
static std::string words(const QJsonValue& v) { return ss(v.toString().trimmed()); }
static QString compact(const QJsonObject& o) { return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact)); }

// Formatted text from plain lines, and back
static std::string rich(const QJsonValue& v) {
    QString o;
    bool list = false;
    for (QString l : v.toString().trimmed().split('\n')) {
        l = l.trimmed();
        const bool item = l.startsWith("- ") || l.startsWith("* ");
        if (item != list) o += item ? "<ul>" : "</ul>";
        list = item;
        if (!l.isEmpty()) o += (item ? "<li>" : "<p>") + qs(richEscape(ss(item ? l.mid(2).trimmed() : l))) + (item ? "</li>" : "</p>");
    }
    return ss(o + (list ? "</ul>" : ""));
}
static QString unrich(std::string s) {
    for (size_t p = 0; (p = s.find("<li>", p)) != s.npos; p += 6) s.insert(p + 4, "- ");
    return qs(richToPlain(s));
}

int AiTools::formAt(const QJsonObject& in, int id) const {
    const QString n = in[in.contains("form") ? "form" : "name"].toString().trimmed();
    const auto& l = wb->sheet(id)->forms;
    if (l.empty() && (n.isEmpty() || alike(n, Form().name))) return 0;  // the one it has until somebody makes one
    if (n.isEmpty() && l.size() == 1) return 0;
    for (size_t i = 0; i < l.size(); ++i) if (alike(n, l[i].name)) return int(i);
    QStringList all;
    for (auto& f : l) all << qs(f.name);
    throw QString("The sheet %1 has no form called %2. ").arg(qs(wb->sheetName(id)), n) + listed(all);
}
const Page* AiTools::pageAt(const QJsonObject& in, const char* key, int* place) const {
    const QString n = in[key].toString().trimmed(), face = in["interface"].toString().trimmed();
    const Page* found = nullptr;
    QStringList all, in_;
    const auto& l = wb->interfaces();
    for (size_t i = 0; i < l.size(); ++i) {
        if (!face.isEmpty() && !alike(face, l[i].name)) continue;
        for (auto& p : l[i].pages) {
            all << qs(p.name) + " (" + qs(l[i].name) + ")";
            if (!alike(n, p.name)) continue;
            in_ << qs(l[i].name);
            if (!found) { found = &p; if (place) *place = int(i); }
        }
    }
    if (in_.size() > 1 && face.isEmpty()) throw QString("Several interfaces have a page called %1: %2. Give interface too.").arg(n, in_.join(", "));
    if (!found) throw QString("There is no page called %1. ").arg(n) + listed(all);
    return found;
}
const Report* AiTools::reportAt(const QString& n) const {
    QStringList all;
    for (auto& r : wb->reports().sheets) { const std::string t = reportTitle(*wb, r); if (alike(n, t)) return &r; all << qs(t); }
    throw QString("There is no report called %1. ").arg(n) + listed(all);
}
const CalcField* AiTools::fieldAt(const QString& n, int id) const {
    QStringList all;
    for (auto& f : wb->reports().fields) if (f.sheet == id) { if (alike(n, f.name)) return &f; all << qs(f.name); }
    throw QString("The sheet %1 has no calculated field called %2. ").arg(qs(wb->sheetName(id)), n) + listed(all);
}
QString AiTools::designs() const {
    QString o;
    for (int id : wb->order()) {
        QStringList l;
        for (auto& f : wb->sheet(id)->forms) l << qs(f.name);
        if (!l.isEmpty()) o += QString("Forms of %1: %2\n").arg(qs(wb->sheetName(id)), l.join(", "));
    }
    for (auto& f : wb->interfaces()) {
        QStringList l;
        for (auto& p : f.pages) l << QString("%1 (%2%3)").arg(qs(p.name), pageKindName(p.kind), p.sheet && wb->sheet(p.sheet) ? " of " + qs(wb->sheetName(p.sheet)) : "");
        o += QString("Interface %1, with the pages: %2\n").arg(qs(f.name), l.isEmpty() ? "none" : l.join(", "));
    }
    QStringList l;
    for (auto& r : wb->reports().sheets) l << QString("%1 (of %2)").arg(qs(reportTitle(*wb, r)), qs(wb->sheetName(r.sheet)));
    if (!l.isEmpty()) o += "Reports: " + l.join(", ") + "\n";
    l.clear();
    for (auto& f : wb->reports().fields) l << QString("%1 (of %2)").arg(qs(f.name), qs(wb->sheetName(f.sheet)));
    if (!l.isEmpty()) o += "Calculated fields: " + l.join(", ") + "\n";
    l.clear();
    for (auto& s : wb->scripts()) l << qs(s.name);
    if (!l.isEmpty()) o += "Custom functions: " + l.join(", ") + (wb->scriptsAllowed() ? "\n" : " (off until the person allows them)\n");
    return o.size() > room / 2 ? o.left(room / 2) + "\n(There is more.)" : o;
}

// ---- writing down how something is made ----

static void put(QJsonObject& o, const char* key, const QString& v) { if (!v.isEmpty()) o[key] = v; }
static void put(QJsonObject& o, const char* key, bool v) { if (v) o[key] = true; }
static void put(QJsonObject& o, const char* key, const char* v) = delete;
static QString letter(int c) { return c < 0 ? QString() : qs(colName(c)); }

QJsonObject AiTools::conditionsTo(const View& v) const {
    auto list = [](const std::vector<Condition>& l) {
        QJsonArray a;
        for (auto& c : l) { QJsonObject o{{"column", letter(c.col)}, {"test", matchName(c.op)}}; put(o, "value", qs(c.value)); a.append(o); }
        return a;
    };
    QJsonObject o;
    if (v.conditions.empty() && v.sets.empty()) return o;
    o["match"] = v.all ? "all" : "any";
    o["filters"] = list(v.conditions);
    QJsonArray sets;
    for (auto& s : v.sets) sets.append(QJsonObject{{"match", s.all ? "all" : "any"}, {"filters", list(s.conditions)}});
    if (!sets.isEmpty()) o["filter_groups"] = sets;
    return o;
}
QJsonObject AiTools::formTo(const Form& f) const {
    QJsonObject o{{"name", qs(f.name)}};
    put(o, "title", qs(f.title));
    put(o, "about", unrich(f.about));
    put(o, "button", qs(f.button));
    put(o, "thanks", qs(f.thanks));
    QJsonArray items;
    for (auto& q : f.items) {
        QJsonObject i{{"type", q.section ? "section" : "question"}};
        if (!q.section) i["column"] = letter(q.col);
        put(i, "title", qs(q.title));
        put(i, "help", qs(q.help));
        put(i, "beside", q.beside);
        if (q.size != 1) i["size"] = kSizes[q.size];
        put(i, "list", q.list);
        if (!q.only.empty()) { QJsonArray l; for (auto& x : q.only) l.append(qs(x)); i["only_options"] = l; }
        put(i, "start", qs(q.start));
        put(i, "locked", q.locked);
        put(i, "can_add_rows", q.adding);
        if (q.color >= 0) i["color"] = colorText(q.color);
        put(i, "names_left", q.side);
        if (const auto w = conditionsTo(q.when); !w.isEmpty()) i["shown_when"] = w;
        items.append(i);
    }
    o["items"] = items;
    return o;
}
QJsonObject AiTools::pageTo(const Page& p) const {
    QJsonObject o{{"name", qs(p.name)}, {"kind", pageKindName(p.kind)}};
    const bool over = p.kind == PageKind::Overview, board = p.kind == PageKind::Dashboard, days = p.kind == PageKind::Calendar, cards = p.kind == PageKind::Cards, details = p.kind == PageKind::Details;
    if (!over && wb->sheet(p.sheet)) o["sheet"] = qs(wb->sheetName(p.sheet));
    put(o, "about", unrich(p.about));
    put(o, "hidden", p.hidden);
    if (!over && !board) {
        const QJsonObject c = conditionsTo(p.filter);
        for (auto i = c.begin(); i != c.end(); ++i) o[i.key()] = i.value();
        put(o, "sort_column", letter(p.sortCol));
        put(o, "descending", p.descending);
        o["can_edit"] = p.edits;
        o["can_add"] = p.adds;
        o["can_search"] = p.searches;
    }
    if (days) { put(o, "date_column", letter(p.dateCol)); put(o, "end_column", letter(p.endCol)); o["span"] = kSpanNames[int(p.span)]; }
    if (days || cards) { put(o, "color_column", letter(p.colorCol)); o["opens_details"] = p.opens; if (const Page* d = findPage(wb->interfaces(), p.details)) o["details_page"] = qs(d->name); }
    if (cards) o["card_size"] = kSizes[p.size];
    if (details) put(o, "under_column", letter(p.underCol));
    QJsonArray items;
    for (auto& x : p.items) {
        QJsonObject i{{"type", kPageItems[x.type]}};
        if (x.type == PageItem::Field) i["column"] = letter(x.col);
        if (x.type == PageItem::Show) if (const Report* r = wb->reports().find(x.report)) { i["report"] = qs(reportTitle(*wb, *r)); i["width"] = x.wide; i["height"] = kSizes[x.tall]; }
        if (x.type == PageItem::PageLink) if (const Page* to = findPage(wb->interfaces(), x.page)) i["page"] = qs(to->name);
        put(i, "title", qs(x.type == PageItem::Plot && x.title.empty() ? chartTitle(*wb, x.chart) : x.title));
        put(i, "text", qs(x.text));
        put(i, "url", qs(x.url));
        if (x.color >= 0) i["color"] = colorText(x.color);
        put(i, x.type == PageItem::Group ? "right_side" : "names_left", x.side);
        put(i, "beside", x.beside);
        if (x.size != 1) i["size"] = kSizes[x.size];
        put(i, "locked", x.locked);
        if (const auto w = conditionsTo(x.when); !w.isEmpty()) i["shown_when"] = w;
        items.append(i);
    }
    o["items"] = items;
    QJsonArray global;
    for (auto& f : p.filters) {
        QJsonObject i;
        put(i, "name", qs(f.name));
        QJsonArray cols, except;
        for (auto& u : f.uses) if (usable(*wb, u)) cols.append(QJsonObject{{"sheet", qs(wb->sheetName(u.sheet))}, {"field", u.field ? qs(wb->reports().field(u.field)->name) : letter(u.col)}});
        i["columns"] = cols;
        for (int id : f.skips) if (const Report* r = wb->reports().find(id)) except.append(qs(reportTitle(*wb, *r)));
        if (!except.isEmpty()) i["except_reports"] = except;
        if (!f.values.empty()) { QJsonArray l; for (auto& v : f.values) l.append(qs(v)); i["values"] = l; }
        put(i, "exclude", f.exclude);
        put(i, "min", qs(f.least));
        put(i, "max", qs(f.most));
        if (!cols.isEmpty()) global.append(i);
    }
    if (!global.isEmpty()) o["dashboard_filters"] = global;
    return o;
}
QJsonObject AiTools::pillTo(const Pill& p, int id) const {
    const CalcField* f = p.field ? wb->reports().field(p.field) : nullptr;
    QJsonObject o{{"field", p.rows() ? QString("rows") : f ? qs(f->name) : letter(p.col)}, {"use", p.total ? "total" : "group"}};
    if (p.total && p.calc != Calc::None) o["calculation"] = calcName(p.calc);
    if (!p.total && p.step != DateStep::Auto) o["date_step"] = kSteps[int(p.step)];
    put(o, "ranges", p.ranges);
    if (p.order != ChartOrder::Label) o["sort"] = kOrders[int(p.order)];
    if (p.most) o["top"] = p.most;
    return o;
}
QJsonObject AiTools::reportTo(const Report& r) const {
    QJsonObject o{{"name", qs(reportTitle(*wb, r))}, {"sheet", qs(wb->sheetName(r.sheet))}, {"mark", markName(r.mark)}, {"show_numbers", r.numbers}};
    put(o, "about", qs(r.about));
    QJsonArray fields;
    for (int s = 0; s < int(Shelf::Filters); ++s) for (auto& p : *r.pills(Shelf(s))) { QJsonObject x = pillTo(p, r.sheet); x["place"] = kShelfKeys[s]; fields.append(x); }
    o["fields"] = fields;
    QJsonArray filters;
    for (auto& f : r.filters) {
        QJsonObject i = pillTo(f.field, r.sheet);
        for (auto* k : {"use", "ranges", "sort", "top", "date_step"}) i.remove(k);
        if (!f.values.empty()) { QJsonArray l; for (auto& v : f.values) l.append(qs(v)); i["values"] = l; }
        put(i, "exclude", f.exclude);
        put(i, "min", qs(f.least));
        put(i, "max", qs(f.most));
        put(i, "on_dashboard", f.shown);
        filters.append(i);
    }
    if (!filters.isEmpty()) o["filters"] = filters;
    if (!r.color.empty()) o["stack"] = kStackNames[int(r.stack)]; else o["color_number"] = r.tone + 1;
    put(o, "target", qs(r.target));
    return o;
}
// The numbers of a report as lines with tabs, or why there are none
static QString numbers(const Workbook& wb, const Report& r, int room) {
    const ReportData d = reportData(wb, r);
    if (!d.problem.empty()) return "It shows nothing: " + qs(d.problem);
    QString o = d.empty() ? QString("It shows nothing, because no rows match.") : QString("It shows:");
    int n = 0;
    for (auto& row : d.table(false)) {
        QStringList l;
        for (auto& x : row) l << qs(oneLine(x)).left(80);
        const QString t = "\n" + l.join('\t');
        if (++n > 60 || o.size() + t.size() > room) { o += "\n(There is more.)"; break; }
        o += t;
    }
    for (auto& x : d.notes) o += "\nNote: " + qs(x);
    return o;
}
QString AiTools::readDesign(const QJsonObject& in) const {
    const QString kind = in["kind"].toString(), name = in["name"].toString().trimmed();
    if (kind == "form") {
        const int id = sheetOf(in), i = formAt(in, id);
        const auto& l = wb->sheet(id)->forms;
        return compact(formTo(l.empty() ? defaultForm(*wb, id) : l[i])) + (l.empty() ? "\n(Nobody changed this form yet, so it asks about every column.)" : "");
    }
    if (kind == "page") return compact(pageTo(*pageAt(in, "name")));
    if (kind == "report") { const Report* r = reportAt(name); return compact(reportTo(*r)) + "\n" + numbers(*wb, *r, room / 2); }
    if (kind == "calculated_field") {
        const CalcField* f = fieldAt(name, sheetOf(in));
        QJsonObject o{{"name", qs(f->name)}, {"formula", qs(showFormula(*wb, f->sheet, f->formula))}};
        put(o, "number_format", qs(f->format));
        return compact(o);
    }
    if (kind == "function") {
        QStringList all;
        for (auto& s : wb->scripts()) { if (alike(name, s.name)) return qs(s.source); all << qs(s.name); }
        throw QString("There is no custom function called %1 in this workbook. ").arg(name) + listed(all);
    }
    if (kind == "view") {
        const Sheet* s = wb->sheet(sheetOf(in));
        QJsonObject o = conditionsTo(s->view);
        QJsonArray by, sums, colors, sorts;
        for (auto& g : s->view.sortBy) { QJsonObject x{{"column", letter(g.col)}}; put(x, "descending", g.descending); sorts.append(x); }
        for (auto& g : s->view.groupBy) { QJsonObject x{{"column", letter(g.col)}}; put(x, "descending", g.descending); by.append(x); }
        for (auto& x : s->view.summaries) sums.append(QJsonObject{{"column", letter(x.col)}, {"calculation", calcName(x.calc)}});
        for (auto& x : s->view.colors) colors.append(QJsonObject{{"column", letter(x.col)}, {"value", qs(x.value)}, {"color", colorText(x.color)}});
        if (!o.contains("filters")) o["filters"] = QJsonArray();
        o["sort_by"] = sorts;
        o["group_by"] = by;
        if (!sums.isEmpty()) o["summaries"] = sums;
        if (!colors.isEmpty()) o["group_colors"] = colors;
        o["summary_rows"] = s->view.summaryRow;
        o["frozen_rows"] = s->freezeRows;
        o["frozen_columns"] = s->freezeCols;
        return compact(o);
    }
    throw QString("kind has to be one of: form, page, report, calculated_field, function, view.");
}

// ---- forms ----

// A name that none of these has: "Form", "Form 2" and so on
static std::string freeName(const std::string& base, const std::vector<std::string>& taken) {
    for (int k = 1;; ++k) {
        const std::string n = k == 1 ? base : base + " " + std::to_string(k);
        if (std::none_of(taken.begin(), taken.end(), [&](auto& t) { return alike(qs(n), t); })) return n;
    }
}
static void notTaken(const std::string& name, const std::vector<std::string>& taken, const char* what) {
    if (name.empty()) throw QString("The %1 needs a name.").arg(what);
    for (auto& t : taken) if (alike(qs(name), t)) throw QString("There is already a %1 called %2. To change that one, give its name as %3.").arg(what, qs(name), QString(what).replace("calculated field", "field"));
}
QString AiTools::saveForm(const QJsonObject& in) {
    const int id = sheetOf(in);
    if (!anyColumns(*wb, id)) throw QString("The sheet %1 has no columns yet. Give it some with set_column first.").arg(qs(wb->sheetName(id)));
    std::vector<Form> all = wb->sheet(id)->forms;
    const bool fresh = in["form"].toString().trimmed().isEmpty();
    int at = fresh ? int(all.size()) : formAt(in, id);
    if (at >= kMaxForms) throw QString("A sheet can have %1 forms at most.").arg(kMaxForms);
    std::vector<std::string> taken;
    for (int i = 0; i < int(all.size()); ++i) if (i != at) taken.push_back(all[i].name);
    if (at == int(all.size())) { all.push_back(defaultForm(*wb, id)); if (fresh && !in.contains("name")) all[at].name = freeName("Form", taken); }
    Form& f = all[at];
    if (in.contains("name")) { f.name = words(in["name"]); notTaken(f.name, taken, "form"); }
    if (in.contains("title")) f.title = words(in["title"]);
    if (in.contains("about")) f.about = rich(in["about"]);
    if (in.contains("button")) f.button = words(in["button"]);
    if (in.contains("thanks")) f.thanks = words(in["thanks"]);
    if (in.contains("items")) {
        f.items.clear();
        int beside = 0;
        for (const auto& v : in["items"].toArray()) {
            const QJsonObject o = v.toObject();
            FormItem q;
            q.section = pick(o, "type", {"question", "section"}) == 1;
            q.title = words(o["title"]);
            q.help = words(o["help"]);
            if (o.contains("size")) q.size = pick(o, "size", kSizes);
            if (q.section) {
                if (q.title.empty()) throw QString("A section needs a title.");
                q.color = colorOf(o["color"]);
                q.side = o["names_left"].toBool();
                q.size = 1;
            } else {
                q.col = column(o["column"], id, true);
                const QString name = qs(columnLabel(*wb, id, q.col));
                if (worksItOut(*wb, id, q.col)) throw QString("Cells works out the column %1 by itself, so a form can't ask about it.").arg(name);
                if (std::any_of(f.items.begin(), f.items.end(), [&](auto& x) { return !x.section && x.col == q.col; })) throw QString("The form asks twice about the column %1.").arg(name);
                const ColumnType t = formType(*wb, id, q.col);
                q.beside = o["beside"].toBool() && !f.items.empty() && !f.items.back().section;
                beside = q.beside ? beside + 1 : 0;
                if (beside >= kMaxBeside) { q.beside = false; beside = 0; }
                q.list = t.picks() && o["list"].toBool();
                for (const auto& x : o["only_options"].toArray()) {
                    const int i = t.option(words(x));
                    if (!t.picks() || i < 0) throw QString("The column %1 has no option called %2.").arg(name, x.toString());
                    q.only.push_back(t.options[i].name);
                }
                q.start = ss(o["start"].toVariant().toString());
                if (!q.start.empty()) { if (const auto why = problem(*wb, id, q, {q.start, {}})) throw QString("%1 can't start with \"%2\": %3").arg(name, qs(q.start), qs(*why)); }
                q.locked = o["locked"].toBool();
                if (q.locked && q.start.empty()) throw QString("%1 is locked but has no start, so nobody could answer it.").arg(name);
                if (t.kind == Kind::Link) { q.adding = o["can_add_rows"].toBool(); }
            }
            f.items.push_back(q);
            FormItem& here = f.items.back();
            here.when = conditionsOf(o["shown_when"].toObject(), id);
            const auto before = columnsBefore(f, int(f.items.size()) - 1);
            for (int c : here.when.filterCols()) if (std::find(before.begin(), before.end(), c) == before.end()) throw QString("shown_when can only use questions that come before. %1 doesn't.").arg(qs(columnLabel(*wb, id, c)));
        }
        if (f.items.size() > size_t(kMaxFormItems)) throw QString("That is too much for one form.");
    }
    if (std::all_of(f.items.begin(), f.items.end(), [](auto& q) { return q.section; })) throw QString("A form needs at least one question.");
    // A required column that the form doesn't ask about would leave every new row marked
    QStringList missing;
    for (auto& [c, t] : wb->sheet(id)->colType) if (t.rules.required && !worksItOut(*wb, id, c) && std::none_of(f.items.begin(), f.items.end(), [&](auto& q) { return !q.section && q.col == c; })) missing << qs(columnLabel(*wb, id, c));
    const QString name = qs(f.name);
    const QString made = in.contains("items") ? QString() : "\n" + compact(formTo(f)).left(room / 2);
    change([&] { wb->setForms(id, std::move(all)); });
    return QString("%1 the form %2 of the sheet %3.").arg(fresh ? "Made" : "Changed", name, qs(wb->sheetName(id))) + (missing.isEmpty() ? "" : " It doesn't ask about these required columns: " + missing.join(", ") + ".") + made;
}

// ---- interfaces ----

QString AiTools::savePage(const QJsonObject& in) {
    Interfaces all = wb->interfaces();
    std::optional<Reports> reports;
    const bool fresh = in["page"].toString().trimmed().isEmpty();
    int place = -1;
    Page p;
    if (!fresh) p = *pageAt(in, "page", &place);
    else {
        const QString face = in["interface"].toString().trimmed();
        for (size_t i = 0; i < all.size() && place < 0; ++i) if (alike(face, all[i].name)) place = int(i);
        if (face.isEmpty()) { if (all.size() != 1) throw QString("Give the name of the interface. One that isn't there yet is made."); place = 0; }
        if (place < 0) {
            if (all.size() >= size_t(kMaxInterfaces)) throw QString("There can be no more interfaces.");
            all.push_back({freeInterfaceId(all), ss(face), {}});
            place = int(all.size()) - 1;
        }
        if (all[place].pages.size() >= size_t(kMaxPages)) throw QString("An interface can have %1 pages at most.").arg(kMaxPages);
        const PageKind k = PageKind(pick(in, "kind", pageKinds()));
        const int id = k == PageKind::Overview ? 0 : sheetOf(in);
        if (id && !anyColumns(*wb, id)) throw QString("The sheet %1 has no columns yet. Give it some with set_column first.").arg(qs(wb->sheetName(id)));
        p = newPage(*wb, k, id);
        p.id = freePageId(all);
        if (!in.contains("items") && k == PageKind::Dashboard) { reports = wb->reports(); startBoard(*wb, p, *reports); }
        if (!in.contains("items") && k == PageKind::Overview) startOverview(p, all[place].pages, "Pages");
    }
    std::vector<std::string> taken;
    for (auto& o : all[place].pages) if (o.id != p.id) taken.push_back(o.name);
    if (in.contains("name")) { p.name = words(in["name"]); notTaken(p.name, taken, "page"); }
    else if (fresh) { QString n = pageKindName(p.kind); n[0] = n[0].toUpper(); p.name = freeName(ss(n), taken); }
    const bool over = p.kind == PageKind::Overview, board = p.kind == PageKind::Dashboard, days = p.kind == PageKind::Calendar, cards = p.kind == PageKind::Cards, details = p.kind == PageKind::Details, rows = !over && !board;
    const int id = p.sheet;
    if (!fresh && in.contains("kind") && pick(in, "kind", pageKinds()) != int(p.kind)) throw QString("A page can't become another kind. Make a new one.");
    if (!fresh && !over && in.contains("sheet") && sheetOf(in) != id) throw QString("A page can't change to another sheet. Make a new one.");
    if (rows && !wb->sheet(id)) throw QString("The sheet of this page was deleted.");
    QStringList ignored;  // small models like to fill in everything
    auto only = [&](bool fits, std::initializer_list<const char*> keys) { if (!fits) for (auto* k : keys) if (in.contains(k)) ignored << k; };
    only(rows, {"filters", "filter_groups", "match", "sort_column", "descending", "can_edit", "can_add", "can_search"});
    only(days, {"date_column", "end_column", "span"});
    only(days || cards, {"color_column", "opens_details", "details_page"});
    only(cards, {"card_size"});
    only(details, {"under_column"});
    only(board, {"dashboard_filters"});
    if (in.contains("about")) p.about = rich(in["about"]);
    if (in["hidden"].isBool()) p.hidden = in["hidden"].toBool();
    if (rows && (in.contains("filters") || in.contains("filter_groups"))) p.filter = conditionsOf(in, id);
    else if (rows && in.contains("match")) p.filter.all = pick(in, "match", {"all", "any"}) == 0;
    auto col = [&](const char* key, int& c, const std::function<bool(const ColumnType&)>& fits, const char* needs) {
        if (!in.contains(key) || ignored.contains(key)) return;
        if (in[key].toString().trimmed().isEmpty()) { c = -1; return; }
        const int n = column(in[key], id, true);
        if (fits && !fits(formType(*wb, id, n))) throw QString("%1 has to be %2. %3 isn't.").arg(key, needs, qs(columnLabel(*wb, id, n)));
        c = n;
    };
    const auto dated = [](const ColumnType& t) { return t.dated(); };
    col("sort_column", p.sortCol, {}, "");
    col("date_column", p.dateCol, dated, "a date column");
    col("end_column", p.endCol, dated, "a date column");
    col("color_column", p.colorCol, [](const ColumnType& t) { return t.kind == Kind::Select; }, "a select column");
    col("under_column", p.underCol, {}, "");
    if (in["descending"].isBool()) p.descending = in["descending"].toBool();
    if (days && in.contains("span")) p.span = Span(pick(in, "span", kSpanNames));
    if (cards && in.contains("card_size")) p.size = pick(in, "card_size", kSizes);
    if (in["opens_details"].isBool()) p.opens = in["opens_details"].toBool();
    if (in["can_edit"].isBool()) p.edits = in["can_edit"].toBool();
    if (in["can_add"].isBool()) p.adds = in["can_add"].toBool();
    if (in["can_search"].isBool()) p.searches = in["can_search"].toBool();
    auto sibling = [&](const QString& n) -> const Page& {
        for (auto& o : all[place].pages) if (o.id != p.id && alike(n, o.name)) return o;
        QStringList l;
        for (auto& o : all[place].pages) if (o.id != p.id) l << qs(o.name);
        throw QString("The interface %1 has no other page called %2. ").arg(qs(all[place].name), n) + listed(l);
    };
    if ((days || cards) && in.contains("details_page")) {
        p.details = 0;
        if (const QString n = in["details_page"].toString().trimmed(); !n.isEmpty()) {
            const Page& d = sibling(n);
            if (d.kind != PageKind::Details || d.sheet != id) throw QString("details_page has to be a details page of the same sheet.");
            p.details = d.id;
        }
    }
    QStringList notes;
    if (!ignored.isEmpty()) notes << QString("Left out, because a page of the kind %1 has no such thing: %2.").arg(pageKindName(p.kind), ignored.join(", "));
    if (in.contains("items")) {
        const std::vector<PageItem> had = p.items;
        p.items.clear();
        std::set<int> cols;
        int beside = 0;
        for (const auto& v : in["items"].toArray()) {
            const QJsonObject o = v.toObject();
            PageItem x;
            x.type = PageItem::Type(pick(o, "type", kPageItems));
            const bool fits = over ? x.type == PageItem::Group || x.type == PageItem::Words || x.type == PageItem::PageLink || x.type == PageItem::WebLink
                            : board ? x.type == PageItem::Show || x.type == PageItem::Plot || x.type == PageItem::Words : x.type == PageItem::Field || (details && x.type == PageItem::Section);
            if (!fits) throw QString("A page of the kind %1 can't have items of the type %2.").arg(pageKindName(p.kind), o["type"].toString());
            x.title = words(o["title"]);
            x.text = words(o["text"]);
            if (x.heads()) x.color = colorOf(o["color"]);
            const auto need = [&] { if (x.title.empty()) throw QString("A %1 needs a title.").arg(o["type"].toString()); };
            switch (x.type) {
                case PageItem::Field:
                    x.col = column(o["column"], id, true);
                    if (x.col == wb->sheet(id)->primary) { notes << qs(columnLabel(*wb, id, x.col)) + " is the primary column, which always shows as the name, so it isn't among the fields."; continue; }
                    if (!cols.insert(x.col).second) throw QString("The column %1 is there twice.").arg(qs(columnLabel(*wb, id, x.col)));
                    if (details) {
                        x.beside = o["beside"].toBool() && !p.items.empty() && !p.items.back().isSection();
                        beside = x.beside ? beside + 1 : 0;
                        if (beside >= kMaxBeside) { x.beside = false; beside = 0; }
                        if (o.contains("size")) x.size = pick(o, "size", kSizes);
                        x.locked = o["locked"].toBool();
                    }
                    break;
                case PageItem::Section: need(); x.side = o["names_left"].toBool(); break;
                case PageItem::Group: need(); x.side = o["right_side"].toBool(); break;
                case PageItem::Words: if (x.title.empty() && x.text.empty()) throw QString("A text needs a title or text."); break;
                case PageItem::PageLink: x.page = sibling(o["page"].toString()).id; break;
                case PageItem::WebLink:
                    x.url = linkOf(Kind::Url, words(o["url"]));
                    if (x.url.empty()) throw QString("\"%1\" is not a web address.").arg(o["url"].toString());
                    if (x.title.empty()) x.title = words(o["url"]);
                    break;
                case PageItem::Show:
                    x.report = reportAt(o["report"].toString())->id;
                    if (const bool number = reportData(*wb, *wb->reports().find(x.report)).number()) { x.wide = 3; x.tall = 0; }
                    if (o.contains("width")) { x.wide = o["width"].toInt(); if (x.wide < 3 || x.wide > 12) throw QString("width has to be between 3 and 12."); }
                    if (o.contains("height")) x.tall = pick(o, "height", kSizes);
                    break;
                case PageItem::Plot: {
                    const auto i = std::find_if(had.begin(), had.end(), [&](auto& h) { return h.type == PageItem::Plot && alike(o["title"].toString(), h.title.empty() ? chartTitle(*wb, h.chart) : h.title); });
                    if (i == had.end()) throw QString("There is no older chart called %1 on this page. Make a report instead.").arg(o["title"].toString());
                    x = *i;
                    break;
                }
            }
            if (details) x.when = conditionsOf(o["shown_when"].toObject(), id);
            p.items.push_back(x);
        }
        if (p.items.size() > size_t(kMaxPageItems)) throw QString("That is too much for one page.");
    }
    if (board && in.contains("dashboard_filters")) {
        const auto had = std::exchange(p.filters, {});
        int most = 0;
        for (auto& f : had) most = std::max(most, f.id);
        for (const auto& v : in["dashboard_filters"].toArray()) {
            const QJsonObject o = v.toObject();
            BoardFilter f;
            f.id = most = newId(most);
            f.name = words(o["name"]);
            for (const auto& c : o["columns"].toArray()) {
                const QJsonObject x = c.toObject();
                const int s = sheetOf(x);
                const Pill q = pill(x["field"], s, true);
                const BoardFilter::Use u{s, q.col, q.field};
                if (!usable(*wb, u)) throw QString("%1 is a total, so a dashboard can't be filtered by it.").arg(x["field"].toString());
                if (f.use(s)) throw QString("Give one column for the sheet %1, not two.").arg(qs(wb->sheetName(s)));
                if (!f.uses.empty() && filterKind(*wb, u) != filterKind(*wb, f.uses[0])) throw QString("The columns of one dashboard filter have to hold the same kind of thing: all dates, all numbers, or all other values. %1 differs from %2.").arg(qs(pillName(*wb, s, u.pill())), qs(pillName(*wb, f.uses[0].sheet, f.uses[0].pill())));
                f.uses.push_back(u);
            }
            if (f.uses.empty()) throw QString("A dashboard filter needs columns, such as \"columns\":[{\"sheet\":\"%1\",\"field\":\"A\"}].").arg(qs(wb->sheetName(wb->order().front())));
            for (const auto& x : o["except_reports"].toArray()) f.skips.push_back(reportAt(x.toString())->id);
            for (const auto& x : o["values"].toArray()) f.values.push_back(ss(x.toVariant().toString()));
            f.exclude = o["exclude"].toBool() && !f.values.empty();
            f.least = words(o["min"].toVariant().toString());
            f.most = words(o["max"].toVariant().toString());
            const QString name = qs(boardFilterName(*wb, f));
            if (!f.values.empty() && (!f.least.empty() || !f.most.empty())) throw QString("A filter has values, or min and max, not both.");
            if (!f.values.empty() && filterKind(*wb, f.uses[0]) != ColumnKind::Text) throw QString("%1 holds dates or numbers, so give min and max instead of values.").arg(name);
            if (const std::string bad = badLimit(*wb, f.uses[0].sheet, f.filter(f.uses[0])); !bad.empty()) throw qs(bad) + ".";
            if (!f.values.empty()) for (const auto there = boardFilterValues(*wb, f); auto& x : f.values) {
                if (const auto i = std::find_if(there.begin(), there.end(), [&](auto& t) { return alike(qs(x), t); }); i != there.end()) x = *i;
                else notes << QString("No row has \"%1\" in %2 now.").arg(qs(x), name);
            }
            QStringList yes, no;
            for (int r : boardReports(p)) if (const Report* x = (reports ? *reports : wb->reports()).find(r)) (f.reaches(*x) ? yes : no) << qs(reportTitle(*wb, *x));
            notes << QString("The filter %1 works on: %2.").arg(name, yes.isEmpty() ? QString("nothing on this page") : yes.join(", ")) + (no.isEmpty() ? QString() : QString(" Not on: %1.").arg(no.join(", ")));
            for (auto& h : had) if (alike(name, boardFilterName(*wb, h)) && std::none_of(p.filters.begin(), p.filters.end(), [&](auto& x) { return x.id == h.id; })) f.id = h.id;
            p.filters.push_back(f);
        }
        if (p.filters.size() > size_t(kMaxBoardFilters)) throw QString("A dashboard can have %1 filters at most.").arg(kMaxBoardFilters);
    }
    if (days && p.dateCol < 0) notes << "It has no date column yet, so the calendar is empty. Give date_column.";
    if (fresh) {
        if (!over && in["link_from_overview"].toBool()) linkPage(all[place], p.id);
        all[place].pages.push_back(p);
    } else for (auto& o : all[place].pages) if (o.id == p.id) o = p;
    const QString face = qs(all[place].name);
    change([&] { if (reports) wb->setReports(*reports); wb->setInterfaces(std::move(all)); });
    const Page* now = findPage(wb->interfaces(), p.id);
    if (rows) notes << QString("%1 rows match.").arg(pageRows(*wb, *now).size());
    return QString("%1 the page %2 of the interface %3.").arg(fresh ? "Made" : "Changed", qs(now->name), face) + (notes.isEmpty() ? "" : " " + notes.join(" ")) + (in.contains("items") ? QString() : "\n" + compact(pageTo(*now)).left(room / 2));
}

// ---- reports ----

Pill AiTools::pill(const QJsonValue& v, int id, bool filter) const {
    const QJsonObject o = v.isString() ? QJsonObject{{"field", v}} : v.toObject();
    const QString name = o["field"].toString().trimmed();
    const CalcField* f = nullptr;
    for (auto& x : wb->reports().fields) if (x.sheet == id && alike(name, x.name)) f = &x;
    const bool rows = !f && name.compare("rows", Qt::CaseInsensitive) == 0;
    Pill p = rows ? columnPill(*wb, id, -1) : f ? columnPill(*wb, id, -1, f->id) : columnPill(*wb, id, column(name, id, true));
    const bool sums = f && fieldInfo(*wb, *f).total;  // it is a total by itself
    const QString shown = qs(rows ? "rows" : f ? f->name : columnLabel(*wb, id, p.col));
    if (rows && filter) throw QString("Filter by a column or a calculated field.");
    const auto group = [&] { if (sums) throw QString("%1 is a total, so it can't be a group.").arg(shown); p.total = false; p.calc = Calc::None; };
    if (filter) { if (!sums) group(); }
    else if (o.contains("use")) {
        if (pick(o, "use", {"group", "total"}) == 0) group();
        else if (!p.total) { p.total = true; p.calc = Calc::Filled; }
    } else if (o["ranges"].toBool() || o.contains("date_step")) group();
    if (o.contains("calculation") && (filter || p.total || !o.contains("use"))) {
        Calc c;
        if (!calcFromName(ss(o["calculation"].toString()), c)) throw QString("calculation has to be one of: %1.").arg(calcs().join(", "));
        if (sums && c != Calc::None) throw QString("%1 is a total already, so leave calculation out.").arg(shown);
        if (!rows && !sums && c != Calc::None) {
            Pill q = p;
            q.total = false; q.calc = Calc::None;
            const auto& can = calcsFor(pillKind(*wb, id, q));
            if (std::find(can.begin(), can.end(), c) == can.end()) { QStringList l; for (Calc x : can) l << calcName(x); throw QString("%1 can't have the calculation %2. It can have: %3.").arg(shown, calcName(c), l.join(", ")); }
            p.total = true;
            p.calc = c;
        }
    }
    const ColumnKind kind = pillKind(*wb, id, p);
    if (o.contains("date_step") && !p.total) { p.step = DateStep(pick(o, "date_step", kSteps)); if (p.step != DateStep::Auto && kind != ColumnKind::Date) throw QString("date_step is only for dates. %1 holds something else.").arg(shown); }
    if (o["ranges"].toBool()) { if (kind != ColumnKind::Number || p.total) throw QString("ranges is only for groups of numbers."); p.ranges = true; }
    if (o.contains("sort")) p.order = ChartOrder(pick(o, "sort", kOrders));
    if (o.contains("top")) p.most = std::clamp(o["top"].toInt(), 0, 1000);
    return p;
}
QString AiTools::saveReport(const QJsonObject& in) {
    Reports all = wb->reports();
    const bool fresh = in["report"].toString().trimmed().isEmpty();
    Report r;
    if (fresh) {
        if (all.sheets.size() >= size_t(kMaxReports)) throw QString("There can be no more reports.");
        r.id = all.freeId();
        r.sheet = sheetOf(in);
    } else {
        r = *reportAt(in["report"].toString());
        if (in.contains("sheet") && sheetOf(in) != r.sheet) throw QString("A report can't change to another sheet. Make a new one.");
    }
    const int id = r.sheet;
    if (in.contains("fields")) {
        const Report was = r;
        const QJsonArray l = in["fields"].toArray();
        if (l.isEmpty()) throw QString("Give at least one field.");
        for (int s = 0; s < int(Shelf::Filters); ++s) r.pills(Shelf(s))->clear();
        r.mark = MarkKind::Auto;
        const auto placed = std::count_if(l.begin(), l.end(), [](const QJsonValue& x) { return x.toObject().contains("place"); });
        if (placed && placed != l.size()) throw QString("Give every field a place, or none of them.");
        std::vector<Pill> loose;
        for (const QJsonValue x : l) {
            const Pill p = pill(x, id);
            if (!placed) { loose.push_back(p); continue; }
            const Shelf s = Shelf(pick(x.toObject(), "place", kShelfKeys));
            auto* to = r.pills(s);
            to->push_back(p);
            if (const size_t most = s == Shelf::Color || s == Shelf::Size ? 1 : kMaxShelf; to->size() > most) throw QString("%1 can have %2 at most.").arg(kShelfKeys[int(s)]).arg(most);
        }
        if (loose.size() > size_t(kMaxShelf)) throw QString("A report can have %1 fields in one place at most.").arg(kMaxShelf);
        if (std::all_of(loose.begin(), loose.end(), [](auto& p) { return p.total; }) && !in.contains("visual")) { if (!placed) { r.mark = MarkKind::Text; if (loose.size() == 1) r.label = loose; else r.across = loose; } }  // only numbers
        else for (auto& p : loose) addPill(*wb, r, p);
        if (!fresh && reportTo(r)["fields"] == reportTo(was)["fields"]) r.mark = was.mark;  // only something else changes
    }
    for (auto& p : r.size) if (!p.total) throw QString("size takes a total, not a group.");
    if (r.empty()) {
        // An example from this sheet: something to group by, and a number
        int by = -1, number = -1;
        for (int c : reportColumns(*wb, id)) { const Pill p = columnPill(*wb, id, c); (p.total ? number : by) < 0 ? void((p.total ? number : by) = c) : void(); }
        QStringList l;
        for (int c : {by, number}) if (c >= 0) l << QString("{\"field\":\"%1\"}").arg(letter(c));
        throw "fields is missing. It says what the report shows. Call this again with fields, such as \"fields\":[" + l.join(",") + "] for " + (by >= 0 ? qs(columnLabel(*wb, id, by)) : QString("nothing")) + (number >= 0 ? " and " + qs(columnLabel(*wb, id, number)) : QString()) + ". Use the columns that fit the question.";
    }
    if (in.contains("visual")) {
        const Visual v = Visual(pick(in, "visual", kVisualNames));
        if (!canShow(*wb, r, v)) throw QString("These fields can't be shown as %1. stacked_bars and side_by_side_bars need two groups, lines and area need a date or ranges to group by, scatter needs two totals, histogram needs a total of a number, and the others at least one group.").arg(in["visual"].toString());
        showAs(*wb, r, v);
    }
    if (in.contains("mark")) r.mark = MarkKind(pick(in, "mark", marks()));
    if (in.contains("stack")) r.stack = Stack(pick(in, "stack", kStackNames));
    if (in.contains("about")) r.about = words(in["about"]);
    if (in["show_numbers"].isBool()) r.numbers = in["show_numbers"].toBool();
    if (in.contains("color_number")) { r.tone = in["color_number"].toInt() - 1; if (r.tone < 0 || r.tone >= kSeriesColors) throw QString("color_number has to be between 1 and %1.").arg(kSeriesColors); }
    if (in.contains("target")) { r.target = words(in["target"].toVariant().toString()); if (!r.target.empty() && !textToNumber(r.target)) throw QString("target has to be a number."); }
    QStringList notes;
    if (in.contains("filters")) {
        r.filters.clear();
        for (const auto& v : in["filters"].toArray()) {
            const QJsonObject o = v.toObject();
            ReportFilter f;
            f.field = pill(v, id, true);
            for (const auto& x : o["values"].toArray()) f.values.push_back(ss(x.toVariant().toString()));
            f.exclude = o["exclude"].toBool();
            f.least = words(o["min"].toVariant().toString());
            f.most = words(o["max"].toVariant().toString());
            f.shown = o["on_dashboard"].toBool();
            if (!f.values.empty() && (!f.least.empty() || !f.most.empty())) throw QString("A filter has values, or min and max, not both.");
            if (!f.active() && !f.shown) throw QString("The filter on %1 needs values, min or max.").arg(o["field"].toString());
            if (const std::string bad = badLimit(*wb, id, f); !bad.empty()) throw qs(bad) + ".";
            if (!f.values.empty()) {
                const auto there = pillValues(*wb, id, f.field);
                for (auto& x : f.values) {
                    const auto i = std::find_if(there.begin(), there.end(), [&](auto& t) { return alike(qs(x), t); });
                    if (i != there.end()) { x = *i; continue; }
                    QStringList l;
                    for (size_t k = 0; k < there.size() && k < 15; ++k) l << qs(there[k]);
                    notes << QString("No row has \"%1\" in %2 now. Some that are there: %3.").arg(qs(x), o["field"].toString(), l.join(", "));
                }
            }
            std::erase_if(r.filters, [&](auto& x) { return x.field.same(f.field); });
            r.filters.push_back(f);
        }
    }
    std::vector<std::string> taken;
    for (auto& x : all.sheets) if (x.id != r.id) taken.push_back(reportTitle(*wb, x));
    if (in.contains("name")) { r.name = words(in["name"]); notTaken(r.name, taken, "report"); }
    else if (const std::string t = reportTitle(*wb, r), n = freeName(t, taken); n != t) r.name = n;  // two with one name couldn't be told apart
    std::optional<Interfaces> pages;
    if (const QString to = in["dashboard"].toString().trimmed(); !to.isEmpty()) {
        const int page = pageAt({{"page", to}}, "page")->id;
        pages = wb->interfaces();
        for (auto& f : *pages) for (auto& p : f.pages) if (p.id == page) {
            if (p.kind != PageKind::Dashboard) throw QString("%1 is not a dashboard.").arg(to);
            if (std::any_of(p.items.begin(), p.items.end(), [&](auto& x) { return x.type == PageItem::Show && x.report == r.id; })) { notes << "It is on that dashboard already."; continue; }
            PageItem x;
            x.type = PageItem::Show;
            x.report = r.id;
            if (reportData(*wb, r).number()) { x.wide = 3; x.tall = 0; }
            p.items.push_back(x);
        }
    }
    if (fresh) all.sheets.push_back(r); else for (auto& x : all.sheets) if (x.id == r.id) x = r;
    change([&] { wb->setReports(std::move(all)); if (pages) wb->setInterfaces(std::move(*pages)); });
    const Report* now = wb->reports().find(r.id);
    if (const auto& l = wb->interfaces(); std::none_of(l.begin(), l.end(), [&](auto& f) { return std::any_of(f.pages.begin(), f.pages.end(), [&](auto& p) { return std::any_of(p.items.begin(), p.items.end(), [&](auto& x) { return x.type == PageItem::Show && x.report == r.id; }); }); }))
        notes << "It is on no dashboard yet. If one was asked for, make it now with save_page: an interface, kind dashboard, and this report among the items.";
    return QString("%1 the report %2.").arg(fresh ? "Made" : "Changed", qs(reportTitle(*wb, *now))) + (notes.isEmpty() ? "" : " " + notes.join(" ")) + "\n" + numbers(*wb, *now, room / 3);
}
QString AiTools::saveField(const QJsonObject& in) {
    const int id = sheetOf(in);
    Reports all = wb->reports();
    const bool fresh = in["field"].toString().trimmed().isEmpty();
    CalcField f;
    f.sheet = id;
    if (!fresh) f = *fieldAt(in["field"].toString(), id);
    else if (all.fields.size() >= size_t(kMaxCalcFields)) throw QString("There can be no more calculated fields.");
    std::vector<std::string> taken;
    for (auto& x : all.fields) if (x.sheet == id && x.id != f.id) taken.push_back(x.name);
    if (fresh || in.contains("name")) f.name = oneLine(words(in["name"]));
    notTaken(f.name, taken, "calculated field");
    for (int c : reportColumns(*wb, id)) if (alike(qs(f.name), fieldName(*wb, id, c))) throw QString("There is a column called %1. Use another name.").arg(qs(f.name));
    if (fresh && !in.contains("formula")) throw QString("The formula is missing.");
    if (in.contains("formula")) {
        std::string why;
        f.formula = storeFormula(*wb, id, words(in["formula"]), &why);
        if (!why.empty()) {
            QStringList l;
            for (int c : reportColumns(*wb, id)) l << "[" + qs(fieldName(*wb, id, c)) + "]";
            throw qs(why) + ". The columns are: " + l.join(", ") + ".";
        }
        if (f.formula.empty()) throw QString("The formula is missing.");
    }
    if (in.contains("number_format")) f.format = words(in["number_format"]);
    const FieldInfo i = fieldInfo(*wb, f);
    if (!i.error.empty()) throw qs(i.error) + ".";
    if (fresh) { f.id = all.freeFieldId(); all.fields.push_back(f); } else for (auto& x : all.fields) if (x.id == f.id) x = f;
    change([&] { wb->setReports(std::move(all)); });
    return QString("%1 the calculated field %2. ").arg(fresh ? "Made" : "Changed", qs(f.name)) + (i.total ? QString("It gives a total for each mark. For the whole sheet: %1").arg(qs(i.sample)) : QString("It gives an answer for each row. The first: %1").arg(qs(i.sample)));
}

// ---- custom functions ----

QString AiTools::saveFunction(const QJsonObject& in) {
    if (!wb->scriptsAllowed()) throw QString("The functions in this workbook came from someone else and are off. The person has to allow them first, in the bar above the sheet.");
    const std::string source = ss(in["source"].toString());
    ScriptEngine trial;
    if (const std::string bad = trial.load("draft", source, false); !bad.empty()) throw "The code has a mistake: " + qs(bad);
    if (trial.functions().size() != 1) throw QString("The source has to define one function, with cells.defineFunction.");
    const std::string name = trial.functions()[0].name;
    std::vector<Script> all = wb->scripts();
    bool fresh = true;
    int id = 0;
    for (auto& s : all) { id = std::max(id, s.id); if (alike(qs(s.name), name)) { s.source = source; fresh = false; } }
    if (fresh) all.push_back({id + 1, name, source});
    change([&] { wb->setScripts(std::move(all)); });
    if (approve) approve();
    QStringList l;
    for (auto& x : trial.functions()[0].params) l << qs(x.name);
    return QString("%1 the function %2(%3). Try it in a cell, or read the cells that use it, to see that it works.").arg(fresh ? "Made" : "Changed", qs(name), l.join(", "));
}

// ---- all of them ----

template <class T> static void moveTo(std::vector<T>& l, size_t from, int position) {
    if (position < 1 || position > int(l.size())) throw QString("position has to be between 1 and %1.").arg(l.size());
    T x = l[from];
    l.erase(l.begin() + from);
    l.insert(l.begin() + position - 1, std::move(x));
}
QString AiTools::changeItem(const QJsonObject& in) {
    enum { Rename, Copy, Move, Delete };
    const int action = pick(in, "action", {"rename", "copy", "move", "delete"}), kind = pick(in, "kind", {"form", "interface", "page", "report", "calculated_field", "function"});
    const QString name = in["name"].toString().trimmed();
    const std::string to = words(in["new_name"]);
    const int position = in["position"].toInt();
    const auto cant = [&] { throw QString("A %1 can't be changed this way.").arg(in["kind"].toString().replace('_', ' ')); };
    if (action == Rename && to.empty()) throw QString("Give new_name.");
    // Does it to a list. `named` gives an item its name.
    auto edit = [&](auto& l, size_t i, const char* what, auto nameOf, auto named, auto copied) {
        std::vector<std::string> taken;
        for (size_t k = 0; k < l.size(); ++k) if (k != i || action == Copy) taken.push_back(nameOf(l[k]));
        if (!to.empty() && action < Move) notTaken(to, taken, what);
        if (action == Rename) named(l[i], to);
        if (action == Copy) { auto x = l[i]; copied(x); named(x, to.empty() ? freeName(nameOf(l[i]) + " copy", taken) : to); l.insert(l.begin() + i + 1, x); }
        if (action == Move) moveTo(l, i, position);
        if (action == Delete) l.erase(l.begin() + i);
    };
    const auto nameOf = [](const auto& x) { return x.name; };
    const auto named = [](auto& x, const std::string& n) { x.name = n; };
    const auto nothing = [](auto&) {};
    if (kind == 0) {
        const int id = sheetOf(in), at = formAt({{"form", name}}, id);
        auto l = wb->sheet(id)->forms;
        if (l.empty()) { if (action == Delete) throw QString("This form isn't saved yet, so there is nothing to delete."); l.push_back(defaultForm(*wb, id)); }
        if (action == Copy && l.size() >= size_t(kMaxForms)) throw QString("A sheet can have %1 forms at most.").arg(kMaxForms);
        edit(l, size_t(at), "form", nameOf, named, nothing);
        change([&] { wb->setForms(id, std::move(l)); });
    } else if (kind == 1) {
        Interfaces l = wb->interfaces();
        QStringList all;
        size_t at = l.size();
        for (size_t i = 0; i < l.size(); ++i) { all << qs(l[i].name); if (at == l.size() && alike(name, l[i].name)) at = i; }
        if (at == l.size()) throw QString("There is no interface called %1. ").arg(name) + listed(all);
        if (action == Copy) cant();
        edit(l, at, "interface", nameOf, named, nothing);
        change([&] { wb->setInterfaces(std::move(l)); });
    } else if (kind == 2) {
        int place = 0;
        const int id = pageAt(in, "name", &place)->id;
        Interfaces l = wb->interfaces();
        auto& pages = l[place].pages;
        if (action == Copy && pages.size() >= size_t(kMaxPages)) throw QString("An interface can have %1 pages at most.").arg(kMaxPages);
        const size_t at = std::find_if(pages.begin(), pages.end(), [&](auto& p) { return p.id == id; }) - pages.begin();
        edit(pages, at, "page", nameOf, named, [&](Page& p) { p.id = freePageId(l); });
        change([&] { wb->setInterfaces(std::move(l)); });
    } else if (kind == 3) {
        const int id = reportAt(name)->id;
        Reports l = wb->reports();
        if (action == Copy && l.sheets.size() >= size_t(kMaxReports)) throw QString("There can be no more reports.");
        const size_t at = l.find(id) - l.sheets.data();
        edit(l.sheets, at, "report", [&](const Report& r) { return reportTitle(*wb, r); }, named, [&](Report& r) { r.id = l.freeId(); });
        int on = 0;
        if (action == Delete) for (auto& f : wb->interfaces()) for (auto& p : f.pages) on += std::any_of(p.items.begin(), p.items.end(), [&](auto& x) { return x.type == PageItem::Show && x.report == id; });
        change([&] { wb->setReports(std::move(l)); });
        if (on) return QString("Deleted, also from %1 dashboards that showed it.").arg(on);
    } else if (kind == 4) {
        const int id = sheetOf(in);
        if (action == Rename) return saveField({{"sheet", qs(wb->sheetName(id))}, {"field", name}, {"name", in["new_name"]}});
        if (action != Delete) cant();
        const int field = fieldAt(name, id)->id;
        Reports l = wb->reports();
        std::erase_if(l.fields, [&](auto& f) { return f.id == field; });
        change([&] { wb->setReports(std::move(l)); });
        return QString("Deleted, also from the reports that used it.");
    } else {
        if (action != Delete) throw QString("Use save_function: the name of a function is in its code.");
        auto l = wb->scripts();
        if (!std::erase_if(l, [&](auto& s) { return alike(name, s.name); })) throw QString("There is no custom function called %1 in this workbook.").arg(name);
        const bool mine = wb->scriptsAllowed();  // the ones that are left are still someone else's if they were off
        change([&] { wb->setScripts(std::move(l)); });
        if (mine && approve) approve();
        return QString("Deleted. Formulas that used it show an error now.");
    }
    return QString("Done.");
}
QString AiTools::open(const QJsonObject& in) {
    const int kind = pick(in, "kind", {"sheet", "form", "page", "report"});
    int id = 0, which = 0;
    if (kind == 0) { if (in["name"].toString().trimmed().isEmpty()) throw QString("Say which sheet."); id = sheetOf(in, "name"); }
    if (kind == 1) { id = sheetOf(in); which = formAt(in, id); }
    if (kind == 2) {
        for (auto& r : wb->reports().sheets) if (alike(in["name"].toString(), reportTitle(*wb, r))) {
            bool page = false;
            for (auto& f : wb->interfaces()) for (auto& p : f.pages) page = page || alike(in["name"].toString(), p.name);
            if (!page) throw QString("That is a report, not a page. Open it with the kind report, or make a dashboard page for it with save_page first.");
        }
        which = pageAt(in, "name")->id;
    }
    if (kind == 3) which = reportAt(in["name"].toString())->id;
    const QString why = show ? show(in["kind"].toString(), id, which) : QString("It can't be shown here.");
    if (!why.isEmpty()) throw why;
    return QString("The person sees it now.");
}

std::optional<QString> AiTools::runDesign(const QString& t, const QJsonObject& in) {
    if (t == "read_design") return readDesign(in);
    if (t == "save_form") return saveForm(in);
    if (t == "save_page") return savePage(in);
    if (t == "save_report") return saveReport(in);
    if (t == "save_calculated_field") return saveField(in);
    if (t == "save_function") return saveFunction(in);
    if (t == "change_item") return changeItem(in);
    if (t == "open") return open(in);
    return {};
}
QString AiTools::describeDesign(const QString& t, const QJsonObject& in, bool done) const {
    auto tr = [](const char* s) { return QObject::tr(s); };
    const auto name = [&](const char* key) { return in[key].toString().simplified().left(80); };
    const auto save = [&](const char* key, const QString& made, const QString& make, const QString& changed, const QString& changing) {
        const QString was = name(key), now = name("name");
        return was.isEmpty() ? (done ? made : make).arg(now).trimmed() : (done ? changed : changing).arg(was);
    };
    if (t == "read_design") return tr("Looked at %1").arg(name("name").isEmpty() ? tr("how it is made") : name("name"));
    if (t == "open") return tr("Opened %1").arg(name("name").isEmpty() ? tr("the form") : name("name"));
    if (t == "save_form") return save("form", tr("Made the form %1"), tr("Make the form %1"), tr("Changed the form %1"), tr("Change the form %1"));
    if (t == "save_page") return save("page", tr("Made the page %1"), tr("Make the page %1"), tr("Changed the page %1"), tr("Change the page %1"));
    if (t == "save_report") return save("report", tr("Made the report %1"), tr("Make the report %1"), tr("Changed the report %1"), tr("Change the report %1"));
    if (t == "save_calculated_field") return save("field", tr("Made the calculated field %1"), tr("Make the calculated field %1"), tr("Changed the calculated field %1"), tr("Change the calculated field %1"));
    if (t == "save_function") return done ? tr("Saved a custom function") : tr("Save this custom function");
    if (t == "change_item") {
        const QString a = in["action"].toString(), n = name("name");
        if (a == "rename") return (done ? tr("Renamed %1 to %2") : tr("Rename %1 to %2")).arg(n, name("new_name"));
        if (a == "copy") return (done ? tr("Copied %1") : tr("Copy %1")).arg(n);
        if (a == "move") return (done ? tr("Moved %1") : tr("Move %1")).arg(n);
        return (done ? tr("Deleted %1") : tr("Delete %1")).arg(n);
    }
    return t;
}
