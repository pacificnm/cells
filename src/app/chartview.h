// Draws a chart, and the grid that a dashboard puts its charts in.
#pragma once
#include <QPointer>
#include <QWidget>
#include <functional>
#include <vector>

#include "interface.h"
#include "workbook.h"

QString chartKindTitle(cells::ChartKind k);
QString chartKindIcon(cells::ChartKind k);
QColor seriesColor(int slot, int rgb = -1);  // in the colors of now; neither: gray

class ChartView : public QWidget {
    Q_OBJECT
public:
    explicit ChartView(QWidget* parent = nullptr);
    void setChart(const cells::Workbook& wb, const cells::PageItem& item, cells::ChartData data);
    const cells::ChartData& data() const { return data_; }
    QString title() const { return title_; }
    QPixmap picture(qreal scale);               // without what only the mouse is for
    std::vector<QStringList> table(bool plain) const;  // the names first. plain: numbers without their format
    QPoint markAt(int series, int category);    // the middle of a bar, slice or point
    bool editing = false, chosen = false;
    QSize sizeHint() const override { return {420, 300}; }
    QSize minimumSizeHint() const override { return {100, 60}; }

public slots:
    void showNumbers();
    void copyNumbers();
    void copyPicture();
    void savePicture();

signals:
    void clicked();                             // while editing
    void dragged(const QPoint& global, bool done);
    void rowsWanted(const QString& about, const std::vector<int>& rows, const QPoint& global);

protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void leaveEvent(QEvent*) override;
    void enterEvent(QEnterEvent*) override { update(); }
    void keyPressEvent(QKeyEvent* e) override;
    void focusInEvent(QFocusEvent*) override { update(); }
    void focusOutEvent(QFocusEvent*) override;
    void contextMenuEvent(QContextMenuEvent* e) override;

private:
    struct Mark { QRectF at; QPointF tip; int series, category; };
    struct Slice { double from, to; };
    void draw(QPainter& p, const QSize& size, bool live);
    void drawNumber(QPainter& p, QRectF box);
    void drawPie(QPainter& p, QRectF box);
    void drawBars(QPainter& p, QRectF box);
    void drawLines(QPainter& p, QRectF box);
    void drawDots(QPainter& p, QRectF box);
    double drawLegend(QPainter& p, const QRectF& box);  // returns how tall it is
    void drawTarget(QPainter& p, const QRectF& plot, double at, bool upright);
    std::vector<double> ticksFor(double length, double line, bool zero, double* low, double* high) const;
    void names(QPainter& p, const QRectF& plot, double band, double tall);  // of the categories, under the plot
    double namesHeight(const QRectF& box, double band, const QFontMetricsF& fm) const;
    bool stacked() const;
    QString shown(double v, const std::string& format) const;
    QColor colorOf(int series, int category) const;
    void point(const QPoint& at);               // what the mouse is over
    void tell(const QPoint& at);                // about it
    void menu(const QPoint& global);
    QRect dots() const;
    QString about(int series, int category) const;
    std::vector<int> rowsOf(int series, int category) const;

    cells::Chart chart_;
    cells::ChartData data_;
    QString title_, text_;
    std::vector<Mark> marks_;
    std::vector<Slice> slices_;
    QRectF plot_;
    double band_ = 0;
    int overSeries_ = -1, overCategory_ = -1;
    bool repeats_ = false, live_ = true, pressed_ = false, drag_ = false;
    QPoint from_;
};

class ChartGrid : public QWidget {  // twelve columns; what doesn't fit goes on the next line
    Q_OBJECT
public:
    void add(QWidget* w, int wide, int tall, int place);  // tall: as in Chart, or -1 for as tall as its text. place: in the page
    void section(int color);  // what is added from here on has this color behind it; -1: none
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int w) const override { return lay(w, false); }
    QSize sizeHint() const override { return {700, heightForWidth(700)}; }
    QSize minimumSizeHint() const override { return {220, 60}; }
    void dragging(QWidget* w, const QPoint& global, bool done);

signals:
    void moved(int from, int to);  // to: its place once it is there

protected:
    void resizeEvent(QResizeEvent*) override { lay(width(), true); }
    void paintEvent(QPaintEvent*) override;

private:
    struct Part { QWidget* w; int wide, tall, place, section, color; };
    int lay(int width, bool put) const;
    std::vector<Part> parts_;
    int section_ = 0, color_ = -1;
    mutable std::vector<std::pair<QRect, int>> bands_;  // the colors, as laid out
    QRect line_;
};
