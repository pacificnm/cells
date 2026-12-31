// Drawing the lines of cells, and the window where they are chosen.
#pragma once
#include <QAbstractButton>
#include <QDialog>
#include <QMenu>
#include <QPainter>
#include <functional>
#include <vector>

#include "border.h"

class QGridLayout;
class QLabel;

// A block of cells next to each other on the screen, and the lines each one has.
struct LineGrid {
    std::vector<int> x, y;                       // where columns and rows start, and where the last one ends
    std::vector<const cells::Borders*> cells;    // row by row; nothing for a cell without lines
    std::vector<int> fills;                      // each cell's color or -1, seen between the two lines of a double one
    int scale = 1;                               // how many pixels a thin line gets
    qint64 phaseX = 0, phaseY = 0;               // added to x and y so that dashes stay put while scrolling
    bool startsX = false, startsY = false;       // nothing is before the first column or row, so its lines move inside
    QColor ink, paper;                           // automatic lines, and cells without a color
};
void drawLines(QPainter& p, const LineGrid& g);
void drawSample(QPainter& p, const QRect& box, const cells::Line& line, const QColor& ink);  // one line across the middle
QPixmap borderPicture(const cells::BorderChange& c, qreal dpr);  // four small cells with these lines, for menus
QString lineTitle(cells::LineKind k);

// A menu with room for larger pictures than Qt gives one.
class PictureMenu : public QMenu {
    Q_OBJECT
public:
    using QMenu::QMenu;

protected:
    void paintEvent(QPaintEvent* e) override;
};

// One kind of line to pick, drawn as it looks.
class LineButton : public QAbstractButton {
    Q_OBJECT
public:
    LineButton(cells::LineKind kind, QWidget* parent = nullptr);
    cells::LineKind kind() const { return kind_; }
    void setColor(int c) { color_ = c; update(); }
    QSize sizeHint() const override { return {116, 24}; }

protected:
    void paintEvent(QPaintEvent*) override;
    void enterEvent(QEnterEvent*) override { update(); }
    void leaveEvent(QEvent*) override { update(); }

private:
    cells::LineKind kind_;
    int color_ = -1;
};

// The cells in the middle of the window. Click an edge to add or remove its line.
class BorderPreview : public QWidget {
    Q_OBJECT
public:
    enum Edge { ETop, ERight, EBottom, ELeft, EInsideH, EInsideV, EDown, EUp, EdgeCount };
    BorderPreview(bool rows, bool cols, QWidget* parent = nullptr);
    std::array<std::optional<cells::Line>, EdgeCount> edges;  // nothing: the cells differ
    QPoint middle(int edge) const;  // a place to click it
signals:
    void clicked(int edge);

protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;

private:
    QRect box() const { return rect().adjusted(20, 16, -20, -16); }
    int edgeAt(const QPoint& p) const;
    bool rows_, cols_;
};

class BorderDialog : public QDialog {
    Q_OBJECT
public:
    // `rows` and `cols`: whether the selection has more than one, and so edges inside
    BorderDialog(QWidget* parent, const cells::BorderChange& now, bool rows, bool cols, const cells::Line& pen);
    cells::BorderChange change() const;  // only what was touched
    cells::Line pen() const { return pen_; }

private:
    void set(int edge, const cells::Line& l);
    void toggle(int edge);
    void setColor(int c);
    void sync();
    bool has(int edge) const { return edge == BorderPreview::EInsideH ? rows_ : edge == BorderPreview::EInsideV ? cols_ : true; }
    bool rows_, cols_;
    cells::Line pen_;
    std::array<bool, 8> touched_{};
    BorderPreview* preview_;
    std::vector<LineButton*> kinds_;
    std::array<class QToolButton*, 8> sides_{};
    class QToolButton* color_;
};
