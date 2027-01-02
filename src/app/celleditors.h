// The boxes that open on a cell in a typed column: a list of options, a calendar, or a page of text.
#pragma once
#include <QFrame>
#include <QPainter>
#include <functional>
#include <string>

#include "arrange.h"
#include "coltype.h"

class QCalendarWidget;
class QLineEdit;
class QListWidget;
class QTimeEdit;
class QToolButton;
class QVBoxLayout;
class RichEdit;

QString kindTitle(cells::Kind k);
QString calcTitle(cells::Calc c, cells::ColumnKind k, bool brief = false);  // brief: beside the answer
QString kindIcon(cells::Kind k);
// An option as a colored tag. A color below 0 is for text that isn't one of the options.
int tagWidth(const QFontMetrics& fm, const QString& name, double zoom = 1);
void drawTag(QPainter& p, const QRect& box, const QString& name, int color, double zoom = 1);

class CellPopup : public QFrame {
    Q_OBJECT
public:
    explicit CellPopup(QWidget* parent);
    void openAt(const QRect& cell);     // in the parent's coordinates
    void finish(bool keep = true);      // hands over the result once, then goes away
    std::function<QRect()> where;       // follows the cell when the grid moves
    void place();

signals:
    void closed();
    void moveOn(int down, int right);   // Enter or Tab: the next cell

protected:
    virtual void give() = 0;            // hands over the result if it changed
    virtual QWidget* first() = 0;       // gets the keyboard
    virtual QSize want(const QRect& cell) = 0;
    bool eventFilter(QObject* o, QEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;
    QVBoxLayout* v_;

private:
    bool over_ = false;
};

// The rows a link can go to, as options (see linkChoices)
cells::ColumnType linkOptions(const cells::Workbook& wb, const cells::ColumnType& t, const std::string& now, int sheet = -1, int row = -1);

class SelectPopup : public CellPopup {
    Q_OBJECT
public:
    // `typed` starts the search. `chosen` gets the cell's new text.
    // With `sheet`, the options are the rows of that sheet, and a new one is a new row there.
    SelectPopup(QWidget* parent, const cells::ColumnType& type, const std::string& now, const QString& typed, const QString& sheet = {}, bool fixed = false);  // fixed: nothing can be added
    void hides(std::function<bool(const std::string&)> fn) { hidden_ = std::move(fn); fill(); }  // names of rows that the other sheet's filter leaves out
    std::vector<std::string> added;  // chosen, but not on the list before
    std::function<void(const std::string&)> chosen;
    std::function<void()> editOptions;

protected:
    void give() override;
    QWidget* first() override;
    QSize want(const QRect& cell) override;
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    void fill();
    void take(int row);
    QString sheet_;
    bool fixed_;
    std::function<bool(const std::string&)> hidden_;
    cells::ColumnType type_;
    std::vector<std::string> had_, now_;
    QLineEdit* find_;
    QListWidget* list_;
};

class DatePopup : public CellPopup {
    Q_OBJECT
public:
    DatePopup(QWidget* parent, const cells::ColumnType& type, const cells::Value& now, const std::string& shown);
    std::function<void(const cells::Value&)> chosen;

protected:
    void give() override;
    QWidget* first() override;
    QSize want(const QRect& cell) override;

private:
    void show(double serial);
    cells::ColumnType type_;
    cells::Value had_;
    std::string text_;
    QLineEdit* edit_;
    QCalendarWidget* days_;
    QTimeEdit* time_ = nullptr;
};

class TextPopup : public CellPopup {
    Q_OBJECT
public:
    TextPopup(QWidget* parent, const std::string& plain, const std::string* rich, const QString& typed, const QFont& font);
    std::function<void(const std::string& plain, const std::string& rich)> chosen;
    RichEdit* editor() const { return edit_; }

protected:
    void give() override;
    QWidget* first() override;
    QSize want(const QRect& cell) override;
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    void linkBox();
    void showState();
    RichEdit* edit_;
    QWidget* linkRow_;
    QLineEdit* link_;
    std::vector<QToolButton*> tools_;
};
