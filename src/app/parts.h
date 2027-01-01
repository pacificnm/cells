// Small parts that forms and interfaces share.
#pragma once
#include <QCheckBox>
#include <QComboBox>
#include <QImage>
#include <QIcon>
#include <QLabel>
#include <QPainter>
#include <QLineEdit>
#include <QPixmap>
#include <QPushButton>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <QWidget>
#include <functional>
#include <string>

#include "form.h"
#include "theme.h"

class RichEdit;

QLabel* words(const QString& t, const char* name = nullptr);  // plain text that wraps
void openAddress(const QString& to);  // only web and email addresses are ever opened
QLabel* formatted(const std::string& rich, const QFont& font);
struct Cover : QWidget {  // fills the width, and cuts off what is too tall
    QPixmap px;
    explicit Cover(const QImage& i) : px(QPixmap::fromImage(i)) { setObjectName("formCover"); setFixedHeight(150); }
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        const QSizeF s = QSizeF(px.size()).scaled(size(), Qt::KeepAspectRatioByExpanding);
        p.drawPixmap(QRectF((width() - s.width()) / 2, (height() - s.height()) / 2, s.width(), s.height()), px, QRectF(px.rect()));
    }
};
QImage readPicture(QIODevice* d);  // a PNG or JPEG
QImage picture(const cells::Picture& p);
cells::Picture loadPicture(const QString& file, bool cover);  // made smaller if it is large; null if it can't be used
QIcon dot(int color, qreal dpr);
// Windows doesn't tell Orders.cells from orders.cells
#ifdef Q_OS_WIN
constexpr Qt::CaseSensitivity kPathCase = Qt::CaseInsensitive;
#else
constexpr Qt::CaseSensitivity kPathCase = Qt::CaseSensitive;
#endif
inline bool samePath(const QString& a, const QString& b) { return !a.compare(b, kPathCase); }
QWidget* richTools(RichEdit* e);   // buttons for formatting the text in it
RichEdit* richBox(const std::string& plain, const std::string& rich, const QFont& base, int height);
constexpr int kBesideStretch[] = {2, 4, 7};  // widths of fields on one line: small, medium, large
QColor sectionBack(int color);     // a light shade of it, for behind a section
QWidget* sectionBox(int color, QVBoxLayout** in);  // a box with that shade
// The rows behind a mark, to go to one of them
void showRowsMenu(QWidget* parent, const cells::Workbook& wb, int sheet, const QString& about, const std::vector<int>& rows, const QPoint& at, const std::function<void(int, int)>& go);
void inert(QWidget* w);            // a picture of itself, for the designer

struct Choice : QComboBox {  // turning the wheel over it scrolls the page, and changes nothing
    void wheelEvent(QWheelEvent* e) override { e->ignore(); }
};
struct Maker {  // puts labeled controls under each other
    QVBoxLayout* v;
    std::function<void()> touched;
    void head(const QString& t) { v->addSpacing(8); v->addWidget(words(t, "formHead")); }
    QLineEdit* text(const QString& label, const char* name, const std::string& now, std::function<void(const std::string&)> set, const QString& hint = {}) {
        auto* l = words(label, "muted");
        auto* e = new QLineEdit(qs(now));
        e->setObjectName(name);
        e->setAccessibleName(label);
        e->setPlaceholderText(hint);
        e->setMaxLength(2000);
        v->addWidget(l);
        v->addWidget(e);
        QObject::connect(e, &QLineEdit::textChanged, e, [set, t = touched](const QString& s) { set(ss(s)); t(); });
        return e;
    }
    QCheckBox* tick(const QString& label, const char* name, bool now, std::function<void(bool)> set) {
        auto* b = new QCheckBox(label);
        b->setObjectName(name);
        b->setChecked(now);
        v->addWidget(b);
        QObject::connect(b, &QCheckBox::toggled, b, [set, t = touched](bool y) { set(y); t(); });
        return b;
    }
    QComboBox* pick(const QString& label, const char* name, const QStringList& all, int now, std::function<void(int)> set) {
        auto* b = new Choice;
        b->setObjectName(name);
        b->setAccessibleName(label);
        b->addItems(all);
        b->setCurrentIndex(now);
        v->addWidget(words(label, "muted"));
        v->addWidget(b);
        QObject::connect(b, &QComboBox::activated, b, [set, t = touched](int i) { set(i); t(); });
        return b;
    }
    QComboBox* back(const char* name, int now, std::function<void(int)> set);  // the background color of a section; -1: none
    QPushButton* press(const QString& label, const char* name, std::function<void()> fn) {
        auto* b = new QPushButton(label);
        b->setObjectName(name);
        b->setAutoDefault(false);
        v->addWidget(b);
        QObject::connect(b, &QPushButton::clicked, b, [fn] { fn(); });
        return b;
    }
};
