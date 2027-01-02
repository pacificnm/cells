// Interfaces: the list of pages, the page that is open, and its settings while it is being edited.
#pragma once
#include <QDialog>
#include <QPointer>
#include <QWidget>
#include <functional>
#include <optional>
#include <vector>

#include "chartview.h"
#include "pageviews.h"
#include "recordview.h"
#include "reportchart.h"

class QButtonGroup;
class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QPushButton;
class QScrollArea;
class QTabBar;
class QTimer;
class QToolButton;
class QTreeWidget;
class QVBoxLayout;
class ViewPanel;

class NewPageDialog : public QDialog {  // what kind of page, which rows, and its name
    Q_OBJECT
public:
    // `place` is the interface it goes to, or -1 for a new one.
    NewPageDialog(QWidget* parent, const cells::Workbook& wb, int sheet, int place);
    cells::PageKind kind() const;
    int sheet() const;
    int place() const;
    QString interfaceName() const;
    QString pageName() const;
    bool linked() const;  // also as a link on the interface's overview

private:
    void show_();
    const cells::Workbook& wb_;
    QButtonGroup* kinds_;
    QComboBox *place_, *sheet_;
    QLabel *sheetLabel_, *nameLabel_, *note_;
    QLineEdit *title_, *name_;
    QCheckBox* link_;
    bool named_ = false;
};

class InterfaceView : public QWidget {
    Q_OBJECT
public:
    explicit InterfaceView(QWidget* parent = nullptr);
    RecordView::Change change;  // runs one undoable change
    void setWorkbook(cells::Workbook* wb);
    void refresh();             // after the workbook changed
    void relook();              // new colors
    void leave();               // the sheets come back: saves what is being typed

    int page() const { return page_; }
    void openPage(int id);      // 0: the first there is
    void addReport(int id);     // a report sheet on this dashboard; 0 makes a new one and opens it
    bool editing() const { return editing_; }
    void edit(bool on);
    void newPage(int place);    // asks; -1 for a new interface
    int addPage(int place, const QString& interfaceName, cells::PageKind k, int sheet, const QString& name, bool linked);
    void openRow(int row);      // its details; -1 closes them
    int row() const { return row_; }
    void follow(const std::function<int(int sheet, bool rows, int at)>& now);  // somebody else moved rows
    void flush();
    void findText();
    RecordView* record() const { return record_; }

signals:
    void backWanted();
    void rowWanted(int sheet, int row);
    void addWanted(int sheet, const cells::Answers& start);
    void reportWanted(int id);  // to change it
    void message(const QString& t);

protected:
    void keyPressEvent(QKeyEvent* e) override;
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    using Edit = std::function<void(cells::Page&)>;
    const cells::Page* now() const;
    void change_(const std::function<void(cells::Interfaces&)>& fn, const QString& key = {}, const std::optional<cells::Reports>& reports = {});  // changes with one key in a row are one undo step
    void set(const Edit& fn, const QString& key = {});
    void later(const Edit& fn, const QString& key);  // for text that is being typed
    void fillPages();
    void pageMenu(const QPoint& at);
    void rename(int place, int id);
    void remove(int place, int id);
    void move(int place, int id, int by);
    void duplicate(int id);
    void buildPage();
    void buildOverview(QVBoxLayout* v, const cells::Page& p);
    void buildBoard(QVBoxLayout* v, const cells::Page& p);
    void fillRows();
    // Filters that people can change, above a dashboard
    struct Shown { int sheet; cells::ReportFilter filter; bool changed; };
    std::vector<Shown> shownFilters(const cells::Page& p) const;
    std::vector<cells::ReportFilter> chosen(const cells::Report& r) const;
    std::vector<cells::BoardFilter> boardFilters(const cells::Page& p) const;  // for the whole dashboard, as somebody set them
    void showFilters();
    void addBoardFilter();
    void editBoardFilter(int id);
    void sideForReport(QVBoxLayout* v, const cells::Page& p);
    void toReport(int i);       // a chart from before there were report sheets
    void showRecord();
    void showPlace();
    std::vector<cells::PageItem> layoutOf(const cells::Page& p) const;
    // The settings at the right, in tabs: what is picked (or how the cards or days look), the numbers of a chart, the rows, the page
    enum Tab { ItemTab, DataTab, RowsTab, PageTab };
    std::vector<std::pair<Tab, QString>> tabs(const cells::Page& p) const;
    void showTab(Tab t);
    void buildSide();
    void remakeSide();          // soon: one of its controls may be busy
    void sideForPage(QVBoxLayout* v, const cells::Page& p);
    void sideForRows(QVBoxLayout* v, const cells::Page& p);
    void sideForLook(QVBoxLayout* v, const cells::Page& p);
    void sideForChart(QVBoxLayout* v, const cells::Page& p, bool data);
    void sideForField(QVBoxLayout* v, const cells::Page& p);
    void itemHead(QVBoxLayout* v, const cells::Page& p);  // its name, and buttons to move and remove it
    void columnPick(QVBoxLayout* v, const cells::Page& p, const QString& label, const char* name, int now, const QString& none, const std::function<bool(int)>& fits, const std::function<void(cells::Page&, int)>& put);
    enum Rules { PageRules, ChartRules, ItemRules };  // whose conditions are open
    void openRules(Rules r, int sheet, QWidget* button, const QString& about, int col = 0);
    void whenPart(QVBoxLayout* v, const cells::Page& p);
    void showWhen();
    // What is on the page, and what can be added, under the list of pages
    void buildTray();
    void trayForFields(QVBoxLayout* v, const cells::Page& p);
    void trayForColumns(QVBoxLayout* v, const cells::Page& p);
    void trayForItems(QVBoxLayout* v, const cells::Page& p);
    void addField(int col, int before, bool beside);
    void addSection();
    void removeItem(int i);
    void arrange(int i, int before, bool beside);
    void showPicked(bool scroll);  // after another item was picked
    void insertItem(cells::PageItem n);  // after the one that is picked
    void pickItem(int i);  // -1: nothing, just the page
    QWidget* pickable(int i, QVBoxLayout** in);
    void showRows(const QString& about, int sheet, const std::vector<int>& rows, const QPoint& at);
    QListWidget* itemList(QVBoxLayout* v, const char* name);
    void sideForItem(QVBoxLayout* v, const cells::Page& p);
    void follow(const cells::PageItem& i);
    bool adds(const cells::Page& p) const;

    cells::Workbook* wb_ = nullptr;
    int page_ = 0, row_ = -1, sel_ = -1;
    bool editing_ = false, busy_ = false;
    cells::Page drawn_;         // as the page was made
    cells::Interfaces listed_;  // as the list of pages was made
    cells::Page sided_, trayed_;
    std::map<int, cells::ColumnType> types_;
    std::map<int, std::string> titles_;
    std::vector<std::string> sheets_;
    size_t reported_ = 0;
    std::vector<int> rows_;
    QString find_;
    QString key_;               // of the last change
    uint64_t step_ = 0;
    Edit pending_;
    QString pendingKey_;
    QTimer *typing_, *finding_;

    QTreeWidget* pages_;
    QToolButton *edit_, *addPage_;
    QWidget *middle_, *head_ = nullptr;
    QVBoxLayout* mid_;
    QWidget *sideBox_, *tray_ = nullptr;
    QScrollArea* side_;
    QVBoxLayout* left_;
    QTabBar* tabBar_;
    Tab tab_ = PageTab;
    Rules ruled_ = PageRules;
    int sideWidth_ = 0;
    Arranger* arranger_;
    QPointer<QLineEdit> search_;
    QPointer<QLabel> period_, empty_, position_, whenText_;
    QPointer<QToolButton> undated_, filter_;
    QPointer<CardsView> cards_;
    QPointer<CalendarView> calendar_;
    QPointer<NameList> names_;
    std::vector<std::pair<QPointer<ChartView>, int>> charts_;  // and their places in the page's items
    std::vector<std::pair<QPointer<ReportChart>, int>> reports_;
    QPointer<QWidget> filters_;
    std::vector<std::pair<int, cells::ReportFilter>> choices_;  // what somebody chose there, by sheet. Not saved
    std::map<int, cells::ReportFilter> boardChoices_;           // and for the filters of the whole dashboard
    QPointer<QListWidget> items_;
    QPointer<QWidget> recordBox_;
    RecordView* record_ = nullptr;
    ViewPanel* rules_;
};
