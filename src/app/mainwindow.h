// One window: a workbook with its menus, toolbar, formula bar, and sheets.
#pragma once
#include <QMainWindow>
#include <QPointer>
#include <memory>

#include "formview.h"
#include "arrange.h"
#include "workbook.h"
#include "xlsx.h"

class AiPanel;
class Faces;
class JoinDialog;
class ShareClient;
class ShareDialog;
class ShareSession;
class SheetSync;
class SyncDialog;
class FormulaEdit;
class QVBoxLayout;
class FunctionsPanel;
class InterfaceView;
class ReportView;
class GridView;
class CellPopup;
class ViewPanel;
struct AppView;
class QCheckBox;
class QComboBox;
class QDialog;
class QFontComboBox;
class QFrame;
class QLabel;
class QLineEdit;
class QPushButton;
class QSplitter;
class QMenuBar;
class QTabBar;
class SheetTabs;
class QToolButton;
class StripLabel;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    MainWindow();
    ~MainWindow() override;

    static MainWindow* newWorkbook();                     // a new window with an empty workbook
    static MainWindow* openWorkbook(const QString& path, bool quiet = false); // a window for this file, or null
    static void restoreSession(const QStringList& files); // at startup
    static void applyTheme(int mode);
    static void askProfile();  // soon, if this person has no name or email address yet
    static void quitAll();

    static MainWindow* importWorkbook(const QString& path);  // brings an Excel file into a new workbook, or null
    bool load(const QString& path, bool quiet = false);  // quiet: say nothing if it's open elsewhere
    bool saveTo(const QString& path);
    cells::Workbook& workbook() { return *wb_; }
    GridView* grid() const { return grid_; }
    FormulaEdit* formulaBar() const { return bar_; }
    FunctionsPanel* functions() const { return panel_; }
    QTabBar* tabs() const;
    QString problem() const;  // what is wrong with the formula being typed
    bool commitEdit(int dRow = 0, int dCol = 0);
    void cancelEdit();
    void copy(bool cut);
    void paste(bool valuesOnly);
    void goTo(const QString& where);
    void sort(bool ascending);
    void showPanel(bool on);
    QMenuBar* menuBar() const { return menus_; }  // instead of QMainWindow's, which would replace the top row
    AiPanel* assistant() const { return ai_; }
    void showAssistant(bool on);
    ViewPanel* viewPanel() const { return viewPanel_; }
    void showViewPanel(int mode, int col = -1);  // 0 filter, 1 group, 2 sort. A column starts a rule for it
    void numberStyle(const std::string& format, int decimals);  // a format, or more or fewer decimals
    void editColumn(int col, bool about = false);  // its type, options and title
    FormView* openForm(bool design = false, int which = 0);  // the form of the open sheet
    FormView* openFormOf(int sheet, const cells::Answers& start = {}, bool design = false, int which = 0);
    InterfaceView* interfaces() const { return faces_; }
    bool showInterfaces(bool on, int page = 0);  // instead of the sheets. False if the person stays where they are
    ReportView* reports() const { return reports_; }
    bool showReports(bool on, int report = 0);
    bool inReports() const { return reportsOn_; }
    bool inInterfaces() const { return facesOn_; }  // a form can be open over them
    FormView* form() const { return form_; }  // the one that is open, in the place of the sheet or the interface
    bool leaveForm();  // false if the person stays there
    bool sheetsOn() const { return !facesOn_ && !reportsOn_; }  // or a form over them
    bool inSheets() const { return sheetsOn() && !form_; }
    void clearRules(bool filters, bool groups, bool sorts = false);
    void allowScripts();
    SheetSync* sync() const { return sync_; }
    SyncDialog* syncDialog(const QString& file = {});  // keeps the open sheet, or a new one, the same as an Excel file
#ifdef CELLS_SHARING
    ShareSession* sharing() const { return share_.get(); }
    bool startSharing(QString* why = nullptr);
    void stopSharing();  // also leaves somebody else's
    ShareDialog* shareDialog();
    JoinDialog* joinDialog();
#endif
    QString showFor(const QString& kind, int sheet, int id);  // for the assistant: goes there, or says why not

protected:
    void closeEvent(QCloseEvent* e) override;
    bool eventFilter(QObject* o, QEvent* e) override;
    void changeEvent(QEvent* e) override;

private:
    using StyleFn = std::function<void(cells::Style&)>;
    void buildToolbar();
    void buildMenus();
    void setIcons();
    void attach(std::unique_ptr<cells::Workbook> wb, const QString& path);
    // Gives a new workbook a file among the drafts. With no workbook, starts an empty one.
    bool createDraft(std::unique_ptr<cells::Workbook> wb = nullptr, const QString& name = {});
    void showImport(const QString& file, const cells::ImportReport& report);
    bool isEmptyDraft() const;
    void beginEdit(const QString& text, bool typing, bool inCell);
    void endEdit();
    // Columns with a type: opens the list, calendar or editor for the selected cell. False if it has none.
    bool openCell(const QString& typed, bool typing);
    void setHere(int sheet, int r, int c, const std::function<void()>& fn);  // one cell was filled in
    void tick(int r, int c);
    void goToRow(int sheet, int row);  // in its primary column
    void openLink(int r, int c);
    void toggleLock();  // encrypted columns
    void addLookups(int link);  // asks which columns of the linked sheet to show beside it
    void lookupHint(int sheet, int c);
    // Runs one undoable change, then redraws.
    bool change(const std::function<void()>& fn, bool keepClip = false);
    void style(const StyleFn& fn, bool fitRows = false);
    void refresh();
    void refreshTabs();
    void showSelection();
    void showPlace();  // the sheet, the interface or the form, and only the menus that belong to it
    void closeForm();
    void showNames();  // asks what the rows of names on top are, if there are any
    void showView();  // the Filter and Group buttons, and how many rows show
    // Whether the rows that show can take this many rows in a row. Says so if not.
    bool together(const std::vector<int>& rows);
    void showStats();
    void showSaveState();
    void updateTitle();
    void say(const QString& text);
    void goToSheet(int id);
    void rename(int id);
    void removeSheet(int id);
    void moveColumns(int from, int count, int to);
    void lines(bool rows, bool insert, bool below = false);  // below is for inserting rows
    void cellMenu(const QPoint& at, int area);
    void useAsTitles(int row);  // the row's cells become the column titles
    void summaryMenu(QMenu& m, int col);  // what the summary rows show for a column
    void setSummaryRows(bool on);
    void groupColorMenu(QMenu& m, const cells::GroupLine& g);
    void tabMenu(const QPoint& at);
    void findDialog();
    void fillAlong(bool down);
    void putText(int sheet, int r, int c, const QString& text);
    int firstPicked() const;  // the top row of the selection, as it shows
    void findNext(int dir);
    void functionList();
    void undo(bool redo);
    void setZoom(double z, bool keep = true);  // keep: as the person's own choice
    void startView();
    AppView viewNow() const;
    void saveView();
    void profileDialog();
    void preferences();
    QString folderNow() const;  // where the file windows start
    void openDialog();
    void importDialog();
    void saveAsDialog();
    void recentMenu(QMenu* m);
    void interfacesMenu(QMenu* m);
    void reportsMenu(QMenu* m);
    void approve();
    bool approved() const;
    void pasteFormat();
    QAction* act(const QString& icon, const QString& text, const QKeySequence& key, std::function<void()> fn);
    QToolButton* button(const QString& icon, const QString& tip, std::function<void()> fn, QMenu* menu = nullptr);
    QMenu* colorMenu(const QString& none, const int& now, std::function<void(int)> pick);  // -1: none
    QMenu* borderMenu();
    std::vector<cells::Range> borderBlock() const;
    void drawPreset(int i);   // one of the ready-made borders at the top of the menu
    void setPencil(int mode);  // GridView::Pencil
    void linesDrawn(const std::vector<cells::Range>& block, int side);
    void borderDialog();

    // Changes that the person didn't make: from others, or from a file
    bool holdBack() const;
    void beforeOthers();
    void afterOthers(bool functions);
    void applySync(const SyncDialog& d);
    void showSync();  // where the sheet's rows come from, above it
    void syncNow();
#ifdef CELLS_SHARING
    void setSession(std::unique_ptr<ShareSession> s);
    void resumeSharing();
    void showShare();   // who is here, and whether this person can change things
    cells::Workbook* joined(ShareClient* c, const QByteArray& file);
    cells::Workbook* replaceWorkbook(const QByteArray& file);
#endif
    bool mayEdit();  // says so if not
    QString whyNot() const;

    std::unique_ptr<cells::Workbook> wb_;
#ifdef CELLS_SHARING
    std::unique_ptr<ShareSession> share_;  // ends before the workbook does
    QPointer<ShareDialog> shareDialog_;
    Faces* others_;
    StripLabel* shareState_;
    QAction* viewForAll_;
    QTimer* placeTimer_;
#endif
    std::map<int, std::pair<cells::AxisPtr, cells::AxisPtr>> axes_;  // before others changed something
    SheetSync* sync_;
    bool refused_ = false;
    QString path_;
    bool draft_ = false;
    GridView* grid_;
    FormulaEdit* bar_;
    FormulaEdit* active_ = nullptr;  // where typing goes
    FunctionsPanel* panel_;
    AiPanel* ai_;
    SheetTabs* tabs_;
    QSplitter* split_;
    QFrame *notice_, *namesNotice_, *syncBar_;
    StripLabel* syncText_;
    QPushButton *syncNow_, *syncSettings_;
    QLabel* namesText_;
    QLineEdit* name_;
    QLabel* error_;
    StripLabel *state_, *stats_, *message_, *shown_;  // beside the menus
    QMenuBar* menus_;
    ViewPanel* viewPanel_;
    InterfaceView* faces_;
    ReportView* reports_;
    bool facesOn_ = false, reportsOn_ = false;
    bool fromPage_ = false;  // the report sheets were opened from a dashboard
    QPointer<FormView> form_;
    QVBoxLayout* middle_;  // the sheet, the interface or the form
    std::vector<QWidget*> sheetParts_;   // hidden while an interface or a form shows
    std::vector<QAction*> sheetActs_;    // and what can't be done then
    QToolButton *filterButton_, *groupButton_, *sortButton_;
    QToolButton *cancel_, *accept_, *zoomButton_;
    QFontComboBox* font_;
    QComboBox *size_, *format_;
    std::vector<std::pair<QObject*, QString>> icons_;
    QAction *undo_, *redo_, *bold_, *italic_, *under_, *strike_, *wrap_, *paint_, *panelAct_, *aiAct_;
    QToolButton *align_, *valign_, *freeze_, *borderButton_;
    QMenu* formatMenu_;
    std::array<QAction*, 3> pencils_{};
    cells::Line pen_{cells::LineKind::Thin};  // for the next borders
    int lastBorder_ = 0;
    QPointer<CellPopup> box_;  // open on a cell
    QString before_;  // the cell's text when the edit began
    bool quiet_ = false;
    int textColor_ = 0xB3261E, fillColor_ = 0xFFF2CC;

    struct Clip { QString token; int sheet = 0; cells::Range range; bool cut = false; std::vector<int> rows; };  // rows: when filters or groups were on
    std::optional<Clip> clip_;
    struct Painter { int sheet; cells::Range range; std::vector<int> rows; };
    std::optional<Painter> painter_;

    QDialog* find_ = nullptr;
    QLineEdit *findText_ = nullptr, *withText_ = nullptr;
    QCheckBox *matchCase_ = nullptr, *whole_ = nullptr;
    QLabel* found_ = nullptr;
    QTimer *statTimer_, *saveTimer_, *viewTimer_;
};
