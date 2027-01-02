// The grid of cells: drawing, selecting, sizing and editing in place.
#pragma once
#include <QAbstractScrollArea>
#include <QLineEdit>
#include <map>
#include <optional>

#include "arrange.h"
#include "formulaedit.h"
#include "sharing.h"
#include "workbook.h"

// Where rows or columns are, in pixels, when only some have a custom size.
class Pixels {
public:
    void set(const std::map<int, int>& sizes, int def, int count, double zoom);
    int size(int i) const;
    qint64 pos(int i) const;     // the start of line i
    int at(qint64 p) const;      // the line that covers p
    int count() const { return count_; }

private:
    int def_ = 28, count_ = 1;
    double zoom_ = 1;
    int scaled(int s) const { return s <= 0 ? 0 : std::max(2, int(s * zoom_ + 0.5)); }
    std::vector<int> idx_, size_;
    std::vector<qint64> extra_;  // difference from the default size before idx_[k], plus one at the end
};

class GridView : public QAbstractScrollArea {
    Q_OBJECT
public:
    static constexpr int kRowHeight = 28, kColWidth = 100;

    explicit GridView(QWidget* parent = nullptr);
    void setWorkbook(cells::Workbook* wb);
    void setSheet(int id);
    int sheet() const { return sheet_; }
    void refresh();  // after anything in the workbook changed

    // Somebody else moved rows or columns: what the person was at stays where it was on screen. `now` says where a row or
    // column of a sheet is by now, or -1. False if the cell being edited is gone.
    using Now = std::function<int(int sheet, bool rows, int at)>;
    bool follow(const Now& now);
    void setPeople(const std::vector<cells::Person>& all);  // the cells that others are in
    const std::vector<cells::Person>& people() const { return people_; }

    // Filters and groups. The rows on screen can then skip numbers and be in another order.
    bool arranged() const { return arr_.on; }
    const cells::Arrangement& arrangement() const { return arr_; }
    // The selected rows that show, as runs of rows next to each other in the sheet.
    std::vector<cells::Range> pieces(bool trim = true) const;
    std::vector<int> pickedRows() const;                // the same, one by one
    std::vector<int> rowsFrom(int row, int count) const;  // rows that show, from this one down
    int stepRow(int row, int by) const;                 // to another row that shows
    void release() { held_ = -1; }  // rows go where they belong at the next refresh
    // New rows were added above or below this one. A sort leaves them there until the person leaves them.
    void keepBeside(int from, int to, int row);
    void hold(int row);         // after typing: keep the row where it is until the person leaves it
    void keep(int from, int to);  // new empty rows show even if they don't match
    void openGroups(bool open);
    const std::optional<cells::GroupLine>& menuGroup() const { return menuGroup_; }  // the one whose menu was asked for
    int menuCol() const { return menuCol_; }  // in a summary row, the column that was clicked
    QRect summaryRect(int line, int col) const { return {xOf(col), yLine(line), cols_.size(col), rows_.size(line)}; }
    QString summaryText(int line, int col) const;  // as it shows, without the name of the calculation
    int lineY(int line) const { return yLine(line); }

    int row() const { return cur_.y(); }
    int col() const { return cur_.x(); }
    cells::Range selection() const;
    // The selection without the empty rows and columns past the end of the data.
    cells::Range trimmed() const;
    void select(int r, int c, bool extend = false, bool scroll = true);
    void selectRange(const cells::Range& g, int curRow, int curCol);
    void scrollTo(int r, int c);
    int stepCol(int from, int d) const;  // the next column that isn't hidden, or `from` if there is none
    void setZoom(double z);
    double zoom() const { return zoom_; }
    // Drawing lines with the mouse, until setPencil(NoPencil).
    enum Pencil { NoPencil, DrawBox, DrawGrid, Erase };
    void setPencil(Pencil p);
    Pencil pencil() const { return pencil_; }
    void autoFit(bool rows, int from, int to, bool growOnly = false);

    // Editing. The formula bar shares the text with the box in the cell.
    FormulaEdit* editor() const { return editor_; }
    bool editing() const { return editing_; }
    int editSheet() const { return editSheet_; }
    void startEdit(const QString& text, bool typing, bool focusCell = true);
    void stopEdit();
    void editTitle(int col);        // type a column's title in its header
    void finishTitle(bool keep);
    QLineEdit* titleEditor() const { return titleBox_; }
    int formRow() const { return formRow_; }  // the first empty row, where the button for the sheet's form is
    QRect formButton() const;
    QRect headerRect(int c) const { return {xOf(c), 0, cols_.size(c), headH()}; }
    void showRefs(const QString& text);
    void setMarch(int sheet, const std::vector<cells::Range>& r);  // dashes around copied cells
    QRect cellRect(int r, int c) const;
    // Where a mouse click inserts a reference: the box in the cell or the formula bar.
    std::function<FormulaEdit*()> refTarget;

    int linkRow = -1;  // the row in another sheet that linkRequested is about

signals:
    void selectionChanged();
    void selectionDone();   // the mouse button was let go
    void leaveEdit();       // the person clicked elsewhere: finish the edit
    void escaped();
    void editRequested(const QString& text, bool typing);
    // With filters or groups, the ranges count places in `rows`.
    void fillRequested(const cells::Range& from, const cells::Range& to, const std::vector<int>& rows);
    void rowLeft(int row);  // it doesn't match the filter, so it went out of sight
    void sizeRequested(bool rows, int from, int to, int px);
    void autoFitRequested(bool rows, int from, int to);
    void moveRequested(int from, int count, int to);  // columns were dragged: the first of them becomes column `to`
    void titleRequested(int col, const QString& title);
    void clearRequested();
    void openRequested();                 // the button at the edge of the cell: a list, a calendar or an editor
    void linkRequested(int row, int col);
    // Along one side of these cells, or side -1: around or across all of them
    void linesDrawn(const std::vector<cells::Range>& block, int side);
    void ticked(int row, int col);        // a check box was clicked
    void typeRequested(int col);
    void aboutRequested(int col);  // its description
    void formRequested();
    void formMenuRequested(const QPoint& global);
    void zoomRequested(double z);
    void menuRequested(const QPoint& global, int area);  // 0 cells, 1 row headers, 2 column headers, 3 the heading of a group, 4 a cell of a summary row

protected:
    void paintEvent(QPaintEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    void scrollContentsBy(int, int) override;
    void keyPressEvent(QKeyEvent*) override;
    void inputMethodEvent(QInputMethodEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;
    void contextMenuEvent(QContextMenuEvent*) override;
    void wheelEvent(QWheelEvent*) override;
    void focusInEvent(QFocusEvent*) override { viewport()->update(); }
    void focusOutEvent(QFocusEvent*) override { viewport()->update(); }
    bool viewportEvent(QEvent*) override;
    bool eventFilter(QObject*, QEvent*) override;
    void timerEvent(QTimerEvent*) override;

private:
    enum Drag { None, Cells, Rows, Cols, Fill, SizeRow, SizeCol, Ref, Lines, MoveCols };
    const cells::Sheet* sh() const { return wb_ ? wb_->sheet(sheet_) : nullptr; }
    void layoutAxes();
    void arrange();        // works out arr_ again
    void settleCursor();   // off a row that no longer shows
    void leaveRow(int to);
    int lineOf(int r) const { return arr_.on ? arr_.lineOf(r) : r; }
    int rowOf(int line) const { return arr_.on ? arr_.rowOf(line) : line; }
    int nearLine(int r) const;             // for a hidden row, the next one that shows
    int nearRow(int line) const;           // for the heading of a group, the row after it
    int yLine(int line) const;
    int lineAt(int y) const;
    cells::Range selLines() const;         // the selection, counting lines instead of rows
    QRect lineRect(const cells::Range& lines) const;
    std::vector<QRect> rowRects(const cells::Range& rows) const;
    void drawPeople(QPainter& p);
    void drawGroups(QPainter& p, int from, int width, int height);
    void toggleGroup(int line);
    struct Sum { cells::Calc calc = cells::Calc::None; cells::SummaryText shown; cells::ColumnKind kind = cells::ColumnKind::Text; };
    const Sum& sumAt(int line, int col) const;
    void drawSummary(QPainter& p, int line, int width);
    void hoverSummary(const QPoint& p);
    bool heading(int line) const { return arr_.groupAt(line) || arr_.summaryAt(line); }  // a line without cells
    void updateBars();
    void placeEditor();
    int headW() const;
    int headH() const { return int((sh() && !sh()->colTitle.empty() ? 30 : 26) * std::max(0.8, zoom_)); }
    int frozenW() const;  // width of frozen columns
    int frozenH() const;
    int xOf(int c) const;
    int yOf(int r) const;
    int colAt(int x) const;
    int rowAt(int y) const;
    QRect fillHandle() const;
    void drawPane(QPainter& p, const QRect& clip, int r0, int c0);
    void drawCell(QPainter& p, const cells::Cell& x, int r, int c, const QRect& box, int rightRoom);
    // How a column's type shows its cells. Returns false when the cell looks as it would without one.
    bool drawTyped(QPainter& p, const cells::Cell& x, const cells::ColumnType& t, int r, int c, const QRect& box);
    void drawCorner(QPainter& p, const QRect& box) const;  // says that something is wrong with the cell
    QRect cellButton() const;     // at the edge of the selected cell, if its type has one
    QRect tickRect(int r, int c) const;  // the check box in a cell, if one shows there
    bool rowInUse(int r) const;
    QRect typeIcon(int c) const;  // in the column's header
    bool overLink(const QPoint& p) const;
    struct Tag { QRect at; QString name; int color, row; };  // row: in the sheet it links to
    std::vector<Tag> tagsIn(const QFontMetrics& fm, const cells::ColumnType& t, int r, int c, const QRect& box) const;
    const Tag* linkedTag(const QPoint& p, Tag& out) const;
    QRect primaryIcon(int c) const;
    QRect aboutIcon(int c) const;  // for a column with a description
    QFont fontFor(const cells::Style& s) const;
    int edge(int r, int c, int dr, int dc) const;  // where Ctrl+arrow goes
    int borderAt(const QPoint& p, bool rows) const;  // the line whose edge is under the mouse, or -1
    void dragTo(const QPoint& p);
    void drawBorders(QPainter& p, int r0, int c0, int r1, int c1, bool fr, bool fc);  // rows are lines
    void penTo(const QPoint& p);  // works out which edges the mouse is drawing along
    void lift();        // the mouse was held still on a column's header: from here on, dragging moves the column
    void endHold() { if (holdTimer_) { killTimer(holdTimer_); holdTimer_ = 0; } }
    QRect scrollArea() const;
    void dropMove();    // puts the columns back where they were

    cells::Workbook* wb_ = nullptr;
    int sheet_ = 0;
    std::map<int, std::pair<QRect, QPoint>> memory_;  // each sheet's selection and scroll position
    QPoint cur_{0, 0}, anchor_{0, 0}, end_{0, 0};
    Pixels rows_, cols_;  // rows_ counts lines
    cells::Arrangement arr_;
    std::optional<cells::GroupLine> menuGroup_;
    int menuCol_ = 0;
    mutable std::map<std::pair<int, int>, Sum> sums_;  // by group and column, worked out when they show
    int formRow_ = -1;
    bool overForm_ = false;
    QPoint hover_{-1, -1};  // the cell of a summary row under the mouse: column and line
    cells::View view_;      // the filter and groups that arr_ was made with
    std::set<int> keep_;    // rows that show although they don't match
    int held_ = -1;         // the row being filled in, while nothing moves
    struct { int from = 0, to = -1, row = 0; std::shared_ptr<const cells::Axis> ids; } added_;  // new rows, and the one they belong next to
    void placeAdded();
    std::map<int, std::set<std::string>> closed_;  // each sheet's closed groups
    double zoom_ = 1;
    Drag drag_ = None;
    Pencil pencil_ = NoPencil;
    struct Stroke { int line = 0, col = 0; int dTop = 0, dBottom = 0, dLeft = 0, dRight = 0; } penFrom_;  // where it began, with the distance to each edge
    QPoint penStart_;
    cells::Range pen_;   // the cells it covers, counting lines
    int penSide_ = -1;   // the side of them it runs along
    QPoint linkAt_{-1, -1};
    int dragLine_ = 0, dragStart_ = 0, dragSize_ = 0, dragGuide_ = -1;
    QPoint dragPos_, refStart_;
    int scrollTimer_ = 0, holdTimer_ = 0;
    cells::Range held0_;          // what was selected before the mouse went down on a header
    QPoint holdAt_;
    int moveFrom_ = 0, moveCount_ = 0, moveTo_ = 0, moveX_ = 0;  // moveX_: the line that shows where they would go
    cells::Range fillTo_;
    FormulaEdit* editor_;
    QLineEdit* titleBox_;
    int titleCol_ = -1;
    bool editing_ = false;
    int editSheet_ = 0, editRow_ = 0, editCol_ = 0;
    std::vector<RefColor> refs_;
    std::vector<cells::Person> people_;
    std::map<int, qint64> arrived_;  // when each came to their cell: their name shows for a while
    int overPerson_ = -1, nameTimer_ = 0;
    int marchSheet_ = 0;
    std::vector<cells::Range> march_;
};
