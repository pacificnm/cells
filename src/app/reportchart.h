// Draws what a report sheet shows: headings along two sides, and bars, lines, dots, squares, words or pies between them.
#pragma once
#include <QAbstractScrollArea>
#include <QEvent>
#include <QMouseEvent>
#include <QPainterPath>
#include <map>
#include <vector>

#include "report.h"
#include "workbook.h"

class ReportChart : public QAbstractScrollArea {
    Q_OBJECT
public:
    explicit ReportChart(QWidget* parent = nullptr);
    // `title` and `text` take the place of the report's own if they aren't empty
    void setReport(const cells::Workbook& wb, const cells::Report& r, cells::ReportData data, const std::string& title = {}, const std::string& text = {});
    const cells::ReportData& data() const { return data_; }
    QString title() const { return title_; }
    QPixmap picture(qreal scale);  // all of it, also what has to be scrolled to
    QPoint markAt(int mark);       // in the viewport
    void setCard(bool editing, bool chosen);  // on a dashboard, with a frame
    bool card = false;
    bool editing = false, chosen = false;
    QSize sizeHint() const override { return {420, 300}; }
    QSize minimumSizeHint() const override { return {100, 60}; }

public slots:
    void showNumbers();
    void copyNumbers();
    void copyPicture();
    void savePicture();

signals:
    void clicked();  // while editing
    void opened();   // twice
    void dragged(const QPoint& global, bool done);
    void rowsWanted(const QString& about, const std::vector<int>& rows, const QPoint& global);

protected:
    bool event(QEvent* e) override;
    void paintEvent(QPaintEvent*) override;
    void resizeEvent(QResizeEvent*) override { fit(); }
    void changeEvent(QEvent* e) override { QAbstractScrollArea::changeEvent(e); if (e->type() == QEvent::FontChange) fit(); }
    void showEvent(QShowEvent* e) override { QAbstractScrollArea::showEvent(e); fit(); }
    bool viewportEvent(QEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override { if (card && editing && e->button() == Qt::LeftButton) emit opened(); else mousePressEvent(e); }
    void wheelEvent(QWheelEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;
    void focusInEvent(QFocusEvent*) override { update(); viewport()->update(); }
    void focusOutEvent(QFocusEvent*) override { update(); viewport()->update(); }
    void contextMenuEvent(QContextMenuEvent* e) override;

private:
    struct Axis { double low = 0, high = 1; std::vector<double> ticks; };
    struct Plan {                 // where everything goes
        QRectF plot;              // the part of it that shows
        double wide = 1, tall = 1;    // of one heading's place, or one axis in it
        double whole = 0, height = 0; // all of it
        double top = 0;               // of the headings over it
        std::vector<double> sides;    // widths of the headings at the left
        double ticks = 0, name = 0;   // widths of the axis there
        double under = 0;             // headings under it
        int over = 0;                 // how many of the headings are over it
        bool inner = false;           // the last one is under it
        bool upright = false;         // and written upwards
    };
    struct Spot { QRectF at; QPointF tip; int mark; QPainterPath path; };  // no path: the rectangle
    void draw(QPainter& p, const QSize& size, QPointF scroll, bool live);
    double head(QPainter* p, QRectF box, bool live);  // the title, and what the colors mean. Returns how tall it is
    void drawNumber(QPainter& p, QRectF box);
    Plan plan(QRectF box) const;
    std::vector<Axis> axes(bool across, double length) const;
    void headings(QPainter& p, const Plan& g, const QRectF& box, QPointF scroll);
    void drawAxes(QPainter& p, const Plan& g, const QRectF& box, QPointF scroll);
    void marks(QPainter& p, const Plan& g, QPointF scroll);
    void bars(QPainter& p, const Plan& g, QPointF scroll);
    void lines(QPainter& p, const Plan& g, QPointF scroll);
    void cells(QPainter& p, const Plan& g, QPointF scroll);  // squares, words, pies, and dots without an axis
    void dots(QPainter& p, const Plan& g, QPointF scroll);
    double padUp(double room) const, padSide(double room) const;
    void fit();                   // the scroll bars
    void pack();                  // bubbles
    bool flat() const { return !data_.xs.empty() && !data_.written && data_.ys.empty(); }
    bool tall() const { return !data_.ys.empty() && !data_.written; }
    bool additive() const;
    bool piled() const;           // marks at one heading go on top of each other
    bool share() const { return piled() && report_.stack == cells::Stack::Share; }
    int beside() const;           // or next to each other, so many at most
    QColor colorOf(const cells::ReportMark& m) const;
    QString shown(double v, const std::string& f) const;
    QString words(const cells::ReportMark& m) const;  // on Label
    int at(const QPoint& p) const;
    void tell(int mark, const QPoint& at);
    void menu(const QPoint& global);
    QRect dotsRect() const;
    void choose(int mark, const QPoint& at);

    cells::Report report_;
    cells::ReportData data_;
    QString title_, text_;
    std::map<std::pair<int, int>, std::vector<int>> in_;  // the marks at each pair of headings
    std::map<int, QPointF> packed_;
    std::map<std::pair<int, int>, QRectF> spread_;        // the room that the bubbles there take
    std::vector<Spot> spots_;
    int over_ = -1;
    bool live_ = true, pressed_ = false, drag_ = false;
    QPoint from_;
};
QString markTitle(cells::MarkKind k);
QString markIcon(cells::MarkKind k);
