// Colors, icons and the app's overall look, in light and dark.
#pragma once
#include <QColor>
#include <QIcon>
#include <QString>

struct Theme {
    bool dark = false;
    QColor bg, chrome, bar, line, grid, ink, mute, acc, accInk, tint, hover, sect, neg, green, greenTint, key, str;
    static const Theme& current();
    static void apply(int mode);  // 0 follow the system, 1 light, 2 dark
    // The colors given to references while a formula is being typed.
    static QColor ref(int i);
    static QColor person(int i);  // somebody else in a shared workbook; 0 is who shares it. White text can be read on it
};
QIcon icon(const QString& name);
QIcon appIcon();

inline QString qs(const std::string& s) { return QString::fromUtf8(s.data(), int(s.size())); }
inline std::string ss(const QString& s) { return s.toStdString(); }
QString aboutTip(const std::string& about);  // a column's description, for a tooltip
