// Small helpers to write down a tool's schema, and to read what a model sent. Only what every provider takes: one type
// each, no object without properties, no empty list. Mistakes are thrown as a QString that the model can act on.
#pragma once
#include <QColor>
#include <QJsonArray>
#include <QJsonObject>
#include <QStringList>

#include "view.h"

inline QJsonObject text(const char* about) { return {{"type", "string"}, {"description", about}}; }
inline QJsonObject flag(const char* about) { return {{"type", "boolean"}, {"description", about}}; }
inline QJsonObject whole(const char* about) { return {{"type", "integer"}, {"description", about}}; }
inline QJsonObject oneOf(const QStringList& l, const char* about) { return {{"type", "string"}, {"enum", QJsonArray::fromStringList(l)}, {"description", about}}; }
inline QJsonObject object(const QJsonObject& properties, const QStringList& required) {
    QJsonObject o{{"type", "object"}, {"properties", properties}};
    if (!required.isEmpty()) o["required"] = QJsonArray::fromStringList(required);
    return o;
}
inline QJsonObject listOf(const QJsonObject& item, const char* about) { return {{"type", "array"}, {"items", item}, {"description", about}}; }
inline QJsonObject tool(const char* name, const char* about, const QJsonObject& properties, const QStringList& required) {
    return {{"name", name}, {"description", about}, {"parameters", object(properties, required)}};
}

inline QStringList calcs() { QStringList l; for (int i = 1; i < cells::kCalcCount; ++i) l << cells::calcName(cells::Calc(i)); return l; }
inline QStringList matches() { QStringList l; for (int i = 0; i < cells::kMatchCount; ++i) l << cells::matchName(cells::Match(i)); return l; }
inline QJsonObject conditions(const char* about) {
    return listOf(object({{"column", text("Column letter.")}, {"test", oneOf(matches(), "How to compare. any_of and none_of take one value per line. within takes words such as the past week.")},
                          {"value", text("What to compare with. Dates can be words such as today or 3 days ago. TRUE or FALSE for checkboxes.")}}, {"column", "test"}), about);
}
inline QJsonObject groupsOfConditions() {
    return listOf(object({{"match", oneOf({"all", "any"}, "Whether all of these have to match, or one of them.")}, {"filters", conditions("The conditions.")}}, {"match", "filters"}),
                  "Conditions that count as one, for something like A and (B or C).");
}

inline int pick(const QJsonObject& in, const char* key, const QStringList& l) {  // the place in the list
    const int i = int(l.indexOf(in[key].toString()));
    if (i < 0) throw QString("%1 has to be one of: %2.").arg(key, l.join(", "));
    return i;
}
inline int colorOf(const QJsonValue& v) {
    const QString t = v.toString().trimmed().toLower();
    if (t.isEmpty() || t == "none" || t == "automatic") return -1;
    const QColor c(t);
    if (!c.isValid()) throw QString("\"%1\" is not a color. Write it like #FFF2CC.").arg(t);
    return int(c.rgb() & 0xFFFFFF);
}
inline QString colorText(int rgb) { return QString("#%1").arg(rgb, 6, 16, QChar('0')).toUpper(); }
