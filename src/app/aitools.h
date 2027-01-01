// What the assistant can do in a workbook: read cells, and the changes a person could make.
#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <functional>
#include <optional>

#include "workbook.h"

class AiTools {
public:
    cells::Workbook* wb = nullptr;
    std::function<int()> sheet;                                     // the one that is open
    std::function<bool(const std::function<void()>&)> change;       // runs one undoable change, then redraws
    std::function<void()> settle;                                   // saves what the person is typing in a form, page or report
    std::function<QString()> where;                                 // what shows instead of the sheet, in a sentence; or nothing
    std::function<QString(const QString& kind, int sheet, int id)> show;  // goes there. Says why if it can't. id: of a page or report, or the place of a form
    std::function<void()> approve;                                  // the workbook's functions are this person's own
    int room = 24000;                                               // characters that one answer can hold

    static QString instructions();
    static const QJsonArray& list();  // names, descriptions and JSON schemas
    static QJsonArray shortList(bool design = true);  // the same with fewer words, for models with little memory. design: also forms, interfaces and reports
    static bool changes(const QString& tool);
    // One line for the person about what this does, such as "Write 12 cells from B2 in Sales".
    QString describe(const QString& tool, const QJsonObject& in, bool done) const;
    // Runs a tool. The answer is written for the model. Nothing changes when *error is set.
    QString run(const QString& tool, const QJsonObject& in, bool* error);
    // Where the person is, for the start of each question.
    QString situation(const cells::Range& selected) const;

private:
    struct Place { int sheet = 0; cells::Range range; };
    int sheetOf(const QJsonObject& in, const char* key = "sheet") const;  // throws QString, like the ones below
    Place place(const QJsonObject& in, const char* key = "range") const;
    int column(const QJsonValue& v, int sheet, bool there = false) const;  // a letter or a title. there: only one that is in use
    cells::View conditionsOf(const QJsonObject& in, int sheet) const;  // match, filters and filter_groups
    QString called(int sheet, const cells::Range& g) const;  // Sales!B2:B9
    QString overview(const QJsonObject& in) const;
    QString readCells(const QJsonObject& in) const;
    QString findCells(const QJsonObject& in) const;
    QString functions(const QJsonObject& in) const;
    QString write(const QJsonObject& in);
    QString fill(const QJsonObject& in);
    QString format(const QJsonObject& in);
    QString view(const QJsonObject& in);
    QString lines(const QJsonObject& in);
    QString copy(const QJsonObject& in);
    QString sheets(const QJsonObject& in);
    QString columnSettings(const QJsonObject& in);
    // What formulas in these cells show now, and any mistakes.
    QString answers(int sheet, const cells::Range& g) const;
    static QJsonArray cells_();

    // ---- aidesign.cpp: forms, interfaces, reports and functions ----
    static QJsonArray design();
    std::optional<QString> runDesign(const QString& tool, const QJsonObject& in);  // nothing: it isn't one of these
    QString describeDesign(const QString& tool, const QJsonObject& in, bool done) const;
    QString designs() const;  // the names of all there is
    int formAt(const QJsonObject& in, int sheet) const;
    const cells::Page* pageAt(const QJsonObject& in, const char* key, int* place = nullptr) const;
    const cells::Report* reportAt(const QString& name) const;
    const cells::CalcField* fieldAt(const QString& name, int sheet) const;
    cells::Pill pill(const QJsonValue& v, int sheet, bool filter = false) const;
    QJsonObject conditionsTo(const cells::View& v) const;
    QJsonObject pillTo(const cells::Pill& p, int sheet) const;
    QJsonObject formTo(const cells::Form& f) const;
    QJsonObject pageTo(const cells::Page& p) const;
    QJsonObject reportTo(const cells::Report& r) const;
    QString readDesign(const QJsonObject& in) const;
    QString saveForm(const QJsonObject& in);
    QString savePage(const QJsonObject& in);
    QString saveReport(const QJsonObject& in);
    QString saveField(const QJsonObject& in);
    QString saveFunction(const QJsonObject& in);
    QString changeItem(const QJsonObject& in);
    QString open(const QJsonObject& in);
};
