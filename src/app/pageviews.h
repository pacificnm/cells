// What fills the pages of an interface: cards, a calendar, a list of names, and tiles that lead elsewhere.
#pragma once
#include <QAbstractButton>
#include <QAbstractScrollArea>
#include <QDate>
#include <QListView>
#include <QPainter>
#include <functional>
#include <set>
#include <vector>

#include "interface.h"
#include "workbook.h"

QDate dayOfSerial(int serial);
int serialOfDay(const QDate& d);
QString pageKindTitle(cells::PageKind k);
QString pageKindIcon(cells::PageKind k);
// One cell on one line, as its column shows it: tags, a check box, or text.
void drawField(QPainter& p, const QRect& box, const cells::Workbook& wb, int sheet, int row, int col);
int rowColor(const cells::Workbook& wb, const cells::Page& p, int row);  // of its option in the color column, or -1

class CardsView : public QAbstractScrollArea {
    Q_OBJECT
public:
    explicit CardsView(QWidget* parent = nullptr);
    void setRows(const cells::Workbook* wb, const cells::Page& page, std::vector<int> rows);
    void setOpen(int row);  // the one whose details show, or -1
    QRect cardRect(int i) const;  // in the viewport
    int count() const { return int(rows_.size()); }

signals:
    void picked(int row);

protected:
    void paintEvent(QPaintEvent*) override;
    void resizeEvent(QResizeEvent*) override { fit(); }
    void mousePressEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void leaveEvent(QEvent*) override { over_ = -1; viewport()->update(); }
    void keyPressEvent(QKeyEvent* e) override;
    void focusInEvent(QFocusEvent*) override { viewport()->update(); }
    void focusOutEvent(QFocusEvent*) override { viewport()->update(); }

private:
    void fit();
    int at(const QPoint& p) const;
    const cells::Workbook* wb_ = nullptr;
    cells::Page page_;
    std::vector<int> rows_;
    std::vector<int> cols_;
    int across_ = 1, wide_ = 200, tall_ = 100, over_ = -1, now_ = 0, down_ = -1, open_ = -1;
};

class CalendarView : public QWidget {
    Q_OBJECT
public:
    explicit CalendarView(QWidget* parent = nullptr);
    void setRows(const cells::Workbook* wb, const cells::Page& page, const std::vector<int>& rows, bool adds);
    void go(cells::Span span, const QDate& day);  // shows the time around that day
    void step(int n);                             // back or forward
    cells::Span span() const { return span_; }
    QDate day() const { return day_; }
    QString title() const;
    void setOpen(int row) { open_ = row; update(); }
    QRect dayRect(const QDate& d) const;
    QRect barRect(int row) const;  // the first one that shows, or nothing
    QRect addRect(const QDate& d) const;

signals:
    void picked(int row);
    void moved(int row, int days);
    void addWanted(const QDate& d);
    void turned();  // another period shows

protected:
    void paintEvent(QPaintEvent*) override;
    void resizeEvent(QResizeEvent*) override { lay(); }
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;
    void leaveEvent(QEvent*) override { over_ = {}; update(); }
    void wheelEvent(QWheelEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;
    void focusInEvent(QFocusEvent*) override { update(); }
    void focusOutEvent(QFocusEvent*) override { update(); }
    bool event(QEvent* e) override;

private:
    struct Bar { QRect at; int entry; bool starts, ends; };
    struct More { QRect at; QDate day; int count; };
    void lay();
    int head() const { return fontMetrics().height() + 12; }
    int numberLine() const { return fontMetrics().height() + 10; }
    QDate dayAt(const QPoint& p) const;
    int barAt(const QPoint& p) const;
    void list(const QDate& d);  // everything on that day
    QString label(const cells::DayEntry& e, bool name) const;

    const cells::Workbook* wb_ = nullptr;
    cells::Page page_;
    std::vector<cells::DayEntry> entries_;
    std::vector<Bar> bars_;
    std::vector<More> more_;
    cells::Span span_ = cells::Span::Month;
    QDate day_, first_;
    int weeks_ = 5, across_ = 7, open_ = -1;
    bool adds_ = false;
    QDate over_;
    struct { int entry = -1; QPoint from; QDate day, to; bool on = false; } drag_;
};

class NameList : public QListView {  // names, with something small under each
    Q_OBJECT
public:
    explicit NameList(QWidget* parent = nullptr);
    void setRows(const cells::Workbook* wb, const cells::Page& page, std::vector<int> rows);
    void setOpen(int row);
    int count() const;

signals:
    void picked(int row);

protected:
    void currentChanged(const QModelIndex& now, const QModelIndex& before) override;

private:
    class Names;
    Names* names_;
    bool quiet_ = false;
};

class LinkTile : public QAbstractButton {
    Q_OBJECT
public:
    LinkTile(const QString& icon, const QString& title, const QString& text, bool slim = false);
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return {120, sizeHint().height()}; }
    bool chosen = false;

protected:
    void paintEvent(QPaintEvent*) override;
    void enterEvent(QEnterEvent*) override { update(); }
    void leaveEvent(QEvent*) override { update(); }
    void keyPressEvent(QKeyEvent* e) override;

private:
    QString icon_, title_, text_;
    bool slim_;
};
class TileGrid : public QWidget {  // as many beside each other as fit
public:
    void add(QWidget* w) { w->setParent(this); tiles_.push_back(w); }
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int w) const override;
    QSize sizeHint() const override { return {520, heightForWidth(520)}; }
    QSize minimumSizeHint() const override { return {200, 40}; }

protected:
    void resizeEvent(QResizeEvent*) override;

private:
    int across(int w) const { return std::max(1, std::min(3, (w + 12) / 252)); }
    std::vector<QWidget*> tiles_;
};
