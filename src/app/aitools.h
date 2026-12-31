// What the assistant can do in a workbook: read cells, and the changes a person could make.
#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <functional>

#include "workbook.h"

class AiTools {
public:
    cells::Workbook* wb = nullptr;
    std::function<int()> sheet;                                     // the one that is open
    std::function<bool(const std::function<void()>&)> change;       // runs one undoable change, then redraws
    int room = 24000;                                               // characters that one answer can hold

    static QString instructions();
    static const QJsonArray& list();  // names, descriptions and JSON schemas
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
    int column(const QJsonValue& v) const;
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
    QString sheets(const QJsonObject& in);
    QString columnSettings(const QJsonObject& in);
    // What formulas in these cells show now, and any mistakes.
    QString answers(int sheet, const cells::Range& g) const;
};
