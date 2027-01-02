#include "mainwindow.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QCloseEvent>
#include <QColorDialog>
#include <QComboBox>
#include <QCryptographicHash>
#include <QDialog>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontComboBox>
#include <QGridLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QPainter>
#include <QActionGroup>
#include <QPushButton>
#include <QRegularExpression>
#include <QSettings>
#include <QSplitter>
#include <QStandardPaths>
#include <QScrollBar>
#include <QTabBar>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QUuid>
#include <QVBoxLayout>
#include <QWidgetAction>

#include "aipanel.h"
#include "borders.h"
#include "celleditors.h"
#include "columndialog.h"
#include "formview.h"
#include "eval.h"
#include "format.h"
#include "functionspanel.h"
#include "gridview.h"
#include "interfaceview.h"
#include "reportview.h"
#include "parts.h"
#include "passworddialog.h"
#include "profiledialog.h"
#include "sheetsync.h"
#include "sheettabs.h"
#include "syncdialog.h"
#ifdef CELLS_SHARING
#include "sharedialog.h"
#endif
#include "striplabel.h"
#include "theme.h"
#include "viewpanel.h"

using namespace cells;

static QList<MainWindow*> windows;
static bool quitting = false;
static int theme_ = 0;
static const char* const kMime = "application/x-cells-copy";

static const std::pair<const char*, const char*> kFormats[] = {
    {"General", ""}, {"Number", "#,##0.00"}, {"Whole number", "#,##0"}, {"Currency", "$#,##0.00"}, {"Accounting", "$#,##0.00;[Red]($#,##0.00)"}, {"Percent", "0.00%"}, {"Scientific", "0.00E+00"},
    {"Short date", "m/d/yyyy"}, {"Long date", "mmmm d, yyyy"}, {"ISO date", "yyyy-mm-dd"}, {"Time", "h:mm AM/PM"}, {"Date and time", "m/d/yyyy h:mm"}, {"Text", "@"}};

static QString draftsDir() { return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/drafts"; }
static QString clean(const QString& p) { return QDir::cleanPath(QFileInfo(p).absoluteFilePath()); }
static void remember(const QString& path) {
    QSettings s;
    QStringList l = s.value("recent").toStringList();
    l.removeIf([&](const QString& p) { return samePath(p, path); });
    l.prepend(path);
    s.setValue("recent", l.mid(0, 10));
}
static void saveSession(const QStringList& files) { QSettings().setValue("session", files); }

// ---- windows ----

MainWindow* MainWindow::newWorkbook() {
    auto* w = new MainWindow;
    if (!w->createDraft()) { delete w; return nullptr; }
    w->startView();
    w->show();
    return w;
}
MainWindow* MainWindow::openWorkbook(const QString& file, bool quiet) {
    const QString path = clean(file);
    if (isExcelFile(ss(path))) return importWorkbook(path);
    for (auto* w : windows) if (samePath(w->path_, path)) { w->raise(); w->activateWindow(); return w; }
    auto* now = qobject_cast<MainWindow*>(qApp->activeWindow());
    MainWindow* w = now && now->isEmptyDraft() ? now : new MainWindow;
    if (!w->load(path, quiet)) { if (w != now) delete w; return nullptr; }
    if (w != now) w->startView();
    w->show();
    return w;
}
MainWindow* MainWindow::importWorkbook(const QString& file) {
    const QString path = clean(file);
    auto* now = qobject_cast<MainWindow*>(qApp->activeWindow());
    if (now && now->grid_->editing() && !now->commitEdit()) return nullptr;
    auto wb = std::make_unique<Workbook>();
    wb->setLibrary(Library::load());  // a function Cells lacks may be one of the person's own
    ImportReport report;
    std::string why;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    bool ok;
    try { ok = importExcel(ss(path), *wb, report, &why); }
    catch (const std::bad_alloc&) { ok = false; why = "There isn't enough memory to import this workbook."; }
    QApplication::restoreOverrideCursor();
    if (!ok) {
        QMessageBox::warning(now, tr("Can't import this file"), tr("%1\n\n%2").arg(QFileInfo(path).fileName(), qs(why)));
        return nullptr;
    }
    MainWindow* w = now && now->isEmptyDraft() ? now : new MainWindow;
    const QString old = w == now ? now->path_ : QString();
    if (!w->createDraft(std::move(wb), QFileInfo(path).completeBaseName())) { if (w != now) delete w; return nullptr; }
    if (!old.isEmpty()) QFile::remove(old);
    if (w != now) w->startView();
    w->show();
    w->showImport(QFileInfo(path).fileName(), report);
    return w;
}
void MainWindow::restoreSession(const QStringList& files) {
    QString why;
    const bool ok = Prefs::start(&why);
    Workbook::rowColumnsByDefault = Prefs::view().rowColumns;
    QStringList l = files;
    if (l.isEmpty()) for (auto& f : QSettings().value("session").toStringList()) if (QFile::exists(f)) l << f;
    for (auto& f : l) openWorkbook(f, files.isEmpty());  // a second Cells may already have it
    if (windows.isEmpty()) newWorkbook();
    if (!ok && !windows.isEmpty()) windows.first()->say(tr("%1. See Preferences in the File menu").arg(why));
}
void MainWindow::quitAll() {
    QStringList open;
    for (auto* w : windows) if (!w->isEmptyDraft()) open << w->path_;
    saveSession(open);
    quitting = true;
    QApplication::closeAllWindows();
}
void MainWindow::askProfile() {
    Profile p;
    // A folder or file that can't be read is a problem of its own, and not a reason to keep anyone out
    if (!Prefs::profile(p, nullptr) || !(p.name.empty() || p.email.empty()) || windows.isEmpty()) return;
    QTimer::singleShot(0, windows.first(), [w = windows.first()] {
        ProfileDialog d(w, true);
        if (d.exec() == QDialog::Accepted) w->say(tr("Profile saved"));
        else if (!d.stuck()) quitAll();
    });
}
void MainWindow::applyTheme(int mode) {
    theme_ = mode;
    Theme::apply(mode);
    for (auto* w : windows) { w->setIcons(); w->panel_->refresh(); w->grid_->refresh(); w->faces_->relook(); w->reports_->relook(); if (w->form_) w->form_->relook(); }
}

// The zoom and the panel that the person had last
void MainWindow::startView() {
    const AppView v = Prefs::view();
    setZoom(v.zoom, false);
    if (v.side == "functions") showPanel(true); else if (v.side == "assistant") showAssistant(true);
    grid_->setFocus();
}
AppView MainWindow::viewNow() const { return {theme_, grid_->zoom(), panelAct_->isChecked() ? "functions" : aiAct_->isChecked() ? "assistant" : "", Workbook::rowColumnsByDefault}; }
void MainWindow::saveView() {
    viewTimer_->stop();
    if (QString why; !Prefs::setView(viewNow(), &why)) say(tr("Your view settings aren't saved. %1").arg(why));
}
void MainWindow::profileDialog() {
    if (!commitEdit() || ProfileDialog(this).exec() != QDialog::Accepted) return;
    say(tr("Profile saved"));
#ifdef CELLS_SHARING
    Profile p;
    if (!Prefs::profile(p, nullptr)) return;
    for (auto* w : windows) if (auto* h = qobject_cast<ShareServer*>(w->share_.get())) h->setName(qs(p.name)); else if (auto* c = qobject_cast<ShareClient*>(w->share_.get())) c->setName(qs(p.name));
#endif
}
void MainWindow::preferences() {
    if (!commitEdit()) return;
    if (viewTimer_->isActive()) saveView();
    PreferencesDialog d(this, viewNow());
    if (d.exec() != QDialog::Accepted) return;
    const AppView v = d.view();
    if (v.theme != theme_) applyTheme(v.theme);
    Workbook::rowColumnsByDefault = v.rowColumns;
    for (auto* w : windows) { w->setZoom(v.zoom, false); if (w->wb_) w->wb_->rowColumns = v.rowColumns; }
    if (v.side != viewNow().side) {
        if (v.side == "functions") showPanel(true); else if (v.side == "assistant") showAssistant(true);
        else if (panelAct_->isChecked()) showPanel(false); else showAssistant(false);
    }
    if (v.side != viewNow().side) saveView();  // a function that isn't saved kept its panel open
    say(tr("Preferences saved"));
}

MainWindow::MainWindow() {
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowIcon(appIcon());
    windows << this;

    grid_ = new GridView;
    panel_ = new FunctionsPanel;
    ai_ = new AiPanel;
    ai_->change = [this](const std::function<void()>& fn) {
        const bool ok = change(fn);
        if (!ok && refused_) throw whyNot();  // the assistant tells the person
        return ok;
    };
    ai_->sheet = [this] { return grid_->sheet(); };
    ai_->selected = [this] { return grid_->selection(); };
    ai_->typing = [this] { return grid_->editing(); };
    ai_->undo = [this] { undo(false); };
    ai_->settle = [this] { if (form_) { if (form_->designing()) form_->flush(); } else if (inInterfaces()) faces_->flush(); else if (inReports()) reports_->flush(); };
    ai_->where = [this]() -> QString {
        if (form_) return QString("The person is looking at the form %1 of the sheet %2.").arg(qs(form_->form().name), qs(wb_->sheetName(form_->sheet())));
        if (inInterfaces()) if (const auto* p = findPage(wb_->interfaces(), faces_->page())) return QString("The person is looking at the page %1 of an interface.").arg(qs(p->name));
        if (inReports()) if (const auto* r = wb_->reports().find(reports_->report())) return QString("The person is looking at the report %1.").arg(qs(reportTitle(*wb_, *r)));
        return {};
    };
    ai_->show = [this](const QString& kind, int sheet, int id) { return showFor(kind, sheet, id); };
    ai_->approve = [this] { approve(); };
    bar_ = new FormulaEdit;
    active_ = bar_;

    auto* formulaRow = new QWidget;
    formulaRow->setObjectName("formulaRow");
    formulaRow->setAttribute(Qt::WA_StyledBackground);
    auto* fr = new QHBoxLayout(formulaRow);
    fr->setContentsMargins(10, 5, 10, 5);
    fr->setSpacing(6);
    name_ = new QLineEdit;
    name_->setFixedWidth(104);
    name_->setAccessibleName(tr("Cell name"));
    name_->setToolTip(tr("The selected cell. Type a name such as B12 to go there."));
    auto plain = [&](const QString& ic, const QString& tip, std::function<void()> fn) { auto* b = button(ic, tip, fn); b->setFocusPolicy(Qt::NoFocus); return b; };
    cancel_ = plain("x", tr("Cancel (Esc)"), [this] { cancelEdit(); });
    accept_ = plain("check", tr("Accept (Enter)"), [this] { commitEdit(); });
    auto* fx = plain("fx", tr("All functions"), [this] { functionList(); });
    bar_->setFixedHeight(30);
    bar_->setAccessibleName(tr("Formula bar"));
    bar_->setWordWrapMode(QTextOption::NoWrap);
    bar_->document()->setDocumentMargin(std::max(2, (30 - bar_->fontMetrics().height()) / 2));
    error_ = new QLabel;
    error_->setObjectName("bad");
    error_->setStyleSheet("padding: 4px 8px;");
    error_->hide();
    fr->addWidget(name_);
    fr->addWidget(fx);
    fr->addWidget(bar_, 1);
    fr->addWidget(error_);
    fr->addWidget(cancel_);
    fr->addWidget(accept_);
    auto worded = [&](const QString& ic, const QString& tip, int mode) {
        auto* b = button(ic, tip, [this, mode] { showViewPanel(mode); });
        b->setObjectName(ic + "Button");
        b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        b->setCheckable(true);
        fr->addWidget(b);
        return b;
    };
    sortButton_ = worded("sort", tr("Choose the order of the rows. Nothing in the sheet moves"), ViewPanel::Sort);
    filterButton_ = worded("filter", tr("Show only the rows that match (Ctrl+Shift+L)"), ViewPanel::Filter);
    groupButton_ = worded("group", tr("Put rows with the same value together"), ViewPanel::Group);

    notice_ = new QFrame;
    notice_->setObjectName("notice");
    auto* nr = new QHBoxLayout(notice_);
    nr->setContentsMargins(14, 7, 10, 7);
    auto* nt = new QLabel(tr("This workbook has its own functions. They are off until you allow them."));
    nt->setWordWrap(true);
    auto* view = new QPushButton(tr("View code"));
    auto* on = new QPushButton(tr("Turn on"));
    on->setObjectName("allow");
    on->setProperty("primary", true);
    nr->addWidget(nt, 1);
    nr->addWidget(view);
    nr->addWidget(on);
    connect(view, &QPushButton::clicked, this, [this] { showPanel(true); });
    connect(on, &QPushButton::clicked, this, &MainWindow::allowScripts);
    notice_->hide();

    // For sheets whose first rows may be names: files from before 0.11, and some Excel files
    namesNotice_ = new QFrame;
    namesNotice_->setObjectName("namesNotice");
    auto* tr2 = new QHBoxLayout(namesNotice_);
    tr2->setContentsMargins(14, 7, 10, 7);
    namesText_ = new QLabel;
    namesText_->setWordWrap(true);
    auto* keepRow = new QPushButton(tr("Keep as a row"));
    keepRow->setObjectName("keepNames");
    auto* toTitles = new QPushButton(tr("Use as column titles"));
    toTitles->setObjectName("useNames");
    toTitles->setProperty("primary", true);
    tr2->addWidget(namesText_, 1);
    tr2->addWidget(keepRow);
    tr2->addWidget(toTitles);
    connect(keepRow, &QPushButton::clicked, this, [this] { change([&] { wb_->setNameRows(grid_->sheet(), 0); }); grid_->setFocus(); });
    connect(toTitles, &QPushButton::clicked, this, [this] { useAsTitles(wb_->sheet(grid_->sheet())->nameRows - 1); grid_->setFocus(); });
    namesNotice_->hide();

    // For sheets that follow an Excel file
    syncBar_ = new QFrame;
    syncBar_->setObjectName("syncBar");
    auto* sr = new QHBoxLayout(syncBar_);
    sr->setContentsMargins(14, 4, 10, 4);
    syncText_ = new StripLabel("syncText");
    syncText_->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    syncNow_ = new QPushButton(tr("Sync now"));
    syncNow_->setObjectName("syncNow");
    syncSettings_ = new QPushButton(tr("Settings..."));
    syncSettings_->setObjectName("syncSettings");
    sr->addWidget(syncText_, 1);
    sr->addWidget(syncNow_);
    sr->addWidget(syncSettings_);
    connect(syncNow_, &QPushButton::clicked, this, &MainWindow::syncNow);
    connect(syncSettings_, &QPushButton::clicked, this, [this] { syncDialog(); });
    syncBar_->hide();
    sync_ = new SheetSync(this);
    sync_->hold = [this] { return grid_->editing() || holdBack(); };
#ifdef CELLS_SHARING
    sync_->off = [this] { return qobject_cast<ShareClient*>(share_.get()) != nullptr; };  // the computer that shares the workbook does it
#endif
    sync_->bring = [this](const SheetSync::Found& f) -> QString {
        SyncResult r;
        std::string why;
        const std::string name = wb_->sheetName(f.sheet);
        beforeOthers();
        const bool ok = wb_->syncRows(f.sheet, f.table, ss(f.file.name()), ss(f.file.stamp), r, &why);
        if (ok && !r.changed()) return {};
        afterOthers(false);
        if (ok) say(tr("%1 synced: %2").arg(qs(name), qs(r.text())));
        return qs(why);
    };
    connect(sync_, &SheetSync::changed, this, &MainWindow::showSync);

    auto* tabRow = new QWidget;
    tabRow->setObjectName("tabRow");
    tabRow->setAttribute(Qt::WA_StyledBackground);
    auto* trw = new QHBoxLayout(tabRow);
    trw->setContentsMargins(6, 0, 6, 0);
    trw->setSpacing(4);
    tabs_ = new SheetTabs;
    tabs_->setMovable(true);
    tabs_->setExpanding(false);
    tabs_->setDrawBase(false);
    tabs_->setUsesScrollButtons(true);
    tabs_->setMinimumWidth(1);  // the usual minimum leaves a gap after a single tab
    tabs_->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
    tabs_->setContextMenuPolicy(Qt::CustomContextMenu);
    tabs_->setAccessibleName(tr("Sheets"));
    trw->addWidget(tabs_);
    trw->addWidget(plain("plus", tr("New sheet"), [this] { int id = 0; change([&] { id = wb_->addSheet(); }); goToSheet(id); }));
    trw->addStretch();

    auto* left = new QWidget;
    auto* lv = new QVBoxLayout(left);
    lv->setContentsMargins(0, 0, 0, 0);
    lv->setSpacing(0);
    lv->addWidget(syncBar_);
    lv->addWidget(namesNotice_);
    lv->addWidget(grid_, 1);
    lv->addWidget(tabRow);
    faces_ = new InterfaceView;
    faces_->hide();
    lv->addWidget(faces_, 1);
    reports_ = new ReportView;
    reports_->hide();
    lv->addWidget(reports_, 1);
    middle_ = lv;
    sheetParts_ = {grid_, tabRow, formulaRow};
    faces_->change = [this](const std::function<void()>& fn) { return change(fn, true); };
    connect(faces_, &InterfaceView::backWanted, this, [this] { showInterfaces(false); });
    connect(faces_, &InterfaceView::rowWanted, this, &MainWindow::goToRow);
    connect(faces_, &InterfaceView::message, this, &MainWindow::say);
    connect(faces_, &InterfaceView::addWanted, this, [this](int id, const Answers& a) { openFormOf(id, a); });
    connect(faces_, &InterfaceView::reportWanted, this, [this](int id) { if (!showReports(true, id)) return; fromPage_ = true; reports_->setBack(tr("Back to the dashboard")); });
    reports_->change = [this](const std::function<void()>& fn) { return change(fn, true); };
    connect(reports_, &ReportView::backWanted, this, [this] { if (fromPage_) showInterfaces(true, faces_->page()); else showReports(false); });
    connect(reports_, &ReportView::rowWanted, this, &MainWindow::goToRow);
    connect(reports_, &ReportView::message, this, &MainWindow::say);
    connect(reports_, &ReportView::pageWanted, this, [this](int id) { showInterfaces(true, id); });
    split_ = new QSplitter;
    split_->setHandleWidth(1);
    split_->setChildrenCollapsible(false);
    split_->addWidget(left);
    split_->addWidget(panel_);
    split_->addWidget(ai_);
    split_->setStretchFactor(0, 1);
    split_->setStretchFactor(1, 0);
    split_->setStretchFactor(2, 0);
    split_->setSizes({900, 400, 380});
    panel_->hide();
    ai_->hide();

    auto* all = new QWidget;
    auto* v = new QVBoxLayout(all);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    v->addWidget(notice_);
    v->addWidget(formulaRow);
    v->addWidget(split_, 1);
    setCentralWidget(all);
    viewPanel_ = new ViewPanel(all);
    connect(viewPanel_, &ViewPanel::viewChanged, this, [this](const View& v) {
        if (wb_) change([&] { wb_->setView(grid_->sheet(), v); }, true);
    });
    connect(viewPanel_, &ViewPanel::groupsOpened, this, [this](bool on) { grid_->openGroups(on); });
    connect(viewPanel_, &ViewPanel::closed, this, [this] { showView(); if (!grid_->editing()) grid_->setFocus(); });

    // Messages, sums, matching rows, whether it is saved and the zoom, to the right of the menus
    message_ = new StripLabel("message");
    stats_ = new StripLabel("stats");
    shown_ = new StripLabel("shownRows");
    state_ = new StripLabel("saveState");
    zoomButton_ = new QToolButton;
    zoomButton_->setPopupMode(QToolButton::InstantPopup);
    zoomButton_->setText("100%");
    zoomButton_->setToolTip(tr("Zoom"));
    auto* zm = new QMenu(this);
    for (int z : {50, 75, 90, 100, 125, 150, 200, 300}) zm->addAction(QString("%1%").arg(z), this, [this, z] { setZoom(z / 100.0); });
    zoomButton_->setMenu(zm);
    // Not QMainWindow's own menu bar: on a Mac that one leaves the window, and this row has to stay
    menus_ = new QMenuBar;
    menus_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred);  // messages give way before menus do
    auto* top = new QWidget;
    top->setObjectName("topRow");
    auto* th = new QHBoxLayout(top);
    th->setContentsMargins(0, 0, 8, 0);
    th->setSpacing(0);
    th->addWidget(menus_);
#ifdef CELLS_SHARING
    shareState_ = new StripLabel("shareState");
    th->addWidget(new Strip({message_, stats_, shown_, shareState_, state_}, {state_, shareState_, message_, shown_, stats_}), 1);
    others_ = new Faces;
    connect(others_, &QToolButton::clicked, this, [this] { shareDialog(); });
    th->addWidget(others_);
    placeTimer_ = new QTimer(this);
    placeTimer_->setSingleShot(true);
    placeTimer_->setInterval(60);
    connect(placeTimer_, &QTimer::timeout, this, [this] { if (share_ && wb_) { if (inSheets()) share_->setPlace(grid_->sheet(), grid_->row(), grid_->col()); else share_->setPlace(0, -1, -1); } });
#else
    th->addWidget(new Strip({message_, stats_, shown_, state_}, {state_, message_, shown_, stats_}), 1);
#endif
    th->addWidget(zoomButton_);
    setMenuWidget(top);

    buildMenus();
    buildToolbar();
    setIcons();

    statTimer_ = new QTimer(this);
    statTimer_->setSingleShot(true);
    statTimer_->setInterval(40);
    connect(statTimer_, &QTimer::timeout, this, &MainWindow::showStats);
    saveTimer_ = new QTimer(this);
    saveTimer_->setInterval(250);
    connect(saveTimer_, &QTimer::timeout, this, &MainWindow::showSaveState);
    saveTimer_->start();
    viewTimer_ = new QTimer(this);
    viewTimer_->setSingleShot(true);
    viewTimer_->setInterval(500);
    connect(viewTimer_, &QTimer::timeout, this, &MainWindow::saveView);

    // Editing: the cell box and the formula bar show the same text
    FormulaEdit* cell = grid_->editor();
    for (FormulaEdit* e : {cell, bar_}) {
        e->installEventFilter(this);
        FormulaEdit* other = e == cell ? bar_ : cell;
        connect(e, &FormulaEdit::edited, this, [this, e, other] {
            if (!grid_->editing()) { if (e == bar_) beginEdit(bar_->text(), false, false); return; }
            other->setText(e->text());
            QTextCursor c = other->textCursor();
            c.setPosition(std::min(e->textCursor().position(), int(other->text().size())));
            other->setTextCursor(c);
            error_->hide();
            grid_->showRefs(e->text());
        });
        connect(e, &FormulaEdit::accepted, this, &MainWindow::commitEdit);
        connect(e, &FormulaEdit::canceled, this, &MainWindow::cancelEdit);
    }
    grid_->refTarget = [this] { return active_; };
    connect(grid_, &GridView::editRequested, this, [this](const QString& t, bool typing) { if (!openCell(typing ? t : QString(), typing)) beginEdit(t, typing, true); });
    connect(grid_, &GridView::openRequested, this, [this] { openCell({}, false); });
    connect(grid_, &GridView::linkRequested, this, &MainWindow::openLink);
    connect(grid_, &GridView::ticked, this, &MainWindow::tick);
    connect(grid_, &GridView::typeRequested, this, [this](int c) { editColumn(c); });
    connect(grid_, &GridView::aboutRequested, this, [this](int c) { editColumn(c, true); });
    connect(grid_, &GridView::formRequested, this, [this] { openForm(); });
    connect(grid_, &GridView::formMenuRequested, this, [this](const QPoint& at) {
        if (!commitEdit()) return;
        QMenu m;
        const auto forms = wb_->sheet(grid_->sheet())->forms;
        if (forms.size() < 2) m.addAction(tr("Fill in the form..."), this, [this] { openForm(); });
        else for (int i = 0; i < int(forms.size()); ++i) m.addAction(tr("Fill in %1...").arg(fontMetrics().elidedText(qs(forms[i].name), Qt::ElideRight, 260).replace('&', "&&")), this, [this, i] { openForm(false, i); });
        m.addAction(tr("Edit form..."), this, [this] { openForm(true); });
        m.addAction(tr("New form..."), this, [this] { if (auto* f = openForm(true)) f->newForm(); });
        m.exec(at);
    });
    for (auto* b : {grid_->horizontalScrollBar(), grid_->verticalScrollBar()}) connect(b, &QScrollBar::valueChanged, this, [this] { if (box_) box_->place(); });
    connect(grid_, &GridView::leaveEdit, this, [this] { commitEdit(); });
    connect(grid_, &GridView::escaped, this, [this] { clip_.reset(); painter_.reset(); paint_->setChecked(false); setPencil(0); });
    connect(grid_, &GridView::linesDrawn, this, &MainWindow::linesDrawn);
    connect(grid_, &GridView::selectionChanged, this, &MainWindow::showSelection);
    connect(grid_, &GridView::selectionDone, this, [this] { if (painter_) pasteFormat(); });
    connect(grid_, &GridView::clearRequested, this, [this] { change([this] { for (auto& p : grid_->pieces()) wb_->clear(grid_->sheet(), p); }); });
    connect(grid_, &GridView::fillRequested, this, [this](const Range& a, const Range& b, const std::vector<int>& rows) {
        change([&] { wb_->fill(grid_->sheet(), a, b, rows); });
        if (rows.empty()) grid_->selectRange(b, a.r0, a.c0);
        else grid_->selectRange({rows[b.r0], b.c0, rows[b.r1], b.c1}, rows[a.r0], a.c0);
    });
    connect(grid_, &GridView::rowLeft, this, [this](int r) { say(tr("Row %1 doesn't match the filter, so it is hidden").arg(r + 1)); });
    connect(grid_, &GridView::sizeRequested, this, [this](bool rows, int a, int b, int px) {
        change([&] {
            if (rows && a != b && grid_->arranged()) for (auto& p : grid_->pieces()) wb_->setSize(grid_->sheet(), true, p.r0, p.r1, px);
            else wb_->setSize(grid_->sheet(), rows, a, b, px);
        });
    });
    connect(grid_, &GridView::moveRequested, this, &MainWindow::moveColumns);
    connect(grid_, &GridView::titleRequested, this, [this](int c, const QString& t) {
        int at = c;
        change([&] { if (!t.trimmed().isEmpty()) at = wb_->openColumn(grid_->sheet(), c); wb_->setColumnTitle(grid_->sheet(), at, ss(t)); });
        if (at != c) grid_->select(grid_->row(), at);
    });
    connect(grid_, &GridView::autoFitRequested, this, [this](bool rows, int a, int b) {
        const Range g = grid_->selection();
        if (rows && grid_->arranged() && g.c1 == kMaxCols - 1) {
            const auto all = grid_->pieces();
            if (std::any_of(all.begin(), all.end(), [&](auto& p) { return a >= p.r0 && a <= p.r1; })) { change([&] { for (auto& p : all) grid_->autoFit(true, p.r0, p.r1); }); return; }
        }
        if (rows ? g.c1 == kMaxCols - 1 && a >= g.r0 && a <= g.r1 : g.r1 == kMaxRows - 1 && a >= g.c0 && a <= g.c1) { a = rows ? g.r0 : g.c0; b = rows ? g.r1 : g.c1; }
        change([&] { grid_->autoFit(rows, a, b); });
    });
    connect(grid_, &GridView::zoomRequested, this, [this](double z) { setZoom(z); });
    connect(grid_, &GridView::menuRequested, this, &MainWindow::cellMenu);
    connect(name_, &QLineEdit::returnPressed, this, [this] { goTo(name_->text()); });
    connect(tabs_, &QTabBar::currentChanged, this, [this](int i) { if (!quiet_ && i >= 0 && !tabs_->held()) goToSheet(tabs_->tabData(i).toInt()); });  // a tab that is dragged changes its number, not the sheet
    tabs_->dropped = [this](int at) {
        if (quiet_) return;
        wb_->moveSheet(tabs_->tabData(at).toInt(), at);
        undo_->setEnabled(wb_->canUndo());
        redo_->setEnabled(wb_->canRedo());
    };
    connect(tabs_, &QTabBar::tabBarDoubleClicked, this, [this](int i) { if (i >= 0) rename(tabs_->tabData(i).toInt()); });
    connect(tabs_, &QWidget::customContextMenuRequested, this, &MainWindow::tabMenu);
    connect(ai_, &AiPanel::closed, this, [this] { showAssistant(false); saveView(); });
    connect(ai_, &AiPanel::settingsChanged, this, [] { for (auto* w : windows) w->ai_->reload(); });
    connect(panel_, &FunctionsPanel::closed, this, [this] { showPanel(false); saveView(); });
    connect(panel_, &FunctionsPanel::workbookScripts, this, [this](const std::vector<Script>& s) {
        // A new workbook function is the person's own. That says nothing about functions that are still off.
        const bool ok = wb_->scriptsAllowed();
        change([&] { wb_->setScripts(s); });
        if (ok) approve();
    });
    connect(panel_, &FunctionsPanel::libraryChanged, this, [] {
        for (auto* w : windows) { w->wb_->setLibrary(Library::load()); w->grid_->refresh(); w->showSelection(); if (w->panel_->code()->toPlainText().isEmpty() || !w->isActiveWindow()) w->panel_->refresh(); }
    });

    resize(1280, 820);
    if (const auto g = QSettings().value("geometry").toByteArray(); !g.isEmpty()) {
        if (QGuiApplication::platformName().startsWith("wayland")) resize(QSettings().value("size", size()).toSize());  // Wayland places windows itself
        else restoreGeometry(g);
    }
}
QTabBar* MainWindow::tabs() const { return tabs_; }
MainWindow::~MainWindow() { windows.removeAll(this); }

void MainWindow::attach(std::unique_ptr<Workbook> wb, const QString& path) {
    if (box_) box_->finish();
    viewPanel_->shut();
    grid_->setWorkbook(wb.get());
    ai_->setWorkbook(wb.get());
    if (form_) closeForm();
    showInterfaces(false);
    showReports(false);
    faces_->setWorkbook(wb.get());
    reports_->setWorkbook(wb.get());
    sync_->setWorkbook(wb.get());
    std::swap(wb_, wb);
    wb_->onLock = [this] { refresh(); };
    wb_->refused = [this] { refused_ = true; QTimer::singleShot(0, this, [this] { if (!wb_) return; refreshTabs(); say(whyNot()); }); };
    path_ = path;
    draft_ = path.startsWith(clean(draftsDir()) + "/", kPathCase);
    clip_.reset();
    for (auto* e : {bar_, grid_->editor()}) e->setEngine(&wb_->engine());
    panel_->setWorkbook(wb_.get());
    notice_->setVisible(!wb_->scriptsAllowed() && !wb_->scripts().empty());
    refreshTabs();
    goToSheet(wb_->order().front());
    refresh();
    updateTitle();
    showSaveState();
    grid_->setFocus();
    QStringList open;
    for (auto* w : windows) if (!w->path_.isEmpty()) open << w->path_;
    saveSession(open);
}
bool MainWindow::createDraft(std::unique_ptr<Workbook> wb, const QString& base) {
    QDir().mkpath(draftsDir());
    QString path, name;
    for (int i = 1; ; ++i) {
        name = base.isEmpty() ? tr("Untitled %1").arg(i) : i == 1 ? base : QString("%1 %2").arg(base).arg(i);
        path = clean(draftsDir() + "/" + name + ".cells");
        if (!QFile::exists(path)) break;
    }
#ifdef CELLS_SHARING
    ShareStore::forget(path);  // of an old draft with this name
#endif
    const bool fresh = !wb;
    if (fresh) wb = std::make_unique<Workbook>();
    std::string why;
    if (!wb->create(ss(path), &why)) {
        QMessageBox::critical(this, tr("Cells"), tr("A new workbook could not be made in %1.\n%2").arg(QDir::toNativeSeparators(draftsDir()), qs(why)));
        return false;
    }
    if (fresh) wb->setLibrary(Library::load());
    attach(std::move(wb), path);
    return true;
}
bool MainWindow::isEmptyDraft() const {
#ifdef CELLS_SHARING
    if (share_) return false;
#endif
    if (!draft_ || !wb_ || wb_->order().size() != 1 || !wb_->scripts().empty()) return false;
    const Sheet* s = wb_->sheet(wb_->order().front());
    return s->used().r1 < 0 && !wb_->canUndo();
}
bool MainWindow::load(const QString& file, bool quiet) {
    const QString path = clean(file);
    auto wb = std::make_unique<Workbook>();
    wb->setScriptsAllowed(false);  // nothing in the file runs before it is checked
    wb->setLibrary(Library::load());
    std::string why;
    if (!wb->open(ss(path), &why)) {
        if (quiet && why.find("already open") != std::string::npos) return false;
        QMessageBox::warning(isVisible() ? this : nullptr, tr("Can't open this file"), tr("%1\n\n%2").arg(QFileInfo(path).fileName(), qs(why)));
        return false;
    }
    const QString old = isEmptyDraft() ? path_ : QString();
    std::swap(wb_, wb);
    const bool ok = wb_->scripts().empty() || approved();
    std::swap(wb_, wb);
    if (ok) wb->setScriptsAllowed(true);
    attach(std::move(wb), path);
    if (!old.isEmpty()) QFile::remove(old);
    if (!draft_) remember(path);
#ifdef CELLS_SHARING
    resumeSharing();
#endif
    return true;
}
bool MainWindow::saveTo(const QString& file) {
    const QString path = clean(file);
    if (samePath(path, path_)) return true;
    for (auto* w : windows) if (samePath(w->path_, path)) { QMessageBox::information(this, tr("Save as"), tr("That workbook is open in another window. Close it first, or choose another name.")); return false; }
    if (!commitEdit()) return false;
    std::string why;
#ifdef CELLS_SHARING
    ShareStore::forget(path);  // what was there before
    if (qobject_cast<ShareClient*>(share_.get())) {  // this one stays the copy that is kept the same
        if (!wb_->saveCopy(ss(path), &why)) { QMessageBox::warning(this, tr("Not saved"), qs(why)); return false; }
        say(tr("Saved a copy of your own. This window still shows the shared workbook"));
        return true;
    }
#endif
    if (!wb_->saveAs(ss(path), &why)) { QMessageBox::warning(this, tr("Not saved"), qs(why)); return false; }
    if (draft_) QFile::remove(path_);
#ifdef CELLS_SHARING
    if (auto* h = qobject_cast<ShareServer*>(share_.get())) h->moved(path);
#endif
    path_ = path;
    draft_ = false;
    remember(path);
    QStringList open;
    for (auto* w : windows) open << w->path_;
    saveSession(open);
    updateTitle();
    return true;
}
void MainWindow::updateTitle() { setWindowTitle(QFileInfo(path_).completeBaseName() + " - Cells"); setWindowFilePath(draft_ ? QString() : path_); }

void MainWindow::closeEvent(QCloseEvent* e) {
    if (!wb_) return;
    if (!leaveForm()) { quitting = false; e->ignore(); return; }
    if (viewTimer_->isActive()) saveView();
    viewPanel_->shut();
    faces_->leave();
    reports_->leave();
    if (box_) box_->finish();
    if (grid_->editing() && !commitEdit()) cancelEdit();
    if (!panel_->leaveDraft()) { quitting = false; e->ignore(); return; }
#ifdef CELLS_SHARING
    if (share_ && !share_->settle(2500)) if (auto* c = qobject_cast<ShareClient*>(share_.get())) {
        QMessageBox ask(QMessageBox::Warning, tr("Changes are not shared yet"), tr("Your last changes haven't reached the computer of %1.").arg(c->hostName()), QMessageBox::Discard | QMessageBox::Cancel, this);
        ask.setTextFormat(Qt::PlainText);
        ask.setInformativeText(tr("Close anyway and lose them?"));
        ask.setDefaultButton(QMessageBox::Cancel);
        if (ask.exec() != QMessageBox::Discard) { quitting = false; e->ignore(); return; }
    }
#endif
    std::string why;
    if (!wb_->flush(&why) &&
        QMessageBox::warning(this, tr("Changes are not saved"), tr("%1\n\nClose anyway and lose the unsaved changes?").arg(qs(why)), QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Discard) {
        quitting = false;
        e->ignore();
        return;
    }
    QSettings s;
    s.setValue("geometry", saveGeometry());
    s.setValue("size", size());
    const bool empty = isEmptyDraft();
    QStringList open;
    for (auto* w : windows) if ((w != this || windows.size() == 1) && !(w == this && empty)) open << w->path_;
    if (!quitting) saveSession(open);
    grid_->setWorkbook(nullptr);
    for (auto* x : {bar_, grid_->editor()}) x->setEngine(nullptr);
    panel_->setWorkbook(nullptr);
    ai_->setWorkbook(nullptr);
    faces_->setWorkbook(nullptr);
    reports_->setWorkbook(nullptr);
    sync_->setWorkbook(nullptr);
    saveTimer_->stop();
    statTimer_->stop();
#ifdef CELLS_SHARING
    if (shareDialog_) { shareDialog_->setSession(nullptr); shareDialog_->close(); }
    if (share_) share_->disconnect(this);
    share_.reset();
#endif
    wb_.reset();
    if (empty) QFile::remove(path_);
    windows.removeAll(this);
    e->accept();
}
void MainWindow::changeEvent(QEvent* e) {
    QMainWindow::changeEvent(e);
    if (e->type() == QEvent::ActivationChange && !isActiveWindow() && bar_) { bar_->hideHelp(); grid_->editor()->hideHelp(); }
}

// ---- menus and toolbar ----

QAction* MainWindow::act(const QString& ic, const QString& text, const QKeySequence& key, std::function<void()> fn) {
    auto* a = new QAction(text, this);
    if (!key.isEmpty()) {
        a->setShortcut(key);
        QString t = text;
        a->setToolTip(QString("%1 (%2)").arg(t.remove('&').remove("..."), key.toString(QKeySequence::NativeText)));
    }
    if (!ic.isEmpty()) icons_.push_back({a, ic});
    connect(a, &QAction::triggered, this, [fn] { fn(); });
    addAction(a);
    return a;
}
QToolButton* MainWindow::button(const QString& ic, const QString& tip, std::function<void()> fn, QMenu* menu) {
    auto* b = new QToolButton;
    b->setToolTip(tip);
    b->setAccessibleName(tip);
    b->setIconSize({18, 18});
    b->setFocusPolicy(Qt::TabFocus);
    icons_.push_back({b, ic});
    if (menu) { b->setMenu(menu); b->setPopupMode(fn ? QToolButton::MenuButtonPopup : QToolButton::InstantPopup); }
    if (fn) connect(b, &QToolButton::clicked, this, [fn] { fn(); });
    return b;
}
void MainWindow::setIcons() {
    for (auto& [o, n] : icons_) {
        if (auto* a = qobject_cast<QAction*>(o)) a->setIcon(icon(n));
        else static_cast<QToolButton*>(o)->setIcon(icon(n));
    }
}
// A button inside a menu doesn't close it, or the menus it opened from, by itself
static void closeMenus() {
    for (int i = 0; i < 8; ++i) if (auto* m = qobject_cast<QMenu*>(QApplication::activePopupWidget())) m->close(); else return;
}
QMenu* MainWindow::colorMenu(const QString& none, const int& now, std::function<void(int)> pick) {
    auto* m = new QMenu(this);
    auto* box = new QWidget;
    auto* g = new QGridLayout(box);
    g->setContentsMargins(6, 6, 6, 6);
    g->setSpacing(4);
    static const int colors[] = {0x000000, 0x434D57, 0x7A8590, 0xB7BFC7, 0xE4E8EC, 0xFFFFFF, 0xB3261E, 0xC05A00, 0x8A6D00, 0x1C6B3F, 0x0B6A80, 0x1F5FC4,
                                 0x8A3FA8, 0xB0286B, 0xF4C7C3, 0xFCE0C5, 0xFFF2CC, 0xD5EDDB, 0xD0ECF2, 0xD3E2FB, 0xEAD7F3, 0xF8D3E3, 0x5F3B1E, 0x14384A};
    int i = 0;
    for (int c : colors) {
        auto* b = new QToolButton;
        QPixmap px(20, 20);
        px.fill(QColor(QRgb(c)));
        QPainter p(&px);
        p.setPen(QColor(128, 128, 128, 120));
        p.drawRect(0, 0, 19, 19);
        p.end();
        b->setIcon(px);
        b->setIconSize({20, 20});
        b->setAccessibleName(QColor(QRgb(c)).name());
        b->setToolTip(QColor(QRgb(c)).name());
        b->setStyleSheet("padding: 3px;");
        connect(b, &QToolButton::clicked, m, [m, pick, c] {
            closeMenus();
            m->close();
            pick(c);
        });
        g->addWidget(b, i / 6, i % 6);
        ++i;
    }
    auto* w = new QWidgetAction(m);
    w->setDefaultWidget(box);
    m->addAction(none, this, [pick] { pick(-1); });
    m->addAction(w);
    m->addAction(tr("More colors..."), this, [this, &now, pick] {
        const QColor c = QColorDialog::getColor(QColor(QRgb(std::max(now, 0))), this);
        if (c.isValid()) pick(int(c.rgb() & 0xFFFFFF));
    });
    return m;
}

// ---- borders ----

namespace {
struct Preset { const char *icon, *name; };
// In the order of Excel's menu
constexpr Preset kPresets[] = {{"bbottom", QT_TRANSLATE_NOOP("MainWindow", "Bottom border")}, {"btop", QT_TRANSLATE_NOOP("MainWindow", "Top border")}, {"bleft", QT_TRANSLATE_NOOP("MainWindow", "Left border")}, {"bright", QT_TRANSLATE_NOOP("MainWindow", "Right border")},
    {"bnone", QT_TRANSLATE_NOOP("MainWindow", "No border")}, {"ball", QT_TRANSLATE_NOOP("MainWindow", "All borders")}, {"boutside", QT_TRANSLATE_NOOP("MainWindow", "Outside borders")}, {"bthick", QT_TRANSLATE_NOOP("MainWindow", "Thick outside borders")},
    {"bdouble", QT_TRANSLATE_NOOP("MainWindow", "Bottom double border")}, {"bthickbottom", QT_TRANSLATE_NOOP("MainWindow", "Thick bottom border")}, {"btopbottom", QT_TRANSLATE_NOOP("MainWindow", "Top and bottom border")},
    {"btopthick", QT_TRANSLATE_NOOP("MainWindow", "Top and thick bottom border")}, {"btopdouble", QT_TRANSLATE_NOOP("MainWindow", "Top and double bottom border")}};
BorderChange presetChange(int i, const Line& pen) {
    const Line thick{LineKind::Thick, pen.color}, twice{LineKind::Double, pen.color};
    BorderChange c;
    switch (i) {
        case 0: c.bottom = pen; break;
        case 1: c.top = pen; break;
        case 2: c.left = pen; break;
        case 3: c.right = pen; break;
        case 4: return BorderChange::none();
        case 5: return BorderChange::all(pen);
        case 6: return BorderChange::outside(pen);
        case 7: return BorderChange::outside(thick);
        case 8: c.bottom = twice; break;
        case 9: c.bottom = thick; break;
        case 10: c.top = c.bottom = pen; break;
        case 11: c.top = pen; c.bottom = thick; break;
        case 12: c.top = pen; c.bottom = twice; break;
    }
    return c;
}
}  // namespace

QMenu* MainWindow::borderMenu() {
    auto* m = new PictureMenu(tr("Bo&rders"), this);
    m->setObjectName("borderMenu");
    std::vector<QAction*> presets;
    for (int i = 0; i < int(std::size(kPresets)); ++i) {
        if (i == 4 || i == 8) m->addSeparator();
        auto* a = m->addAction(tr(kPresets[i].name), this, [this, i] { drawPreset(i); });
        presets.push_back(a);
        // Excel's keys. The second one is for keyboards where Shift has already turned the key into its other sign
        if (i == 6) a->setShortcuts({QKeySequence("Ctrl+Shift+7"), QKeySequence("Ctrl+Shift+&"), QKeySequence("Ctrl+&")});
        if (i == 4) a->setShortcuts({QKeySequence("Ctrl+Shift+-"), QKeySequence("Ctrl+Shift+_"), QKeySequence("Ctrl+_")});
        if (i == 4 || i == 6) addAction(a);
    }
    m->addSeparator();
    static const std::pair<const char*, const char*> pens[] = {{"pencil", QT_TR_NOOP("Draw border")}, {"pencilgrid", QT_TR_NOOP("Draw border grid")}, {"eraser", QT_TR_NOOP("Erase border")}};
    for (int i = 0; i < 3; ++i) {
        auto* a = m->addAction(tr(pens[i].second), this, [this, i] { setPencil(grid_->pencil() == i + 1 ? 0 : i + 1); });
        a->setCheckable(true);
        icons_.push_back({a, pens[i].first});
        pencils_[i] = a;
    }
    // As in Excel, choosing how lines look also starts drawing them. A preset uses the choice too
    auto draw = [this] { setPencil(grid_->pencil() == GridView::DrawGrid ? GridView::DrawGrid : GridView::DrawBox); };
    auto* cm = colorMenu(tr("Automatic"), pen_.color, [this, draw](int c) { pen_.color = c; draw(); });
    cm->setTitle(tr("Line color"));
    icons_.push_back({m->addMenu(cm), "tcolor"});
    auto* sm = m->addMenu(tr("Line style"));
    sm->setObjectName("lineStyles");
    icons_.push_back({sm->menuAction(), "linestyle"});
    auto* box = new QWidget;
    auto* v = new QVBoxLayout(box);
    v->setContentsMargins(4, 4, 4, 4);
    v->setSpacing(1);
    std::vector<LineButton*> kinds;
    using K = LineKind;
    for (K k : {K::Thin, K::Hair, K::Dotted, K::Dashed, K::DashDot, K::DashDotDot, K::Double, K::Medium, K::MediumDashed, K::MediumDashDot, K::MediumDashDotDot, K::SlantDashDot, K::Thick}) {
        auto* b = new LineButton(k);
        connect(b, &QAbstractButton::clicked, this, [this, k, m, sm, draw] { closeMenus(); sm->close(); pen_.kind = k; draw(); });
        v->addWidget(b);
        kinds.push_back(b);
    }
    auto* w = new QWidgetAction(sm);
    w->setDefaultWidget(box);
    sm->addAction(w);
    connect(sm, &QMenu::aboutToShow, this, [this, kinds] { for (auto* b : kinds) { b->setChecked(b->kind() == pen_.kind); b->setColor(pen_.color); } });
    m->addSeparator();
    m->addAction(act("border", tr("More borders..."), {}, [this] { borderDialog(); }));
    // The menu draws its own pictures. They show what each choice does, with the line style and color chosen now
    for (auto* a : m->actions()) a->setIconVisibleInMenu(false);
    connect(m, &QMenu::aboutToShow, this, [this, presets] { for (int i = 0; i < int(presets.size()); ++i) presets[i]->setIcon(borderPicture(presetChange(i, pen_), devicePixelRatioF())); });
    return m;
}
// The selected cells, as blocks of the rows that show. Whole columns stay whole.
std::vector<Range> MainWindow::borderBlock() const {
    const Range all = grid_->selection();
    if (all.r0 == 0 && all.r1 == kMaxRows - 1) return {all};
    return grid_->pieces(false);
}
void MainWindow::drawPreset(int i) {
    setPencil(0);
    lastBorder_ = i;
    borderButton_->setToolTip(tr(kPresets[i].name));
    borderButton_->setAccessibleName(tr(kPresets[i].name));
    for (auto& [o, n] : icons_) if (o == borderButton_) n = kPresets[i].icon;
    borderButton_->setIcon(icon(kPresets[i].icon));
    change([&] { wb_->setBorders(grid_->sheet(), borderBlock(), presetChange(i, pen_)); }, true);
}
void MainWindow::setPencil(int mode) {
    if (mode && !commitEdit()) return;
    const bool was = grid_->pencil() != GridView::NoPencil;
    grid_->setPencil(GridView::Pencil(mode));
    for (int i = 0; i < 3; ++i) pencils_[i]->setChecked(mode == i + 1);
    if (mode) { say(mode == GridView::Erase ? tr("Click a line or drag over cells to erase borders. Press Esc to stop.") : tr("Drag along an edge or over cells to draw borders. Press Esc to stop.")); grid_->setFocus(); }
    else if (was) say({});
}
void MainWindow::linesDrawn(const std::vector<Range>& block, int side) {
    const auto mode = grid_->pencil();
    const Line l = mode == GridView::Erase ? Line{} : pen_;
    change([&] {
        const int id = grid_->sheet();
        if (side < 0) wb_->setBorders(id, block, mode == GridView::Erase ? BorderChange::none() : mode == GridView::DrawGrid ? BorderChange::all(l) : BorderChange::outside(l));
        else for (auto& g : block) {
            BorderChange c;
            (side == Top ? c.top : side == Right ? c.right : side == Bottom ? c.bottom : c.left) = l;
            wb_->setBorders(id, {g}, c);
        }
    }, true);
    setPencil(mode);  // still on, and says so
}
void MainWindow::borderDialog() {
    if (!commitEdit()) return;
    setPencil(0);
    const auto block = borderBlock();
    if (block.empty()) return;
    BorderDialog d(this, wb_->bordersOf(grid_->sheet(), block), block.size() > 1 || block[0].r1 > block[0].r0, block[0].c1 > block[0].c0, pen_);
    if (d.exec() != QDialog::Accepted) return;
    if (d.pen()) pen_ = d.pen();
    if (const auto c = d.change(); !c.empty()) change([&] { wb_->setBorders(grid_->sheet(), block, c); }, true);
}

void MainWindow::buildMenus() {
    auto text = [this](const char* slot) {  // Copy and paste act on a text box when one has the focus
        QWidget* f = QApplication::focusWidget();
        if (!f || f == grid_ || !(qobject_cast<QLineEdit*>(f) || qobject_cast<QPlainTextEdit*>(f) || qobject_cast<QTextEdit*>(f))) return false;
        QMetaObject::invokeMethod(f, slot);
        return true;
    };
    auto* file = menuBar()->addMenu(tr("&File"));
    file->addAction(act("", tr("&New workbook"), QKeySequence::New, [] { newWorkbook(); }));
    file->addAction(act("", tr("&Open..."), QKeySequence::Open, [this] { openDialog(); }));
    file->addAction(act("", tr("&Import Excel workbook..."), {}, [this] { importDialog(); }));
    auto* recent = file->addMenu(tr("Open &recent"));
    connect(recent, &QMenu::aboutToShow, this, [this, recent] { recentMenu(recent); });
    recent->addAction("");
    file->addSeparator();
    file->addAction(act("", tr("Save &as..."), QKeySequence("Ctrl+Shift+S"), [this] { saveAsDialog(); }));
    file->addAction(act("", tr("Save a &copy..."), {}, [this] {
        if (!commitEdit()) return;
        const QString p = QFileDialog::getSaveFileName(this, tr("Save a copy"), folderNow() + "/" + tr("%1 copy").arg(QFileInfo(path_).completeBaseName()) + ".cells", tr("Cells workbook (*.cells)"));
        std::string why;
        if (p.isEmpty()) return;
        if (samePath(clean(p), path_)) { QMessageBox::information(this, tr("Save a copy"), tr("Choose a different name for the copy.")); return; }
        if (wb_->saveCopy(ss(p.endsWith(".cells") ? p : p + ".cells"), &why)) say(tr("Copy saved"));
        else QMessageBox::warning(this, tr("Not saved"), qs(why));
    }));
#ifdef CELLS_SHARING
    file->addSeparator();
    file->addAction(act("", tr("S&hare..."), {}, [this] { if (commitEdit()) shareDialog(); }));
    file->addAction(act("", tr("&Join a shared workbook..."), {}, [this] { if (commitEdit()) joinDialog(); }));
#endif
    file->addSeparator();
    auto* who = act("", tr("&Profile..."), {}, [this] { profileDialog(); });
    who->setMenuRole(QAction::NoRole);
    file->addAction(who);
    auto* prefs = act("", tr("Pr&eferences..."), QKeySequence("Ctrl+,"), [this] { preferences(); });
    prefs->setMenuRole(QAction::PreferencesRole);
    file->addAction(prefs);
    // Saving is automatic; Ctrl+S gives a new workbook its name, or says that everything is saved
    addAction(act("", tr("Save"), QKeySequence::Save, [this] {
        if (!commitEdit()) return;
        if (draft_) saveAsDialog();
        else if (std::string why; wb_->flush(&why)) say(tr("Everything is saved")); else showSaveState();
    }));
    file->addSeparator();
    file->addAction(act("", tr("&Close window"), QKeySequence::Close, [this] { close(); }));
    auto* quit = act("", tr("&Quit"), QKeySequence("Ctrl+Q"), [] { quitAll(); });
    quit->setMenuRole(QAction::QuitRole);
    file->addAction(quit);

    auto* edit = menuBar()->addMenu(tr("&Edit"));
    edit->addAction(undo_ = act("undo", tr("&Undo"), QKeySequence("Ctrl+Z"), [=, this] { if (!text("undo")) undo(false); }));
    edit->addAction(redo_ = act("redo", tr("&Redo"), QKeySequence("Ctrl+Y"), [=, this] { if (!text("redo")) undo(true); }));
    redo_->setShortcuts({QKeySequence("Ctrl+Y"), QKeySequence("Ctrl+Shift+Z")});
    edit->addSeparator();
    edit->addAction(act("", tr("Cu&t"), QKeySequence::Cut, [=, this] { if (!text("cut") && inSheets()) copy(true); }));
    edit->addAction(act("", tr("&Copy"), QKeySequence::Copy, [=, this] { if (!text("copy") && inSheets()) copy(false); }));
    edit->addAction(act("", tr("&Paste"), QKeySequence::Paste, [=, this] { if (!text("paste") && inSheets()) paste(false); }));
    edit->addAction(act("", tr("Paste &values only"), QKeySequence("Ctrl+Shift+V"), [=, this] { if (!text("paste") && inSheets()) paste(true); }));
    edit->addSeparator();
    edit->addAction(act("", tr("Fill &down"), QKeySequence("Ctrl+D"), [this] { fillAlong(true); }));
    edit->addAction(act("", tr("Fill r&ight"), QKeySequence("Ctrl+R"), [this] { fillAlong(false); }));
    edit->addAction(act("", tr("C&lear contents"), {}, [this] { change([this] { for (auto& p : grid_->pieces()) wb_->clear(grid_->sheet(), p); }); }));
    edit->addAction(act("", tr("Clear &formatting"), {}, [this] { style([](Style& s) { s = {}; }); }));
    edit->addSeparator();
    edit->addAction(act("", tr("Select &all"), QKeySequence::SelectAll, [=, this] { if (!text("selectAll") && inSheets()) grid_->selectRange({0, 0, kMaxRows - 1, kMaxCols - 1}, grid_->row(), grid_->col()); }));
    edit->addAction(act("find", tr("Fi&nd and replace..."), QKeySequence::Find, [this] { if (form_ || inReports()) return; if (inInterfaces()) faces_->findText(); else findDialog(); }));

    auto* view = menuBar()->addMenu(tr("&View"));
    panelAct_ = act("fx", tr("&Functions panel"), QKeySequence("Ctrl+Shift+F"), [this] { showPanel(panelAct_->isChecked()); saveView(); });
    panelAct_->setCheckable(true);
    view->addAction(panelAct_);
    aiAct_ = act("chat", tr("&Assistant"), QKeySequence("Ctrl+Shift+A"), [this] { showAssistant(aiAct_->isChecked()); saveView(); });
    aiAct_->setCheckable(true);
    view->addAction(aiAct_);
    view->addSeparator();
    view->addAction(act("", tr("Zoom &in"), QKeySequence("Ctrl++"), [this] { setZoom(grid_->zoom() + 0.1); }));
    actions().last()->setShortcuts({QKeySequence("Ctrl++"), QKeySequence("Ctrl+=")});
    view->addAction(act("", tr("Zoom &out"), QKeySequence("Ctrl+-"), [this] { setZoom(grid_->zoom() - 0.1); }));
    view->addAction(act("", tr("Act&ual size"), QKeySequence("Ctrl+0"), [this] { setZoom(1); }));
    view->addSeparator();
    auto* look = view->addMenu(tr("&Appearance"));
    auto* group = new QActionGroup(this);
    int mode = 0;
    for (auto& n : {tr("Same as the system"), tr("Light"), tr("Dark")}) {
        auto* a = look->addAction(n);
        a->setCheckable(true);
        group->addAction(a);
        connect(a, &QAction::triggered, this, [this, mode] { applyTheme(mode); saveView(); });
        connect(look, &QMenu::aboutToShow, a, [a, mode] { a->setChecked(theme_ == mode); });
        ++mode;
    }

    auto* ins = menuBar()->addMenu(tr("&Insert"));
    ins->addAction(act("", tr("&Rows above"), {}, [this] { lines(true, true); }));
    ins->addAction(act("", tr("Rows &below"), {}, [this] { lines(true, true, true); }));
    ins->addAction(act("", tr("&Columns to the left"), {}, [this] { lines(false, true); }));
    ins->addAction(act("", tr("Row &history columns"), {}, [this] {
        if (!commitEdit()) return;
        const int id = grid_->sheet(), n = int(wb_->sheet(id)->colType.size());
        change([&] { wb_->addRowColumns(id); });
        if (int(wb_->sheet(id)->colType.size()) == n) { say(tr("This sheet already has Created, Created By, Last Modified and Modified By")); return; }
        grid_->select(grid_->row(), wb_->sheet(id)->colType.rbegin()->first);
        say(tr("Added the columns that Cells fills in, after the others"));
    }));
    ins->addAction(act("", tr("&Sheet"), QKeySequence("Shift+F11"), [this] { int id = 0; change([&] { id = wb_->addSheet(); }); goToSheet(id); }));
    ins->addSeparator();
    ins->addAction(act("", tr("&Function..."), QKeySequence("Shift+F3"), [this] { functionList(); }));
    ins->addAction(act("", tr("&New custom function"), {}, [this] { showPanel(true); panel_->newFunction(); }));

    auto* fmt = menuBar()->addMenu(tr("F&ormat"));
    formatMenu_ = fmt;
    auto toggle = [this](const char* ic, const QString& t, const char* key, bool Style::*m) {
        auto* a = act(ic, t, QKeySequence(key), {});
        a->disconnect();
        a->setCheckable(true);
        connect(a, &QAction::triggered, this, [this, m, a] {
            const bool on = !(wb_->styleAt(grid_->sheet(), grid_->row(), grid_->col()).*m);
            style([=](Style& s) { s.*m = on; }, m == &Style::wrap);
            a->setChecked(on);
        });
        return a;
    };
    fmt->addAction(bold_ = toggle("bold", tr("&Bold"), "Ctrl+B", &Style::bold));
    fmt->addAction(italic_ = toggle("italic", tr("&Italic"), "Ctrl+I", &Style::italic));
    fmt->addAction(under_ = toggle("under", tr("&Underline"), "Ctrl+U", &Style::underline));
    fmt->addAction(strike_ = toggle("strike", tr("&Strikethrough"), "Ctrl+Shift+X", &Style::strike));
    fmt->addAction(wrap_ = toggle("wrap", tr("&Wrap text"), "", &Style::wrap));
    fmt->addSeparator();
    fmt->addAction(act("", tr("Column &title"), {}, [this] { if (commitEdit()) grid_->editTitle(grid_->col()); }));
    fmt->addAction(act("", tr("&Use this row as column titles"), {}, [this] { if (commitEdit()) useAsTitles(grid_->row()); }));
    fmt->addAction(act("", tr("Column t&ype..."), {}, [this] { editColumn(grid_->col()); }));
    fmt->addAction(act("", tr("Column descr&iption..."), {}, [this] { editColumn(grid_->col(), true); }));
    auto* nf = fmt->addMenu(tr("&Number format"));
    for (auto& [n, f] : kFormats) nf->addAction(tr(n), this, [this, f = f] { numberStyle(f, 0); });
    fmt->addSeparator();
    fmt->addAction(act("", tr("Fit &row heights"), {}, [this] { const auto all = grid_->pieces(); change([&] { for (auto& g : all) grid_->autoFit(true, g.r0, g.r1); }); }));
    fmt->addAction(act("", tr("Fit &column widths"), {}, [this] { const Range g = grid_->trimmed(); change([&] { grid_->autoFit(false, g.c0, g.c1); }); }));

    auto* data = menuBar()->addMenu(tr("&Data"));
    data->addAction(act("", tr("Move rows into order, &A to Z"), {}, [this] { sort(true); }));
    data->addAction(act("", tr("Move rows into order, &Z to A"), {}, [this] { sort(false); }));
    data->addSeparator();
    data->addAction(act("sort", tr("Sor&t by..."), {}, [this] { showViewPanel(ViewPanel::Sort); }));
    data->addAction(act("filter", tr("&Filter..."), QKeySequence("Ctrl+Shift+L"), [this] { showViewPanel(0); }));
    data->addAction(act("group", tr("&Group by..."), {}, [this] { showViewPanel(1); }));
    auto* open = act("", tr("&Open all groups"), {}, [this] { grid_->openGroups(true); });
    auto* close = act("", tr("&Close all groups"), {}, [this] { grid_->openGroups(false); });
    auto* noFilter = act("", tr("Clear f&ilter"), {}, [this] { clearRules(true, false); });
    auto* noSort = act("", tr("Clea&r sort"), {}, [this] { clearRules(false, false, true); });
    auto* noGroups = act("", tr("Clear gro&uping"), {}, [this] { clearRules(false, true); });
    auto* sums = act("", tr("Summary ro&ws"), {}, [this] { if (const Sheet* s = wb_->sheet(grid_->sheet())) setSummaryRows(!s->view.summaryRow); });
    sums->setObjectName("summaryRows");
    data->addActions({open, close, sums, noSort, noFilter, noGroups});
#ifdef CELLS_SHARING
    viewForAll_ = act("", tr("Use this sort, filter and grouping for &everyone"), {}, [this] {
        if (!commitEdit() || !share_) return;
        if (!share_->edits()) { say(whyNot()); return; }
        share_->sendView(grid_->sheet());
        say(tr("Everyone in this workbook has this sort, filter and grouping now"));
    });
    viewForAll_->setObjectName("viewForAll");
    viewForAll_->setVisible(false);
    data->addAction(viewForAll_);
#endif
    connect(data, &QMenu::aboutToShow, this, [=, this] {
        const Sheet* s = wb_ ? wb_->sheet(grid_->sheet()) : nullptr;
        const bool g = s && !s->view.groupBy.empty(), f = s && !(s->view.conditions.empty() && s->view.sets.empty());
        open->setEnabled(g); close->setEnabled(g); sums->setEnabled(g); sums->setCheckable(true); sums->setChecked(s && s->view.summaryRow); noGroups->setEnabled(g); noFilter->setEnabled(f); noSort->setEnabled(s && !s->view.sortBy.empty());
    });
    connect(data, &QMenu::aboutToHide, this, [=] { for (auto* a : {open, close, sums, noSort, noFilter, noGroups}) a->setEnabled(true); });
    data->addSeparator();
    auto* source = act("", tr("S&ync with an Excel file..."), {}, [this] { syncDialog(); });
    source->setObjectName("syncMenu");
    auto* again = act("", tr("Sync &now"), {}, [this] { syncNow(); });
    data->addActions({source, again});
    connect(data, &QMenu::aboutToShow, this, [=, this] {
        const Sheet* s = wb_ ? wb_->sheet(grid_->sheet()) : nullptr;
        source->setText(s && s->sync.on() ? tr("S&ync settings...") : tr("S&ync with an Excel file..."));
        again->setEnabled(s && s->sync.on());
    });
    connect(data, &QMenu::aboutToHide, this, [=] { again->setEnabled(true); });
    data->addSeparator();
    auto* key = act("klock", tr("Unloc&k encrypted columns..."), {}, [this] { toggleLock(); });
    key->setObjectName("lockColumns");
    auto* password = act("", tr("Change encryption &password..."), {}, [this] { if (commitEdit() && mayEdit() && wb_->encrypts()) { PasswordDialog d(this, wb_.get(), true); if (d.exec() == QDialog::Accepted) say(tr("The password is changed")); } });
    password->setObjectName("changePassword");
    data->addActions({key, password});
    connect(data, &QMenu::aboutToShow, this, [=, this] {
        const bool any = wb_ && wb_->encrypts();
        key->setText(any && !wb_->locked() ? tr("Loc&k encrypted columns") : tr("Unloc&k encrypted columns..."));
        key->setEnabled(any);
        password->setEnabled(any);
    });
    connect(data, &QMenu::aboutToHide, this, [=] { key->setEnabled(true); password->setEnabled(true); });
    data->addSeparator();
    data->addAction(act("", tr("&Recalculate everything"), QKeySequence("F9"), [this] { if (commitEdit()) { wb_->engine().newRound(); wb_->recalcAll(); refresh(); } }));

    auto* forms = menuBar()->addMenu(tr("For&ms"));
    forms->setObjectName("formsMenu");
    forms->addAction(act("", tr("&Fill in a form..."), QKeySequence("Ctrl+Shift+M"), [this] { openForm(); }));
    forms->addAction(act("", tr("&Edit form..."), {}, [this] { openForm(true); }));

    auto* faces = menuBar()->addMenu(tr("Inter&faces"));
    faces->setObjectName("interfacesMenu");
    connect(faces, &QMenu::aboutToShow, this, [this, faces] { interfacesMenu(faces); });
    faces->addAction("");

    auto* reports = menuBar()->addMenu(tr("Repo&rts"));
    reports->setObjectName("reportsMenu");
    connect(reports, &QMenu::aboutToShow, this, [this, reports] { reportsMenu(reports); });
    reports->addAction("");

    auto* tools = menuBar()->addMenu(tr("&Tools"));
    tools->addAction(panelAct_);
    tools->addAction(act("", tr("Open my function &library folder"), {}, [] {
        QDir().mkpath(Library::dir());
        QMessageBox::information(nullptr, tr("Function library"), tr("Your functions are .js files in this folder:\n%1").arg(QDir::toNativeSeparators(Library::dir())));
    }));
    auto* help = menuBar()->addMenu(tr("&Help"));
    help->addAction(act("", tr("&All functions"), QKeySequence("F1"), [this] { functionList(); }));
    auto* about = act("", tr("A&bout Cells"), {}, [this] {
        QMessageBox::about(this, tr("About Cells"), tr("<b>Cells %1</b><p>A free, open source spreadsheet.</p><p>Built with Qt %2, SQLite and QuickJS-ng.</p>").arg(qApp->applicationVersion(), qVersion()));
    });
    about->setMenuRole(QAction::AboutRole);
    help->addAction(about);

    std::function<void(QMenu*)> take = [&](QMenu* m) {
        sheetActs_.push_back(m->menuAction());
        for (auto* a : m->actions()) if (a->menu()) take(a->menu()); else if (!a->isSeparator()) sheetActs_.push_back(a);
    };
    for (auto* m : {ins, fmt, data, forms}) take(m);
    const auto e = edit->actions();
    for (auto* a : e) if (const QString t = a->text(); t == tr("Fill &down") || t == tr("Fill r&ight") || t == tr("C&lear contents") || t == tr("Clear &formatting")) sheetActs_.push_back(a);
}

void MainWindow::buildToolbar() {
    auto* t = new QToolBar(tr("Toolbar"));
    t->setMovable(false);
    t->setIconSize({18, 18});
    t->setContextMenuPolicy(Qt::PreventContextMenu);
    setContextMenuPolicy(Qt::NoContextMenu);
    addToolBar(t);
    t->addAction(undo_);
    t->addAction(redo_);
    paint_ = act("paint", tr("Copy formatting to other cells"), {}, [this] {
        setPencil(0);
        if (painter_) painter_.reset(); else painter_ = Painter{grid_->sheet(), grid_->trimmed(), grid_->arranged() ? grid_->pickedRows() : std::vector<int>()};
        paint_->setChecked(painter_.has_value());
        if (painter_) say(tr("Now select the cells to format"));
    });
    paint_->setCheckable(true);
    t->addAction(paint_);
    t->addSeparator();
    font_ = new QFontComboBox;
    font_->setFixedWidth(132);
    font_->setAccessibleName(tr("Font"));
    font_->setToolTip(tr("Font"));
    font_->setFocusPolicy(Qt::ClickFocus);
    connect(font_, &QComboBox::activated, this, [this] { const std::string f = ss(font_->currentFont().family()); style([=](Style& s) { s.font = f; }, true); grid_->setFocus(); });
    t->addWidget(font_);
    size_ = new QComboBox;
    size_->setEditable(true);
    size_->setInsertPolicy(QComboBox::NoInsert);
    size_->setFixedWidth(58);
    size_->setAccessibleName(tr("Font size"));
    size_->setToolTip(tr("Font size"));
    for (int s : {8, 9, 10, 11, 12, 14, 16, 18, 20, 24, 28, 36, 48, 72}) size_->addItem(QString::number(s));
    connect(size_, &QComboBox::activated, this, [this] {
        const int n = size_->currentText().toInt();
        if (n >= 4 && n <= 200) style([=](Style& s) { s.size = n; }, true);
        showSelection();
        grid_->setFocus();
    });
    connect(size_->lineEdit(), &QLineEdit::returnPressed, this, [this] { emit size_->activated(size_->currentIndex()); });
    t->addWidget(size_);
    t->addSeparator();
    for (auto* a : {bold_, italic_, under_, strike_}) t->addAction(a);
    t->addSeparator();
    t->addWidget(button("tcolor", tr("Text color"), [this] { const int c = textColor_; style([=](Style& s) { s.color = c; }); }, colorMenu(tr("Automatic"), textColor_, [this](int c) { if (c >= 0) textColor_ = c; style([=](Style& s) { s.color = c; }); })));
    t->addWidget(button("fill", tr("Fill color"), [this] { const int c = fillColor_; style([=](Style& s) { s.fill = c; }); }, colorMenu(tr("No fill"), fillColor_, [this](int c) { if (c >= 0) fillColor_ = c; style([=](Style& s) { s.fill = c; }); })));
    t->addWidget(borderButton_ = button("bbottom", tr("Bottom border"), [this] { drawPreset(lastBorder_); }, borderMenu()));
    formatMenu_->insertMenu(formatMenu_->actions().at(formatMenu_->actions().indexOf(wrap_) + 1), borderButton_->menu());
    int k = 0;
    t->addSeparator();
    auto* am = new QMenu(this);
    k = 0;
    for (auto& n : {tr("Automatic"), tr("Left"), tr("Center"), tr("Right")}) { am->addAction(n, this, [this, k] { style([=](Style& s) { s.align = k; }); }); ++k; }
    t->addWidget(align_ = button("left", tr("Align"), {}, am));
    auto* vm = new QMenu(this);
    k = 0;
    for (auto& n : {tr("Middle"), tr("Top"), tr("Bottom")}) { vm->addAction(n, this, [this, k] { style([=](Style& s) { s.valign = k; }); }); ++k; }
    t->addWidget(valign_ = button("mid", tr("Align up and down"), {}, vm));
    t->addAction(wrap_);
    t->addSeparator();
    format_ = new QComboBox;
    format_->setFixedWidth(116);
    format_->setAccessibleName(tr("Number format"));
    format_->setToolTip(tr("Number format"));
    for (auto& [n, f] : kFormats) format_->addItem(tr(n), QString(f));
    format_->addItem(tr("Custom..."), "custom");
    connect(format_, &QComboBox::activated, this, [this](int i) {
        QString f = format_->itemData(i).toString();
        if (f == "custom") {
            bool ok = false;
            f = QInputDialog::getText(this, tr("Number format"), tr("Format, such as #,##0.0 or yyyy-mm-dd:"), QLineEdit::Normal, qs(wb_->styleAt(grid_->sheet(), grid_->row(), grid_->col()).format), &ok);
            if (!ok) { showSelection(); return; }
        }
        numberStyle(ss(f), 0);
        grid_->setFocus();
    });
    t->addWidget(format_);
    auto word = [&](const QString& w, const QString& tip, std::function<void()> fn) {
        auto* b = new QToolButton;
        b->setText(w);
        b->setToolTip(tip);
        b->setAccessibleName(tip);
        b->setFocusPolicy(Qt::TabFocus);
        QFont f = b->font();
        f.setBold(true);
        b->setFont(f);
        connect(b, &QToolButton::clicked, this, [fn] { fn(); });
        t->addWidget(b);
    };
    word("%", tr("Percent"), [this] { numberStyle("0%", 0); });
    word(".0", tr("Fewer decimals"), [this] { numberStyle({}, -1); });
    word(".00", tr("More decimals"), [this] { numberStyle({}, 1); });
    t->addSeparator();
    auto* fm = new QMenu(this);
    fm->addAction(tr("Above and left of this cell"), this, [this] { change([this] { wb_->setFreeze(grid_->sheet(), grid_->row(), grid_->col()); }); });
    fm->addAction(tr("Top row"), this, [this] { change([this] { wb_->setFreeze(grid_->sheet(), 1, 0); }); });
    fm->addAction(tr("First column"), this, [this] { change([this] { wb_->setFreeze(grid_->sheet(), 0, 1); }); });
    fm->addAction(tr("Unfreeze"), this, [this] { change([this] { wb_->setFreeze(grid_->sheet(), 0, 0); }); });
    t->addWidget(freeze_ = button("freeze", tr("Keep rows and columns in view"), {}, fm));
    fm->setTitle(tr("&Keep in view"));
    menuBar()->actions().at(2)->menu()->insertMenu(menuBar()->actions().at(2)->menu()->actions().at(1), fm);
    auto* sm = new QMenu(this);
    sm->addAction(tr("A to Z, or smallest first"), this, [this] { sort(true); });
    sm->addAction(tr("Z to A, or largest first"), this, [this] { sort(false); });
    t->addWidget(button("sort", tr("Move the rows into order, A to Z or Z to A"), {}, sm));
    t->addWidget(button("find", tr("Find and replace (Ctrl+F)"), [this] { findDialog(); }));
    auto* fb = new QToolButton;
    fb->setDefaultAction(panelAct_);
    fb->setText(tr("Functions"));
    panelAct_->setIconText(tr("Functions"));
    fb->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    fb->setFocusPolicy(Qt::TabFocus);
    t->addSeparator();
    t->addWidget(fb);
    auto* ab = new QToolButton;
    ab->setDefaultAction(aiAct_);
    ab->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    ab->setFocusPolicy(Qt::TabFocus);
    t->addWidget(ab);
}

// ---- changes ----

bool MainWindow::change(const std::function<void()>& fn, bool keepClip) {
    if (!commitEdit()) return false;
    refused_ = false;
    wb_->begin();
    fn();
    wb_->commit();
    if (!keepClip && clip_) { clip_.reset(); grid_->setMarch(0, {}); }
    grid_->release();
    refresh();
    return !refused_;
}
void MainWindow::fillAlong(bool down) {
    if (!commitEdit()) return;
    Range g = grid_->trimmed();
    if (wb_->locked()) for (int c = g.c0; c <= g.c1; ++c) if (!readyToWrite(this, wb_.get(), grid_->sheet(), c)) return;
    std::vector<int> rows;
    if (grid_->arranged()) { rows = grid_->pickedRows(); if (rows.empty()) return; g.r0 = 0; g.r1 = int(rows.size()) - 1; }
    Range a = g;
    if (down) a.r1 = a.r0; else a.c1 = a.c0;
    if (!(a == g)) change([&] { wb_->fill(grid_->sheet(), a, g, rows); });
}
void MainWindow::style(const StyleFn& fn, bool fitRows) {
    change([&] {
        // Whole columns take the style themselves. Otherwise only rows that show do
        const Range all = grid_->selection();
        if (all.r0 == 0 && all.r1 == kMaxRows - 1) wb_->restyle(grid_->sheet(), all, fn);
        else for (auto& p : grid_->pieces(false)) wb_->restyle(grid_->sheet(), p, fn);
        const Range g = grid_->trimmed();
        if (fitRows && g.r1 - g.r0 < 5000) for (auto& p : grid_->pieces()) grid_->autoFit(true, p.r0, p.r1, true);
    }, true);
}
void MainWindow::numberStyle(const std::string& format, int decimals) {
    const int id = grid_->sheet(), c = grid_->col();
    const ColumnType* now = wb_->typeAt(id, grid_->row(), c);
    if (!now || !now->numeric()) { style([=](Style& s) { s.format = decimals ? changeDecimals(s.format, decimals) : format; }); return; }
    if (!commitEdit()) return;
    // The column's type says how its numbers look
    ColumnType t = *now;
    NumberLook l = t.look();
    l.decimals = std::clamp(l.decimals + decimals, 0, 10);
    t.setLook(l);
    if (!(t == *now)) { change([&] { wb_->setColumnType(id, c, t); }); return; }
    showSelection();
    say(tr("Column %1 is a %2 column. Right-click its header and choose Column type to change how it looks").arg(qs(columnLabel(*wb_, id, c)), kindTitle(t.kind).toLower()));
}
void MainWindow::undo(bool redo) {
    if (form_ && !form_->designing()) { say(tr("Close the form first to undo or redo a change to the sheet")); return; }
    if (form_) form_->flush(); else if (inInterfaces()) faces_->flush(); else if (inReports()) reports_->flush();
    if (!commitEdit()) return;
    const Interfaces faces = wb_->interfaces();
    const Reports reports = wb_->reports();
    auto allForms = [this] { std::map<int, std::vector<Form>> o; for (int s : wb_->order()) if (!wb_->sheet(s)->forms.empty()) o[s] = wb_->sheet(s)->forms; return o; };
    auto columns = [this] { const Sheet* s = wb_->sheet(grid_->sheet()); return s ? std::tuple(s->colTitle, s->colType, s->used().c1, s->id) : std::tuple(std::map<int, std::string>(), std::map<int, ColumnType>(), -1, 0); };
    const auto forms = allForms();
    const auto had = columns();
    const uint64_t last = wb_->lastChange();
    const bool ok = wb_->scriptsAllowed();
    const auto scripts = wb_->scripts();
    const int id = redo ? wb_->redo() : wb_->undo();
    if (form_ && forms == allForms()) {  // nobody would see what changed
        if (wb_->lastChange() != last) redo ? wb_->undo() : wb_->redo();
        form_->sync();
        say(tr("Close the form first to undo or redo a change to the sheet"));
        return;
    }
    if (ok && scripts != wb_->scripts()) approve();
    clip_.reset();
    grid_->setMarch(0, {});
    grid_->release();
    refresh();
    if (!inSheets()) return;
    if (id && wb_->sheet(id)) goToSheet(id);
    if (forms != allForms() && had == columns()) say(tr("That was a change to a form"));  // it can't be seen in the sheet
    else if (!(id && wb_->sheet(id)) && faces != wb_->interfaces()) say(tr("That was a change to an interface"));
    else if (!(id && wb_->sheet(id)) && !(reports == wb_->reports())) say(tr("That was a change to a report"));
}
void MainWindow::showNames() {
    const Sheet* s = wb_ ? wb_->sheet(grid_->sheet()) : nullptr;
    if (s && s->nameRows) namesText_->setText(tr("Row %1 looks like the names of the columns. Use them as the column titles? The row then goes away, and the rows below move up.").arg(s->nameRows));
    namesNotice_->setVisible(s && s->nameRows && inSheets());
}
void MainWindow::useAsTitles(int row) {
    if (!commitEdit()) return;
    std::string why;
    int kept = 0;
    bool done = false;
    change([&] { done = wb_->rowToTitles(grid_->sheet(), row, &why, &kept); });
    if (!done) { QMessageBox::information(this, tr("Column titles"), qs(why)); return; }
    grid_->select(0, grid_->col());
    say(!kept ? tr("Row %1 is now the column titles. Undo brings it back.").arg(row + 1)
              : kept == 1 ? tr("Row %1 is now the column titles. 1 column had another title and kept it. Undo brings the row back.").arg(row + 1)
                          : tr("Row %1 is now the column titles. %2 columns had another title and kept it. Undo brings the row back.").arg(row + 1).arg(kept));
}
void MainWindow::refresh() {
    if (!wb_) return;
    refreshTabs();
    if (!wb_->sheet(grid_->sheet())) grid_->setSheet(tabs_->tabData(std::max(0, tabs_->currentIndex())).toInt());
    grid_->refresh();
    notice_->setVisible(!wb_->scriptsAllowed() && !wb_->scripts().empty());
    if (panel_->isVisible()) panel_->refresh();
    ai_->refresh();
    viewPanel_->sync();
    for (auto* f : findChildren<FormView*>()) f->sync();
    faces_->refresh();
    reports_->refresh();
    showView();
    showSelection();
    showSaveState();
}
void MainWindow::refreshTabs() {
    tabs_->letGo();
    const auto& order = wb_->order();
    quiet_ = true;
    while (tabs_->count() > int(order.size())) tabs_->removeTab(tabs_->count() - 1);
    for (int i = 0; i < int(order.size()); ++i) {
        const QString n = qs(wb_->sheetName(order[i])).replace('&', "&&");
        if (i >= tabs_->count()) tabs_->addTab(n);
        else if (tabs_->tabText(i) != n) tabs_->setTabText(i, n);
        tabs_->setTabData(i, order[i]);
        if (order[i] == grid_->sheet()) tabs_->setCurrentIndex(i);
    }
    tabs_->updateGeometry();  // its first size was worked out with no tabs
    quiet_ = false;
}
void MainWindow::goToSheet(int id) {
    if (!wb_ || !wb_->sheet(id)) return;
    if (!leaveForm()) return;
    if (inInterfaces()) showInterfaces(false);
    if (inReports()) showReports(false);
    if (grid_->editing() && id != grid_->sheet()) {
        // A formula can pick cells on another sheet. Anything else is finished first.
        if (id != grid_->editSheet() && !active_->isFormula()) { if (!commitEdit()) { refreshTabs(); return; } }
        else {
            const int at = active_->textCursor().position();
            grid_->setSheet(id);
            active_ = id == grid_->editSheet() ? grid_->editor() : bar_;
            active_->setFocus();
            QTextCursor c = active_->textCursor();
            c.setPosition(std::min(at, int(active_->text().size())));
            active_->setTextCursor(c);
            refreshTabs();
            return;
        }
    }
    if (id != grid_->sheet()) viewPanel_->shut();
    grid_->setSheet(id);
    refreshTabs();
    showView();
    if (!grid_->editing() && viewPanel_->isHidden()) grid_->setFocus();
}

// ---- filters and groups ----

void MainWindow::showViewPanel(int mode, int col) {
    auto* b = mode == ViewPanel::Sort ? sortButton_ : mode == ViewPanel::Group ? groupButton_ : filterButton_;
    if (col < 0 && viewPanel_->isVisible() && viewPanel_->mode() == mode) { viewPanel_->shut(); return; }
    if (commitEdit()) {
        viewPanel_->open(wb_.get(), grid_->sheet(), ViewPanel::Mode(mode), b, col < 0 ? grid_->col() : col);
        if (col >= 0) { if (mode == ViewPanel::Sort) viewPanel_->addSort(col); else if (mode == ViewPanel::Group) viewPanel_->addGroup(col); else viewPanel_->addCondition(); }
    }
    showView();
}
FormView* MainWindow::openForm(bool design, int which) { return openFormOf(grid_->sheet(), {}, design, which); }
FormView* MainWindow::openFormOf(int id, const Answers& start, bool design, int which) {
    if (!commitEdit()) return nullptr;
    if (form_) return form_;
    if (!anyColumns(*wb_, id)) { say(tr("Give this sheet a column first: double-click a column header to name it")); return nullptr; }
    auto* f = new FormView(nullptr, wb_.get(), id, [this](const std::function<void()>& fn) { return change(fn); }, inInterfaces() ? tr("Back to the interface") : inReports() ? tr("Back to the report") : tr("Back to the sheet"));
    connect(f, &FormView::closed, this, &MainWindow::closeForm);
    connect(f, &FormView::submitted, this, [this, id](int row) {
        if (!sheetsOn()) { say(tr("The form added row %1 to %2").arg(row + 1).arg(qs(wb_->sheetName(id)))); return; }
        if (grid_->sheet() != id) return;
        grid_->keep(row, row);  // it shows even if the filter would hide it
        grid_->select(row, 0);
        say(tr("The form added row %1").arg(row + 1));
    });
    if (which) f->showForm(which);
    if (!start.empty()) f->prefill(start);
    if (design) f->design(true);
    form_ = f;
    middle_->addWidget(f, 1);
    showPlace();
    f->show();
    if (design) f->setFocus(); else f->begin();
    return f;
}
QString MainWindow::showFor(const QString& kind, int sheet, int id) {
    if (form_ && form_->unsent()) return "The person is filling in a form. Ask them to finish it first.";
    const bool here = focusWidget() && ai_->isAncestorOf(focusWidget());
    const auto shown = [&] {
        if (kind == "page") return showInterfaces(true, id) && faces_->page() == id;
        if (kind == "report") return showReports(true, id) && reports_->report() == id;
        goToSheet(sheet);
        if (grid_->sheet() != sheet || !inSheets()) return false;
        return kind != "form" || openFormOf(sheet, {}, false, id);
    }();
    if (here) ai_->opened();  // the next question goes there
    return shown ? QString() : QString("It can't be shown while the person is busy with something else.");
}
bool MainWindow::leaveForm() {
    if (!form_) return true;
    if (!form_->leave()) return false;
    closeForm();
    return true;
}
void MainWindow::closeForm() {
    if (!form_) return;
    form_->hide();
    form_->deleteLater();
    form_ = nullptr;
    showPlace();
    if (inInterfaces()) { faces_->refresh(); faces_->setFocus(); return; }
    if (inReports()) { reports_->refresh(); reports_->setFocus(); return; }
    if (wb_) refresh();
    grid_->setFocus();
}
void MainWindow::showPlace() {
    const bool sheet = inSheets();
    if (!sheet) { viewPanel_->shut(); setPencil(0); painter_.reset(); paint_->setChecked(false); if (find_) find_->hide(); stats_->setText({}); }
    for (auto* w : sheetParts_) w->setVisible(sheet);
    for (auto* t : findChildren<QToolBar*>()) t->setVisible(sheet);
    faces_->setVisible(facesOn_ && !form_);
    reports_->setVisible(reportsOn_ && !form_);
    for (auto* a : sheetActs_) a->setEnabled(sheet);
#ifdef CELLS_SHARING
    if (share_) placeTimer_->start();
#endif
    showNames();
    showView();
}

// ---- interfaces ----

bool MainWindow::showInterfaces(bool on, int page) {
    if (!leaveForm()) return false;
    if (on == inInterfaces()) { if (on) faces_->openPage(page); return true; }
    if (on && !commitEdit()) return false;
    if (on) { faces_->setProperty("sheet", grid_->sheet()); reports_->leave(); reportsOn_ = false; } else faces_->leave();
    facesOn_ = on;
    showPlace();
    if (on) { faces_->openPage(page ? page : faces_->page()); faces_->setFocus(); }
    else { faces_->edit(false); if (wb_) refresh(); grid_->setFocus(); }
    return true;
}
bool MainWindow::showReports(bool on, int report) {
    if (!leaveForm()) return false;
    if (on == inReports()) { if (on) reports_->open(report); return true; }
    if (on && !commitEdit()) return false;
    fromPage_ = false;
    reports_->setBack(tr("Back to the sheets"));
    if (on) { reports_->setSource(grid_->sheet()); if (facesOn_) faces_->leave(); facesOn_ = false; } else reports_->leave();
    reportsOn_ = on;
    showPlace();
    if (on) { reports_->open(report); reports_->setFocus(); }
    else { if (wb_) refresh(); grid_->setFocus(); }
    return true;
}
void MainWindow::reportsMenu(QMenu* m) {
    m->clear();
    if (!wb_) return;
    const auto& all = wb_->reports().sheets;
    for (size_t i = 0; i < all.size() && i < 30; ++i) {
        const Report& r = all[i];
        auto* a = m->addAction(icon(markIcon(r.mark)), fontMetrics().elidedText(r.empty() && r.name.empty() ? tr("New report sheet") : qs(reportTitle(*wb_, r)).replace('\n', ' '), Qt::ElideRight, 320).replace('&', "&&"), this, [this, id = r.id] { showReports(true, id); });
        a->setCheckable(true);
        a->setChecked(inReports() && reports_->report() == r.id);
    }
    if (all.empty()) m->addAction(tr("&Open reports"), this, [this] { showReports(true); })->setObjectName("openReports");
    else m->addSeparator();
    m->addAction(tr("&New report sheet"), this, [this, sheet = grid_->sheet(), on = inReports()] { if (showReports(true)) reports_->newReport(on ? 0 : sheet); })->setObjectName("newReportSheet");
    m->addAction(tr("New &calculated field..."), this, [this] { if (showReports(true)) reports_->editField(0); })->setObjectName("newCalcField");
    m->addSeparator();
    m->addAction(tr("&Back to the sheets"), this, [this] { showReports(false); })->setEnabled(inReports());
}
void MainWindow::interfacesMenu(QMenu* m) {
    m->clear();  // and the menus in it, which belong to it
    for (auto* x : m->findChildren<QMenu*>()) x->deleteLater();
    if (!wb_) return;
    const auto& all = wb_->interfaces();
    for (auto& f : all) {
        auto* one = new QMenu(fontMetrics().elidedText(qs(f.name), Qt::ElideRight, 260).replace('&', "&&"), m);
        for (auto& p : f.pages) if (!p.hidden) {
            auto* a = one->addAction(icon(pageKindIcon(p.kind)), fontMetrics().elidedText(qs(p.name), Qt::ElideRight, 260).replace('&', "&&"), this, [this, id = p.id] { showInterfaces(true, id); });
            a->setCheckable(true);
            a->setChecked(inInterfaces() && faces_->page() == p.id);
        }
        one->setEnabled(!one->isEmpty());
        m->addMenu(one);
    }
    if (!all.empty()) m->addSeparator();
    m->addAction(tr("&New interface..."), this, [this] { if (showInterfaces(true, faces_->page())) faces_->newPage(-1); })->setObjectName("newInterface");
    int place = all.empty() ? -1 : 0;
    findPage(all, faces_->page(), &place);
    m->addAction(tr("New &page..."), this, [this, place] { if (showInterfaces(true, faces_->page())) faces_->newPage(place); })->setEnabled(!all.empty());
    auto* e = m->addAction(faces_->editing() ? tr("&Done editing") : tr("&Edit interfaces"), this, [this] { const bool on = !faces_->editing(); if (showInterfaces(true, faces_->page())) faces_->edit(on); });
    e->setEnabled(!all.empty());
    m->addSeparator();
    m->addAction(tr("&Back to the sheets"), this, [this] { showInterfaces(false); })->setEnabled(inInterfaces());
}
void MainWindow::clearRules(bool filters, bool groups, bool sorts) {
    change([&] {
        View v = wb_->sheet(grid_->sheet())->view;
        if (filters) { v.conditions.clear(); v.sets.clear(); }
        if (groups) v.groupBy.clear();
        if (sorts) v.sortBy.clear();
        wb_->setView(grid_->sheet(), v);
    }, true);
}
void MainWindow::showView() {
    const Sheet* s = wb_ ? wb_->sheet(grid_->sheet()) : nullptr;
    if (!s) return;
    auto name = [&](int c) {
        const std::string t = columnTitle(*wb_, s->id, c);
        return t.empty() ? qs(colName(c)) : filterButton_->fontMetrics().elidedText(qs(t).replace('&', "&&"), Qt::ElideRight, 110);
    };
    const auto f = s->view.filterCols();
    const auto& g = s->view.groupBy;
    const auto& o = s->view.sortBy;
    sortButton_->setText(o.empty() ? tr("Sort") : o.size() == 1 ? tr("Sorted by %1").arg(name(o[0].col)) : tr("Sorted by %1 columns").arg(o.size()));
    sortButton_->setChecked(!o.empty() || (viewPanel_->isVisible() && viewPanel_->mode() == ViewPanel::Sort));
    filterButton_->setText(f.empty() ? tr("Filter") : f.size() == 1 ? tr("Filtered by %1").arg(name(f[0])) : tr("Filtered by %1 columns").arg(f.size()));
    groupButton_->setText(g.empty() ? tr("Group") : g.size() == 1 ? tr("Grouped by %1").arg(name(g[0].col)) : tr("Grouped by %1 columns").arg(g.size()));
    filterButton_->setChecked(!f.empty() || (viewPanel_->isVisible() && viewPanel_->mode() == ViewPanel::Filter));
    groupButton_->setChecked(!g.empty() || (viewPanel_->isVisible() && viewPanel_->mode() == ViewPanel::Group));
    const auto& a = grid_->arrangement();
    const QLocale l(QLocale::English);
    shown_->setText(f.empty() || !a.on || !inSheets() ? QString() : tr("%1 of %2 rows match").arg(l.toString(a.matching), l.toString(a.total)));
    showNames();
    showSync();
}
bool MainWindow::together(const std::vector<int>& rows) {
    for (size_t i = 1; i < rows.size(); ++i) if (rows[i] != rows[i - 1] + 1) {
        say(tr("Cells can't be cut and moved between rows that aren't next to each other. Copy them, or clear the sort, filter and grouping first."));
        return false;
    }
    return true;
}
void MainWindow::rename(int id) {
    if (!commitEdit()) return;
    QString name = qs(wb_->sheetName(id)), note;
    for (;;) {
        bool ok = false;
        name = QInputDialog::getText(this, tr("Rename sheet"), note + tr("Sheet name:"), QLineEdit::Normal, name, &ok);
        if (!ok) return;
        std::string why;
        bool done = false;
        change([&] { done = wb_->renameSheet(id, ss(name), &why); });
        if (done) return;
        note = qs(why) + "\n\n";
    }
}
void MainWindow::removeSheet(int id) {
    if (!commitEdit()) return;
    change([&] { wb_->removeSheet(id); });
    say(tr("Sheet deleted. Undo brings it back."));
}
void MainWindow::tabMenu(const QPoint& at) {
    const int i = tabs_->tabAt(at);
    if (i < 0) return;
    const int id = tabs_->tabData(i).toInt();
    QMenu m;
    m.addAction(tr("Rename..."), this, [=, this] { rename(id); });
    m.addAction(tr("Duplicate"), this, [=, this] { int n = 0; change([&] { n = wb_->duplicateSheet(id); }); goToSheet(n); });
    m.addAction(tr("Move left"), this, [=, this] { change([&] { wb_->moveSheet(id, i - 1); }); })->setEnabled(i > 0);
    m.addAction(tr("Move right"), this, [=, this] { change([&] { wb_->moveSheet(id, i + 1); }); })->setEnabled(i + 1 < tabs_->count());
    m.addSeparator();
    m.addAction(tr("Delete"), this, [=, this] { removeSheet(id); })->setEnabled(tabs_->count() > 1);
    m.exec(tabs_->mapToGlobal(at));
}
void MainWindow::moveColumns(int from, int count, int to) {
    if (!commitEdit()) return;
    const int id = grid_->sheet(), row = grid_->row(), into = std::clamp(grid_->col() - from, 0, count - 1);
    const QString name = qs(columnLabel(*wb_, id, from));
    bool done = false;
    int changed = 0;
    change([&] { done = wb_->moveColumns(id, from, count, to, &changed); });
    if (!done) return;
    grid_->selectRange({0, to, kMaxRows - 1, to + count - 1}, row, to + into);
    const int down = grid_->verticalScrollBar()->value();
    grid_->scrollTo(row, to + count - 1);
    grid_->scrollTo(row, to);
    grid_->verticalScrollBar()->setValue(down);
    const QString what = count > 1 ? tr("%1 columns moved").arg(count) : tr("Column %1 moved").arg(name);
    if (!changed) say(what);
    else say(what + ". " + (changed == 1 ? tr("1 formula now has another answer, because of the new order.") : tr("%1 formulas now have another answer, because of the new order.").arg(changed)));
}
void MainWindow::lines(bool rows, bool insert, bool below) {
    if (!commitEdit()) return;
    const Range g = grid_->selection();
    if (rows && grid_->arranged() && !(g.r0 == 0 && g.r1 == kMaxRows - 1)) {
        const int id = grid_->sheet();
        const auto picked = grid_->pickedRows();
        if (picked.empty()) return;
        if (!insert) {
            const auto all = grid_->pieces();
            const Sheet* s = wb_->sheet(id);
            if (double(all.size()) * s->rowBound() * std::max(1, s->colCount()) > 3e9) { say(tr("These rows are in too many separate places to delete at once. Sort the sheet first, or select fewer.")); return; }
            QApplication::setOverrideCursor(Qt::WaitCursor);
            change([&] { for (auto p = all.rbegin(); p != all.rend(); ++p) wb_->deleteLines(id, true, p->r0, p->r1 - p->r0 + 1); });
            QApplication::restoreOverrideCursor();
            say(all.size() == 1 && all[0].r0 == all[0].r1 ? tr("1 row deleted") : tr("%1 rows deleted. Hidden rows were left alone.").arg(picked.size()));
            return;
        }
        const int row = below ? picked.back() + 1 : picked.front(), count = int(picked.size()), col = grid_->col();
        if (row >= kMaxRows) { say(tr("There is no room below the last row")); return; }
        const int beside = below ? row - 1 : row + count;  // the row they were added to, once they are in
        change([&] {
            wb_->insertLines(id, true, row, count);
            // The new rows go in the group they were added to
            const Sheet* s = wb_->sheet(id);
            const auto groups = s->view.groupBy;
            for (auto& by : groups) {
                const Cell from = s->at(beside, by.col);
                if (std::min(row, beside) < s->nameRows || from.formula || from.value.isBlank() || s->filledCol(by.col)) continue;
                Cell x;
                x.value = from.value;
                x.style = from.style;
                for (int r = row; r < row + count; ++r) wb_->setCell(id, r, by.col, x);
            }
        });
        grid_->keepBeside(row, row + count - 1, beside);
        grid_->select(row, col);
        return;
    }
    const int at = rows ? (below ? g.r1 + 1 : g.r0) : g.c0, n = rows ? g.r1 - g.r0 + 1 : g.c1 - g.c0 + 1;
    if (n >= (rows ? kMaxRows : kMaxCols)) { say(rows ? tr("Select fewer rows first") : tr("Select fewer columns first")); return; }
    if (rows && at >= kMaxRows) { say(tr("There is no room below the last row")); return; }
    change([&] { insert ? wb_->insertLines(grid_->sheet(), rows, at, n) : wb_->deleteLines(grid_->sheet(), rows, at, n); });
    if (below) {
        const int col = grid_->col();
        grid_->selectRange({at, g.c0, at + n - 1, g.c1}, at, col);
        grid_->scrollTo(at + n - 1, col);
        grid_->scrollTo(at, col);
    }
}
void MainWindow::setSummaryRows(bool on) {
    change([&] {
        View v = wb_->sheet(grid_->sheet())->view;
        v.summaryRow = on;
        wb_->setView(grid_->sheet(), v);
    }, true);
}
void MainWindow::summaryMenu(QMenu& m, int col) {
    const int id = grid_->sheet();
    const Calc now = wb_->sheet(id)->view.summary(col);
    const ColumnKind kind = columnKind(*wb_, id, col);
    std::vector<Calc> all = calcsFor(kind);
    if (now != Calc::None && std::find(all.begin(), all.end(), now) == all.end()) all.insert(all.begin(), now);  // chosen when the column held something else
    all.insert(all.begin(), Calc::None);
    for (Calc c : all) {
        auto* a = m.addAction(calcTitle(c, kind), this, [this, id, col, c] {
            change([&] {
                View v = wb_->sheet(id)->view;
                v.setSummary(col, c);
                v.summaryRow = true;
                wb_->setView(id, v);
            }, true);
        });
        a->setObjectName(QString("calc_") + calcName(c));
        a->setCheckable(true);
        a->setChecked(c == now);
        if (c == Calc::None || (c == Calc::Deviation || (c == Calc::Spread && kind == ColumnKind::Date))) m.addSeparator();
    }
}
// The colors for one group, at the top of its menu.
void MainWindow::groupColorMenu(QMenu& m, const GroupLine& g) {
    auto set = [this, g](int color) {
        change([&] {
            View v = wb_->sheet(grid_->sheet())->view;
            v.setColor(g.col, g.label, color);
            wb_->setView(grid_->sheet(), v);
        }, true);
    };
    static const char* const names[] = {QT_TR_NOOP("Blue"), QT_TR_NOOP("Orange"), QT_TR_NOOP("Green"), QT_TR_NOOP("Purple"), QT_TR_NOOP("Red"), QT_TR_NOOP("Teal"),
                                        QT_TR_NOOP("Pink"), QT_TR_NOOP("Yellow"), QT_TR_NOOP("Indigo"), QT_TR_NOOP("Lime"), QT_TR_NOOP("Brown"), QT_TR_NOOP("Slate")};
    static_assert(std::size(names) == std::size(kGroupColors));
    auto* box = new QWidget;
    auto* v = new QVBoxLayout(box);
    v->setContentsMargins(10, 4, 10, 4);
    v->setSpacing(6);
    const QString label = g.label.empty() ? tr("(Empty)") : qs(g.label);
    auto* title = new QLabel(tr("Color for %1").arg(fontMetrics().elidedText(label, Qt::ElideRight, 160)));
    title->setTextFormat(Qt::PlainText);
    title->setObjectName("muted");
    v->addWidget(title);
    auto* grid = new QGridLayout;
    grid->setSpacing(4);
    const qreal dpr = devicePixelRatioF();
    for (int i = 0; i < int(std::size(kGroupColors)); ++i) {
        const int c = kGroupColors[i];
        auto* b = new QToolButton;
        QPixmap px(QSize(24, 24) * dpr);
        px.setDevicePixelRatio(dpr);
        px.fill(Qt::transparent);
        QPainter p(&px);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(QRgb(c)));
        p.drawRoundedRect(QRectF(1, 1, 22, 22), 5, 5);
        if (c == g.color) {  // a tick on the one in use
            p.setPen(QPen(Qt::white, 2.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.drawPolyline(QPolygonF({QPointF(7, 12.5), QPointF(10.5, 16), QPointF(17, 8.5)}));
        }
        p.end();
        b->setIcon(px);
        b->setIconSize({24, 24});
        b->setObjectName(QString("groupColor%1").arg(i));
        b->setToolTip(tr(names[i]));
        b->setAccessibleName(tr(names[i]));
        b->setStyleSheet("padding: 2px;");
        connect(b, &QToolButton::clicked, &m, [&m, set, c] { m.close(); set(c); });
        grid->addWidget(b, i / 6, i % 6);
    }
    v->addLayout(grid);
    auto* w = new QWidgetAction(&m);
    w->setDefaultWidget(box);
    m.addAction(w);
    m.addAction(tr("More colors..."), this, [this, set, g] {
        const QColor c = QColorDialog::getColor(QColor(QRgb(g.color)), this, tr("Group color"));
        if (c.isValid()) set(int(c.rgb() & 0xFFFFFF));
    });
    m.addAction(tr("Automatic color"), this, [set] { set(-1); })->setEnabled(g.picked);
    m.addSeparator();
}
void MainWindow::cellMenu(const QPoint& at, int area) {
    if (!commitEdit()) return;
    const Range g = grid_->selection();
    QMenu m;
    if (area == 3) {
        if (grid_->menuGroup()) groupColorMenu(m, *grid_->menuGroup());
        m.addAction(tr("Open all groups"), this, [this] { grid_->openGroups(true); });
        m.addAction(tr("Close all groups"), this, [this] { grid_->openGroups(false); });
        m.addSeparator();
        auto* sums = m.addAction(tr("Summary rows"), this, [this] { setSummaryRows(!wb_->sheet(grid_->sheet())->view.summaryRow); });
        sums->setCheckable(true);
        sums->setChecked(wb_->sheet(grid_->sheet())->view.summaryRow);
        m.addAction(tr("Change grouping..."), this, [this] { if (viewPanel_->isHidden() || viewPanel_->mode() != ViewPanel::Group) showViewPanel(1); });
        m.addAction(tr("Clear grouping"), this, [this] { clearRules(false, true); });
        m.exec(at);
        return;
    }
    if (area == 4) {
        if (const int c = grid_->menuCol(); c >= 0) {
            auto* title = m.addAction(tr("Summary of %1").arg(fontMetrics().elidedText(qs(columnLabel(*wb_, grid_->sheet(), c)), Qt::ElideRight, 180).replace('&', "&&")));
            title->setEnabled(false);
            summaryMenu(m, c);
            m.addSeparator();
        }
        m.addAction(tr("Hide summary rows"), this, [this] { setSummaryRows(false); });
        m.exec(at);
        return;
    }
    if (area == 2 && g.c0 == g.c1) {
        const auto& types = wb_->sheet(grid_->sheet())->colType;
        const auto t = types.find(g.c0);
        m.addAction(t == types.end() || t->second.kind == Kind::Any ? tr("Column type...") : tr("Column type: %1...").arg(kindTitle(t->second.kind)), this, [this, g] { editColumn(g.c0); });
        m.addAction(wb_->sheet(grid_->sheet())->colAbout.count(g.c0) ? tr("Edit description...") : tr("Add description..."), this, [this, g] { editColumn(g.c0, true); })->setObjectName("columnDescription");
        if (t != types.end() && t->second.kind == Kind::Link && wb_->sheet(t->second.target)) m.addAction(tr("Add lookup columns..."), this, [this, g] { addLookups(g.c0); })->setObjectName("addLookups");
        const bool sealed = t != types.end() && t->second.kind == Kind::Encrypted;
        if (sealed) m.addAction(wb_->locked() ? tr("Unlock encrypted columns...") : tr("Lock encrypted columns"), this, [this] { toggleLock(); })->setObjectName("lockColumn");
        const bool first = wb_->sheet(grid_->sheet())->primary == g.c0;
        auto* key = m.addAction(first ? tr("Primary column") : tr("Make this the primary column"), this, [this, g] {
            change([&] { wb_->setPrimary(grid_->sheet(), g.c0); });
            say(tr("Column %1 now names the rows of this sheet in links").arg(qs(columnLabel(*wb_, grid_->sheet(), g.c0))));
        });
        key->setObjectName("makePrimary");
        key->setCheckable(first);
        key->setChecked(first);
        key->setEnabled(!first && !sealed);
        m.addSeparator();
        const auto& sorts = wb_->sheet(grid_->sheet())->view.sortBy;
        if (std::any_of(sorts.begin(), sorts.end(), [&](auto& x) { return x.col == g.c0; })) m.addAction(tr("Stop sorting by this column"), this, [this, g] {
            change([&] { View v = wb_->sheet(grid_->sheet())->view; std::erase_if(v.sortBy, [&](auto& x) { return x.col == g.c0; }); wb_->setView(grid_->sheet(), v); }, true);
        });
        else m.addAction(tr("Sort by this column..."), this, [this, g] { showViewPanel(ViewPanel::Sort, g.c0); })->setEnabled(sorts.size() < kMaxSortBy);
        m.addAction(tr("Filter by this column..."), this, [this, g] { showViewPanel(0, g.c0); });
        const auto& by = wb_->sheet(grid_->sheet())->view.groupBy;
        const bool on = std::any_of(by.begin(), by.end(), [&](auto& x) { return x.col == g.c0; });
        if (on) m.addAction(tr("Stop grouping by this column"), this, [this, g] {
            change([&] { View v = wb_->sheet(grid_->sheet())->view; std::erase_if(v.groupBy, [&](auto& x) { return x.col == g.c0; }); wb_->setView(grid_->sheet(), v); }, true);
        });
        else m.addAction(tr("Group by this column"), this, [this, g] { showViewPanel(1, g.c0); })->setEnabled(by.size() < kMaxGroupBy);
        if (!by.empty()) { auto* sum = m.addMenu(tr("Group summary")); sum->setObjectName("groupSummary"); summaryMenu(*sum, g.c0); }
        m.addSeparator();
    }
    m.addAction(tr("Cut"), this, [this] { copy(true); });
    m.addAction(tr("Copy"), this, [this] { copy(false); });
    m.addAction(tr("Paste"), this, [this] { paste(false); });
    m.addAction(tr("Paste values only"), this, [this] { paste(true); });
    m.addSeparator();
    if (area != 2) {
        const int n = grid_->arranged() ? int(grid_->pickedRows().size()) : g.r1 - g.r0 + 1;
        m.addAction(n == 1 ? tr("Insert row above") : tr("Insert %1 rows above").arg(n), this, [this] { lines(true, true); });
        m.addAction(n == 1 ? tr("Insert row below") : tr("Insert %1 rows below").arg(n), this, [this] { lines(true, true, true); });
        m.addAction(n == 1 ? tr("Delete row") : tr("Delete %1 rows").arg(n), this, [this] { lines(true, false); });
    }
    if (area != 1) {
        const int n = g.c1 - g.c0 + 1;
        if (area == 2) {  // one place, past any hidden columns
            const int before = grid_->stepCol(g.c0, -1), after = grid_->stepCol(g.c1, 1);
            auto* left = m.addAction(n == 1 ? tr("Move left") : tr("Move %1 columns left").arg(n), this, [=, this] { moveColumns(g.c0, n, before); });
            left->setObjectName("moveLeft");
            left->setEnabled(before < g.c0);
            auto* right = m.addAction(n == 1 ? tr("Move right") : tr("Move %1 columns right").arg(n), this, [=, this] { moveColumns(g.c0, n, after - n + 1); });
            right->setObjectName("moveRight");
            right->setEnabled(after > g.c1);
            m.addSeparator();
        }
        m.addAction(n == 1 ? tr("Insert column to the left") : tr("Insert %1 columns to the left").arg(n), this, [this] { lines(false, true); });
        m.addAction(n == 1 ? tr("Delete column") : tr("Delete %1 columns").arg(n), this, [this] { lines(false, false); });
    }
    if (area == 1 && g.r0 == g.r1) m.addAction(tr("Use as column titles"), this, [this, g] { useAsTitles(g.r0); })->setObjectName("rowToTitles");
    if (area) {
        const bool rows = area == 1;
        const int a = rows ? g.r0 : g.c0, b = rows ? g.r1 : g.c1;
        m.addSeparator();
        if (!rows) m.addAction(tr("Column title"), this, [=, this] { grid_->editTitle(std::clamp(grid_->col(), a, b)); });
        m.addAction(rows ? tr("Fit row height") : tr("Fit column width"), this, [=, this] { const auto all = grid_->pieces(); change([&] { if (rows) for (auto& p : all) grid_->autoFit(true, p.r0, p.r1); else grid_->autoFit(false, a, b); }); });
        m.addAction(tr("Hide"), this, [=, this] { const auto all = grid_->pieces(); change([&] { if (rows && grid_->arranged()) for (auto& p : all) wb_->setSize(grid_->sheet(), true, p.r0, p.r1, 0); else wb_->setSize(grid_->sheet(), rows, a, b, 0); }); });
        m.addAction(tr("Show hidden"), this, [=, this] {
            change([&] {
                const auto sizes = rows ? wb_->sheet(grid_->sheet())->rowSize : wb_->sheet(grid_->sheet())->colSize;
                for (auto [k, s] : sizes) if (s == 0 && k >= a - 1 && k <= b + 1) wb_->setSize(grid_->sheet(), rows, k, k, -1);
            });
        });
    }
    m.addSeparator();
    m.addAction(tr("Clear contents"), this, [this] { change([this] { for (auto& p : grid_->pieces()) wb_->clear(grid_->sheet(), p); }); });
    m.exec(at);
}
void MainWindow::pasteFormat() {
    const Painter p = *painter_;
    painter_.reset();
    paint_->setChecked(false);
    if (!wb_->sheet(p.sheet)) return;
    const Range to = grid_->selection();
    const bool wholeCols = to.r0 == 0 && to.r1 == kMaxRows - 1;
    const std::vector<Range> parts = wholeCols ? std::vector<Range>{to} : grid_->pieces(false);
    const std::vector<int> dest = grid_->arranged() && !parts.empty() ? grid_->rowsFrom(grid_->pickedRows().empty() ? 0 : grid_->pickedRows().front(), 1000) : std::vector<int>();
    change([&] {
        const int id = grid_->sheet();
        auto from = [&](int i) { return p.rows.empty() ? p.range.r0 + i : p.rows[i]; };
        auto onto = [&](int i) { return dest.empty() ? to.r0 + i : dest[i]; };
        const int lines = p.rows.empty() ? p.range.r1 - p.range.r0 + 1 : int(p.rows.size());
        if (lines == 1 && p.range.c0 == p.range.c1) {
            const Style s = wb_->styleAt(p.sheet, from(0), p.range.c0);
            for (auto& q : parts) wb_->restyle(id, q, [&](Style& x) { x = s; });
            return;
        }
        const int h = std::min({lines, 1000, dest.empty() ? 1000 : int(dest.size())}), w = std::min(p.range.c1 - p.range.c0 + 1, 100);
        std::vector<Style> all;
        for (int r = 0; r < h; ++r) for (int c = 0; c < w; ++c) all.push_back(wb_->styleAt(p.sheet, from(r), p.range.c0 + c));
        for (int r = 0; r < h && onto(r) < kMaxRows; ++r)
            for (int c = 0; c < w && to.c0 + c < kMaxCols; ++c)
                wb_->restyle(id, {onto(r), to.c0 + c, onto(r), to.c0 + c}, [&](Style& x) { x = all[size_t(r) * w + c]; });
    });
}
void MainWindow::sort(bool up) {
    if (!commitEdit()) return;
    const Sheet* s = wb_->sheet(grid_->sheet());
    Range g = grid_->trimmed();
    const auto& a = grid_->arrangement();
    if (a.on) g = {a.header, 0, a.end - 1, s->colCount() - 1};  // whole rows, hidden ones too, so that nothing comes apart
    else if (g.r0 == g.r1 && g.c0 == g.c1) {  // one cell: sort the block of cells around it
        auto any = [&](int r0, int c0, int r1, int c1) {
            bool found = false;
            if (r0 >= 0 && c0 >= 0) s->each({r0, c0, r1, c1}, [&](int, int, const Cell& x) { found = found || !x.value.isBlank() || x.formula; });
            return found;
        };
        for (bool grew = true; grew;) {
            grew = false;
            const int l = std::max(0, g.c0 - 1), r = std::min(kMaxCols - 1, g.c1 + 1), t = std::max(0, g.r0 - 1), b = std::min(kMaxRows - 1, g.r1 + 1);
            while (g.r1 < s->rowBound() && any(g.r1 + 1, l, g.r1 + 1, r)) { ++g.r1; grew = true; }
            while (g.r0 > 0 && any(g.r0 - 1, l, g.r0 - 1, r)) { --g.r0; grew = true; }
            if (g.c0 > 0 && any(t, g.c0 - 1, b, g.c0 - 1)) { --g.c0; grew = true; }
            if (g.c1 < s->colCount() && any(t, g.c1 + 1, b, g.c1 + 1)) { ++g.c1; grew = true; }
        }
        g.r0 = std::max(g.r0, std::min(s->nameRows, g.r1));
    }
    if (g.r1 <= g.r0) { say(tr("There is nothing to sort here")); return; }
    const int by = std::clamp(grid_->col(), g.c0, g.c1);
    const bool all = a.on;
    change([&] { wb_->sortRange(grid_->sheet(), g, by, up); });
    if (!all) grid_->selectRange(g, g.r0, by);
    const QString done = tr("Sorted %1 by column %2").arg(qs(rangeName(g)), qs(columnLabel(*wb_, grid_->sheet(), by)));
    say(wb_->sheet(grid_->sheet())->view.sortBy.empty() ? done : done + ". " + tr("The Sort button above the sheet still decides the order you see."));
}

// ---- editing ----

bool MainWindow::eventFilter(QObject* o, QEvent* e) {
    if (e->type() == QEvent::FocusIn && (o == bar_ || o == grid_->editor())) {
        active_ = static_cast<FormulaEdit*>(o);
        if (o == bar_ && wb_ && !grid_->editing() && !box_ && wb_->sheet(grid_->sheet())->at(grid_->row(), grid_->col()).rich && wb_->typeAt(grid_->sheet(), grid_->row(), grid_->col())) {
            QTimer::singleShot(0, this, [this] { if (!grid_->editing() && !box_) openCell({}, false); });  // the bar would lose its formatting
            return false;
        }
        if (o == bar_ && wb_ && !grid_->editing() && static_cast<QFocusEvent*>(e)->reason() != Qt::ActiveWindowFocusReason) beginEdit(bar_->text(), false, false);
    }
    return QMainWindow::eventFilter(o, e);
}
void MainWindow::beginEdit(const QString& text, bool typing, bool inCell) {
    if (grid_->editing() || !wb_ || !mayEdit()) return;
    if (const int id = grid_->sheet(), r = grid_->row(), c = grid_->col(); !wb_->canOpen(id, c) || (isSealed(wb_->valueAt(id, r, c)) && wb_->locked())) {
        QTimer::singleShot(0, this, [=, this] {  // not while the focus is on its way
            if (!wb_ || grid_->sheet() != id || grid_->row() != r || grid_->col() != c) return;
            const bool ok = askPassword(this, wb_.get());
            grid_->setFocus();
            if (ok && wb_->canOpen(id, c)) beginEdit(typing ? text : qs(wb_->editable(id, r, c)), typing, inCell);
        });
        return;
    }
    before_ = qs(wb_->editable(grid_->sheet(), grid_->row(), grid_->col()));
    active_ = inCell ? grid_->editor() : bar_;
    error_->hide();
    grid_->startEdit(text, typing, inCell);
    bar_->typing = false;
    bar_->setText(text);
    cancel_->setEnabled(true);
    accept_->setEnabled(true);
    if (!inCell) bar_->setFocus();
}
void MainWindow::endEdit() {
    const int home = grid_->editSheet();
    error_->hide();
    grid_->stopEdit();
    bar_->hideHelp();
    for (auto* e : {bar_, grid_->editor()}) e->endRef();
    if (grid_->sheet() != home) grid_->setSheet(home);
    refreshTabs();
}
QString MainWindow::problem() const { return error_->isHidden() ? QString() : error_->text(); }
// ---- columns with a type ----

void MainWindow::editColumn(int c, bool about) {
    if (!commitEdit() || findChild<ColumnDialog*>()) return;
    const int id = grid_->sheet();
    auto* d = new ColumnDialog(this, *wb_, id, c);
    d->setAttribute(Qt::WA_DeleteOnClose);
    connect(d, &QDialog::accepted, this, [this, d, id, c]() mutable {
        ColumnType t = d->type();
        auto more = d->lookups();
        const Sheet* s = wb_->sheet(id);
        if (!s) return;
        const auto now = s->colType.find(c);
        const bool same = (now == s->colType.end() ? ColumnType() : now->second) == t;
        const std::string had = columnAbout(*wb_, id, c);
        int left = 0;
        const int was = c;
        if (!same && !takePassword(*wb_, *d, t)) return;
        change([&] {
            if (!same || !d->title().trimmed().isEmpty() || !d->about().isEmpty()) c = makeColumn(*wb_, id, c, t, more);
            wb_->setColumnTitle(id, c, ss(d->title()));
            wb_->setColumnAbout(id, c, ss(d->about()));
            if (!same) left = wb_->setColumnType(id, c, t, d->renamed());
            if (d->primary()) wb_->setPrimary(id, c);
            wb_->addLookups(id, c, more);
        });
        if (c != was && grid_->sheet() == id) grid_->select(grid_->row(), c);
        if (left < 0) say(tr("The column wasn't changed"));
        else if (!more.empty()) say(more.size() == 1 ? tr("Added 1 lookup column") : tr("Added %1 lookup columns").arg(more.size()));
        else if (!same) say(left ? (left == 1 ? tr("1 cell doesn't fit or breaks a rule and was left as it is") : tr("%1 cells don't fit or break a rule and were left as they are").arg(left))
                            : t.kind == Kind::Any ? tr("Column %1 can hold anything again").arg(qs(columnLabel(*wb_, id, c))) : tr("Column %1 is now: %2").arg(qs(columnLabel(*wb_, id, c)), kindTitle(t.kind)));
        else if (const std::string now = columnAbout(*wb_, id, c); now != had) say((now.empty() ? tr("Took away the description of column %1") : tr("Saved the description of column %1")).arg(qs(columnLabel(*wb_, id, c))));
    });
    d->open();
    if (about) d->editAbout();
}
void MainWindow::toggleLock() {
    if (!wb_ || !wb_->encrypts() || !commitEdit()) return;
    if (wb_->locked()) { if (askPassword(this, wb_.get())) say(tr("Encrypted columns can be read until you lock them or close the workbook")); return; }
    if (form_ && form_->designing()) form_->flush();
    wb_->lock();
    say(tr("Encrypted columns are locked"));
}
void MainWindow::addLookups(int c) {
    if (!commitEdit() || findChild<LookupDialog*>()) return;
    const int id = grid_->sheet();
    auto* d = new LookupDialog(this, *wb_, id, c);
    d->setAttribute(Qt::WA_DeleteOnClose);
    connect(d, &QDialog::accepted, this, [this, d, id, c] {
        std::vector<int> at;
        change([&] { at = wb_->addLookups(id, c, d->lookups()); });
        if (at.empty()) { say(tr("There is no room for more columns")); return; }
        if (grid_->sheet() == id) grid_->select(grid_->row(), at.front());
        say(at.size() == 1 ? tr("Added 1 lookup column") : tr("Added %1 lookup columns").arg(at.size()));
    });
    d->open();
}
void MainWindow::setHere(int id, int r, int c, const std::function<void()>& fn) {
    if (!wb_ || !wb_->sheet(id) || !commitEdit()) return;
    wb_->begin();
    fn();
    wb_->commit();
    if (clip_) { clip_.reset(); grid_->setMarch(0, {}); }
    if (grid_->sheet() == id && grid_->row() == r) grid_->hold(r);  // the row waits until the person leaves it
    refresh();
    (void)c;
}
bool MainWindow::openCell(const QString& typed, bool typing) {
    if (!wb_ || grid_->editing() || box_) return bool(box_);
    const int id = grid_->sheet(), r = grid_->row(), c = grid_->col();
    const ColumnType* t = wb_->typeAt(id, r, c);
    if (!t) return false;
    const Cell& x = wb_->sheet(id)->at(r, c);
    // In the first of the columns at the end, and where the row is empty, typing moves them along
    if (t->kind == Kind::Lookup) { lookupHint(id, c); return true; }
    if (t->filled() && !x.value.isBlank() && (!typing || c != wb_->rowColumnsAt(id))) { say(tr("Cells fills in this column by itself")); return true; }
    if (isSealed(x.value)) return false;
    if (x.formula || x.spilled || (typing && typed.startsWith('='))) return false;
    auto put = [this, id, r, c](Value v, const std::string& rich = {}) {
        setHere(id, r, c, [&] {
            Cell n = wb_->sheet(id)->at(r, c);
            n.value = std::move(v);
            n.formula = nullptr;
            n.spilled = false;
            n.rich = rich.empty() ? nullptr : std::make_shared<const std::string>(rich);
            wb_->setCell(id, r, c, n);
        });
    };
    QWidget* on = centralWidget();
    CellPopup* b = nullptr;
    if (t->picks()) {
        auto* p = new SelectPopup(on, *t, x.value.isBlank() ? std::string() : wb_->display(id, r, c), typed);
        p->chosen = [this, id, r, c](const std::string& s) { setHere(id, r, c, [&] { wb_->setInput(id, r, c, s.empty() || (s[0] != '=' && s[0] != '\'') ? s : "'" + s); }); };
        p->editOptions = [this, c] { editColumn(c); };
        b = p;
    } else if (t->kind == Kind::Link) {
        const Sheet* to = wb_->sheet(t->target);
        if (!to) { editColumn(c); return true; }
        const int target = t->target;
        const std::string now = x.value.isBlank() ? std::string() : wb_->display(id, r, c);
        auto* p = new SelectPopup(on, linkOptions(*wb_, *t, now, id, r), now, typed, qs(to->name));
        p->hides([all = wb_->names(target), own = target == id ? r : -1](const std::string& n) { const auto i = all->at.find(cells::lower(n)); return i != all->at.end() && i->second != own; });
        p->chosen = [this, id, r, c, target, p](const std::string& s) {
            auto guard = [](const std::string& s) { return s.empty() || (s[0] != '=' && s[0] != '\'') ? s : "'" + s; };
            setHere(id, r, c, [&] {
                for (auto& n : p->added) wb_->addRow(target, n);
                wb_->setInput(id, r, c, guard(s));
            });
            if (!p->added.empty()) say(p->added.size() == 1 ? tr("Added %1 to %2").arg(qs(p->added[0]), qs(wb_->sheetName(target))) : tr("Added %1 rows to %2").arg(p->added.size()).arg(qs(wb_->sheetName(target))));
        };
        int row = -1;
        for (auto& l : wb_->linkParts(*t, now)) if (row < 0) row = l.row;
        p->editOptions = [this, target, row] { goToRow(target, row); };
        b = p;
    } else if (t->kind == Kind::LongText) {
        QFont f = font();
        f.setPixelSize(14);
        auto* p = new TextPopup(on, x.value.isBlank() ? std::string() : wb_->display(id, r, c), x.rich.get(), typed, f);
        p->chosen = [put](const std::string& plain, const std::string& rich) { put(plain.empty() ? Value() : Value::text(plain), rich); };
        b = p;
    } else if (t->kind == Kind::Date && !typing) {
        auto* p = new DatePopup(on, *t, x.value, wb_->inputText(id, r, c));
        p->chosen = [put](const Value& v) { put(v); };
        b = p;
    }
    if (!b) return false;
    box_ = b;
    b->where = [this, on, r, c] { const QRect q = grid_->cellRect(r, c); return QRect(grid_->viewport()->mapTo(on, q.topLeft()), q.size()); };
    grid_->scrollTo(r, c);
    connect(b, &CellPopup::closed, this, [this] { box_ = nullptr; QWidget* f = QApplication::focusWidget(); if (!f || !f->isVisible() || centralWidget()->isAncestorOf(f)) grid_->setFocus(); showSelection(); });
    connect(b, &CellPopup::moveOn, this, [this, b, r, c](int down, int right) { b->finish(); grid_->select(down ? grid_->stepRow(r, down) : r, std::clamp(c + right, 0, kMaxCols - 1)); });
    b->openAt(b->where());
    return true;
}
void MainWindow::lookupHint(int id, int c) {
    const QString from = qs(wb_->lookupText(id, c));
    say(from.isEmpty() ? tr("This lookup has nothing to show. Choose another column in Column type") : tr("This shows %1. Change it there").arg(from));
}
void MainWindow::tick(int r, int c) {
    if (!commitEdit()) return;
    const int id = grid_->sheet();
    if (wb_->sheet(id)->lookupCol(c)) { lookupHint(id, c); return; }
    const Sheet* s = wb_->sheet(id);
    if (s->at(r, c).formula || s->at(r, c).spilled) { say(tr("A formula works out this box, so it can't be checked by hand")); return; }
    const Value now = s->at(r, c).value;
    if (!now.isBlank() && !now.isBool()) { beginEdit(qs(wb_->inputText(id, r, c)), false, true); return; }
    const bool on = !(now.isBool() && now.boolean());
    const bool many = !(grid_->selection() == Range{r, c, r, c}) && grid_->selection().contains(r, c);
    std::vector<std::pair<int, int>> all{{r, c}};
    if (many) for (auto& p : grid_->pieces()) for (int k = p.r0; k <= p.r1; ++k) for (int j = p.c0; j <= p.c1; ++j) {
        const ColumnType* t = s->typeAt(k, j);
        const Cell& x = s->at(k, j);
        if (t && t->kind == Kind::Checkbox && !x.formula && !x.spilled && (x.value.isBlank() || x.value.isBool())) all.emplace_back(k, j);
    }
    setHere(id, r, c, [&] { for (auto [k, j] : all) { Cell x = wb_->sheet(id)->at(k, j); x.value = Value::boolean(on); wb_->setCell(id, k, j, x); } });
}
void MainWindow::goToRow(int id, int row) {
    const Sheet* s = wb_->sheet(id);
    if (s) goTo(qs(quoteSheet(s->name) + "!" + cellName(row < 0 ? s->nameRows : row, s->primary)));
}
void MainWindow::openLink(int r, int c) {
    const ColumnType* t = wb_->lookAt(grid_->sheet(), r, c);
    if (t && t->kind == Kind::Link) { if (grid_->linkRow >= 0) goToRow(t->target, grid_->linkRow); return; }
    const std::string to = t ? linkOf(t->kind, wb_->display(grid_->sheet(), r, c)) : std::string();
    if (!to.empty() && !QDesktopServices::openUrl(QUrl(qs(to)))) say(tr("Nothing on this computer opens %1").arg(qs(to)));
}

bool MainWindow::commitEdit(int dr, int dc) {
    tabs_->letGo();
    if (box_) box_->finish();
    grid_->finishTitle(true);
    if (!grid_->editing()) return true;
    const QString text = active_->text();
    const int id = grid_->editSheet();
    bool changed = text != before_;
    const bool inGrid = QApplication::focusWidget() == bar_ || QApplication::focusWidget() == grid_->editor() || !QApplication::focusWidget();
    int r = grid_->row(), c = grid_->col();
    if (grid_->sheet() != id) {  // back to where the edit began
        const QString keep = text;
        grid_->setSheet(id);
        r = grid_->row();
        c = grid_->col();
    }
    const int next = grid_->stepRow(r, dr);
    if (changed) {
        if (const auto why = wb_->setInput(id, r, c, ss(text))) {
            error_->setText(qs(*why));
            error_->show();
            refreshTabs();
            active_->setFocus();
            return false;
        }
        if (clip_) { clip_.reset(); grid_->setMarch(0, {}); }
    }
    if (inGrid) grid_->setFocus();
    endEdit();
    if (changed && wb_->styleAt(id, r, c).wrap) grid_->autoFit(true, r, r, true);
    if (changed) { grid_->hold(r); refresh(); }
    grid_->select(next, c + dc);
    if (changed) if (const auto why = wb_->wrongAt(id, r, c)) say(tr("%1: %2").arg(qs(cellName(r, c)), qs(*why)));
        else if (const Sheet* s = wb_->sheet(id); s && s->sync.cols.count(c)) say(tr("This column comes from the file, so the next sync may replace what you typed"));
    return true;
}
void MainWindow::cancelEdit() {
    if (!grid_->editing()) { grid_->setFocus(); return; }
    grid_->setFocus();
    endEdit();
    showSelection();
}
void MainWindow::showSelection() {
    if (!wb_ || !wb_->sheet(grid_->sheet())) return;
    const int id = grid_->sheet(), r = grid_->row(), c = grid_->col();
    if (!name_->hasFocus() || !grid_->editing()) name_->setText(qs(cellName(r, c)));
    if (!grid_->editing()) {
        bar_->setText(qs(wb_->editable(id, r, c)));
        cancel_->setEnabled(false);
        accept_->setEnabled(false);
    }
    const Style& s = wb_->styleAt(id, r, c);
    bold_->setChecked(s.bold);
    italic_->setChecked(s.italic);
    under_->setChecked(s.underline);
    strike_->setChecked(s.strike);
    wrap_->setChecked(s.wrap);
    font_->setCurrentFont(s.font.empty() ? QApplication::font() : QFont(qs(s.font)));
    size_->setCurrentText(QString::number(s.size ? s.size : 10));
    int f = format_->count() - 1;
    for (int i = 0; i < format_->count(); ++i) if (format_->itemData(i).toString() == qs(s.format)) { f = i; break; }
    if (f == format_->count() - 1) for (int i = 0; i < int(std::size(kFormats)); ++i) {  // the same format with another number of decimals
        for (int d = 0; d <= 4; ++d) for (int sgn : {-1, 1}) {
            std::string t = kFormats[i].second;
            for (int k = 0; k < d; ++k) t = changeDecimals(t, sgn);
            if (*kFormats[i].second && std::string(kFormats[i].second) != "@" && t == s.format && f == format_->count() - 1) f = i;
        }
    }
    format_->setCurrentIndex(f);
    align_->setIcon(icon(s.align == 2 ? "center" : s.align == 3 ? "rightal" : "left"));
    undo_->setEnabled(wb_->canUndo());
    redo_->setEnabled(wb_->canRedo());
    message_->setText({});
    if (const auto k = wb_->filledBy(id, r, c)) say(tr("Filled in by the formula in %1").arg(qs(cellName(keyRow(*k), keyCol(*k)))));
    else if (const std::string from = wb_->sheet(id)->lookupCol(c) ? wb_->lookupText(id, c) : std::string(); !from.empty()) say(tr("Shows %1").arg(qs(from)));
    else if (const auto why = wb_->wrongAt(id, r, c)) say(tr("%1: %2").arg(qs(cellName(r, c)), qs(*why)));
    statTimer_->start();
#ifdef CELLS_SHARING
    if (share_) placeTimer_->start();
#endif
}
void MainWindow::showStats() {
    if (!wb_ || !inSheets()) return;
    const Range g = grid_->trimmed();
    if (g.r0 == g.r1 && g.c0 == g.c1) { stats_->setText({}); return; }
    double sum = 0;
    int64_t nums = 0, count = 0;
    for (auto& p : grid_->pieces()) wb_->sheet(grid_->sheet())->each(p, [&](int, int, const Cell& x) {
        if (x.value.isBlank()) return;
        ++count;
        if (x.value.isNumber()) { sum += x.value.num(); ++nums; }
    });
    QString t = tr("Count: %1").arg(QLocale(QLocale::English).toString(qlonglong(count)));
    const std::string f = wb_->styleAt(grid_->sheet(), grid_->row(), grid_->col()).format;
    auto n = [&](double v) { return qs(formatValue(Value::number(v), f.empty() || f == "@" || isDateFormat(f) ? "#,##0.##########" : f)).remove(QRegularExpression("\\.$")); };
    if (nums) t = tr("Sum: %1     Average: %2     ").arg(n(sum), n(sum / double(nums))) + t;
    stats_->setText(t);
}
void MainWindow::showSaveState() {
    if (!wb_) return;
    const QString why = qs(wb_->saveError());
    const QString now = !why.isEmpty() ? tr("Not saved: %1").arg(why) : wb_->saving() ? tr("Saving...") : draft_ ? tr("Saved as a draft") : tr("Saved");
    if (state_->text() == now) return;
    state_->reserve({tr("Saving..."), draft_ ? tr("Saved as a draft") : tr("Saved")});  // so the rest doesn't move at every change
    state_->setBrief(now == tr("Saved as a draft") ? tr("Draft") : QString());
    state_->setText(now);
    state_->setStyleSheet(why.isEmpty() ? QString() : QString("color: %1; font-weight: 600;").arg(Theme::current().neg.name()));
}
void MainWindow::say(const QString& t) { message_->setText(t); }
void MainWindow::goTo(const QString& where) {
    if (!commitEdit()) return;
    const std::string t = "=" + ss(where.trimmed());
    const auto refs = findRefs(t);
    const int id = refs.size() == 1 ? (refs[0].sheet.empty() ? grid_->sheet() : wb_->sheetByName(refs[0].sheet)) : 0;
    if (!id || refs[0].start != 1 || refs[0].length != t.size() - 1) {
        if (const int s = wb_->sheetByName(t.substr(1))) { goToSheet(s); return; }
        say(tr("Type a cell name such as B12"));
        name_->selectAll();
        return;
    }
    const Range g = refs[0].range;
    goToSheet(id);
    grid_->select(g.r0, g.c0);
    grid_->selectRange(g, g.r0, g.c0);
    grid_->setFocus();
}
void MainWindow::setZoom(double z, bool keep) {
    const double was = grid_->zoom();
    grid_->setZoom(z);
    if (keep && grid_->zoom() != was) viewTimer_->start();  // once the wheel stops
    zoomButton_->setText(QString("%1%").arg(int(grid_->zoom() * 100 + 0.5)));
}

// ---- copy and paste ----

void MainWindow::copy(bool cut) {
    if (!commitEdit()) return;
    const Range g = grid_->trimmed();
    const bool part = grid_->arranged();
    const std::vector<int> rows = part ? grid_->pickedRows() : std::vector<int>();
    if (part && rows.empty()) return;
    if (cut && part && !together(rows)) return;
    const int height = part ? int(rows.size()) : g.r1 - g.r0 + 1;
    if (int64_t(height) * (g.c1 - g.c0 + 1) > 5'000'000) { say(tr("That is too much to copy at once")); return; }
    QString t;
    for (int i = 0; i < height; ++i) {
        const int r = part ? rows[i] : g.r0 + i;
        for (int c = g.c0; c <= g.c1; ++c) {
            if (c > g.c0) t += '\t';
            QString x = qs(wb_->reveal(grid_->sheet(), r, c));
            if (x.contains('\t') || x.contains('\n') || x.contains('"')) x = '"' + x.replace("\"", "\"\"") + '"';
            t += x;
        }
        t += '\n';
    }
    if (height == 1 && g.c0 == g.c1) t = qs(wb_->reveal(grid_->sheet(), part ? rows[0] : g.r0, g.c0));
    auto* m = new QMimeData;
    m->setText(t);
    clip_ = Clip{QUuid::createUuid().toString(), grid_->sheet(), part ? Range{rows.front(), g.c0, rows.back(), g.c1} : g, cut, part && !cut ? rows : std::vector<int>()};
    m->setData(kMime, clip_->token.toLatin1());
    QApplication::clipboard()->setMimeData(m);
    grid_->setMarch(clip_->sheet, grid_->pieces());
}
// Rows of cells from tab-separated text, where quotes can hold line breaks.
static std::vector<QStringList> readTable(const QString& t) {
    std::vector<QStringList> rows(1);
    QString x;
    bool quoted = false;
    for (int i = 0; i < t.size(); ++i) {
        const QChar ch = t[i];
        if (quoted) {
            if (ch == '"' && i + 1 < t.size() && t[i + 1] == '"') { x += '"'; ++i; }
            else if (ch == '"') quoted = false;
            else x += ch;
        } else if (ch == '"' && x.isEmpty() && t.indexOf('"', i + 1) > 0) quoted = true;
        else if (ch == '\t') { rows.back() << x; x.clear(); }
        else if (ch == '\n' || ch == '\r') {
            if (ch == '\r' && i + 1 < t.size() && t[i + 1] == '\n') ++i;
            rows.back() << x;
            x.clear();
            if (i + 1 < t.size()) rows.emplace_back();
        } else x += ch;
    }
    if (!x.isEmpty() || (!t.isEmpty() && t.back() == '\t')) rows.back() << x;
    return rows;
}
void MainWindow::putText(int id, int r, int c, const QString& x) {
    if (const auto why = wb_->setInput(id, r, c, ss(x)); !why || *why == Workbook::kLocked) return;
    Cell t = wb_->sheet(id)->at(r, c);  // a formula Cells can't read stays as text
    t.formula = nullptr;
    t.value = Value::text(ss(x));
    wb_->setCell(id, r, c, t);
}
int MainWindow::firstPicked() const {
    const auto rows = grid_->pickedRows();
    return rows.empty() ? grid_->row() : rows.front();
}
void MainWindow::paste(bool valuesOnly) {
    if (!commitEdit()) return;
    const QMimeData* m = QApplication::clipboard()->mimeData();
    if (!m) return;
    const int id = grid_->sheet();
    const Range to = grid_->selection();
    const bool own = clip_ && wb_->sheet(clip_->sheet) && QString::fromLatin1(m->data(kMime)) == clip_->token;
    if (wb_->locked() && (own || m->hasText())) {
        int w = own ? clip_->range.c1 - clip_->range.c0 + 1 : 1;
        if (!own) for (auto& l : readTable(m->text())) w = std::max(w, int(l.size()));
        for (int c = to.c0; c <= std::min(std::max(to.c0 + w - 1, grid_->trimmed().c1), kMaxCols - 1); ++c) if (!readyToWrite(this, wb_.get(), id, c)) return;
    }
    if (own) {
        const Clip k = *clip_;
        const bool lists = !k.rows.empty() || grid_->arranged();
        const int h = k.rows.empty() ? k.range.r1 - k.range.r0 + 1 : int(k.rows.size()), w = k.range.c1 - k.range.c0 + 1;
        if (to.r0 + h > kMaxRows || to.c0 + w > kMaxCols) { say(tr("There isn't enough room to paste here")); return; }
        // Fill the selection when it is a whole number of copies
        const int tall = grid_->arranged() ? int(grid_->pickedRows().size()) : to.r1 - to.r0 + 1;
        int down = tall < h || tall % h ? 1 : tall / h, across = (to.c1 - to.c0 + 1) % w ? 1 : (to.c1 - to.c0 + 1) / w;
        if (k.cut || int64_t(down) * across * h * w > 5'000'000) down = across = 1;
        if (lists) {  // one row at a time, onto the rows that show
            const auto dest = grid_->rowsFrom(firstPicked(), h * down);
            if (int(dest.size()) < h * down) { say(tr("There isn't enough room to paste here")); return; }
            if (k.cut && !together(dest)) return;
            change([&] {
                if (k.cut && !valuesOnly) { wb_->moveCells(k.sheet, k.range, id, dest[0], to.c0); return; }
                std::vector<int> from;
                for (int i = 0; i < h * down; ++i) from.push_back(k.rows.empty() ? k.range.r0 + i % h : k.rows[i % h]);
                // Copies to the right repeat the first one, which may have covered the cells it came from
                for (int b = 0; b < across; ++b) {
                    if (id == k.sheet && b) { for (size_t i = 0; i < dest.size(); ++i) for (int c = 0; c < w; ++c) {
                        Cell x = wb_->sheet(id)->at(dest[i], to.c0 + c);
                        if (x.formula) x.formula = offsetRefs(x.formula, 0, b * w);
                        if (valuesOnly) x.style = wb_->sheet(id)->at(dest[i], to.c0 + b * w + c).style;
                        x.spilled = false;
                        wb_->setCell(id, dest[i], to.c0 + b * w + c, x);
                    } }
                    else wb_->copyRows(k.sheet, from, k.range.c0, k.range.c1, id, dest, to.c0 + b * w, valuesOnly);
                }
            }, !k.cut);
            grid_->selectRange({dest.front(), to.c0, dest.back(), to.c0 + w * across - 1}, dest.front(), to.c0);
            return;
        }
        change([&] {
            if (valuesOnly) {
                std::vector<Value> v;
                for (int r = 0; r < h; ++r) for (int c = 0; c < w; ++c) v.push_back(wb_->valueAt(k.sheet, k.range.r0 + r, k.range.c0 + c));
                for (int r = 0; r < h * down; ++r) for (int c = 0; c < w * across; ++c) {
                    Cell x;
                    x.style = wb_->sheet(id)->at(to.r0 + r, to.c0 + c).style;
                    x.value = v[size_t(r % h) * w + c % w];
                    wb_->setCell(id, to.r0 + r, to.c0 + c, x);
                }
            } else if (k.cut) wb_->moveCells(k.sheet, k.range, id, to.r0, to.c0);
            else for (int a = 0; a < down; ++a) for (int b = 0; b < across; ++b)
                if (!(id == k.sheet && to.r0 + a * h == k.range.r0 && to.c0 + b * w == k.range.c0)) wb_->copyCells(k.sheet, k.range, id, to.r0 + a * h, to.c0 + b * w);
        }, !k.cut);
        grid_->selectRange({to.r0, to.c0, to.r0 + h * down - 1, to.c0 + w * across - 1}, to.r0, to.c0);
        return;
    }
    if (!m->hasText()) { say(tr("There is nothing here that can be pasted into cells")); return; }
    const auto rows = readTable(m->text());
    int w = 0;
    for (auto& r : rows) w = std::max(w, int(r.size()));
    if (!w) return;
    if (to.r0 + int(rows.size()) > kMaxRows || to.c0 + w > kMaxCols) { say(tr("There isn't enough room to paste here")); return; }
    if (grid_->arranged()) {
        const bool single = rows.size() == 1 && w == 1;
        const auto dest = single ? grid_->pickedRows() : grid_->rowsFrom(firstPicked(), int(rows.size()));
        if (dest.empty() || (!single && dest.size() < rows.size())) { say(tr("There isn't enough room to paste here")); return; }
        int right = single ? grid_->trimmed().c1 : to.c0 + w - 1;
        if (const int own = wb_->rowColumnsAt(id); single && own > to.c0) right = std::min(right, own - 1);
        change([&] {
            wb_->makeRoom(id, right);
            for (size_t i = 0; i < dest.size(); ++i) for (int c = to.c0; c <= right; ++c) {
                const QStringList& line = rows[single ? 0 : i];
                if (const int at = single ? 0 : c - to.c0; at < line.size()) putText(id, dest[i], c, line[at]);
            }
        });
        grid_->selectRange({dest.front(), to.c0, dest.back(), right}, dest.front(), to.c0);
        return;
    }
    const bool one = rows.size() == 1 && w == 1;  // one value fills the whole selection
    Range area = one ? Range{to.r0, to.c0, std::min(to.r1, std::max(to.r0, grid_->trimmed().r1)), std::min(to.c1, std::max(to.c0, grid_->trimmed().c1))} : Range{to.r0, to.c0, to.r0 + int(rows.size()) - 1, to.c0 + w - 1};
    if (const int own = wb_->rowColumnsAt(id); one && own > area.c0) area.c1 = std::min(area.c1, own - 1);
    change([&] {
        if (std::any_of(rows.begin(), rows.end(), [](auto& l) { return std::any_of(l.begin(), l.end(), [](auto& x) { return !x.isEmpty(); }); })) wb_->makeRoom(id, area.c1);
        auto put = [&](int r, int c, const QString& x) { putText(id, r, c, x); };
        if (one) { for (int r = area.r0; r <= area.r1; ++r) for (int c = area.c0; c <= area.c1; ++c) put(r, c, rows[0][0]); }
        else for (int r = 0; r < int(rows.size()); ++r) for (int c = 0; c < rows[r].size(); ++c) put(to.r0 + r, to.c0 + c, rows[r][c]);
    });
    grid_->selectRange(area, to.r0, to.c0);
}

// ---- find ----

void MainWindow::findDialog() {
    if (!commitEdit()) return;
    if (!find_) {
        find_ = new QDialog(this);
        find_->setWindowTitle(tr("Find and replace"));
        auto* g = new QGridLayout(find_);
        findText_ = new QLineEdit;
        withText_ = new QLineEdit;
        auto* l1 = new QLabel(tr("&Find"));
        auto* l2 = new QLabel(tr("Replace &with"));
        l1->setBuddy(findText_);
        l2->setBuddy(withText_);
        matchCase_ = new QCheckBox(tr("Match &capital letters"));
        whole_ = new QCheckBox(tr("&Whole cell only"));
        found_ = new QLabel;
        found_->setObjectName("muted");
        g->addWidget(l1, 0, 0);
        g->addWidget(findText_, 0, 1, 1, 4);
        g->addWidget(l2, 1, 0);
        g->addWidget(withText_, 1, 1, 1, 4);
        g->addWidget(matchCase_, 2, 1, 1, 2);
        g->addWidget(whole_, 2, 3, 1, 2);
        g->addWidget(found_, 3, 0, 1, 5);
        auto add = [&](const QString& t, int col, std::function<void()> fn, bool main = false) {
            auto* b = new QPushButton(t);
            b->setAutoDefault(main);
            b->setDefault(main);
            if (main) b->setProperty("primary", true);
            connect(b, &QPushButton::clicked, this, [fn] { fn(); });
            g->addWidget(b, 4, col);
        };
        auto options = [this] { return matchCase_->isChecked() ? Qt::CaseSensitive : Qt::CaseInsensitive; };
        add(tr("Replace a&ll"), 1, [this] {
            int n = 0;
            change([&] { for (int id : std::vector<int>(wb_->order())) n += wb_->replaceAll(id, ss(findText_->text()), ss(withText_->text()), matchCase_->isChecked(), whole_->isChecked()); });
            found_->setText(n == 1 ? tr("Replaced 1 cell") : tr("Replaced %1 cells").arg(n));
        });
        add(tr("&Replace"), 2, [this, options] {
            const int id = grid_->sheet(), r = grid_->row(), c = grid_->col();
            QString t = qs(wb_->inputText(id, r, c));
            const QString what = findText_->text();
            if (!what.isEmpty() && (whole_->isChecked() ? t.compare(what, options()) == 0 : t.contains(what, options()))) {
                if (whole_->isChecked()) t = withText_->text(); else t.replace(what, withText_->text(), options());
                std::optional<std::string> why;
                change([&] { why = wb_->setInput(id, r, c, ss(t)); });
                if (why) { found_->setText(tr("%1 was not changed: %2").arg(qs(cellName(r, c)), qs(*why))); return; }
            }
            findNext(1);
        });
        add(tr("&Previous"), 3, [this] { findNext(-1); });
        add(tr("&Next"), 4, [this] { findNext(1); }, true);
        find_->setMinimumWidth(460);
    }
    find_->show();
    find_->raise();
    find_->activateWindow();
    findText_->setFocus();
    findText_->selectAll();
}
void MainWindow::findNext(int dir) {
    std::vector<CellKey> all;
    int at = -1;  // in sheet order
    const auto& order = wb_->order();
    const CellKey now = key(grid_->sheet(), grid_->row(), grid_->col());
    bool passed = false;
    for (int id : order) {
        for (CellKey k : wb_->find(id, ss(findText_->text()), matchCase_->isChecked(), whole_->isChecked())) {
            if (!passed && id == grid_->sheet() && (dir > 0 ? k > now : k >= now)) { passed = true; at = int(all.size()); }
            all.push_back(k);
        }
        if (!passed && id == grid_->sheet()) { passed = true; at = int(all.size()); }
    }
    if (all.empty()) { found_->setText(tr("Nothing found")); return; }
    const int n = int(all.size());
    const int i = ((dir > 0 ? at : at - 1) % n + n) % n;
    goToSheet(keySheet(all[i]));
    grid_->select(keyRow(all[i]), keyCol(all[i]));
    found_->setText(tr("%1 of %2").arg(i + 1).arg(n));
    find_->activateWindow();
}

// ---- functions ----

void MainWindow::functionList() {
    QDialog d(this);
    d.setWindowTitle(tr("Functions"));
    d.resize(640, 520);
    auto* v = new QVBoxLayout(&d);
    auto* q = new QLineEdit;
    q->setPlaceholderText(tr("Search by name or what it does"));
    auto* l = new QListWidget;
    auto* about = new QLabel;
    about->setWordWrap(true);
    about->setTextFormat(Qt::PlainText);
    about->setMinimumHeight(48);
    v->addWidget(q);
    v->addWidget(l, 1);
    v->addWidget(about);
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Cancel);
    auto* use = bb->addButton(tr("Use in this cell"), QDialogButtonBox::AcceptRole);
    use->setProperty("primary", true);
    v->addWidget(bb);
    auto add = [&](const QString& n, const QString& group, const QString& args, const QString& help) {
        auto* i = new QListWidgetItem(n + "     " + help, l);
        i->setData(Qt::UserRole, n);
        i->setData(Qt::UserRole + 1, n + "(" + args + ")\n" + help + "  [" + group + "]");
    };
    for (auto& f : wb_->engine().functions()) {
        QStringList a;
        for (auto& p : f.params) a << (p.hasDefault ? "[" + qs(p.name) + "]" : qs(p.name));
        add(qs(f.name), tr("Custom"), a.join(", "), qs(f.description));
    }
    for (auto& f : builtinFunctions()) add(f.name, f.group, f.args, f.help);
    connect(l, &QListWidget::currentItemChanged, &d, [&](QListWidgetItem* i) { about->setText(i ? i->data(Qt::UserRole + 1).toString() : QString()); });
    connect(q, &QLineEdit::textChanged, &d, [&](const QString& t) {
        QListWidgetItem *first = nullptr, *named = nullptr;
        for (int i = 0; i < l->count(); ++i) {
            const bool ok = l->item(i)->data(Qt::UserRole + 1).toString().contains(t, Qt::CaseInsensitive);
            l->item(i)->setHidden(!ok);
            if (ok && !first) first = l->item(i);
            const QString n = l->item(i)->data(Qt::UserRole).toString();
            if (n.startsWith(t, Qt::CaseInsensitive) && (!named || n.compare(t, Qt::CaseInsensitive) == 0)) named = l->item(i);
        }
        l->setCurrentItem(named ? named : first);
    });
    connect(l, &QListWidget::itemDoubleClicked, &d, &QDialog::accept);
    connect(bb, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    l->setCurrentRow(0);
    use->setVisible(inSheets());  // there is no cell in sight otherwise
    if (!d.exec() || !l->currentItem() || !inSheets()) return;
    const QString n = l->currentItem()->data(Qt::UserRole).toString() + "(";
    if (!grid_->editing()) beginEdit("=" + n, false, true);
    else { if (active_->text().isEmpty()) active_->insertPlainText("="); active_->insertPlainText(n); }
    active_->setFocus();
}
void MainWindow::showPanel(bool on) {
    if (!on && !panel_->leaveDraft()) { panelAct_->setChecked(true); return; }
    if (on && ai_->isVisibleTo(this)) { ai_->hide(); aiAct_->setChecked(false); }
    panel_->setVisible(on);
    panelAct_->setChecked(on);
    if (on) panel_->refresh(); else grid_->setFocus();
}
void MainWindow::showAssistant(bool on) {
    // The two panels share one place
    if (on && panelAct_->isChecked()) { showPanel(false); if (panelAct_->isChecked()) { aiAct_->setChecked(false); return; } }
    ai_->setVisible(on);
    aiAct_->setChecked(on);
    if (on) ai_->opened(); else grid_->setFocus();
}
static QString fingerprint(const std::vector<Script>& s) {
    QCryptographicHash h(QCryptographicHash::Sha256);
    for (auto& x : s) for (auto& t : {x.name, x.source}) {
        h.addData(QByteArray::number(qulonglong(t.size())) + ":");
        h.addData(QByteArray::fromStdString(t));
    }
    return h.result().toHex();
}
bool MainWindow::approved() const { return QSettings().value("allowedFunctions").toStringList().contains(fingerprint(wb_->scripts())); }
void MainWindow::approve() {
    if (wb_->scripts().empty()) return;
    QSettings s;
    QStringList l = s.value("allowedFunctions").toStringList();
    const QString f = fingerprint(wb_->scripts());
    l.removeAll(f);
    l.prepend(f);
    s.setValue("allowedFunctions", l.mid(0, 500));
}
void MainWindow::allowScripts() {
    if (!commitEdit()) return;
    wb_->setScriptsAllowed(true);
    approve();
    refresh();
    panel_->refresh();
    say(tr("This workbook's functions are on"));
}

// ---- files ----

// Beside the open workbook, or in the default folder when it has no place of its own yet
QString MainWindow::folderNow() const { return draft_ ? Prefs::saveFolder() : QFileInfo(path_).path(); }
void MainWindow::openDialog() {
    const QString p = QFileDialog::getOpenFileName(this, tr("Open workbook"), folderNow(),
        tr("Workbooks (*.cells *.xlsx *.xlsm *.xltx *.xltm);;Cells workbook (*.cells);;Excel workbook (*.xlsx *.xlsm *.xltx *.xltm)"));
    if (!p.isEmpty()) openWorkbook(p);
}
void MainWindow::importDialog() {
    if (!commitEdit()) return;
    QSettings s;
    const QString from = s.value("importFolder", QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)).toString();
    const QString p = QFileDialog::getOpenFileName(this, tr("Import Excel workbook"), from, tr("Excel workbook (*.xlsx *.xlsm *.xltx *.xltm)"));
    if (p.isEmpty()) return;
    s.setValue("importFolder", QFileInfo(p).absolutePath());
    importWorkbook(p);
}
void MainWindow::showImport(const QString& file, const ImportReport& r) {
    const QLocale l(QLocale::English);
    const QString what = tr("%1 %2, %3 cells and %4 formulas").arg(r.sheets).arg(r.sheets == 1 ? tr("sheet") : tr("sheets"), l.toString(qulonglong(r.cells)), l.toString(qulonglong(r.formulas)));
    say(r.titled.empty() ? tr("Imported %1: %2").arg(file, what) : r.titled.size() == 1 ? tr("Imported %1: %2. The first row of %3 became its column titles").arg(file, what, qs(r.titled[0])) : tr("Imported %1: %2. The first row became the column titles in %3 sheets").arg(file, what).arg(r.titled.size()));
    if (r.clean()) return;
    auto* d = new QDialog(this);
    d->setObjectName("importReport");
    d->setAttribute(Qt::WA_DeleteOnClose);
    d->setWindowTitle(tr("Imported from Excel"));
    auto* v = new QVBoxLayout(d);
    v->setContentsMargins(18, 16, 18, 14);
    v->setSpacing(10);
    QStringList lines;
    if (r.fixedCount && !r.saved) lines << tr("Formulas that use something Cells doesn't have yet: %1. They don't show an answer.").arg(l.toString(qulonglong(r.fixedCount)));
    else if (r.fixedCount) lines << (r.fixedCount == 1 ? tr("1 formula uses something Cells doesn't have yet. It shows Excel's last value and won't update.")
                                                 : tr("%1 formulas use something Cells doesn't have yet. They show Excel's last values and won't update.").arg(l.toString(qulonglong(r.fixedCount))));
    if (r.differsCount) lines << (r.differsCount == 1 ? tr("1 formula gives a different answer than it did in Excel.") : tr("%1 formulas give a different answer than they did in Excel.").arg(l.toString(qulonglong(r.differsCount))));
    if (!r.left.empty()) lines << tr("Some things weren't brought over. They're listed below.");
    auto* head = new QLabel(tr("%1 is now a Cells workbook, with %2. The Excel file hasn't changed.").arg(file, what) + (lines.isEmpty() ? "" : "\n\n" + lines.join("\n")));
    head->setTextFormat(Qt::PlainText);
    head->setWordWrap(true);
    auto* list = new QPlainTextEdit(qs(r.text(*wb_)));
    list->setReadOnly(true);
    list->setLineWrapMode(QPlainTextEdit::NoWrap);
    list->setAccessibleName(tr("What changed"));
    auto* box = new QDialogButtonBox;
    auto* copyList = box->addButton(tr("Copy list"), QDialogButtonBox::ActionRole);
    auto* ok = box->addButton(tr("OK"), QDialogButtonBox::AcceptRole);
    ok->setProperty("primary", true);
    ok->setDefault(true);
    connect(copyList, &QPushButton::clicked, d, [list] { QApplication::clipboard()->setText(list->toPlainText()); });
    connect(ok, &QPushButton::clicked, d, &QDialog::accept);
    v->addWidget(head);
    v->addWidget(list, 1);
    v->addWidget(box);
    d->resize(720, 440);
    ok->setFocus();
    d->open();
}
void MainWindow::saveAsDialog() {
    QString p = QFileDialog::getSaveFileName(this, tr("Save as"), draft_ ? folderNow() + "/" + QFileInfo(path_).fileName() : path_, tr("Cells workbook (*.cells)"));
    if (p.isEmpty()) return;
    if (!p.endsWith(".cells", Qt::CaseInsensitive)) {
        p += ".cells";
        if (QFile::exists(p) && QMessageBox::question(this, tr("Save as"), tr("%1 already exists. Replace it?").arg(QFileInfo(p).fileName())) != QMessageBox::Yes) return;
    }
    saveTo(p);
}
void MainWindow::recentMenu(QMenu* m) {
    m->clear();
    for (auto& p : QSettings().value("recent").toStringList())
        if (QFile::exists(p)) m->addAction(QFileInfo(p).fileName().replace('&', "&&") + "   " + QDir::toNativeSeparators(QFileInfo(p).path()).replace('&', "&&"), this, [p] { openWorkbook(p); });
    const auto drafts = QDir(draftsDir()).entryInfoList({"*.cells"}, QDir::Files, QDir::Time);
    if (!drafts.isEmpty()) m->addSection(tr("Drafts"));
    for (auto& d : drafts.mid(0, 10)) m->addAction(d.completeBaseName(), this, [f = d.filePath()] { openWorkbook(f); });
    if (m->isEmpty()) m->addAction(tr("Nothing yet"))->setEnabled(false);
}

// ---- sheets that follow an Excel file ----

SyncDialog* MainWindow::syncDialog(const QString& file) {
    if (!commitEdit() || !mayEdit()) return nullptr;
    if (sync_->off && sync_->off()) { say(tr("Only the computer that shares this workbook can sync it with a file")); return nullptr; }
    const Sync now = wb_->sheet(grid_->sheet())->sync;
    QString from = file;
    if (from.isEmpty() && now.on()) {
        from = SourceFile::find(now).path;
        if (from.isEmpty()) from = qs(now.path + "/" + now.pattern);
    }
    if (from.isEmpty()) {
        QSettings q;
        from = QFileDialog::getOpenFileName(this, tr("Choose the Excel file to sync with"), q.value("syncFolder", QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)).toString(), tr("Excel workbook (*.xlsx *.xlsm *.xltx *.xltm)"));
        if (from.isEmpty()) return nullptr;
        q.setValue("syncFolder", QFileInfo(from).path());
    }
    auto* d = new SyncDialog(this, *wb_, grid_->sheet());
    d->setAttribute(Qt::WA_DeleteOnClose);
    QString why;
    if (!d->setFile(from, &why) && !now.on()) {
        delete d;
        QMessageBox::warning(this, tr("Can't read this file"), tr("%1\n\n%2").arg(QFileInfo(from).fileName(), why));
        return nullptr;
    }
    connect(d, &QDialog::accepted, this, [this, d] { applySync(*d); });
    d->open();
    return d;
}
void MainWindow::applySync(const SyncDialog& d) {
    int id = grid_->sheet();
    if (d.stopped()) {
        change([&] { wb_->setSync(id, {}); });
        say(tr("This sheet keeps its rows and doesn't follow the file any more"));
        return;
    }
    Sync s = d.sync();
    SyncResult r;
    std::string why;
    bool ok = false;
    const bool fresh = d.fresh();
    if (!change([&] {
        if (fresh) {
            std::string name = ss(d.sheetName());
            if (name.empty()) name = "Synced";
            id = wb_->addSheet(name);
        }
        const auto titles = wb_->sheet(id)->colTitle;
        for (auto& [c, n] : s.cols) if (!titles.count(c)) wb_->setColumnTitle(id, c, n);
        wb_->setSync(id, s);
        for (auto& n : d.added()) if (const int c = wb_->freeColumn(id); c >= 0) {
            wb_->setColumnTitle(id, c, n);
            s = wb_->sheet(id)->sync;  // its columns may have moved
            s.cols[c] = n;
            wb_->setSync(id, s);
        }
        ok = wb_->syncRows(id, d.table(), ss(d.file().name()), ss(d.file().stamp), r, &why);
    })) return;
    SheetSync::allow(s);
    sync_->done(id, d.file().stamp);
    if (fresh) { goToSheet(id); const int n = int(s.cols.size()); const uint64_t was = wb_->lastChange(); grid_->autoFit(false, 0, n - 1); if (wb_->lastChange() != was) wb_->joinLast(); refresh(); }
    if (ok) say(tr("Synced with %1: %2").arg(d.file().name(), qs(r.text())));
    else QMessageBox::warning(this, tr("Not synced"), qs(why));
    showSync();
}
void MainWindow::syncNow() {
    const Sheet* s = wb_ ? wb_->sheet(grid_->sheet()) : nullptr;
    if (!s || !s->sync.on() || !commitEdit() || !mayEdit()) return;
    if (sync_->off && sync_->off()) { say(tr("Only the computer that shares this workbook can sync it with a file")); return; }
    SheetSync::allow(s->sync);  // the bar says which file it is
    sync_->check(s->id);
}
void MainWindow::showSync() {
    const Sheet* s = wb_ ? wb_->sheet(grid_->sheet()) : nullptr;
    const bool on = s && s->sync.on() && inSheets();
    syncBar_->setVisible(on);
    if (!on) return;
    const Sync& y = s->sync;
    const auto& now = sync_->state(s->id);
    const bool away = sync_->off && sync_->off(), ok = away || SheetSync::allowed(y);
    const QString file = y.pattern.empty() ? QFileInfo(qs(y.path)).fileName() : qs(y.pattern);
    auto at = [](const QDateTime& t) { const QLocale l; return t.date() == QDate::currentDate() ? tr("today %1").arg(l.toString(t.time(), QLocale::ShortFormat)) : l.toString(t, QLocale::ShortFormat); };
    QString t;
    if (!ok) t = tr("This sheet follows %1. Cells doesn't read that file until you turn it on for this computer.").arg(syncPlace(y));
    else if (!now.problem.isEmpty() && !away) t = tr("Not synced with %1. %2 The sheet stays as it was.").arg(file, now.problem);
    else {
        t = tr("Synced with %1").arg(file);
        if (y.when) t += tr(". Last change %1: %2").arg(at(QDateTime::fromSecsSinceEpoch(y.when)), qs(y.note));
        if (now.reading) t += tr(". Reading the file...");
        else if (now.checked && !away) t += tr(". Checked %1").arg(at(QDateTime::fromMSecsSinceEpoch(now.checked)));
        if (!y.automatic) t += tr(". Only when you choose Sync now");
    }
    const bool bad = !ok || (!now.problem.isEmpty() && !away);
    syncBar_->setProperty("bad", bad);
    syncBar_->style()->unpolish(syncBar_);
    syncBar_->style()->polish(syncBar_);
    syncText_->setText(t);
    syncNow_->setText(ok ? tr("Sync now") : tr("Turn on"));
    syncNow_->setEnabled(!now.reading);
    syncNow_->setVisible(!away);
    syncSettings_->setVisible(!away);
}

// ---- sharing ----

QString MainWindow::whyNot() const {
#ifdef CELLS_SHARING
    if (auto* c = qobject_cast<ShareClient*>(share_.get())) {
        if (c->state() == ShareClient::Live) return tr("You can view this workbook, but not change it");
        if (c->state() == ShareClient::Over) return tr("This workbook is no longer shared with you. Choose Share in the File menu to keep it as your own");
        return c->canEdit() ? tr("You can change this workbook again when %1 is back").arg(c->hostName()) : tr("You can view this workbook, but not change it");
    }
#endif
    return tr("This workbook can't be changed now");
}
bool MainWindow::mayEdit() {
    if (!wb_->readOnly) return true;
    say(whyNot());
    return false;
}
struct KeyClock : QObject {  // when a key was last pressed
    QElapsedTimer last;
    KeyClock() : QObject(qApp) { qApp->installEventFilter(this); }
    bool eventFilter(QObject*, QEvent* e) override { if (e->type() == QEvent::KeyPress || e->type() == QEvent::InputMethod) last.restart(); return false; }
    static KeyClock& get() { static QPointer<KeyClock> k; if (!k) k = new KeyClock; return *k; }
};
// Changes from others wait while the person is in the middle of something that is about a certain row or column
bool MainWindow::holdBack() const {
    if (box_ || tabs_->held() || QApplication::activePopupWidget()) return true;
    for (const QWidget* m = QApplication::activeModalWidget(); m; m = m->parentWidget()) if (m == this) return true;
    if (QGuiApplication::mouseButtons() != Qt::NoButton && isActiveWindow()) return true;
    QWidget* f = QApplication::focusWidget();
    const bool page = f && (faces_->isAncestorOf(f) || reports_->isAncestorOf(f)) && (qobject_cast<QLineEdit*>(f) || qobject_cast<QPlainTextEdit*>(f) || qobject_cast<QTextEdit*>(f));
    return page && KeyClock::get().last.isValid() && KeyClock::get().last.elapsed() < 1500;
}
void MainWindow::beforeOthers() {
    if (!wb_) return;
    if (inInterfaces()) faces_->flush(); else if (inReports()) reports_->flush();
    axes_.clear();
    for (int id : wb_->order()) axes_[id] = {wb_->sheet(id)->rowIds, wb_->sheet(id)->colIds};
}
void MainWindow::afterOthers(bool) {
    if (!wb_) return;
    auto now = [this](int id, bool rows, int at) {
        const Sheet* s = wb_->sheet(id);
        const auto was = axes_.find(id);
        if (!s || was == axes_.end()) return -1;
        const AxisPtr& a = rows ? was->second.first : was->second.second;
        const AxisPtr& b = rows ? s->rowIds : s->colIds;
        if (at < 0 || a == b) return at;
        const int64_t n = b->find(a->idAt(at));
        return n < (rows ? kMaxRows : kMaxCols) ? int(n) : -1;
    };
    const QString t = message_->text();
    bool gone = false;
    if (!grid_->follow(now) && grid_->editing()) { const int id = grid_->editSheet(); const bool sheet = wb_->sheet(id); if (!sheet) { grid_->stopEdit(); bar_->hideHelp(); error_->hide(); } else cancelEdit(); gone = true; }
    if (clip_) {
        Clip k = *clip_;
        auto map = [&](int& v, bool rows) { v = now(k.sheet, rows, v); return v >= 0; };
        const int h = k.range.r1 - k.range.r0, w = k.range.c1 - k.range.c0;
        bool ok = map(k.range.r0, true) && map(k.range.r1, true) && map(k.range.c0, false) && map(k.range.c1, false) && k.range.c1 - k.range.c0 == w && (!k.rows.empty() || k.range.r1 - k.range.r0 == h);
        for (int& r : k.rows) ok = ok && map(r, true);
        if (ok) clip_ = k; else { clip_.reset(); grid_->setMarch(0, {}); }
    }
    if (painter_) { int r = painter_->range.r0, c = painter_->range.c0; if (now(painter_->sheet, true, r) != r || now(painter_->sheet, false, c) != c) { painter_.reset(); paint_->setChecked(false); } }
    faces_->follow(now);
    refresh();
    if (gone) say(tr("Somebody deleted the row or column you were typing in"));
    else if (message_->text().isEmpty()) say(t);
}
#ifdef CELLS_SHARING
static QString myName() { Profile p; Prefs::profile(p, nullptr); return qs(p.name); }

ShareDialog* MainWindow::shareDialog() {
    if (!shareDialog_) {
        shareDialog_ = new ShareDialog(this);
        connect(shareDialog_, &ShareDialog::startWanted, this, [this] { QString why; if (!startSharing(&why)) QMessageBox::warning(shareDialog_, tr("Share"), tr("This workbook can't be shared now.\n\n%1").arg(why)); });
        connect(shareDialog_, &ShareDialog::stopWanted, this, &MainWindow::stopSharing);
        connect(shareDialog_, &ShareDialog::leaveWanted, this, &MainWindow::stopSharing);
    }
    shareDialog_->setSession(share_.get());
    shareDialog_->show();
    shareDialog_->raise();
    shareDialog_->activateWindow();
    return shareDialog_;
}
JoinDialog* MainWindow::joinDialog() {
    auto* d = new JoinDialog(this, myName());
    d->setAttribute(Qt::WA_DeleteOnClose);
    d->opened = [this](ShareClient* c, const QByteArray& file) { return joined(c, file); };
    if (const QString t = QApplication::clipboard()->text(); t.size() < 5000) if (Invite i; Invite::read(t, i)) d->setInvite(t.trimmed());
    d->open();
    return d;
}
bool MainWindow::startSharing(QString* why) {
    if (share_) return true;
    if (!wb_ || !commitEdit()) return false;
    auto s = std::make_unique<ShareServer>(*wb_, path_, myName());
    if (!s->start(why)) return false;
    setSession(std::move(s));
    return true;
}
void MainWindow::resumeSharing() {
    const QJsonObject o = ShareStore::read(path_);
    if (o["role"].toString() == "host") {
        if (QString why; !startSharing(&why)) say(tr("This workbook can't be shared now: %1").arg(why));
    } else if (o["role"].toString() == "guest") {
        auto c = std::make_unique<ShareClient>(o, myName());
        c->setPath(path_);
        ShareClient* p = c.get();
        setSession(std::move(c));
        p->start();
    }
}
void MainWindow::setSession(std::unique_ptr<ShareSession> s) {
    if (share_) share_->disconnect(this);
    share_ = std::move(s);
    if (share_) {
        KeyClock::get();
        share_->hold = [this] { return holdBack(); };
        share_->before = [this] { beforeOthers(); };
        share_->after = [this](bool f) { afterOthers(f); };
        connect(share_.get(), &ShareSession::people, this, &MainWindow::showShare);
        connect(share_.get(), &ShareSession::said, this, [this](const QString& t) { QTimer::singleShot(0, this, [this, t] { say(t); }); });
        if (auto* c = qobject_cast<ShareClient*>(share_.get())) c->open = [this](const QByteArray& f) { return replaceWorkbook(f); };
        placeTimer_->start();
    }
    if (shareDialog_) shareDialog_->setSession(share_.get());
    showShare();
}
void MainWindow::stopSharing() {
    if (!share_ || !commitEdit()) return;
    if (auto* h = qobject_cast<ShareServer*>(share_.get())) { h->stop(); h->settle(500); } else if (auto* c = qobject_cast<ShareClient*>(share_.get())) { c->settle(2000); c->leave(); }
    setSession(nullptr);
    say(tr("This workbook isn't shared any more"));
}
void MainWindow::showShare() {
    if (!wb_) return;
    const auto all = share_ ? share_->others() : std::vector<Person>();
    others_->setPeople(all, bool(share_));
    grid_->setPeople(all);
    shareState_->setText(share_ ? share_->status() : QString());
    wb_->readOnly = share_ && !share_->edits();
    viewForAll_->setVisible(bool(share_));
}
Workbook* MainWindow::joined(ShareClient* c, const QByteArray& file) {
    QString name = c->bookName();
    name.remove(QRegularExpression("[\\x00-\\x1f<>:\"/\\\\|?*]"));
    name = name.trimmed().left(100);
    while (name.startsWith('.')) name.remove(0, 1);
    if (name.isEmpty()) name = tr("Workbook");
    const QString dir = Prefs::saveFolder();
    QString path;
    for (int i = 1; ; ++i) { path = clean(dir + "/" + (i == 1 ? tr("%1 (shared)").arg(name) : tr("%1 (shared %2)").arg(name).arg(i)) + ".cells"); if (!QFile::exists(path)) break; }
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly) || f.write(file) != file.size() || !f.flush()) { QMessageBox::warning(this, tr("Join a shared workbook"), tr("The copy can't be saved in %1.\n\n%2").arg(QDir::toNativeSeparators(dir), f.errorString())); f.close(); f.remove(); return nullptr; }
    f.close();
    ShareStore::forget(path);
    MainWindow* w = isEmptyDraft() ? this : new MainWindow;
    if (!w->load(path)) { if (w != this) delete w; QFile::remove(path); return nullptr; }
    if (w != this) w->startView();
    w->show();
    c->setPath(path);
    w->setSession(std::unique_ptr<ShareSession>(c));
    return &w->workbook();
}
// The host sent all of it again, because too much happened to send only that. The file stays where it is.
Workbook* MainWindow::replaceWorkbook(const QByteArray& file) {
    const QString path = path_, fresh = path + ".new", empty = clean(draftsDir() + "/" + QUuid::createUuid().toString(QUuid::WithoutBraces) + ".cells");
    auto fail = [&](const QString& why) -> Workbook* { QFile::remove(fresh); QTimer::singleShot(0, this, [this, why] { say(tr("The shared workbook couldn't be updated: %1").arg(why)); }); return nullptr; };
    QFile f(fresh);
    if (!f.open(QIODevice::WriteOnly) || f.write(file) != file.size() || !f.flush()) return fail(f.errorString());
    f.close();
    std::string why;
    { Workbook test; test.setScriptsAllowed(false); if (!test.open(ss(fresh), &why)) return fail(qs(why)); }
    // What the person was looking at
    struct Had { View view; std::map<int, std::string> titles; std::map<int, ColumnType> types; };
    std::map<int, Had> had;
    for (int id : wb_->order()) { const Sheet* s = wb_->sheet(id); had[id] = {s->view, s->colTitle, s->colType}; }
    const int sheet = grid_->sheet(), r = grid_->row(), c = grid_->col(), page = inInterfaces() ? faces_->page() : 0;
    if (grid_->editing()) cancelEdit();
    if (box_) box_->finish();
    QDir().mkpath(draftsDir());
    auto blank = std::make_unique<Workbook>();  // so that the old file can be closed
    if (!blank->create(ss(empty), &why)) return fail(qs(why));
    setUpdatesEnabled(false);
    attach(std::move(blank), path);
    const bool put = QFile::remove(path) && QFile::rename(fresh, path);
    auto wb = std::make_unique<Workbook>();
    wb->setScriptsAllowed(false);
    wb->setLibrary(Library::load());
    if (!wb->open(ss(put ? path : fresh), &why)) { setUpdatesEnabled(true); return fail(qs(why)); }
    std::swap(wb_, wb);
    const bool ok = wb_->scripts().empty() || approved();
    std::swap(wb_, wb);
    if (ok) wb->setScriptsAllowed(true);
    attach(std::move(wb), path);
    QFile::remove(empty);
    for (auto& [id, h] : had) if (const Sheet* s = wb_->sheet(id); s && s->colTitle == h.titles && s->colType == h.types && !(s->view == h.view)) wb_->setView(id, h.view);
    if (wb_->sheet(sheet)) { goToSheet(sheet); grid_->select(r, c); }
    if (page) showInterfaces(true, page);
    refresh();
    setUpdatesEnabled(true);
    showShare();
    return wb_.get();
}
#endif
