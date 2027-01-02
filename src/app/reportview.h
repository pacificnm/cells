// Report sheets: each one is a visual, made by dragging fields onto shelves. This is the page where they are built.
#pragma once
#include <QAbstractButton>
#include <QDialog>
#include <QFrame>
#include <QPointer>
#include <QTreeWidget>
#include <functional>
#include <optional>
#include <vector>

#include "report.h"
#include "reportchart.h"
#include "workbook.h"

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QMenu;
class QPlainTextEdit;
class QPushButton;
class QRadioButton;
class QScrollArea;
class QTimer;
class QToolButton;
class QVBoxLayout;

// Widgets next to each other, on as many lines as they need
class FlowBox : public QWidget {
    Q_OBJECT
public:
    explicit FlowBox(QWidget* parent = nullptr) : QWidget(parent) { QSizePolicy p(QSizePolicy::Preferred, QSizePolicy::Preferred); p.setHeightForWidth(true); setSizePolicy(p); }
    bool column = false;  // under each other, as wide as it is
    void add(QWidget* w);
    void clear();
    const std::vector<QWidget*>& items() const { return items_; }
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int w) const override { return lay(w, false); }
    QSize sizeHint() const override { return {200, lay(200, false)}; }
    QSize minimumSizeHint() const override { return {40, 8}; }

protected:
    void resizeEvent(QResizeEvent*) override { lay(width(), true); }
    bool event(QEvent* e) override;

private:
    int lay(int width, bool put) const;
    std::vector<QWidget*> items_;
};

// A field on a shelf
class PillChip : public QAbstractButton {
    Q_OBJECT
public:
    PillChip(const QString& text, const QString& iconName, bool measure);
    QSize sizeHint() const override;
    bool measure, broken = false;

signals:
    void dragWanted();
    void removeWanted();

protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent* e) override { from_ = e->pos(); QAbstractButton::mousePressEvent(e); }
    void mouseMoveEvent(QMouseEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;
    void enterEvent(QEnterEvent*) override { update(); }
    void leaveEvent(QEvent*) override { update(); }

private:
    QString icon_;
    QPoint from_;
};

class FieldTree : public QTreeWidget {
    Q_OBJECT
signals:
    void dragWanted(QTreeWidgetItem* i);

protected:
    void startDrag(Qt::DropActions) override { if (currentItem()) emit dragWanted(currentItem()); }
};

class CalcDialog : public QDialog {  // a calculated field
    Q_OBJECT
public:
    CalcDialog(QWidget* parent, const cells::Workbook& wb, const cells::CalcField& f);
    cells::CalcField field() const { return field_; }

private:
    void check();
    void listFunctions();
    void put(const QString& text, int back);  // in the formula, with the cursor so far from its end
    const cells::Workbook& wb_;
    cells::CalcField field_;
    QLineEdit *name_, *find_;
    QPlainTextEdit* formula_;
    QListWidget *fields_, *functions_;
    QLabel *answer_, *help_;
    QComboBox* format_;
    QPushButton* save_;
};

cells::BoardFilter::Use firstUse(const cells::Workbook& wb, const cells::BoardFilter& f);  // that is still there
class FilterDialog : public QDialog {  // which values of a field count
    Q_OBJECT
public:
    // `people`: someone is looking at a dashboard, so they choose values and nothing else
    FilterDialog(QWidget* parent, const cells::Workbook& wb, int sheet, const cells::ReportFilter& f, bool people = false);
    FilterDialog(QWidget* parent, const cells::Workbook& wb, const cells::BoardFilter& f);  // of a whole dashboard
    cells::ReportFilter filter() const;

private:
    FilterDialog(QWidget* parent, const cells::Workbook& wb, int sheet, const cells::ReportFilter& f, bool people, const cells::BoardFilter* board);
    void check();
    const cells::Workbook& wb_;
    int sheet_;
    cells::ReportFilter had_;
    QRadioButton *byLimits_ = nullptr, *byValues_ = nullptr;
    QWidget *limits_, *values_;
    QLineEdit *least_, *most_, *find_;
    QListWidget* list_;
    QCheckBox *exclude_, *shown_;
    QLabel* bad_;
    QPushButton* ok_;
};

class ReportView : public QWidget {
    Q_OBJECT
public:
    explicit ReportView(QWidget* parent = nullptr);
    std::function<bool(const std::function<void()>&)> change;  // runs one undoable change
    void setWorkbook(cells::Workbook* wb);
    void refresh();
    void relook();
    void leave() { flush(); }
    void flush();
    int report() const { return id_; }
    void open(int id);           // 0: the first there is
    int newReport(int sheet);
    void suggest(int sheet);     // some to start with
    void setBack(const QString& t);  // where the button at the top goes
    void setSource(int sheet);   // where new ones start
    ReportChart* chart() const { return chart_; }
    // What is being dragged, as text: from a shelf (or -1, the list of fields) and its place there
    QByteArray payload(int shelf, int index, const cells::Pill& p) const;
    void editField(int id);      // a calculated field; 0 for a new one

signals:
    void backWanted();
    void rowWanted(int sheet, int row);
    void pageWanted(int page);
    void message(const QString& t);

protected:
    bool eventFilter(QObject* o, QEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;

private:
    using Edit = std::function<void(cells::Report&)>;
    struct Dropped { int shelf, index; cells::Pill pill; };
    const cells::Report* now() const;
    void change_(const std::function<void(cells::Reports&)>& fn, const QString& key = {});
    void set(const Edit& fn, const QString& key = {});
    void later(const Edit& fn, const QString& key);
    void rebuild();
    void fillList();
    void fillFields();
    void fillShelf(cells::Shelf s, FlowBox* box);
    void addChips(cells::Shelf s, FlowBox* box);
    void fillMarks();
    void draw();
    void drag(int shelf, int index, const cells::Pill& p);
    std::optional<Dropped> dropped(const QMimeData* m) const;
    int placeAt(FlowBox* box, const QPoint& p, QRect* line) const;
    void put(cells::Shelf to, int at, Dropped d);  // at: -1 for the end
    void take(cells::Shelf s, int index);
    void filterBy(const cells::Pill& p);
    void editFilter(int index);
    void pillMenu(cells::Shelf s, int index, QWidget* at);
    void addMenu(cells::Shelf s, QWidget* at);
    void fieldMenu(const QPoint& at);
    void listMenu(const QPoint& at);
    void removeField(int id);
    void copy(int id);
    void remove(int id);
    void move(int id, int by);
    void rename(int id);
    void dashboardMenu(QMenu* m);
    void toDashboard(int page);
    std::vector<cells::Pill> choices() const;
    bool partsOf(const cells::Pill& p) const;

    cells::Workbook* wb_ = nullptr;
    int id_ = 0, source_ = 0;
    bool busy_ = false;
    QString key_;
    uint64_t step_ = 0;
    Edit pending_;
    QString pendingKey_;
    QTimer* typing_;
    cells::Report shownFrom_, shownAs_;  // before and after the last ready-made visual
    std::string drawn_;  // what the lists were made from

    QToolButton *back_, *new_, *copy_, *remove_, *calc_, *dash_;
    QListWidget* list_;
    QComboBox *sheet_, *mark_, *stack_, *tone_;
    FieldTree* fields_;
    QLineEdit *title_, *about_, *target_;
    QCheckBox* numbers_;
    QLabel *stackName_, *toneName_, *targetBad_, *notes_;
    QWidget *work_, *none_, *marksSide_;
    FlowBox *across_, *down_, *filters_, *onMarks_, *visuals_;
    std::vector<QToolButton*> tiles_, looks_, adds_;
    ReportChart* chart_;
    QFrame* line_;
};
QString visualTitle(cells::Visual v);
QString visualIcon(cells::Visual v);
QString shelfTitle(cells::Shelf s, bool pie = false);
