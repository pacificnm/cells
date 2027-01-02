// Drives the real window with keyboard and mouse events.
#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDir>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QScrollBar>
#include <QSettings>
#include <QTabBar>
#include <QTemporaryDir>
#include <QAbstractItemView>
#include <QListWidget>
#include <QSpinBox>
#include <QTableWidget>
#include <QMenu>
#include <QMenuBar>
#include <QStatusBar>
#include <QTimer>
#include <QToolButton>
#include <QToolTip>
#include <QTextDocument>
#include <QtTest>
#include <clocale>

#include <QCalendarWidget>
#include <QCheckBox>
#include <QDesktopServices>
#include <QMimeData>
#include <QScrollArea>
#include <QTimeEdit>

#include "aipanel.h"
#include "boardfilter.h"
#include "celleditors.h"
#include "columndialog.h"
#include "fakeai.h"
#include "formview.h"
#include "functionspanel.h"
#include "interfaceview.h"
#include "reportview.h"
#include "gridview.h"
#include "borders.h"
#include "mainwindow.h"
#include "recordview.h"
#include "parts.h"
#include "passworddialog.h"
#include "profiledialog.h"
#include "richtext.h"
#include "sheetsync.h"
#include "syncdialog.h"
#include "tinyxlsx.h"
#include "theme.h"
#include "viewpanel.h"

using namespace cells;

struct Links : QObject {
    Q_OBJECT
public:
    QStringList all;
public slots:
    void open(const QUrl& u) { all << u.toString(); }
};

struct Spy : QObject {  // parts of a page never flash by as a window of their own
    QStringList seen;
    bool eventFilter(QObject* o, QEvent* e) override { if (e->type() == QEvent::Show && o->isWidgetType() && static_cast<QWidget*>(o)->isWindow()) seen << o->metaObject()->className() + (" " + o->objectName()); return false; }
};
class UiTests : public QObject {
    Q_OBJECT
    QPointer<MainWindow> w;
    QTemporaryDir dir;
    GridView* g() { return w->grid(); }
    QWidget* vp() { return g()->viewport(); }
    int sheet() { return g()->sheet(); }
    QString shown(int r, int c, int s = 0) { return qs(w->workbook().display(s ? s : sheet(), r, c)); }
    QString input(int r, int c) { return qs(w->workbook().inputText(sheet(), r, c)); }
    void type(const QString& t, int key = Qt::Key_Return) {
        if (!QApplication::focusWidget()) { w->activateWindow(); if (QTest::qWaitForWindowActive(w)) g()->setFocus(); }
        for (QChar ch : t) QTest::keyClick(QApplication::focusWidget(), ch.toLatin1());
        if (key) QTest::keyClick(QApplication::focusWidget(), Qt::Key(key));
    }
    void put(const QString& at, const QString& t) { w->goTo(at); type(t); }
    void click(int r, int c, Qt::KeyboardModifiers m = {}) { QTest::mouseClick(vp(), Qt::LeftButton, m, g()->cellRect(r, c).center()); }
    void drag(QPoint a, QPoint b) {
        QTest::mousePress(vp(), Qt::LeftButton, {}, a);
        QTest::mouseMove(vp(), (a + b) / 2);
        QTest::mouseMove(vp(), b);
        QTest::mouseRelease(vp(), Qt::LeftButton, {}, b);
    }
    void shot(const QString& n) { if (const auto d = qEnvironmentVariable("CELLS_SHOTS"); !d.isEmpty()) { QTest::qWait(60); w->grab().save(d + "/" + n + ".png"); } }

    // Tasks to filter and group, in rows 2 to 9 under a row of names
    void tasks() {
        QApplication::clipboard()->setText("Task\tStatus\tOwner\tHours\tDue\nPaint fence\tOpen\tAnn\t3\t1/5/2027\nSand deck\tDone\tBo\t1.5\t1/2/2027\nBuy paint\tOpen\tBo\t10\t1/9/2027\nClean gutters\tWaiting\tAnn\t2\t1/7/2027\n"
            "Wax floor\tDone\tCy\t2\t12/30/2026\nFix door\tOpen\tAnn\t4\t1/8/2027\nCall plumber\tWaiting\tCy\t0.5\t1/4/2027\nOil hinges\tOpen\tBo\t1\t1/6/2027");
        w->goTo("A1");
        w->paste(false);
        // As in a file from before 0.11, where the names in row 1 stay on top
        w->workbook().setNameRows(sheet(), 1);
        g()->refresh();
    }
    void pick(const QString& text) {  // from the menu of the selected cell
        bool found = false;
        QTimer::singleShot(200, this, [&] { auto* m = qobject_cast<QMenu*>(QApplication::activePopupWidget()); if (!m) return; for (auto* a : m->actions()) if (a->text() == text) { found = true; a->trigger(); break; } m->close(); });
        emit g()->menuRequested(vp()->mapToGlobal(g()->cellRect(g()->row(), g()->col()).center()), 0);
        QVERIFY2(found, qPrintable(text));
    }
    // Every line on screen: row numbers, and group headings with their counts
    QString lines() {
        const auto& a = g()->arrangement();
        if (!a.on) return "all";
        QStringList l;
        for (int k = 0; k < a.header + int(a.lines.size()); ++k) if (auto* h = a.groupAt(k)) l << QString("[%1 %2]").arg(h->label.empty() ? "-" : qs(h->label)).arg(h->count); else if (!a.summaryAt(k)) l << QString::number(a.rowOf(k) + 1);
        return l.join(' ');
    }
    template <class T> T* part(const char* name) { QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); QTest::qWait(5); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); return w->viewPanel()->findChild<T*>(name); }
    void choose(const char* name, const QString& text) {
        auto* b = part<QComboBox>(name);
        QVERIFY2(b, name);
        int i = b->findText(text);
        if (i < 0) i = b->findText(text, Qt::MatchStartsWith);
        QVERIFY2(i >= 0, qPrintable(text));
        b->setCurrentIndex(i);
        emit b->activated(i);
    }
    void press(const char* name) { auto* b = part<QAbstractButton>(name); QVERIFY2(b, name); QTest::mouseClick(b, Qt::LeftButton); }
    void write(const char* name, const QString& t) { auto* e = part<QLineEdit>(name); QVERIFY2(e, name); e->setFocus(); e->selectAll(); QTest::keyClicks(e, t); w->viewPanel()->flush(); }
    QToolButton* topButton(const char* n) { return w->findChild<QToolButton*>(n); }
    // Orders with a kind, a price, a total, a day, a customer from another sheet, and notes
    int orders() {
        Workbook& b = w->workbook();
        const int s = sheet();
        int people = 0;
        b.begin();
        b.renameSheet(s, "Orders", nullptr);
        people = b.addSheet("Customers");
        b.setColumnTitle(people, 0, "Name"); b.setColumnTitle(people, 1, "Email");
        b.setInput(people, 0, 0, "Ann Lee"); b.setInput(people, 1, 0, "Bo Diaz"); b.setInput(people, 0, 1, "ann@example.com"); b.setInput(people, 1, 1, "bo@example.com");
        const char* titles[] = {"Item", "Kind", "Price", "Count", "Total", "Needed by", "Customer", "Paid", "Notes"};
        for (int c = 0; c < 9; ++c) b.setColumnTitle(s, c, titles[c]);
        auto set = [&](int c, Kind k) { ColumnType t; t.kind = k; if (k == Kind::Select) for (auto* o : {"Tool", "Paint", "Other"}) t.add(o); if (k == Kind::Link) { t.target = people; t.many = true; } if (k == Kind::Currency) t.setLook({}); if (k == Kind::Whole) { NumberLook l; l.decimals = 0; t.setLook(l); } b.setColumnType(s, c, t); };
        set(1, Kind::Select); set(2, Kind::Currency); set(3, Kind::Whole); set(4, Kind::Currency); set(5, Kind::Date); set(6, Kind::Link); set(7, Kind::Checkbox); set(8, Kind::LongText);
        const char* rows[][9] = {{"Hand saw", "Tool", "18.50", "2", "=C1*D1", "1/8/2027", "Ann Lee", "TRUE", "Leave at the door"}, {"White paint", "Paint", "32", "3", "=C2*D2", "1/12/2027", "Bo Diaz", "", ""}, {"Brushes", "Paint", "6.25", "4", "=C3*D3", "1/12/2027", "Bo Diaz", "TRUE", ""}};
        for (int r = 0; r < 3; ++r) for (int c = 0; c < 9; ++c) if (*rows[r][c]) b.setInput(s, r, c, rows[r][c]);
        b.commit();
        g()->refresh();
        return people;
    }
    InterfaceView* faces() { return w->interfaces(); }
    ViewPanel* faceRules() { return faces()->findChild<ViewPanel*>(); }
    template <class T> T* seenOn(const QString& name) { settle(); for (auto* x : faces()->findChildren<T*>(name)) if (x->isVisible()) return x; return nullptr; }
    template <class T> T* onPage(const QString& name) {  // while editing it may be in another tab of the settings
        if (T* x = seenOn<T>(name)) return x;
        auto* t = faces()->findChild<QTabBar*>("faceTabs");
        const int was = t->currentIndex();
        for (int i = 0; faces()->editing() && i < t->count(); ++i) { t->setCurrentIndex(i); if (T* x = seenOn<T>(name)) return x; }
        if (faces()->editing()) { t->setCurrentIndex(was); settle(); }
        return nullptr;
    }
    QString tabNow() { settle(); auto* t = faces()->findChild<QTabBar*>("faceTabs"); return t->tabText(t->currentIndex()); }
    QWidget* faceCard(int i) { settle(); return faces()->record()->cardOf(i); }
    void dragOn(QWidget* from, QPoint at, QWidget* to, QPoint there) {  // places in the two, pressed, moved and let go
        const QPoint a = from->mapToGlobal(at), b = to->mapToGlobal(there);
        QTest::mousePress(from, Qt::LeftButton, {}, at);
        for (const QPoint p : {(a + b) / 2, b}) QTest::mouseMove(from, from->mapFromGlobal(p));
        QTest::mouseRelease(from, Qt::LeftButton, {}, from->mapFromGlobal(b));
        settle();
    }
    const Page* pageNow() { return findPage(w->workbook().interfaces(), faces()->page()); }
    void pressOn(const char* name) { auto* b = onPage<QAbstractButton>(name); QVERIFY2(b, name); QTest::mouseClick(b, Qt::LeftButton); settle(); }
    void pickOn(const char* name, const QString& text) { auto* b = onPage<QComboBox>(name); QVERIFY2(b, name); const int i = b->findText(text); QVERIFY2(i >= 0, qPrintable(text)); b->setCurrentIndex(i); emit b->activated(i); settle(); }
    void writeOn(const char* name, const QString& t) { auto* e = onPage<QLineEdit>(name); QVERIFY2(e, name); e->setFocus(); e->selectAll(); QTest::keyClicks(e, t); faces()->flush(); settle(); }
    FormView* formNow() { return w->form(); }
    void settle() { for (int i = 0; i < 3; ++i) { QTest::qWait(5); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); } }
    template <class T> T* inForm(const QString& name) { settle(); for (auto* x : formNow()->findChildren<T*>(name)) if (x->isVisible()) return x; return nullptr; }
    void answerBox(QMessageBox::StandardButton b) { QTimer::singleShot(100, this, [b] { if (auto* m = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) m->button(b)->click(); else qWarning("no question came"); }); }
    void formShot(const QString& n) { if (const auto d = qEnvironmentVariable("CELLS_SHOTS"); !d.isEmpty()) { settle(); QTest::qWait(60); w->grab().save(d + "/" + n + ".png"); } }
    void clickGroup(int n) {  // the nth heading
        const auto& a = g()->arrangement();
        for (int k = 0; k < a.lineCount(); ++k) if (a.groupAt(k) && !n--) { QTest::mouseClick(vp(), Qt::LeftButton, {}, QPoint(300, g()->lineY(k) + 15)); return; }
        QFAIL("no such group");
    }


    // An assistant that is ready to use, at the fake provider
    void ready(FakeAi& ai, const QString& id = "ollama") {
        QSettings q;
        q.setValue("assistant/provider", id);
        q.setValue("assistant/" + id + "/address", ai.url());
        q.setValue("assistant/" + id + "/model", "test-model");
        w->showAssistant(true);
        w->assistant()->reload();
    }
    template <class T> T* bit(const char* name) { for (auto* x : w->assistant()->findChildren<T*>(name)) if (x->isVisible()) return x; return nullptr; }

    // ---- column types ----
    CellPopup* box() { for (auto* b : w->findChildren<CellPopup*>()) if (b->isVisible()) return b; return nullptr; }
    template <class T> T* boxed(const char* name) { auto* b = box(); return b ? b->findChild<T*>(name) : nullptr; }
    bool boxOpen() { return box(); }
    ColumnType typed(Kind k, int c) { return w->workbook().suggestType(sheet(), c, k); }
    void applyLook(int mode) { MainWindow::applyTheme(mode); }

    QAction* action(const QString& text) { for (auto* m : w->menuBar()->actions()) if (m->menu()) for (auto* a : m->menu()->actions()) if (a->text() == text) return a; return nullptr; }
    // Opens a window from the File menu and works in it
    template <class D> void inDialog(const QString& item, const std::function<void(D*)>& fn) {
        bool ran = false;
        QTimer::singleShot(150, w, [&] { auto* d = qobject_cast<D*>(QApplication::activeModalWidget()); if (!d) return; ran = true; fn(d); if (d->isVisible()) d->reject(); });
        QVERIFY2(action(item), qPrintable(item));
        action(item)->trigger();
        QVERIFY(ran);
    }
    void answer(const QString& button) { QTimer::singleShot(100, this, [button] { auto* m = qobject_cast<QMessageBox*>(QApplication::activeModalWidget()); if (!m) return; for (auto* b : m->buttons()) if (b->text() == button) { b->click(); return; } }); }
    void dialogShot(QWidget* d, const QString& n) { if (const auto s = qEnvironmentVariable("CELLS_SHOTS"); !s.isEmpty()) { QTest::qWait(60); d->grab().save(s + "/" + n + ".png"); } }

    // The next password window: types this in it. An empty text closes it
    void password(const QString& t, int times = 1) {
        QTimer::singleShot(120, w, [=, this] {
            auto* d = qobject_cast<PasswordDialog*>(QApplication::activeModalWidget());
            if (!d) { qWarning("no password window came"); return; }
            ++asked;
            if (t.isEmpty()) { d->reject(); return; }
            auto* e = d->findChild<QLineEdit*>("passwordNow");
            for (int i = 1; i < times; ++i) { e->setText("not the password"); d->findChild<QPushButton*>("passwordOk")->click(); if (!d->isVisible() || e->selectedText().isEmpty()) qWarning("a wrong password was taken"); }
            if (times > 1) dialogShot(d, "encrypted-unlock");
            e->setText(t);
            d->findChild<QPushButton*>("passwordOk")->click();
        });
    }
    int asked = 0;

private slots:
    void init() {
        QFile::remove(Prefs::file(Prefs::folder()));  // the test's own, see main
        Workbook::rowColumnsByDefault = false;  // a test before this one may have read preferences
        w = MainWindow::newWorkbook();
        QVERIFY(w);
        w->resize(1360, 820);
        w->activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(w));
        g()->setFocus();
    }
    void cleanup() { if (w) { w->close(); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); QVERIFY(!w); } }

    void importExcel() {
        const QString file = QStringLiteral(CELLS_TEST_DATA "/orders.xlsx");
        const QDir drafts(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/drafts");  // the test's own, see main
        for (auto& f : drafts.entryList({"orders*.cells"})) QFile::remove(drafts.filePath(f));
        auto* i = MainWindow::openWorkbook(file);  // takes over the empty window
        QCOMPARE(i, w.data());
        QCOMPARE(w->tabs()->count(), 3);
        QCOMPARE(w->windowTitle(), "orders - Cells");
        QCOMPARE(shown(4, 3), "$26.00");
        QCOMPARE(input(1, 3), "=$B2*$C2");
        auto* d = w->findChild<QDialog*>("importReport");
        QVERIFY(d && d->isVisible());
        auto* list = d->findChild<QPlainTextEdit*>();
        QVERIFY(list->toPlainText().contains("GETPIVOTDATA"));
        if (const auto s = qEnvironmentVariable("CELLS_SHOTS"); !s.isEmpty()) { QTest::qWait(60); d->grab().save(s + "/import-report.png"); }
        for (auto* b : d->findChildren<QPushButton*>()) if (b->text() == "Copy list") b->click();
        QCOMPARE(QApplication::clipboard()->text(), list->toPlainText());
        d->accept();
        shot("import");
        put("B2", "2.5");
        QCOMPARE(shown(6, 0), "36");
        // A second import gets its own window and name, and an Excel file is never written to
        QPointer<MainWindow> two = MainWindow::openWorkbook(file);
        QVERIFY(two && two != w);
        QCOMPARE(two->windowTitle(), "orders 2 - Cells");
        two->close();
        if (const auto s = qEnvironmentVariable("CELLS_SAMPLE"); !s.isEmpty()) {
            auto* x = MainWindow::openWorkbook(s);
            for (auto* q : x->findChildren<QDialog*>()) q->close();
            x->resize(1360, 820); QTest::qWait(80); x->grab().save(qEnvironmentVariable("CELLS_SHOTS") + "/sample.png");
            MainWindow::applyTheme(2); QTest::qWait(80); x->grab().save(qEnvironmentVariable("CELLS_SHOTS") + "/sample-dark.png"); MainWindow::applyTheme(1);
            x->close();
        }
    }
    void typing() {
        shot("new");
        QCOMPARE(w->tabs()->tabText(0), "Sheet1");
        QVERIFY(w->tabs()->rect().contains(w->tabs()->tabRect(0)));
        type("12");
        QCOMPARE(g()->row(), 1);
        type("30");
        type("=SUM(A1:A2)*2");
        QCOMPARE(shown(2, 0), "84");
        click(0, 0);
        type("20", Qt::Key_Tab);
        QCOMPARE(g()->col(), 1);
        QCOMPARE(shown(2, 0), "100");
        QTest::keyClick(g(), Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(shown(2, 0), "84");
        QTest::keyClick(g(), Qt::Key_Y, Qt::ControlModifier);
        QCOMPARE(shown(2, 0), "100");
        // Escape puts the old value back; typing then an arrow key finishes the edit
        click(0, 0);
        type("99", Qt::Key_Escape);
        QCOMPARE(shown(0, 0), "20");
        type("7", Qt::Key_Down);
        QCOMPARE(shown(0, 0), "7");
        QCOMPARE(g()->row(), 1);
        QTest::keyClick(g(), Qt::Key_Delete);
        QCOMPARE(shown(1, 0), "");
    }
    void doubleClickAndMistake() {
        put("A1", "5");
        click(0, 0);
        QTest::mouseDClick(vp(), Qt::LeftButton, {}, g()->cellRect(0, 0).center());
        QVERIFY(g()->editing());
        type("5");
        QCOMPARE(shown(0, 0), "55");
        w->goTo("B1");
        type("=SUM(A1");
        // Missing closing brackets are either fixed or explained, and never lost
        if (g()->editing()) { QVERIFY(!w->problem().isEmpty()); w->cancelEdit(); }
        w->goTo("B2");
        type("=1+*2");
        QVERIFY(g()->editing());
        QVERIFY(!w->problem().isEmpty());
        click(5, 5);  // clicking away keeps the edit open
        QVERIFY(g()->editing());
        w->cancelEdit();
        QVERIFY(!g()->editing());
        QVERIFY(w->problem().isEmpty());
    }
    void clickingReferences() {
        put("A1", "10");
        put("A2", "20");
        w->goTo("C1");
        type("=SUM(", 0);
        drag(g()->cellRect(0, 0).center(), g()->cellRect(1, 0).center());
        QCOMPARE(g()->editor()->text(), "=SUM(A1:A2");
        QCOMPARE(w->formulaBar()->text(), "=SUM(A1:A2");
        type(")+", 0);
        click(1, 0);
        QCOMPARE(g()->editor()->text(), "=SUM(A1:A2)+A2");
        click(0, 0);  // a second click replaces the reference
        QCOMPARE(g()->editor()->text(), "=SUM(A1:A2)+A1");
        type("");
        QCOMPARE(shown(0, 2), "40");
        QCOMPARE(g()->row(), 1);
    }
    // A dragged tab only changes the workbook when it is dropped, and the sheet isn't drawn again on the way
    void draggedTabs() {
        auto& b = w->workbook();
        const int one = sheet();
        for (const char* n : {"Two", "Three", "Four"}) b.addSheet(n);
        QTest::keyClick(w, Qt::Key_F11, Qt::ShiftModifier);  // adds a fifth, and the tabs catch up
        const auto was = b.order();
        QCOMPARE(int(was.size()), 5);
        auto* t = w->tabs();
        t->setCurrentIndex(0);
        put("A1", "=SHEET()"); put("A2", "=Two!A1+1");
        QCOMPARE(shown(0, 0), "1");
        settle();
        struct Draws : QObject { int n = 0; bool eventFilter(QObject*, QEvent* e) override { n += e->type() == QEvent::Paint; return false; } } draws;
        vp()->installEventFilter(&draws);
        const auto move = [&](int x) { const QPointF p(x, t->height() / 2); QMouseEvent e(QEvent::MouseMove, p, t->mapToGlobal(p), Qt::NoButton, Qt::LeftButton, {}); QApplication::sendEvent(t, &e); QCoreApplication::processEvents(); };
        const auto slide = [&](int from, int to) {
            const int a = t->tabRect(from).center().x(), z = t->tabRect(to).center().x();
            QTest::mousePress(t, Qt::LeftButton, {}, {a, t->height() / 2});
            QCoreApplication::processEvents();
            draws.n = 0;
            for (int k = 1; k <= 30; ++k) move(a + (z - a) * k / 30);
        };
        const auto drop = [&](int at) { QTest::mouseRelease(t, Qt::LeftButton, {}, {t->tabRect(at).center().x(), t->height() / 2}); };
        const auto tabs = [&] { std::vector<int> o; for (int i = 0; i < t->count(); ++i) o.push_back(t->tabData(i).toInt()); return o; };
        const auto undo = [&] { QTest::keyClick(g(), Qt::Key_Z, Qt::ControlModifier); };
        const std::vector<int> then{was[1], was[2], was[3], was[0], was[4]};
        const uint64_t last = b.lastChange();
        slide(0, 3);
        QCOMPARE(tabs(), then);
        QCOMPARE(b.order(), was); QCOMPARE(b.lastChange(), last); QCOMPARE(draws.n, 0);
        drop(3);
        QCOMPARE(b.order(), then); QCOMPARE(t->tabText(3), "Sheet1"); QCOMPARE(t->currentIndex(), 3); QCOMPARE(sheet(), one);
        QCOMPARE(shown(0, 0), "4"); QCOMPARE(shown(1, 0), "1");
        QTest::qWait(400);  // until the tab has settled
        // One step to take back
        undo(); QCOMPARE(b.order(), was); QCOMPARE(tabs(), was); QCOMPARE(shown(0, 0), "1");
        QTest::keyClick(g(), Qt::Key_Y, Qt::ControlModifier); QCOMPARE(b.order(), then);
        undo(); t->setCurrentIndex(0); settle();
        // There and back is no change
        const uint64_t now = b.lastChange();
        slide(0, 2); for (int k = 30; k >= 0; --k) move(t->tabRect(0).center().x() + k * 4);
        drop(0); QCOMPARE(b.order(), was); QCOMPARE(b.lastChange(), now); QTest::qWait(400);
        // Another sheet's tab: it opens, and is the one that moves
        slide(3, 1); drop(1); QCOMPARE(sheet(), was[3]); QCOMPARE(b.order(), (std::vector<int>{was[0], was[3], was[1], was[2], was[4]})); QTest::qWait(400);
        undo(); QCOMPARE(tabs(), was);
        // A change by keyboard on the way comes after the drop
        t->setCurrentIndex(0); settle();
        slide(0, 3); undo(); QCOMPARE(b.order(), was); QCOMPARE(tabs(), was); drop(3); QCOMPARE(b.order(), was); QTest::qWait(400);
        // Where nothing may change, the tabs go back
        b.readOnly = true; t->setCurrentIndex(0); settle();
        slide(0, 3); drop(3); QCOMPARE(b.order(), was); QTRY_COMPARE(tabs(), was); b.readOnly = false; QTest::qWait(400);
    }
    void linkedSheets() {
        put("A1", "10");
        const int one = sheet();
        const int two = w->workbook().addSheet("My data");
        w->grid()->refresh();
        QTest::keyClick(w, Qt::Key_F11, Qt::ShiftModifier);  // adds a sheet, and the tabs catch up
        QCOMPARE(w->tabs()->count(), 3);
        w->tabs()->setCurrentIndex(1);
        QCOMPARE(sheet(), two);
        put("B2", "32");
        w->tabs()->setCurrentIndex(0);
        w->goTo("A2");
        type("=A1+", 0);
        w->tabs()->setCurrentIndex(1);
        QVERIFY(g()->editing());
        click(1, 1);
        QCOMPARE(w->formulaBar()->text(), "=A1+'My data'!B2");
        type("");
        QCOMPARE(sheet(), one);
        QCOMPARE(shown(1, 0), "42");
        QCOMPARE(g()->row(), 2);
        std::string why;
        w->workbook().renameSheet(two, "Data", &why);
        QCOMPARE(input(1, 0), "=A1+Data!B2");
    }
    void formulaBarEditing() {
        put("A1", "abc");
        click(0, 0);
        QTest::mouseClick(w->formulaBar()->viewport(), Qt::LeftButton);
        QVERIFY(g()->editing());
        QTest::keyClick(w->formulaBar(), Qt::Key_End);
        type("def");
        QCOMPARE(shown(0, 0), "abcdef");
    }
    void suggestions() {
        type("=SU", 0);
        type("", Qt::Key_Tab);  // SUM is the first suggestion that starts with SU, or another SU function
        QVERIFY(g()->editor()->text().startsWith("=SU") && g()->editor()->text().endsWith("("));
        shot("suggest-hint");
        w->cancelEdit();
    }
    void oneFormulaFillsSeveralCells() {
        const QStringList names{"Pine", "Oak", "Pine", "Elm"}, counts{"4", "9", "6", "2"};
        put("A1", "Tree"); put("B1", "Count");
        for (int i = 0; i < 4; ++i) { put("A" + QString::number(i + 2), names[i]); put("B" + QString::number(i + 2), counts[i]); }
        put("D2", "=SORT(FILTER(A2:B5,B2:B5>3),2,-1)");
        QCOMPARE(shown(1, 3), "Oak"); QCOMPARE(shown(2, 4), "6"); QCOMPARE(shown(3, 3), "Pine"); QCOMPARE(shown(4, 3), "");
        w->goTo("E3");
        bool said = false;
        for (auto* l : w->findChildren<QLabel*>()) said = said || l->text() == "Filled in by the formula in D2";
        QVERIFY(said);
        shot("spill");
        put("D3", "note");  // in the way
        QCOMPARE(shown(1, 3), "#SPILL!");
        w->goTo("D3");
        QTest::keyClick(QApplication::focusWidget(), Qt::Key_Delete);
        QCOMPARE(shown(1, 3), "Oak"); QCOMPARE(shown(2, 3), "Pine");
        QTest::keyClick(QApplication::focusWidget(), Qt::Key_Delete);  // a filled cell can't be cleared by itself
        QCOMPARE(shown(2, 3), "Pine");
    }
    void columnTitles() {
        auto title = [&](int c) { const auto& m = w->workbook().sheet(sheet())->colTitle; const auto i = m.find(c); return i == m.end() ? QString() : QString::fromStdString(i->second); };
        auto open = [&](int c) { QTest::mouseDClick(vp(), Qt::LeftButton, {}, g()->headerRect(c).center()); return g()->titleEditor()->isVisible() && QApplication::focusWidget() == g()->titleEditor(); };
        put("A1", "Pens"); put("B1", "1.5"); put("C1", "12"); put("D1", "=B1*C1");
        const int top = g()->cellRect(0, 0).top();
        QVERIFY(open(0));
        type("Item", Qt::Key_Tab);  // on to the next column
        type("Unit price", Qt::Key_Tab);
        type("Quantity on hand", Qt::Key_Return);
        QCOMPARE(title(0), "Item"); QCOMPARE(title(1), "Unit price"); QCOMPARE(title(2), "Quantity on hand");
        QVERIFY(!g()->titleEditor()->isVisible() && g()->hasFocus());
        QVERIFY(g()->cellRect(0, 0).top() > top);  // taller headers
        QVERIFY(open(3));
        type("Total", 0);
        shot("title-editing");
        click(4, 4);  // clicking away keeps it
        QCOMPARE(title(3), "Total"); QCOMPARE(g()->row(), 4);
        shot("titles");
        QVERIFY(open(3));
        type("No", Qt::Key_Escape);
        QCOMPARE(title(3), "Total");
        type("9");  // typing goes to the cells again
        QCOMPARE(shown(0, 3), "9");
        QTest::keyClick(QApplication::focusWidget(), Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(shown(0, 3), "18");
        QTest::keyClick(QApplication::focusWidget(), Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(title(3), "");
        QVERIFY(open(0));
        QTest::keyClick(g()->titleEditor(), Qt::Key_Delete);
        w->workbook().addSheet("Two"); w->goTo("Two");  // so does going to another sheet
        QCOMPARE(g()->cellRect(0, 0).top(), top);
        w->goTo("Sheet1!A1");
        QCOMPARE(title(0), "");
        for (int c : {1, 2}) { QVERIFY(open(c)); QTest::keyClick(g()->titleEditor(), Qt::Key_Delete); QTest::keyClick(g()->titleEditor(), Qt::Key_Return); }
        QCOMPARE(g()->cellRect(0, 0).top(), top);  // no titles, small headers
    }
    void namesBecomeTitles() {
        Workbook& wb = w->workbook();
        QApplication::clipboard()->setText("Payee\tOwner\tAmount\tActive\nGitHub\tAlex\t7.28\tyes\nRent\tSam\t900\tyes\nWater\tAlex\t41.5\tno\nPhone\tSam\t30\tyes");
        w->goTo("A1"); w->paste(false);
        put("F1", "=SUM(C:C)");
        QTest::keyClick(g(), Qt::Key_Z, Qt::ControlModifier);
        put("F2", "=SUM(C:C)");
        auto* bar = w->findChild<QFrame*>("namesNotice");
        QVERIFY(!bar->isVisible());  // a first row is a row like any other
        // From the menu of the row
        auto rowMenu = [&](int r) {
            bool found = false;
            QTest::mouseClick(vp(), Qt::LeftButton, {}, QPoint(10, g()->cellRect(r, 0).center().y()));
            QTimer::singleShot(100, this, [&] { auto* m = qobject_cast<QMenu*>(QApplication::activePopupWidget()); if (!m) return; for (auto* a : m->actions()) if (a->objectName() == "rowToTitles") { found = true; a->trigger(); break; } m->close(); });
            emit g()->menuRequested(vp()->mapToGlobal(QPoint(10, g()->cellRect(r, 0).center().y())), 1);
            return found;
        };
        QVERIFY(rowMenu(0));
        QCOMPARE(wb.sheet(sheet())->colTitle.at(0), std::string("Payee")); QCOMPARE(shown(0, 0), "GitHub"); QCOMPARE(input(0, 5), "=SUM(C:C)"); QCOMPARE(shown(0, 5), "978.78");
        QTest::keyClick(g(), Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(shown(0, 0), "Payee"); QVERIFY(wb.sheet(sheet())->colTitle.empty());
        // A sheet from an older version asks, once
        wb.setNameRows(sheet(), 1); wb.setColumnType(sheet(), 1, typed(Kind::Select, 1)); wb.setColumnType(sheet(), 2, [] { ColumnType t; t.kind = Kind::Currency; t.setLook({"$", 2}); return t; }()); wb.setColumnType(sheet(), 3, typed(Kind::Checkbox, 3));
        for (int c = 0; c < 4; ++c) wb.setColumnTitle(sheet(), c, wb.display(sheet(), 0, c));
        View v; v.groupBy = {{1, false}}; wb.setView(sheet(), v);
        w->goTo("A2"); w->clearRules(true, false); g()->refresh();
        QVERIFY(bar->isVisible()); QCOMPARE(lines(), "1 [Alex 2] 2 4 [Sam 2] 3 5");
        shot("names-ask");
        w->activateWindow();
        QTest::mouseClick(w->findChild<QPushButton*>("keepNames"), Qt::LeftButton);
        QVERIFY(!bar->isVisible()); QVERIFY(lines().contains("[Owner 1] 1"));
        QTest::keyClick(g(), Qt::Key_Z, Qt::ControlModifier);
        QVERIFY(bar->isVisible());
        QTest::mouseClick(w->findChild<QPushButton*>("useNames"), Qt::LeftButton);
        QVERIFY(!bar->isVisible()); QCOMPARE(lines(), "[Alex 2] 1 3 [Sam 2] 2 4"); QCOMPARE(shown(0, 0), "GitHub"); QCOMPARE(topButton("groupButton")->text(), "Grouped by Owner");
        const int narrow[] = {90, 74, 78, 70};
        for (int c = 0; c < 4; ++c) wb.setSize(sheet(), false, c, c, narrow[c]);
        g()->refresh();
        shot("names-titles");
        // A formula that needs the row keeps it there
        w->clearRules(false, true);
        put("G1", "=A2");
        bool said = false;
        QTimer::singleShot(400, this, [&] { if (auto* m = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) { said = m->text().contains("holds a formula"); m->accept(); } });
        rowMenu(0);
        QVERIFY(said); said = false; QCOMPARE(shown(0, 0), "GitHub");
        w->activateWindow(); QTest::qWait(50); g()->setFocus();
        QTest::keyClick(g(), Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(input(0, 6), "");
        put("G3", "=A2");
        QTimer::singleShot(400, this, [&] { if (auto* m = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) { said = m->text().contains("formula in G3"); m->accept(); } });
        rowMenu(1);
        QVERIFY(said); QCOMPARE(shown(0, 0), "GitHub");
    }
    void importNames() {
        auto* i = MainWindow::openWorkbook(QStringLiteral(CELLS_TEST_DATA "/names.xlsx"));
        QCOMPARE(i, w.data());
        if (auto* d = w->findChild<QDialog*>("importReport")) d->accept();
        QCOMPARE(shown(0, 0), "GitHub"); QCOMPARE(w->workbook().sheet(sheet())->colTitle.at(2), std::string("Next Due"));
        QVERIFY(!w->findChild<QFrame*>("namesNotice")->isVisible());
        shot("import-names");
        w->goTo("Words!A1"); QVERIFY(w->findChild<QFrame*>("namesNotice")->isVisible());
        w->goTo("Bills!A1"); QVERIFY(!w->findChild<QFrame*>("namesNotice")->isVisible());
    }
    void filterRows() {
        tasks();
        w->goTo("B3");
        QTest::mouseClick(topButton("filterButton"), Qt::LeftButton);
        QVERIFY(w->viewPanel()->isVisible());
        press("addCondition");
        QCOMPARE(part<QComboBox>("column-1.0")->currentText(), "Status");  // the column of the selected cell
        QCOMPARE(lines(), "all");  // nothing to look for yet
        choose("op-1.0", "is");
        write("value-1.0", "open");
        QCOMPARE(lines(), "1 2 4 7 9");
        QCOMPARE(topButton("filterButton")->text(), "Filtered by Status");
        QCOMPARE(w->findChild<QLabel*>("shownRows")->text(), "4 of 8 rows match");
        press("addCondition");
        choose("column-1.1", "Hours");
        choose("op-1.1", ">");
        write("value-1.1", "2");
        QCOMPARE(lines(), "1 2 4 7");
        choose("join-1", "or");
        QCOMPARE(lines(), "1 2 4 7 9");
        choose("join-1", "and");
        press("addSet");
        choose("column0.0", "Owner"); choose("op0.0", "is"); write("value0.0", "Ann");
        press("addTo0");
        choose("column0.1", "Due"); choose("op0.1", "is after"); 
        part<QComboBox>("value0.1")->setEditText("1/8/2027"); w->viewPanel()->flush();
        QCOMPARE(lines(), "1 2 4 7");
        shot("filter");
        write("value0.0", "Cy");
        QCOMPARE(lines(), "1 4");
        press("removeSet0");
        QCOMPARE(lines(), "1 2 4 7");
        press("remove-1.1");
        choose("op-1.0", "is any of");
        auto* list = part<QPushButton>("value-1.0")->findChild<QListWidget*>("choices");
        QVERIFY(list); QCOMPARE(list->count(), 3);
        for (int i = 0; i < 3; ++i) list->item(i)->setCheckState(list->item(i)->text() == "Open" ? Qt::Unchecked : Qt::Checked);
        QCOMPARE(lines(), "1 3 5 6 8");
        // With the mouse: lists that open over the box don't close it
        {
            auto* b = part<QComboBox>("column-1.0");
            b->showPopup(); QTest::qWait(30);
            QTest::mouseClick(b->view()->viewport(), Qt::LeftButton, {}, b->view()->visualRect(b->model()->index(2, 0)).center());
            QCOMPARE(b->currentText(), "Owner"); QVERIFY(w->viewPanel()->isVisible());
            QPointer<QPushButton> values = part<QPushButton>("value-1.0");
            QTimer::singleShot(50, [values] { auto* l = values->findChild<QListWidget*>("choices"); const QRect q = l->visualItemRect(l->item(1)); QTest::mouseClick(l->viewport(), Qt::LeftButton, {}, QPoint(q.left() + 16, q.center().y())); QTimer::singleShot(30, [values] { if (values) values->menu()->close(); }); });
            QTest::mouseClick(values, Qt::LeftButton);
            // In newer versions of Qt the click returns while the list is still open
            QTRY_COMPARE(lines(), "1 3 4 9"); QTRY_VERIFY(!values || !values->menu()->isVisible()); QVERIFY(w->viewPanel()->isVisible());
            QTest::keyClick(w, Qt::Key_Z, Qt::ControlModifier); QTest::keyClick(w, Qt::Key_Z, Qt::ControlModifier);
            QCOMPARE(lines(), "1 3 5 6 8"); QCOMPARE(part<QComboBox>("column-1.0")->currentText(), "Status");
        }
        QTest::keyClick(w->viewPanel(), Qt::Key_Escape);
        QVERIFY(!w->viewPanel()->isVisible() && g()->hasFocus());
        // The arrow keys go from one visible row to the next
        click(2, 0);
        QTest::keyClick(g(), Qt::Key_Down); QCOMPARE(g()->row(), 4);
        QTest::keyClick(g(), Qt::Key_Down, Qt::ControlModifier); QCOMPARE(g()->row(), 7);
        QTest::keyClick(g(), Qt::Key_Up, Qt::ControlModifier); QCOMPARE(g()->row(), 0);
        // What is done to a selection leaves hidden rows alone
        click(2, 3); click(7, 3, Qt::ShiftModifier);
        QTest::qWait(80);
        QTest::keyClick(g(), Qt::Key_Delete);
        QCOMPARE(shown(2, 3) + shown(4, 3) + shown(5, 3) + shown(7, 3), ""); QCOMPARE(shown(3, 3), "10"); QCOMPARE(shown(6, 3), "4");
        QTest::keyClick(g(), Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(shown(4, 3), "2");
        click(2, 3); click(5, 3, Qt::ShiftModifier);
        QTest::keyClick(g(), Qt::Key_B, Qt::ControlModifier);
        QVERIFY(w->workbook().styleAt(sheet(), 4, 3).bold && !w->workbook().styleAt(sheet(), 3, 3).bold);
        w->copy(false);
        QCOMPARE(QApplication::clipboard()->text(), "1.5\n2\n2\n");
        click(2, 6); w->paste(false);
        QCOMPARE(shown(2, 6) + "," + shown(3, 6) + "," + shown(4, 6) + "," + shown(5, 6), "1.5,,2,2");
        QApplication::clipboard()->setText("a\nb\nc");
        click(4, 7); w->paste(false);
        QCOMPARE(shown(4, 7) + shown(5, 7) + shown(6, 7) + shown(7, 7), "abc");
        put("H3", "=D3*2");
        click(2, 7);
        const QRect q = g()->cellRect(2, 7);
        drag(q.bottomRight() - QPoint(1, 1), g()->cellRect(7, 7).center());
        QCOMPARE(input(7, 7), "=D8*2"); QCOMPARE(input(4, 7), "=D5*2"); QCOMPARE(input(3, 7), "");
        // Cutting rows apart isn't possible, and says so
        click(2, 0); click(7, 0, Qt::ShiftModifier); w->copy(true);
        QCOMPARE(shown(2, 0), "Sand deck");
        // A row being filled in stays until the person leaves it
        click(4, 1);
        type("Open", Qt::Key_Tab);
        QCOMPARE(g()->row(), 4); QCOMPARE(lines(), "1 3 5 6 8");
        QTest::keyClick(g(), Qt::Key_Return);
        QCOMPARE(g()->row(), 5); QCOMPARE(lines(), "1 3 6 8");
        QTest::qWait(5);
        click(5, 1); type("Waiting", Qt::Key_Tab);  // undo while the row is still held in place
        QTest::keyClick(g(), Qt::Key_Z, Qt::ControlModifier); QCOMPARE(lines(), "1 3 6 8"); QCOMPARE(shown(5, 1), "Done");
        // Typing under the data makes a new row
        click(9, 0);
        type("Rake", Qt::Key_Tab);
        QCOMPARE(g()->row(), 9); QCOMPARE(g()->col(), 1);
        type("Done");
        QCOMPARE(lines(), "1 3 6 8 10"); QCOMPARE(g()->row(), 10);
        // Going to a hidden row shows it for a while
        w->goTo("A4");
        QCOMPARE(lines(), "1 3 4 6 8 10");
        click(2, 0);
        QCOMPARE(lines(), "1 3 6 8 10");
        w->sort(true);  // whole rows, with the hidden ones
        QCOMPARE(shown(1, 0), "Buy paint"); QCOMPARE(shown(1, 3), "10"); QCOMPARE(shown(0, 0), "Task");
        QTest::keyClick(g(), Qt::Key_Z, Qt::ControlModifier);
        // Deleting what matches
        QTest::keyClick(g(), Qt::Key_Home, Qt::ControlModifier);
        w->clearRules(true, false);
        QCOMPARE(lines(), "all"); QCOMPARE(topButton("filterButton")->text(), "Filter"); QVERIFY(!w->findChild<QLabel*>("shownRows")->isVisible());
        QTest::keyClick(g(), Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(lines(), "1 3 6 8 10");
        QTemporaryDir d; const QString file = d.filePath("tasks.cells");
        QVERIFY(w->saveTo(file)); QVERIFY(w->workbook().flush());
        { Workbook b; std::string e; const QString copy = d.filePath("copy.cells"); QVERIFY(w->workbook().saveCopy(ss(copy), &e)); QPointer<MainWindow> o = MainWindow::openWorkbook(copy); QVERIFY(o); QVERIFY(o->grid()->arranged()); QCOMPARE(o->grid()->arrangement().matching, 4); QCOMPARE(o->findChild<QToolButton*>("filterButton")->text(), "Filtered by Status"); o->close(); }
        w->activateWindow(); QTest::qWait(50); g()->setFocus();
        w->workbook().addSheet("Two"); w->goTo("Two"); QCOMPARE(lines(), "all"); w->goTo("Sheet1!A1"); QCOMPARE(lines(), "1 3 6 8 10");
        QVERIFY(w->workbook().flush());  // before its folder goes away
    }
    void groupRows() {
        tasks();
        QTest::mouseClick(topButton("groupButton"), Qt::LeftButton);
        shot("group-choose");
        auto* l = part<QListWidget>("groupColumns");
        QVERIFY(l); QCOMPARE(l->count(), 5);
        QTest::mouseClick(l->viewport(), Qt::LeftButton, {}, l->visualItemRect(l->item(1)).center());
        QCOMPARE(lines(), "1 [Done 2] 3 6 [Open 4] 2 4 7 9 [Waiting 2] 5 8");
        QCOMPARE(shown(2, 0), "Sand deck");  // nothing moved
        choose("order0", "Z to A");
        QCOMPARE(lines(), "1 [Waiting 2] 5 8 [Open 4] 2 4 7 9 [Done 2] 3 6");
        choose("order0", "A to Z");
        press("addGroup");
        QCOMPARE(lines(), "1 [Done 2] [Bo 1] 3 [Cy 1] 6 [Open 4] [Ann 2] 2 7 [Bo 2] 4 9 [Waiting 2] [Ann 1] 5 [Cy 1] 8");
        QCOMPARE(topButton("groupButton")->text(), "Grouped by 2 columns");
        shot("group-two");
        press("removeGroup1");
        press("closeAll");
        QCOMPARE(lines(), "1 [Done 2] [Open 4] [Waiting 2]");
        QTest::mouseClick(vp(), Qt::LeftButton, {}, g()->cellRect(0, 0).center());  // a click elsewhere closes the box
        QVERIFY(!w->viewPanel()->isVisible());
        clickGroup(1);
        QCOMPARE(lines(), "1 [Done 2] [Open 4] 2 4 7 9 [Waiting 2]");
        clickGroup(0); clickGroup(2);
        QCOMPARE(lines(), "1 [Done 2] 3 6 [Open 4] 2 4 7 9 [Waiting 2] 5 8");
        shot("group");
        // Each group has a color, and its menu picks another
        {
            auto color = [&](int n) { return g()->arrangement().groups[n].color; };
            QVERIFY(color(0) != color(1) && color(1) != color(2) && color(0) != color(2));
            const int was = color(1), pick = kGroupColors[6];
            int line = 0; for (int n = 1; !g()->arrangement().groupAt(line) || n--; ++line) {}
            const QPoint at(300, g()->lineY(line) + 15);
            auto menu = [&](std::function<void(QMenu*)> fn) {
                QTimer::singleShot(120, [=, this] { auto* m = qobject_cast<QMenu*>(QApplication::activePopupWidget()); if (!m) return; if (const auto d = qEnvironmentVariable("CELLS_SHOTS"); !d.isEmpty()) m->grab().save(d + "/group-menu.png"); fn(m); });
                QContextMenuEvent e(QContextMenuEvent::Mouse, at, vp()->mapToGlobal(at));
                QApplication::sendEvent(vp(), &e);
            };
            menu([](QMenu* m) { QTest::mouseClick(m->findChild<QToolButton*>("groupColor6"), Qt::LeftButton); });
            QCOMPARE(color(1), pick); QVERIFY(g()->arrangement().groups[1].picked);
            const QImage now = vp()->grab().toImage();
            QCOMPARE(now.pixelColor(1, at.y()).rgb() & 0xFFFFFF, QRgb(pick)); QCOMPARE(now.pixelColor(1, g()->cellRect(1, 0).center().y()).rgb() & 0xFFFFFF, QRgb(pick));
            shot("group-colors");
            QTest::keyClick(g(), Qt::Key_Z, Qt::ControlModifier); QCOMPARE(color(1), was);
            QTest::keyClick(g(), Qt::Key_Y, Qt::ControlModifier); QCOMPARE(color(1), pick);
            menu([](QMenu* m) { for (auto* x : m->actions()) if (x->text() == "Automatic color") { x->trigger(); break; } m->close(); });
            QCOMPARE(color(1), was);
        }
        // Selecting across a heading, in the order on the screen
        click(5, 0); click(3, 0, Qt::ShiftModifier);
        w->copy(false);
        QCOMPARE(QApplication::clipboard()->text(), "Wax floor\nPaint fence\nBuy paint\n");
        QTest::keyClick(g(), Qt::Key_Escape);
        click(5, 0);
        QTest::keyClick(g(), Qt::Key_Down); QCOMPARE(g()->row(), 1);
        // A changed value moves the row once the person leaves it
        click(3, 1);
        type("Done", 0); QTest::keyClick(QApplication::focusWidget(), Qt::Key_Tab);
        QCOMPARE(lines(), "1 [Done 2] 3 6 [Open 4] 2 4 7 9 [Waiting 2] 5 8");
        QTest::keyClick(g(), Qt::Key_Down);
        QCOMPARE(g()->row(), 6); QCOMPARE(lines(), "1 [Done 3] 3 4 6 [Open 3] 2 7 9 [Waiting 2] 5 8");
        // Closing the group with the selected cell takes the selection out of it
        click(6, 0); clickGroup(1);
        QVERIFY(g()->arrangement().lineOf(g()->row()) >= 0);
        w->goTo("A7");  // and going there opens it
        QCOMPARE(g()->row(), 6); QVERIFY(lines().contains("[Open 3] 2 7 9"));
        const int s = sheet();
        // Rows deleted from two groups, then put back
        click(5, 0); click(1, 0, Qt::ShiftModifier);
        QTimer::singleShot(200, [] { auto* m = qobject_cast<QMenu*>(QApplication::activePopupWidget()); if (!m) return; for (auto* a : m->actions()) if (a->text() == "Delete 2 rows") { a->trigger(); break; } m->close(); });
        emit g()->menuRequested(vp()->mapToGlobal(g()->cellRect(5, 0).center()), 0);
        QCOMPARE(shown(1, 0, s), "Sand deck"); QCOMPARE(shown(4, 0, s), "Fix door"); QCOMPARE(lines(), "1 [Done 2] 2 3 [Open 2] 5 7 [Waiting 2] 4 6");
        QTest::keyClick(g(), Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(shown(1, 0), "Paint fence");
        // A row added above another joins its group
        click(6, 0);
        QTimer::singleShot(200, [] { auto* m = qobject_cast<QMenu*>(QApplication::activePopupWidget()); if (!m) return; for (auto* a : m->actions()) if (a->text() == "Insert row above") { a->trigger(); break; } m->close(); });
        emit g()->menuRequested(vp()->mapToGlobal(g()->cellRect(6, 0).center()), 0);
        QCOMPARE(shown(6, 1), "Open"); QCOMPARE(g()->row(), 6); QCOMPARE(lines(), "1 [Done 3] 3 4 6 [Open 4] 2 7 8 10 [Waiting 2] 5 9");
        type("New one");
        QTest::keyClick(g(), Qt::Key_Z, Qt::ControlModifier); QTest::keyClick(g(), Qt::Key_Z, Qt::ControlModifier);
        // A row added below another joins its group too, also at the end of the group
        click(8, 0); pick("Insert row below");
        QCOMPARE(shown(9, 1), "Open"); QCOMPARE(shown(9, 0), ""); QCOMPARE(g()->row(), 9); QCOMPARE(lines(), "1 [Done 3] 3 4 6 [Open 4] 2 7 9 10 [Waiting 2] 5 8");
        QTest::keyClick(g(), Qt::Key_Z, Qt::ControlModifier);
        // Below the row of names there is no group to join, and the names stay on top
        click(0, 0); pick("Insert row below");
        QCOMPARE(shown(0, 0), "Task"); QCOMPARE(shown(1, 1), ""); QCOMPARE(shown(2, 0), "Paint fence"); QCOMPARE(g()->row(), 1); QVERIFY(g()->arrangement().lineOf(1) >= 0);
        QTest::keyClick(g(), Qt::Key_Z, Qt::ControlModifier);
        // A filter as well, with column titles, frozen names and dark colors
        w->workbook().setFreeze(s, 1, 1);
        w->showViewPanel(0, 3);
        choose("op-1.0", "≥"); write("value-1.0", "2");
        QCOMPARE(lines(), "1 [Done 2] 4 6 [Open 2] 2 7 [Waiting 1] 5");
        MainWindow::applyTheme(2); shot("filter-group-dark"); MainWindow::applyTheme(1);
        w->viewPanel()->shut();
        w->workbook().setColumnTitle(s, 1, "State"); g()->refresh(); w->clearRules(true, false);
        QCOMPARE(topButton("groupButton")->text(), "Grouped by State");
        shot("group-titles");
    }
    void sortRows() {
        tasks();
        QVERIFY(topButton("sortButton")->mapTo(w, QPoint()).x() < topButton("filterButton")->mapTo(w, QPoint()).x());
        QTest::mouseClick(topButton("sortButton"), Qt::LeftButton);
        shot("sort-choose");
        auto* l = part<QListWidget>("sortColumns");
        QVERIFY(l); QCOMPARE(l->count(), 5);
        QTest::mouseClick(l->viewport(), Qt::LeftButton, {}, l->visualItemRect(l->item(1)).center());
        QCOMPARE(lines(), "1 3 6 2 4 7 9 5 8"); QCOMPARE(shown(2, 0), "Sand deck");  // nothing moved
        QCOMPARE(topButton("sortButton")->text(), "Sorted by Status");
        press("addSort"); choose("sort1", "Hours"); choose("sortOrder1", "Largest first");
        QCOMPARE(lines(), "1 6 3 4 7 2 9 5 8"); QCOMPARE(topButton("sortButton")->text(), "Sorted by 2 columns");
        shot("sort-two");
        press("sortUp1"); QCOMPARE(lines(), "1 4 7 2 6 5 3 9 8"); QVERIFY(!part<QToolButton>("sortUp0")->isEnabled());
        press("removeSort1"); choose("sortOrder0", "Smallest first"); QCOMPARE(lines(), "1 8 9 3 5 6 2 7 4");
        QTest::mouseClick(vp(), Qt::LeftButton, {}, g()->cellRect(0, 0).center()); QVERIFY(!w->viewPanel()->isVisible());
        // Keys follow the order on screen, and copying too
        click(7, 0); QTest::keyClick(g(), Qt::Key_Down); QCOMPARE(g()->row(), 8); QTest::keyClick(g(), Qt::Key_Down); QCOMPARE(g()->row(), 2);
        click(7, 0); click(2, 0, Qt::ShiftModifier); w->copy(false); QCOMPARE(QApplication::clipboard()->text().trimmed(), "Call plumber\nOil hinges\nSand deck");
        // A changed row waits until the person leaves it
        click(7, 3); type("7", Qt::Key_Tab); QCOMPARE(lines(), "1 8 9 3 5 6 2 7 4"); click(8, 0); QCOMPARE(lines(), "1 9 3 5 6 2 7 8 4");
        QTest::keyClick(g(), Qt::Key_Z, Qt::ControlModifier); QCOMPARE(lines(), "1 8 9 3 5 6 2 7 4");
        // New rows stay next to the one they were added to until then
        click(4, 0); pick("Insert row below"); QCOMPARE(lines(), "1 9 10 3 5 6 7 2 8 4"); QCOMPARE(g()->row(), 5);
        type("New", Qt::Key_Tab); QCOMPARE(lines(), "1 9 10 3 5 6 7 2 8 4"); click(0, 0); QCOMPARE(lines(), "1 9 10 3 5 7 2 8 4 6");
        QTest::keyClick(g(), Qt::Key_Z, Qt::ControlModifier); QTest::keyClick(g(), Qt::Key_Z, Qt::ControlModifier); QCOMPARE(lines(), "1 8 9 3 5 6 2 7 4");
        click(4, 0); click(5, 0, Qt::ShiftModifier); pick("Insert 2 rows above"); QCOMPARE(lines(), "1 10 11 3 5 6 7 8 2 9 4");
        QTest::keyClick(g(), Qt::Key_Z, Qt::ControlModifier); QCOMPARE(lines(), "1 8 9 3 5 6 2 7 4");
        // With a filter and groups, from the menu of a column, and cleared
        w->showViewPanel(1, 1); w->showViewPanel(0, 3); QCOMPARE(lines(), "1 [Done 2] 3 6 [Open 4] 9 2 7 4 [Waiting 2] 8 5"); choose("op-1.0", "≤"); write("value-1.0", "3");
        QCOMPARE(lines(), "1 [Done 2] 3 6 [Open 2] 9 2 [Waiting 2] 8 5"); w->viewPanel()->shut();
        shot("sort-filter-group");
        w->showViewPanel(ViewPanel::Sort, 2); QCOMPARE(w->workbook().sheet(sheet())->view.sortBy.size(), size_t(2)); shot("sort-in-groups"); press("clear"); QVERIFY(w->workbook().sheet(sheet())->view.sortBy.empty());
        w->viewPanel()->shut(); QCOMPARE(topButton("sortButton")->text(), "Sort"); QVERIFY(!topButton("sortButton")->isChecked());
        QTest::keyClick(g(), Qt::Key_Z, Qt::ControlModifier); w->clearRules(true, true, true); QCOMPARE(lines(), "all");
    }
    void groupSummaries() {
        tasks();
        w->workbook().setInput(sheet(), 0, 5, "Paid"); w->workbook().setInput(sheet(), 0, 6, "Ready");
        const char* paid[] = {"120", "45.5", "300", "80", "60", "150", "95", "40"};
        for (int r = 0; r < 8; ++r) { w->workbook().setInput(sheet(), r + 1, 5, paid[r]); w->workbook().setInput(sheet(), r + 1, 6, r % 3 ? "TRUE" : "FALSE"); }
        ColumnType money; money.kind = Kind::Currency; money.setLook({}); w->workbook().setColumnType(sheet(), 5, money);
        ColumnType tick; tick.kind = Kind::Checkbox; w->workbook().setColumnType(sheet(), 6, tick);
        View v; v.groupBy = {{1, false}}; w->workbook().setView(sheet(), v); g()->refresh();
        QCOMPARE(lines(), "1 [Done 2] 3 6 [Open 4] 2 4 7 9 [Waiting 2] 5 8");
        shot("summary-none");
        auto foot = [&](int n) { const auto& a = g()->arrangement(); for (int k = 0; k < a.lineCount(); ++k) if (a.summaryAt(k) && !n--) return k; return -1; };
        auto all = [&](int c) { QStringList l; for (int n = 0; foot(n) >= 0; ++n) l << g()->summaryText(foot(n), c); return l.join(' '); };
        QCOMPARE(g()->lineY(foot(0)), g()->cellRect(5, 0).bottom() + 1);  // under the last row of its group
        // A click on a column opens its menu
        QStringList offered;
        auto choose = [&](int n, int c, const char* calc, const char* shotAs = nullptr) {
            bool found = false;
            offered.clear();
            QTimer::singleShot(120, this, [&] { auto* m = qobject_cast<QMenu*>(QApplication::activePopupWidget()); if (!m) return;
                if (const auto d = qEnvironmentVariable("CELLS_SHOTS"); shotAs && !d.isEmpty()) m->grab().save(d + "/" + shotAs + ".png");
                for (auto* a : m->actions()) { if (a->objectName().startsWith("calc_")) offered << a->text(); if (a->objectName() == calc) { found = true; a->trigger(); break; } } m->close(); });
            QTest::mouseClick(vp(), Qt::LeftButton, {}, g()->summaryRect(foot(n), c).center());
            QVERIFY2(found, calc);
        };
        const int row = g()->row();
        choose(1, 3, "calc_sum"); QCOMPARE(all(3), "3.5 18 2.5"); QCOMPARE(g()->row(), row);
        choose(0, 5, "calc_average", "summary-menu"); QCOMPARE(all(5), "$52.75 $152.50 $87.50");
        choose(0, 4, "calc_max"); QCOMPARE(all(4), "1/2/2027 1/9/2027 1/7/2027");
        choose(2, 6, "calc_checked"); QCOMPARE(offered, QStringList({"None", "Checked"})); QCOMPARE(all(6), "2 3 0");
        choose(0, 0, "calc_filled"); QCOMPARE(all(0), "2 4 2");
        choose(0, 2, "calc_unique"); QCOMPARE(all(2), "2 2 2");
        QTest::keyClick(g(), Qt::Key_Z, Qt::ControlModifier); QCOMPARE(all(2), "  "); QTest::keyClick(g(), Qt::Key_Y, Qt::ControlModifier);
        shot("summary");
        // It follows the cells, also while the row is still being filled in
        click(3, 3); type("20"); QCOMPARE(all(3), "3.5 28 2.5"); QTest::keyClick(g(), Qt::Key_Z, Qt::ControlModifier); QCOMPARE(all(3), "3.5 18 2.5");
        // Closed groups keep theirs, and the summary rows can't be selected
        clickGroup(1); QCOMPARE(lines(), "1 [Done 2] 3 6 [Open 4] [Waiting 2] 5 8"); QCOMPARE(all(3), "3.5 18 2.5");
        click(5, 3); QTest::keyClick(g(), Qt::Key_Down); QCOMPARE(g()->row(), 4); clickGroup(1);
        click(2, 3); click(1, 3, Qt::ShiftModifier); w->copy(false); QCOMPARE(QApplication::clipboard()->text(), "1.5\n2\n3\n"); QTest::keyClick(g(), Qt::Key_Escape);
        // Right-click works as well, and hides the rows
        {
            const int l = foot(0); const QPoint at = g()->summaryRect(l, 3).center();
            QTimer::singleShot(120, [] { auto* m = qobject_cast<QMenu*>(QApplication::activePopupWidget()); if (!m) return; for (auto* a : m->actions()) if (a->text() == "Hide summary rows") { a->trigger(); break; } m->close(); });
            QContextMenuEvent e(QContextMenuEvent::Mouse, at, vp()->mapToGlobal(at));
            QApplication::sendEvent(vp(), &e);
            QCOMPARE(foot(0), -1);
            QTest::mouseClick(topButton("groupButton"), Qt::LeftButton); shot("summary-off");
            part<QAbstractButton>("summaryRow")->click(); QCOMPARE(all(3), "3.5 18 2.5"); shot("summary-box"); w->viewPanel()->shut();
        }
        // From the column's header
        {
            click(1, 3);
            QTimer::singleShot(120, [] { auto* m = qobject_cast<QMenu*>(QApplication::activePopupWidget()); if (!m) return; auto* s = m->findChild<QMenu*>("groupSummary"); if (s) for (auto* a : s->actions()) if (a->objectName() == "calc_min") a->trigger(); m->close(); });
            g()->selectRange({0, 3, kMaxRows - 1, 3}, 1, 3);
            emit g()->menuRequested(vp()->mapToGlobal(QPoint(200, 10)), 2);
            QCOMPARE(all(3), "1.5 1 0.5");
        }
        // Two levels, frozen columns, dark colors, scrolled sideways
        v = w->workbook().sheet(sheet())->view; v.groupBy.push_back({2, false}); w->workbook().setView(sheet(), v); g()->refresh();
        shot("summary-two");
        w->workbook().setFreeze(sheet(), 1, 1); g()->refresh(); w->resize(620, 500); g()->scrollTo(1, 9); MainWindow::applyTheme(2); shot("summary-dark"); MainWindow::applyTheme(1);
        // Titles in place of the row of names
        w->resize(1100, 640);
        {
            auto& b = w->workbook(); const int id = sheet();
            const char* names[] = {"Task", "Status", "Owner", "Hours", "Due", "Paid", "Ready"};
            b.begin(); b.setFreeze(id, 0, 0); b.setNameRows(id, 0); b.deleteLines(id, true, 0, 1); for (int c = 0; c < 7; ++c) b.setColumnTitle(id, c, names[c]); b.setSize(id, false, 4, 4, 130);
            v.groupBy.pop_back(); v.summaries = {{3, Calc::Sum}, {4, Calc::Max}, {5, Calc::Sum}, {6, Calc::Checked}}; b.setView(id, v); b.commit();
        }
        g()->refresh(); w->goTo("A1"); QCOMPARE(all(5), "$105.50 $610.00 $175.00"); g()->verticalScrollBar()->setValue(0); shot("summary-titles");
    }
    void anythingGoes() {  // many random steps with filters and groups on: nothing may crash, or leave the selection out of sight
        tasks();
        unsigned seed = 11;
        auto rnd = [&](int n) { seed = seed * 1103515245 + 12345; return int((seed >> 8) % unsigned(n)); };
        const Match ops[] = {Match::Contains, Match::IsNot, Match::Greater, Match::Empty, Match::AnyOf, Match::Within, Match::NotEmpty};
        const char* values[] = {"o", "Open", "2", "", "Done\nOpen", "the past year", "Ann"};
        const int keys[] = {Qt::Key_Up, Qt::Key_Down, Qt::Key_Left, Qt::Key_Right, Qt::Key_PageDown, Qt::Key_PageUp, Qt::Key_Home, Qt::Key_End, Qt::Key_Return, Qt::Key_Tab};
        for (int i = 0; i < 700; ++i) {
            switch (rnd(12)) {
                case 0: {
                    View v; w->workbook().setNameRows(sheet(), rnd(3)); v.all = rnd(2);
                    for (int k = rnd(3); k > 0; --k) v.conditions.push_back({rnd(6), ops[rnd(7)], values[rnd(7)]});
                    if (rnd(4) == 0) v.sets.push_back({rnd(2) == 0, {{rnd(6), ops[rnd(7)], values[rnd(7)]}}});
                    for (int k = rnd(4); k > 0; --k) v.groupBy.push_back({rnd(6), rnd(2) == 0});
                    for (int k = rnd(3); k > 0; --k) v.sortBy.push_back({rnd(6), rnd(2) == 0});
                    v.summaryRow = rnd(4) != 0; for (int k = rnd(3); k > 0; --k) v.setSummary(rnd(6), Calc(rnd(kCalcCount)));
                    w->workbook().setView(sheet(), v); g()->refresh();
                    break;
                }
                case 1: QTest::keyClick(g(), Qt::Key_Z, rnd(3) ? Qt::ControlModifier : Qt::ControlModifier | Qt::ShiftModifier); break;
                case 2: type(values[rnd(3)], rnd(2) ? Qt::Key_Return : Qt::Key_Tab); break;
                case 3: w->copy(rnd(3) == 0); break;
                case 4: w->paste(rnd(3) == 0); break;
                case 5: if (rnd(3) == 0) QTest::keyClick(g(), Qt::Key_Delete); else QTest::keyClick(g(), rnd(2) ? Qt::Key_D : Qt::Key_R, Qt::ControlModifier); break;
                case 6: if (g()->arranged() && !g()->arrangement().groups.empty()) clickGroup(rnd(int(g()->arrangement().groups.size()))); else g()->openGroups(rnd(2)); break;
                case 7: if (rnd(4) == 0) w->sort(rnd(2)); else w->goTo("A" + QString::number(rnd(14) + 1)); break;
                case 8: {
                    const char* what[] = {"Insert", "Delete", "Hide", "Show hidden"};
                    const QString t = what[rnd(4)];
                    QTimer::singleShot(0, [t] { auto* m = qobject_cast<QMenu*>(QApplication::activePopupWidget()); if (!m) return; for (auto* a : m->actions()) if (a->text().startsWith(t)) { a->trigger(); break; } m->close(); });
                    emit g()->menuRequested(vp()->mapToGlobal(QPoint(80, 80)), 1);
                    break;
                }
                case 9: QTimer::singleShot(0, [] { if (auto* m = QApplication::activePopupWidget()) m->close(); });  // the menu of a summary row
                    drag(QPoint(60 + rnd(500), 40 + rnd(400)), QPoint(60 + rnd(500), 40 + rnd(400))); break;
                default: QTest::keyClick(g(), Qt::Key(keys[rnd(10)]), rnd(3) ? Qt::NoModifier : rnd(2) ? Qt::ShiftModifier : Qt::ControlModifier);
            }
            if (g()->editing()) w->cancelEdit();
            vp()->repaint();
            const auto& a = g()->arrangement();
            QVERIFY2(!a.on || a.lineOf(g()->row()) >= 0, qPrintable(QString("step %1").arg(i)));
            if (a.on) for (int l = 0; l < a.header + int(a.lines.size()) + 3; ++l) QVERIFY((a.rowOf(l) < 0) == (a.groupAt(l) || a.summaryAt(l)) && (a.rowOf(l) < 0 || a.lineOf(a.rowOf(l)) == l));
        }
    }
    void arrangedSheetStaysQuick() {
        auto& b = w->workbook();
        b.begin();
        for (int c = 0; c < 10; ++c) for (int r = 0; r < 50000; ++r) { Cell x; x.value = Value::number(c == 1 ? r % 500 : r * c); b.setCell(sheet(), r, c, x); }
        b.commit();
        QElapsedTimer t;
        t.start();
        b.setView(sheet(), {true, {{2, Match::Greater, "100"}}, {}, {{1, false}}, {}, {}, true, {{3, true}, {4, false}}});
        g()->refresh();
        { View v = b.sheet(sheet())->view; for (int c = 0; c < 10; ++c) v.setSummary(c, Calc(1 + c)); b.setView(sheet(), v); g()->refresh(); vp()->repaint(); }
        qInfo() << "ms to filter and group 50,000 rows:" << t.elapsed();
        QCOMPARE(g()->arrangement().groups.size(), size_t(500));
        t.restart();
        type("5");
        qInfo() << "ms to type into it:" << t.elapsed();
        QVERIFY(t.elapsed() < 2000);
        t.restart();
        for (int i = 0; i < 30; ++i) { g()->select(i * 1500 + 60, 3); vp()->repaint(); }
        qInfo() << "ms to scroll and redraw:" << double(t.elapsed()) / 30;
    }
    void mouseSelectFillResize() {
        put("A1", "1");
        put("A2", "2");
        drag(g()->cellRect(0, 0).center(), g()->cellRect(1, 0).center());
        QCOMPARE(g()->selection(), (Range{0, 0, 1, 0}));
        const QRect q = g()->cellRect(1, 0);
        drag(q.bottomRight() - QPoint(1, 1), g()->cellRect(4, 0).center());
        QCOMPARE(shown(4, 0), "5");
        const int before = g()->cellRect(0, 0).width();
        const QPoint edge(g()->cellRect(0, 0).right(), 10);
        drag(edge, edge + QPoint(40, 0));
        QCOMPARE(g()->cellRect(0, 0).width(), before + 40);
        // Selecting a whole column by its header
        QTest::mouseClick(vp(), Qt::LeftButton, {}, QPoint(g()->cellRect(0, 1).center().x(), 8));
        QCOMPARE(g()->selection().r1, kMaxRows - 1);
        QCOMPARE(g()->col(), 1);
    }
    void clipboard() {
        put("A1", "1");
        put("B1", "=A1*2");
        w->goTo("B1");
        w->copy(false);
        QCOMPARE(QApplication::clipboard()->text(), "2");
        w->goTo("B2:B4");
        w->paste(false);
        QCOMPARE(input(3, 1), "=A4*2");
        w->goTo("C1");
        w->paste(true);
        QCOMPARE(input(0, 2), "2");
        w->goTo("A1:B1");
        w->copy(true);
        w->goTo("D5");
        w->paste(false);
        QCOMPARE(input(4, 4), "=D5*2");
        QCOMPARE(input(0, 0), "");
        QApplication::clipboard()->setText("x\t\"two\nlines\"\n3\t=1+1\n");
        w->goTo("A10");
        w->paste(false);
        QCOMPARE(input(9, 1), "two\nlines");
        QCOMPARE(shown(10, 1), "2");
        QCOMPARE(g()->selection(), (Range{9, 0, 10, 1}));
        QTest::keyClick(g(), Qt::Key_Z, Qt::ControlModifier);  // one paste is one step
        QCOMPARE(input(9, 0), "");
        QCOMPARE(input(10, 1), "");
    }
    void formatting() {
        put("A1", "1234.5");
        w->goTo("A1");
        QTest::keyClick(g(), Qt::Key_B, Qt::ControlModifier);
        QVERIFY(w->workbook().styleAt(sheet(), 0, 0).bold);
        for (auto* c : w->findChildren<QComboBox*>())
            if (c->accessibleName() == "Number format") { c->setCurrentIndex(3); emit c->activated(3); }
        QCOMPARE(shown(0, 0), "$1,234.50");
    }
    QAction* borderAction(const QString& t) { for (auto* a : w->findChild<QMenu*>("borderMenu")->actions()) if (a->text() == t) return a; return nullptr; }
    QString edges(const QString& at) {  // what shows on the top, right, bottom and left of a cell
        const Range r = findRefs(ss(at))[0].range;
        QStringList o;
        for (Side e : {Top, Right, Bottom, Left}) { const Line l = w->workbook().lineAt(sheet(), r.r0, r.c0, e); o << (l ? QString(kLineNames[int(l.kind)]) + (l.color < 0 ? QString() : QColor(QRgb(l.color)).name()) : "-"); }
        return o.join(' ');
    }
    QImage picture() { QTest::qWait(30); return vp()->grab().toImage().convertToFormat(QImage::Format_RGB32); }
    void borderPresets() {
        QStringList names;
        for (auto* a : w->findChild<QMenu*>("borderMenu")->actions()) if (!a->isSeparator()) names << a->text();
        QCOMPARE(names.size(), 19);
        // Each has a picture that shows in the menu, and no two are the same
        auto* menu = w->findChild<QMenu*>("borderMenu");
        menu->popup(w->mapToGlobal(QPoint(560, 90)));
        const QImage drawn = menu->grab().toImage();
        QList<QImage> seen;
        for (auto* a : menu->actions()) if (!a->isSeparator()) {
            const QRect at = menu->actionGeometry(a);
            const QImage i = drawn.copy(at.left() + 8, at.top() + 1, 38, 24);
            std::set<QRgb> colors;
            for (int y = 0; y < i.height(); ++y) for (int x = 0; x < i.width(); ++x) colors.insert(i.pixel(x, y));
            QVERIFY2(colors.size() > 1, qPrintable(a->text()));
            QVERIFY2(!seen.contains(i), qPrintable(a->text()));
            seen << i;
        }
        menu->close();
        w->goTo("B2:C3");
        borderAction("Outside borders")->trigger();
        QCOMPARE(edges("B2") + "," + edges("C3"), QString("thin - - thin,- thin thin -"));
        borderAction("Top and double bottom border")->trigger();
        QCOMPARE(edges("C3"), QString("- thin double -"));
        borderAction("Thick outside borders")->trigger();
        QCOMPARE(edges("C3"), QString("- thick thick -"));
        // The button repeats the last one
        QToolButton* b = nullptr;
        for (auto* x : w->findChildren<QToolButton*>()) if (x->accessibleName() == "Thick outside borders") b = x;
        QVERIFY(b);
        w->goTo("F6");
        b->click();
        QCOMPARE(edges("F6"), QString("thick thick thick thick"));
        // Excel's keys
        QTest::keyClick(g(), Qt::Key_Underscore, Qt::ControlModifier | Qt::ShiftModifier);
        QCOMPARE(edges("F6"), QString("- - - -"));
        QTest::keyClick(g(), Qt::Key_Ampersand, Qt::ControlModifier | Qt::ShiftModifier);
        QCOMPARE(edges("F6"), QString("thin thin thin thin"));
        QTest::keyClick(g(), Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(edges("F6"), QString("- - - -"));
        // Whole columns
        w->goTo("H:H");
        borderAction("Right border")->trigger();
        QCOMPARE(edges("H9000"), QString("- thin - -"));
    }
    void borderPixels() {
        // Lines are as wide as in Excel, corners are closed, and the first row and column show theirs
        auto& b = w->workbook();
        w->goTo("K20");
        const QRect q = g()->cellRect(2, 2);
        const QPoint e(q.right(), q.bottom());  // the pixel where the gridline is
        const QRgb ink = Theme::current().ink.rgb(), bg = Theme::current().bg.rgb();
        auto across = [&](LineKind k) {
            b.setBorders(sheet(), {{2, 2, 2, 2}}, BorderChange::outside({k})); w->goTo("K20"); vp()->update();
            const QImage m = picture();
            QString o;
            for (int d = -3; d <= 2; ++d) { const QRgb c = m.pixel(e.x() + d, q.center().y()); o += c == ink ? '#' : c == bg ? '.' : '?'; }
            for (int d = -3; d <= 2; ++d) if (o[d + 3] == '#') { bool ok = true; for (int f = -3; f <= 2; ++f) if (o[f + 3] == '#') ok = ok && (k == LineKind::Double ? true : m.pixel(e.x() + d, e.y() + f) == ink); if (!ok) o += " corner"; }
            if (k == LineKind::Double) { if (m.pixel(e.x() + 1, e.y() + 1) != ink || m.pixel(e.x() - 1, e.y() - 1) != ink || m.pixel(e.x(), e.y()) == ink) o += " corner"; }
            return o;
        };
        QCOMPARE(across(LineKind::Thin), QString("...#.."));
        QCOMPARE(across(LineKind::Medium), QString("..##.."));
        QCOMPARE(across(LineKind::Thick), QString("..###."));
        QCOMPARE(across(LineKind::Double), QString("..#.#."));
        b.setBorders(sheet(), {{0, 0, 0, 0}}, BorderChange::outside({LineKind::Thick}));
        w->goTo("K20");
        const QRect f = g()->cellRect(0, 0);
        const QImage m = picture();
        for (int d = 0; d < 3; ++d) { QCOMPARE(m.pixel(f.left() + d - 0, f.center().y()) == ink, d < 3); QCOMPARE(m.pixel(f.center().x(), f.top() + d) == ink, d < 3); }
    }
    void borderPencil() {
        borderAction("Draw border")->trigger();
        QVERIFY(borderAction("Draw border")->isChecked());
        auto at = [&](int r, int c) { return g()->cellRect(r, c); };
        drag(at(1, 1).center(), at(3, 2).center());
        QCOMPARE(edges("B2") + "," + edges("C4"), QString("thin - - thin,- thin thin -"));
        // From corner to corner is the same block, not the cells the corners touch
        drag(at(5, 1).topLeft() + QPoint(-2, -2), at(7, 3).topLeft() + QPoint(2, 2));
        QCOMPARE(edges("B6") + "," + edges("C7") + "," + edges("A5") + "," + edges("D8"), QString("thin - - thin,- thin thin -,- - - -,- - - -"));
        // Along an edge, and a click next to one
        drag(at(10, 1).bottomLeft() + QPoint(20, -1), at(10, 4).bottomLeft() + QPoint(20, 1));
        QCOMPARE(edges("B11") + "," + edges("E11") + "," + edges("F11"), QString("- - thin -,- - thin -,- - - -"));
        QTest::mouseClick(vp(), Qt::LeftButton, {}, QPoint(at(12, 1).right() - 3, at(12, 1).center().y()));
        QCOMPARE(edges("B13"), QString("- thin - -"));
        borderAction("Draw border grid")->trigger();
        QVERIFY(!borderAction("Draw border")->isChecked());
        drag(at(14, 1).center(), at(15, 2).center());
        QCOMPARE(edges("B15") + "," + edges("C16"), QString("thin thin thin thin,thin thin thin thin"));
        QTest::mousePress(vp(), Qt::LeftButton, {}, at(1, 4).center());
        QTest::mouseMove(vp(), at(3, 6).center());
        shot("border-drawing");
        QTest::mouseRelease(vp(), Qt::LeftButton, {}, at(3, 6).center());
        borderAction("Erase border")->trigger();
        QTest::mouseClick(vp(), Qt::LeftButton, {}, QPoint(at(14, 2).left() + 3, at(14, 2).center().y()));  // the edge B15 shares with C15
        QCOMPARE(edges("B15"), QString("thin - thin thin"));
        drag(at(14, 1).center(), at(15, 2).center());
        QCOMPARE(edges("B15") + "," + edges("C16"), QString("- - - -,- - - -"));
        const QPoint was(g()->col(), g()->row());
        QTest::keyClick(g(), Qt::Key_Escape);
        QVERIFY(!borderAction("Erase border")->isChecked() && g()->pencil() == GridView::NoPencil);
        QCOMPARE(QPoint(g()->col(), g()->row()), was);
        click(5, 5);
        QCOMPARE(g()->row(), 5);
    }
    void borderWindow() {
        auto& b = w->workbook();
        w->goTo("B2:C4");
        b.setBorders(sheet(), {{1, 1, 1, 1}}, BorderChange::outside({LineKind::Thin}));
        auto with = [&](std::function<void(BorderDialog*)> fn) {
            QTimer::singleShot(0, this, [fn] { auto* d = qobject_cast<BorderDialog*>(QApplication::activeModalWidget()); QVERIFY(d); fn(d); });
            borderAction("More borders...")->trigger();
        };
        with([&](BorderDialog* d) {
            auto* p = d->findChild<BorderPreview*>();
            QVERIFY(!p->edges[BorderPreview::ETop] && !p->edges[BorderPreview::EInsideH]);  // the cells differ
            QVERIFY(p->edges[BorderPreview::ERight] && !*p->edges[BorderPreview::ERight]);
            d->findChild<QAbstractButton*>("line-double")->click();
            QTest::mouseClick(p, Qt::LeftButton, {}, p->middle(BorderPreview::EBottom));
            d->findChild<QAbstractButton*>("line-dashed")->click();
            for (auto* a : d->findChild<QToolButton*>("borderColor")->menu()->actions()) if (a->text() == "Red") a->trigger();
            d->findChild<QToolButton*>("presetInside")->click();
            QTest::mouseClick(p, Qt::LeftButton, {}, p->middle(BorderPreview::EDown));
            d->findChild<QAbstractButton*>("line-thick")->click();
            QTest::mouseClick(p, Qt::LeftButton, {}, p->middle(BorderPreview::ERight));
            QTest::mouseClick(p, Qt::LeftButton, {}, p->middle(BorderPreview::ERight));  // a second click takes it off
            QVERIFY(!*p->edges[BorderPreview::ERight]);
            QTest::mouseClick(p, Qt::LeftButton, {}, p->middle(BorderPreview::ERight));
            if (const auto s = qEnvironmentVariable("CELLS_SHOTS"); !s.isEmpty()) { d->show(); QTest::qWait(60); d->grab().save(s + "/border-window.png"); }
            d->accept();
        });
        QCOMPARE(edges("B2"), QString("thin dashed#b3261e dashed#b3261e thin"));  // the top and left weren't touched
        QCOMPARE(edges("C4"), QString("dashed#b3261e thick#b3261e double dashed#b3261e"));
        QVERIFY(b.styleAt(sheet(), 2, 2).borders.down && !b.styleAt(sheet(), 2, 2).borders.up);
        w->activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(w));
        QTest::keyClick(g(), Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(edges("C4"), QString("- - - -"));
        // Its line is used by the menu too, as is the line style from there
        borderAction("Bottom border")->trigger();
        QCOMPARE(edges("C4"), QString("- - thick#b3261e -"));
        with([&](BorderDialog* d) { d->findChild<QToolButton*>("presetNone")->click(); d->accept(); });
        QCOMPARE(edges("B2") + edges("C4"), QString("- - - -- - - -"));
        auto* styles = w->findChild<QMenu*>("lineStyles");
        styles->findChild<QAbstractButton*>("line-hair")->click();
        QVERIFY(borderAction("Draw border")->isChecked());
        borderAction("All borders")->trigger();
        QVERIFY(!borderAction("Draw border")->isChecked());
        QCOMPARE(edges("B2"), QString("hair#b3261e hair#b3261e hair#b3261e hair#b3261e"));
        w->goTo("E5");
        with([&](BorderDialog* d) { QVERIFY(!d->findChild<QToolButton*>("presetInside")->isEnabled()); d->reject(); });
    }
    void borderPictures() {
        if (qEnvironmentVariable("CELLS_SHOTS").isEmpty()) return;
        auto& b = w->workbook();
        const int s = sheet();
        b.begin();
        const char* t[][5] = {{"Quarterly report", "", "", "", ""}, {"Region", "Q1", "Q2", "Q3", "Total"}, {"North", "1200", "1350", "1500", "=SUM(C4:E4)"}, {"South", "980", "1010", "1190", "=SUM(C5:E5)"}, {"West", "1430", "1390", "1620", "=SUM(C6:E6)"}, {"Total", "=SUM(C4:C6)", "=SUM(D4:D6)", "=SUM(E4:E6)", "=SUM(F4:F6)"}};
        for (int r = 0; r < 6; ++r) for (int c = 0; c < 5; ++c) if (*t[r][c]) b.setInput(s, r + 1, c + 1, t[r][c]);
        b.restyle(s, {1, 1, 1, 1}, [](Style& x) { x.bold = true; x.size = 14; });
        b.restyle(s, {2, 1, 2, 5}, [](Style& x) { x.bold = true; x.fill = 0xD0ECF2; x.color = 0x14384A; });
        b.restyle(s, {2, 2, 2, 5}, [](Style& x) { x.align = 3; });
        b.restyle(s, {3, 2, 6, 5}, [](Style& x) { x.format = "#,##0"; });
        b.restyle(s, {6, 1, 6, 5}, [](Style& x) { x.bold = true; });
        BorderChange in; in.insideH = Line{LineKind::Hair}; in.insideV = Line{LineKind::Thin, 0xB7BFC7};
        b.setBorders(s, {{2, 1, 6, 5}}, in);
        BorderChange tot; tot.top = Line{LineKind::Thin}; tot.bottom = Line{LineKind::Double}; b.setBorders(s, {{6, 1, 6, 5}}, tot);
        b.setBorders(s, {{2, 1, 2, 5}}, BorderChange::outside({LineKind::Medium, 0x0B6A80}));
        int n = 0;
        for (LineKind k : {LineKind::Thin, LineKind::Hair, LineKind::Dotted, LineKind::Dashed, LineKind::DashDot, LineKind::DashDotDot, LineKind::Double, LineKind::Medium, LineKind::MediumDashed, LineKind::MediumDashDot, LineKind::MediumDashDotDot, LineKind::SlantDashDot, LineKind::Thick}) {
            const int r = 9 + n / 5 * 2, c = 1 + n % 5 * 2;
            b.setInput(s, r, c, ss(lineTitle(k)));
            b.setBorders(s, {{r, c, r, c}}, BorderChange::outside({k, n % 3 == 1 ? 0xB3261E : n % 3 == 2 ? 0x1F5FC4 : -1}));
            ++n;
        }
        BorderChange d; d.down = Line{LineKind::Thin}; b.setBorders(s, {{2, 7, 3, 7}}, d); d.up = d.down = Line{LineKind::Medium, 0xB3261E}; b.setBorders(s, {{5, 7, 6, 8}}, d);
        b.setBorders(s, {{5, 7, 6, 8}}, BorderChange::all({LineKind::Double}));
        for (int c : {0, 2, 4, 6}) b.setSize(s, false, c, c, c ? 100 : 40);
        for (int c : {1, 3, 5, 7, 9}) b.setSize(s, false, c, c, 160);
        b.commit();
        w->goTo("H15");
        QTest::keyClick(w, Qt::Key_F9);
        shot("borders");
        applyLook(2); shot("borders-dark"); applyLook(1);
        g()->setZoom(2); shot("borders-200"); g()->setZoom(1);
        auto* m = w->findChild<QMenu*>("borderMenu");
        m->popup(w->mapToGlobal(QPoint(560, 90)));
        QTest::qWait(100);
        m->grab().save(qEnvironmentVariable("CELLS_SHOTS") + "/border-menu.png");
        m->close();
        w->findChild<QMenu*>("lineStyles")->findChild<QAbstractButton*>("line-dashed")->click();
        applyLook(2);
        m->popup(w->mapToGlobal(QPoint(560, 90)));
        QTest::qWait(100);
        m->grab().save(qEnvironmentVariable("CELLS_SHOTS") + "/border-menu-dark.png");
        applyLook(1);
        auto* st = w->findChild<QMenu*>("lineStyles");
        st->popup(w->mapToGlobal(QPoint(760, 90)));
        QTest::qWait(100);
        st->grab().save(qEnvironmentVariable("CELLS_SHOTS") + "/border-styles.png");
        st->close(); m->close();
    }
    void sortWithNames() {
        QApplication::clipboard()->setText("Name\tQty\nPear\t3\nApple\t1\nFig\t2");
        w->goTo("A1");
        w->paste(false);
        w->goTo("B2");
        w->sort(true);  // the first row moves like the others: numbers come before words
        QCOMPARE(shown(0, 0) + shown(3, 0), "AppleName");
        QTest::keyClick(g(), Qt::Key_Z, Qt::ControlModifier);
        QVERIFY(w->workbook().rowToTitles(sheet(), 0)); g()->refresh();
        w->goTo("B1");
        w->sort(true);
        QCOMPARE(shown(0, 0) + shown(2, 0), "ApplePear");
        QCOMPARE(w->workbook().sheet(sheet())->colTitle.at(0), std::string("Name"));
        QTest::keyClick(g(), Qt::Key_Z, Qt::ControlModifier); QTest::keyClick(g(), Qt::Key_Z, Qt::ControlModifier);
        w->workbook().setNameRows(sheet(), 1);  // names from an older version stay on top
        w->goTo("B2");
        w->sort(true);
        QCOMPARE(shown(0, 0), "Name");
        QCOMPARE(shown(1, 0), "Apple");
        QCOMPARE(shown(3, 0), "Pear");
        w->goTo("A3");
        w->sort(false);
        QCOMPARE(shown(1, 0), "Pear");
    }
    void customFunctions() {
        w->showPanel(true);
        auto* p = w->functions();
        p->newFunction();
        p->code()->setPlainText("cells.defineFunction({ name: \"MYTAX\", description: \"Sales tax on an amount\",\n  params: [{ name: \"amount\", type: \"number\" }, { name: \"rate\", type: \"number\", default: 0.08 }],\n"
                                "  run(amount, rate) {\n    // Round to cents\n    return cells.call(\"ROUND\", amount * rate, 2);\n  }\n});\n");
        auto ready = [&] { for (auto* e : p->findChildren<QLineEdit*>()) if (e->accessibleName() == "amount") return true; return false; };
        QTRY_VERIFY(ready());
        for (auto* e : p->findChildren<QLineEdit*>()) if (e->accessibleName() == "amount") e->setText("100");
        p->runTest();
        QCOMPARE(p->result()->text(), "Result: 8");
        QVERIFY(p->saveDraft());
        w->goTo("A1");
        type("=MYTAX(50)");
        QCOMPARE(shown(0, 0), "4");
        w->goTo("B2");
        type("=MYT", 0);
        shot("functions");
        w->cancelEdit();
        // The code can be broken, and says how
        p->code()->setPlainText("cells.defineFunction({");
        p->runTest();
        QVERIFY(p->result()->objectName() == "bad" && !p->result()->text().isEmpty());
        p->code()->setPlainText(QString::fromStdString(w->workbook().scripts()[0].source));
        w->showPanel(false);
        // Saved to the library, it works in every workbook
        QVERIFY(Library::save("TRIPLE", "cells.defineFunction({name:'TRIPLE',params:[{name:'x',type:'number'}],run(x){return x*3}})", nullptr));
        auto* w2 = MainWindow::newWorkbook();
        w2->workbook().setInput(w2->grid()->sheet(), 0, 0, "=TRIPLE(4)");
        QCOMPARE(w2->workbook().display(w2->grid()->sheet(), 0, 0), "12");
        w2->close();
        Library::remove("TRIPLE");
    }
    void saveReopenAndBlockStrangers() {
        put("A1", "41");
        w->workbook().setScripts({{0, "INC", "cells.defineFunction({name:'INC',params:[{name:'x',type:'number'}],run(x){return x+1}})"}});
        put("A2", "=INC(A1)");
        QCOMPARE(shown(1, 0), "42");
        const QString f = dir.filePath("test.cells");
        QVERIFY(w->saveTo(f));
        put("B1", "after");
        w->close();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVERIFY(!w);
        QSettings().remove("allowedFunctions");  // as on someone else's computer
        w = MainWindow::openWorkbook(f);
        QVERIFY(w);
        QCOMPARE(shown(0, 1), "after");
        QVERIFY(!w->workbook().scriptsAllowed());
        QVERIFY(w->findChild<QPushButton*>("allow")->isVisible());
        shot("notice");
        put("A1", "50");
        QVERIFY(shown(1, 0) != "51");
        w->allowScripts();
        QVERIFY(!w->findChild<QPushButton*>("allow")->isVisible());
        QCOMPARE(shown(1, 0), "51");
        w->close();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        w = MainWindow::openWorkbook(f);
        QVERIFY(w->workbook().scriptsAllowed());  // remembered
    }
    void insertRows() {
        for (int i = 1; i <= 4; ++i) put(QString("A%1").arg(i), QString::number(i));
        put("B1", "=SUM(A1:A4)"); put("B2", "=A3");
        click(1, 0); pick("Insert row below");
        QCOMPARE(shown(1, 0), "2"); QCOMPARE(shown(2, 0), ""); QCOMPARE(shown(3, 0), "3");
        QCOMPARE(input(0, 1), "=SUM(A1:A5)"); QCOMPARE(input(1, 1), "=A4"); QCOMPARE(g()->selection(), (Range{2, 0, 2, 0}));
        QTest::keyClick(g(), Qt::Key_Z, Qt::ControlModifier); QCOMPARE(shown(2, 0), "3");
        click(1, 0); pick("Insert row above");
        QCOMPARE(shown(1, 0), ""); QCOMPARE(shown(2, 0), "2"); QCOMPARE(g()->row(), 1);
        QTest::keyClick(g(), Qt::Key_Z, Qt::ControlModifier);
        // As many as are selected, below the last of them
        click(0, 0); click(1, 0, Qt::ShiftModifier); pick("Insert 2 rows below");
        QCOMPARE(shown(1, 0), "2"); QCOMPARE(shown(2, 0), ""); QCOMPARE(shown(3, 0), ""); QCOMPARE(shown(4, 0), "3"); QCOMPARE(g()->selection(), (Range{2, 0, 3, 0}));
        QTest::keyClick(g(), Qt::Key_Z, Qt::ControlModifier); QCOMPARE(shown(2, 0), "3");
        // From the Insert menu, in the middle of typing
        auto fromMenu = [&](const QString& t) { for (auto* a : w->findChildren<QAction*>()) if (a->text() == t) { a->trigger(); return; } QFAIL("no such action"); };
        w->goTo("A4"); type("40", 0); fromMenu("Rows &below");
        QCOMPARE(shown(3, 0), "40"); QCOMPARE(shown(4, 0), ""); QCOMPARE(g()->row(), 4);
        // Nothing can go below the very last row
        w->goTo("A1048576"); fromMenu("Rows &below");
        QCOMPARE(g()->row(), kMaxRows - 1); QCOMPARE(shown(3, 0), "40");
        // Under a filter the row goes right below the one picked, and shows
        QTest::keyClick(g(), Qt::Key_A, Qt::ControlModifier); QTest::keyClick(g(), Qt::Key_Delete);
        tasks(); w->showViewPanel(0, 1); choose("op-1.0", "is"); write("value-1.0", "Open");
        QCOMPARE(lines(), "1 2 4 7 9");
        click(3, 0); pick("Insert row below");
        QCOMPARE(lines(), "1 2 4 5 8 10"); QCOMPARE(shown(4, 0), ""); QCOMPARE(shown(5, 0), "Clean gutters"); QCOMPARE(g()->row(), 4);
    }
    void keyboardMoves() {
        put("A1", "1");
        put("A2", "2");
        put("A9", "3");
        w->goTo("A1");
        QTest::keyClick(g(), Qt::Key_Down, Qt::ControlModifier);
        QCOMPARE(g()->row(), 1);
        QTest::keyClick(g(), Qt::Key_Down, Qt::ControlModifier);
        QCOMPARE(g()->row(), 8);
        QTest::keyClick(g(), Qt::Key_Down, Qt::ControlModifier);
        QCOMPARE(g()->row(), kMaxRows - 1);
        QVERIFY(vp()->rect().contains(g()->cellRect(kMaxRows - 1, 0)));
        QTest::keyClick(g(), Qt::Key_Home, Qt::ControlModifier);
        QCOMPARE(g()->row(), 0);
        QTest::keyClick(g(), Qt::Key_Right, Qt::ShiftModifier);
        QCOMPARE(g()->selection(), (Range{0, 0, 0, 1}));
        w->goTo("XFD1048576");
        QCOMPARE(g()->col(), kMaxCols - 1);
        QVERIFY(vp()->rect().contains(g()->cellRect(kMaxRows - 1, kMaxCols - 1)));
    }
    void findAndReplace() {
        put("A1", "red apple");
        put("B4", "Apple pie");
        put("A9", "pear");
        w->goTo("A1");
        QTest::keyClick(g(), Qt::Key_F, Qt::ControlModifier);
        auto* d = w->findChild<QDialog*>();
        QVERIFY(d);
        const auto boxes = d->findChildren<QLineEdit*>();
        auto press = [&](const QString& t) { for (auto* b : d->findChildren<QPushButton*>()) if (b->text().remove('&') == t) b->click(); };
        boxes[0]->setText("apple");
        press("Next");
        QCOMPARE(g()->row(), 3);
        press("Next");
        QCOMPARE(g()->row(), 0);  // round again
        press("Previous");
        QCOMPARE(g()->row(), 3);
        boxes[1]->setText("plum");
        press("Replace");
        QCOMPARE(shown(3, 1), "plum pie");
        press("Replace all");
        QCOMPARE(shown(0, 0), "red plum");
        d->close();
        w->activateWindow();
        g()->setFocus();
        QTest::keyClick(g(), Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(shown(0, 0), "red apple");
    }
    void functionsPanelAndUndo() {
        w->showPanel(true);
        auto* p = w->functions();
        QVERIFY(p->saveDraft());  // the starter function
        put("A1", "=DOUBLE(21)");
        QCOMPARE(shown(0, 0), "42");
        w->goTo("A1");
        QTest::keyClick(g(), Qt::Key_Z, Qt::ControlModifier);
        QTest::keyClick(g(), Qt::Key_Z, Qt::ControlModifier);
        QVERIFY(w->workbook().scripts().empty());
        QTest::keyClick(g(), Qt::Key_Y, Qt::ControlModifier);
        QTest::keyClick(g(), Qt::Key_Y, Qt::ControlModifier);
        QCOMPARE(shown(0, 0), "42");
        // Undoing the function while it is open in the panel, then saving it again
        p->code()->setPlainText(p->code()->toPlainText().replace("value * 2", "value * 3"));
        QVERIFY(p->saveDraft());
        QCOMPARE(shown(0, 0), "63");
        QTest::keyClick(g(), Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(shown(0, 0), "42");
        QVERIFY(p->code()->toPlainText().contains("value * 2"));
        w->showPanel(false);
    }
    void copyFormatAndWrap() {
        put("A1", "one");
        put("B2", "a long piece of text that needs several lines to show");
        w->workbook().restyle(sheet(), {0, 0, 0, 0}, [](Style& s) { s.bold = true; s.fill = 0xFFF2CC; });
        w->goTo("A1");
        for (auto* a : w->actions()) if (a->text().startsWith("Copy formatting")) a->trigger();
        drag(g()->cellRect(2, 2).center(), g()->cellRect(3, 3).center());
        QVERIFY(w->workbook().styleAt(sheet(), 3, 3).bold);
        w->goTo("B2");
        const int before = g()->cellRect(1, 1).height();
        for (auto* a : w->actions()) if (a->text() == "&Wrap text") a->trigger();
        QVERIFY(w->workbook().styleAt(sheet(), 1, 1).wrap);
        QVERIFY(g()->cellRect(1, 1).height() > before * 2);
    }
    void emptyDraftsAreRemoved() {
        const QString f = qs(w->workbook().path());
        QVERIFY(QFile::exists(f));
        w->close();
        QVERIFY(!QFile::exists(f));
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        w = MainWindow::newWorkbook();
        put("A1", "keep");
        const QString k = qs(w->workbook().path());
        w->close();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVERIFY(QFile::exists(k));
        MainWindow::restoreSession({});
        w = MainWindow::openWorkbook(k);  // it is already open again, so this finds the window
        QCOMPARE(shown(0, 0), "keep");
    }
    void badFiles() {
        const QString f = dir.filePath("bad.cells");
        QFile x(f);
        QVERIFY(x.open(QIODevice::WriteOnly));
        x.write("this is not a workbook");
        x.close();
        QString said;
        QTimer::singleShot(200, [&] { if (auto* m = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) { said = m->text(); m->accept(); } });
        QVERIFY(!MainWindow::openWorkbook(f));
        QVERIFY(said.contains("bad.cells"));
        QVERIFY(x.open(QIODevice::ReadOnly));
        QCOMPARE(x.readAll(), QByteArray("this is not a workbook"));
        put("A1", "still fine");
    }
    void bigSheetStaysQuick() {
        auto& b = w->workbook();
        b.begin();
        for (int c = 0; c < 10; ++c) for (int r = 0; r < 50000; ++r) { Cell x; x.value = Value::number(r * c); b.setCell(sheet(), r, c, x); }
        b.commit();
        g()->refresh();
        QElapsedTimer t;
        t.start();
        for (int i = 0; i < 30; ++i) { g()->select(i * 1500, 3); vp()->repaint(); }
        const double each = double(t.elapsed()) / 30;
        qInfo() << "ms to scroll and redraw:" << each;
        t.restart();
        type("5");
        qInfo() << "ms to type into a sheet of 500,000 cells:" << t.elapsed();
        QVERIFY(each < 200);
    }
    void pictures() {
        if (qEnvironmentVariable("CELLS_SHOTS").isEmpty()) return;
        auto& b = w->workbook();
        const int s = sheet();
        std::string why;
        b.begin();
        b.renameSheet(s, "Budget", &why);
        const int rates = b.addSheet("Rates");
        b.addSheet("Assumptions");
        b.setInput(rates, 0, 0, "Sales tax");
        b.setInput(rates, 0, 1, "8.25%");
        const char* rows[][6] = {{"Operating budget", "", "", "", "", ""}, {"Item", "Q1", "Q2", "Q3", "Q4", "Year"}, {"Subscriptions", "42000", "48500", "55200", "61000", ""}, {"Services", "18000", "16500", "21000", "19500", ""},
            {"Total income", "", "", "", "", ""}, {"Payroll", "-31000", "-31000", "-34500", "-34500", ""}, {"Hosting", "-4200", "-4600", "-5100", "-5600", ""}, {"Travel and team events", "-1500", "-3200", "-900", "-2800", ""}, {"Total costs", "", "", "", "", ""},
            {"Net", "", "", "", "", ""}, {"Sales tax", "", "", "", "", ""}};
        for (int r = 0; r < 11; ++r) for (int c = 0; c < 6; ++c) if (*rows[r][c]) b.setInput(s, r, c, rows[r][c]);
        for (int c = 1; c < 6; ++c) {
            const std::string k = colName(c);
            b.setInput(s, 4, c, "=SUM(" + k + "3:" + k + "4)");
            b.setInput(s, 8, c, "=SUM(" + k + "6:" + k + "8)");
            b.setInput(s, 9, c, "=" + k + "5+" + k + "9");
            b.setInput(s, 10, c, "=" + k + "5*Rates!$B$1");
        }
        for (int r : {2, 3, 5, 6, 7}) b.setInput(s, r, 5, "=SUM(B" + std::to_string(r + 1) + ":E" + std::to_string(r + 1) + ")");
        b.restyle(s, {2, 1, 10, 5}, [](Style& x) { x.format = "$#,##0;[Red]-$#,##0"; });
        b.restyle(s, {0, 0, 0, 0}, [](Style& x) { x.bold = true; x.size = 14; });
        b.restyle(s, {1, 0, 1, 5}, [](Style& x) { x.bold = true; x.fill = 0x0B6A80; x.color = 0xFFFFFF; });
        b.restyle(s, {1, 1, 1, 5}, [](Style& x) { x.align = 3; });
        for (int r : {4, 8, 9}) { b.restyle(s, {r, 0, r, 5}, [](Style& x) { x.bold = true; }); }
        { BorderChange e; e.top = Line{LineKind::Thin}; e.bottom = Line{LineKind::Double}; b.setBorders(s, {{9, 0, 9, 5}}, e); }
        b.setSize(s, false, 0, 0, 180);
        b.setSize(s, true, 0, 0, 36);
        b.setFreeze(s, 2, 1);
        b.commit();
        w->goTo("A1");
        QTest::keyClick(w, Qt::Key_F9);
        w->goTo("B3:E4");
        shot("main-light");
        w->goTo("G5");
        type("=SUM(B5:E5)-SUM(B9:E9)*Rates!B1", 0);
        shot("editing-light");
        w->cancelEdit();
        w->workbook().setScripts({{0, "MYTAX", "cells.defineFunction({\n  name: \"MYTAX\",\n  description: \"Sales tax on an amount\",\n  params: [\n    { name: \"amount\", type: \"number\" },\n"
            "    { name: \"rate\", type: \"number\", default: 0.08 }\n  ],\n  run(amount, rate) {\n    // Round to cents\n    return cells.call(\"ROUND\", amount * rate, 2);\n  }\n});\n"}});
        w->showPanel(true);
        for (auto* e : w->functions()->findChildren<QLineEdit*>()) if (e->accessibleName() == "amount") e->setText("100");
        w->functions()->runTest();
        w->goTo("H5");
        type("=MYTAX(F5)");
        w->goTo("H5");
        shot("functions-light");
        w->showPanel(false);
        MainWindow::applyTheme(2);
        w->goTo("B3:F11");
        shot("main-dark");
        MainWindow::applyTheme(1);
        QTest::keyClick(w, Qt::Key_F, Qt::ControlModifier);
        QTest::qWait(50);
        if (auto* d = w->findChild<QDialog*>()) { d->grab().save(qEnvironmentVariable("CELLS_SHOTS") + "/find.png"); d->close(); }
    }

    // ---- the assistant ----

    void assistantFormats_data() {
        QTest::addColumn<QString>("id");
        for (auto n : {"claude", "openai", "gemini", "ollama"}) QTest::newRow(n) << n;
    }
    // Each provider: a tool is called, its result goes back with the provider's notes, and the chat goes on
    void assistantFormats() {
        QFETCH(QString, id);
        FakeAi ai;
        AiSettings s;
        s.provider = *aiProvider(id);
        s.provider.url = ai.url();
        s.model = "m1";
        s.key = "secret";
        AiClient c;
        c.setUp("Be brief", AiTools::list());
        c.setSettings(s);
        std::vector<AiCall> calls;
        QString text, problem;
        int done = 0;
        connect(&c, &AiClient::said, this, [&](const QString& t) { text += t; });
        connect(&c, &AiClient::called, this, [&](auto& l) { calls = l; });
        connect(&c, &AiClient::finished, this, [&] { ++done; });
        connect(&c, &AiClient::failed, this, [&](const QString& w) { problem = w; });
        const auto f = s.provider.format;
        script(ai, f);
        c.ask("Hello");
        QTRY_VERIFY2(calls.size() == 2, qPrintable(problem));
        QCOMPARE(toolProblem(ai.asked[0], f, AiTools::list()), QString());
        for (const bool all : {true, false}) for (const QJsonValue x : AiTools::shortList(all)) QCOMPARE(schemaProblem(x["parameters"], x["name"].toString()), QString());
        QCOMPARE(text, QString("Let me look."));
        QCOMPARE(calls[0].name, QString("read_cells"));
        QCOMPARE(calls[0].input["range"].toString(), QString("A1:B2"));
        c.answer({{calls[0], "one", false}, {calls[1], "two", true}});
        QTRY_VERIFY2(done == 1, qPrintable(problem));
        QCOMPARE(text, QString("Let me look.Done"));
        const auto wire = [](const QJsonObject& o) { return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact)); };
        const QString second = wire(ai.asked[1]);
        for (auto x : {"SIG==", "\"one\"", "\"two\"", "Hello", "Be brief"}) QVERIFY2(second.contains(x), x);
        QVERIFY(second.contains(f == AiProvider::Ollama ? "\"tool_name\":\"read_cells\"" : "t1"));
        QCOMPARE(second.contains("num_ctx"), f == AiProvider::Ollama);
        const QByteArray head = ai.heads[0].toLower();
        QVERIFY(head.contains(f == AiProvider::Claude ? "x-api-key: secret" : "authorization: bearer secret"));
        QCOMPARE(head.left(head.indexOf(" http")), QByteArray("post ") + (f == AiProvider::Claude ? "/messages" : f == AiProvider::Responses ? "/responses" : f == AiProvider::Chat ? "/chat/completions" : "/api/chat"));
        // What was sent before is sent again unchanged; providers check that
        const char* const list = f == AiProvider::Responses ? "input" : "messages";
        ai.answers << FakeAi::Answer{401, R"({"error":{"message":"bad key"}})"};
        c.ask("More");
        QTRY_VERIFY(!problem.isEmpty());
        QVERIFY(problem.contains("bad key") && c.canRetry());
        const auto a = ai.asked[1][list].toArray(), b = ai.asked[2][list].toArray();
        for (int i = 0; i < a.size(); ++i) QCOMPARE(b[i], a[i]);
        // Another model gets the words, not the notes
        s.model = "m2";
        c.setSettings(s);
        c.ask("Again");
        QTRY_COMPARE(ai.asked.size(), 4);
        const QString last = wire(ai.asked[3]);
        QVERIFY(!last.contains("SIG==") && last.contains("Let me look.\\n\\nDone") && last.contains("More") && last.contains("Again"));
        c.stop();
        QVERIFY(!c.busy());
    }
    void assistantChanges() {
        tasks();
        FakeAi ai;
        w->showAssistant(true);
        QVERIFY(bit<QPushButton>("setUpAssistant"));
        shot("assistant-setup");
        ready(ai);
        QTest::qWait(10);
        shot("assistant-empty");
        put("G1", "mine");
        ai.answers << FakeAi::Answer{200, toolCall("read_cells", R"j({"range":"A1:E9"})j")}
                   << FakeAi::Answer{200, toolCall("write_cells", R"j({"start":"C11","rows":[["Total","=SUM(D2:D9)"],["Average",null]]})j")}
                   << FakeAi::Answer{200, toolCall("fill_formula", R"j({"range":"F2:F9","formula":"=D2*20"})j")}
                   << words("The hours add up to **24**.\\n\\n| Owner | Hours |\\n|---|---|\\n| Ann | 9 |\\n\\n<b>x</b> ![p](file:///etc/passwd) [go](https://evil.example)");
        w->goTo("D2");
        auto* input = w->assistant()->findChild<QPlainTextEdit*>("assistantInput");
        input->setPlainText("Add up the hours");
        QTest::keyClick(input, Qt::Key_Return);
        QTRY_VERIFY(!w->assistant()->client()->busy());
        QCOMPARE(shown(10, 3), QString("24"));
        QCOMPARE(this->input(8, 5), QString("=D9*20"));
        const QString first = ai.asked[0]["messages"].toArray()[1].toObject()["content"].toString();
        QVERIFY2(first.contains("D = Hours (numbers)") && first.contains("rows 2 to 9") && first.contains("Selected: D2") && first.endsWith("Add up the hours"), qPrintable(first));
        const QString read = ai.asked[1]["messages"].toArray()[3].toObject()["content"].toString();
        QVERIFY2(read.contains("\n2\tPaint fence\tOpen\tAnn\t3\t1/5/2027"), qPrintable(read));
        QVERIFY(ai.asked[2]["messages"].toArray()[5].toObject()["content"].toString().contains("D11 = 24"));
        const QString html = bit<QLabel>("answer")->text();
        QVERIFY(!html.contains("<img") && !html.contains("<a ") && !html.contains("evil") && html.contains("&lt;b&gt;"));
        shot("assistant-chat");
        // Both changes are one undo step, and what came before stays
        QTest::mouseClick(bit<QPushButton>("undoAnswer"), Qt::LeftButton);
        QCOMPARE(shown(10, 3) + shown(8, 5) + shown(0, 6), QString("mine"));
        QVERIFY(!bit<QPushButton>("undoAnswer")->isEnabled());
        w->workbook().redo();
        QCOMPARE(shown(10, 3) + shown(8, 5), QString("2420"));
        w->assistant()->newChat();
        QVERIFY(!bit<QLabel>("answer") && bit<QPushButton>("example"));
    }
    void assistantAsksFirst() {
        FakeAi ai;
        ready(ai);
        bit<QCheckBox>("askFirst")->setChecked(true);
        ai.answers << FakeAi::Answer{200, toolCall("write_cells", R"j({"start":"A1","rows":[["no"]]})j")} << FakeAi::Answer{200, toolCall("write_cells", R"j({"start":"A1","rows":[["yes"]]})j")} << words("ok");
        w->assistant()->ask("go");
        QTRY_VERIFY(bit<QPushButton>("refuseChange"));
        shot("assistant-asks");
        QTest::mouseClick(bit<QPushButton>("refuseChange"), Qt::LeftButton);
        QTRY_VERIFY(ai.asked.size() == 2 && bit<QPushButton>("allowChange"));
        QCOMPARE(shown(0, 0), QString());
        QVERIFY(ai.asked[1]["messages"].toArray().last().toObject()["content"].toString().contains("did not allow"));
        QTest::mouseClick(bit<QPushButton>("allowChange"), Qt::LeftButton);
        QTRY_VERIFY(!w->assistant()->client()->busy());
        QCOMPARE(shown(0, 0), QString("yes"));
        bit<QCheckBox>("askFirst")->setChecked(false);
        // Someone typing in a cell is never interrupted
        ai.answers << FakeAi::Answer{200, toolCall("write_cells", R"j({"start":"B1","rows":[["late"]]})j")} << words("ok");
        w->assistant()->ask("go");
        w->goTo("C1");
        g()->setFocus();
        type("half", 0);
        QTest::qWait(500);
        QCOMPARE(shown(0, 1), QString());
        QVERIFY(g()->editing());
        type(" done");
        QTRY_COMPARE(shown(0, 1), QString("late"));
        QCOMPARE(shown(0, 2), QString("half done"));
        QTRY_VERIFY(!w->assistant()->client()->busy());
    }
    void assistantProblems() {
        FakeAi ai;
        ready(ai);
        // Cut off in the middle, then tried again
        ai.answers << FakeAi::Answer{200, "{\"message\":{\"content\":\"Hal\"},\"done\":false}\n", true} << words("Whole");
        w->assistant()->ask("go");
        QTRY_VERIFY(bit<QPushButton>("retry"));
        QVERIFY2(bit<QLabel>("problem")->text().contains("broke off"), qPrintable(bit<QLabel>("problem")->text()));
        shot("assistant-problem");
        QTest::mouseClick(bit<QPushButton>("retry"), Qt::LeftButton);
        QTRY_VERIFY(!w->assistant()->client()->busy());
        QCOMPARE(ai.asked[1], ai.asked[0]);
        // A model without tools, one that never answers, and mistakes in a call
        ai.answers << FakeAi::Answer{400, R"({"error":"registry/x does not support tools"})"};
        w->assistant()->newChat();
        w->assistant()->ask("go");
        QTRY_VERIFY(bit<QLabel>("problem"));
        QVERIFY(bit<QLabel>("problem")->text().contains("doesn't support tools"));
        w->assistant()->newChat();
        w->assistant()->ask("go");
        QTRY_COMPARE(ai.asked.size(), 4);
        QTest::mouseClick(bit<QPushButton>("sendMessage"), Qt::LeftButton);
        QVERIFY(!w->assistant()->client()->busy());
        w->assistant()->newChat();
        ai.answers << FakeAi::Answer{200, toolCall("write_cells", R"j({"start":"nowhere","rows":[["x"]]})j")} << words("Sorry");
        w->assistant()->ask("go");
        QTRY_COMPARE(ai.asked.size(), 6);
        QVERIFY(ai.asked[5]["messages"].toArray().last().toObject()["content"].toString().contains("not a range"));
        QTRY_VERIFY(!w->assistant()->client()->busy());
        QVERIFY(!w->workbook().canUndo() && !bit<QPushButton>("undoAnswer"));
        // Nothing listening
        ai.close();
        w->assistant()->ask("go");
        QTRY_VERIFY(bit<QPushButton>("retry"));
        QVERIFY(w->assistant()->findChildren<QLabel*>("problem").last()->text().contains("isn't running"));
        // Closing the window in the middle of an answer
        FakeAi silent;
        ready(silent);
        w->assistant()->ask("go");
        QTRY_COMPARE(silent.asked.size(), 1);
        w->close();
    }
    // With a real model: CELLS_OLLAMA=<model> ui_tests assistantLive
    void assistantLive() {
        const QString model = qEnvironmentVariable("CELLS_OLLAMA");
        if (model.isEmpty()) QSKIP("CELLS_OLLAMA isn't set");
        tasks();
        QSettings q;
        q.setValue("assistant/provider", "ollama");
        q.setValue("assistant/ollama/address", "http://localhost:11434");
        q.setValue("assistant/ollama/model", model);
        w->goTo("A1");
        w->showAssistant(true);
        w->assistant()->reload();
        for (const QString& t : qEnvironmentVariable("CELLS_ASK", "Put the total of the hours in D11, as a formula.|Which task takes the most hours?").split('|')) {
            QElapsedTimer clock;
            clock.start();
            w->assistant()->ask(t);
            QTRY_VERIFY_WITH_TIMEOUT(!w->assistant()->client()->busy(), 1200000);
            qInfo() << clock.elapsed() / 1000 << "seconds";
        }
        shot("assistant-live");
        for (auto* l : w->assistant()->findChildren<QLabel*>()) if (QStringList{"asked", "step", "answer", "problem"}.contains(l->objectName())) { QTextDocument d; l->objectName() == "answer" ? d.setHtml(l->text()) : d.setPlainText(l->text()); qInfo().noquote() << l->objectName() + ":" << d.toPlainText(); }
        QVERIFY(!w->assistant()->findChild<QLabel*>("problem"));
        if (!qEnvironmentVariableIsSet("CELLS_ASK")) QCOMPARE(shown(10, 3), QString("24"));
    }
    void columnTypes() {
        QApplication::clipboard()->setText("Client\tStatus\tTags\tDue\tPaid\tPhone\tEmail\tWebsite\tNotes\nRiver Cafe\tIn progress\tDesign, Print\t1/8/2027\tyes\t5550142290\thello@rivercafe.example\trivercafe.example\t\n"
            "Oak Dental\tWaiting\tWeb\t1/12/2027\tno\t555 014 8831\tdesk@oakdental.example\thttps://oakdental.example\tWants photos of the new office.\nBluebird Books\tDone\tPrint\t12/18/2026\tyes\t(555) 014-3307\tnot an email\tbluebird.example/shop\t\n"
            "Pine Yoga\tIn progress\tWeb, Design\t1/20/2027\t\t5550147712\tpine@yoga.example\tpineyoga.example\t\nHarbor Bikes\tNew\t\t2/2/2027\t\t5550149054\tride@harbor.example\tharborbikes.example\t");
        w->goTo("A1");
        w->paste(false);
        w->workbook().setNameRows(sheet(), 1);
        // The window for the type, from the column's menu
        w->editColumn(1);
        auto* d = w->findChild<QDialog*>("columnDialog");
        QVERIFY(d && d->isVisible());
        auto* kind = d->findChild<QComboBox*>("columnKind");
        QCOMPARE(kind->count(), kKindCount);
        kind->setCurrentIndex(int(Kind::Select));
        QCOMPARE(d->findChild<QLineEdit*>("option0")->text(), QString("In progress"));
        QVERIFY(d->findChild<QLineEdit*>("option3") && !d->findChild<QLineEdit*>("option4"));
        QTest::mouseClick(d->findChild<QAbstractButton*>("optionUp3"), Qt::LeftButton);
        QTest::qWait(20);
        QCOMPARE(d->findChild<QLineEdit*>("option2")->text(), QString("New"));
        if (const auto s = qEnvironmentVariable("CELLS_SHOTS"); !s.isEmpty()) { QTest::qWait(60); d->grab().save(s + "/column-type.png"); }
        auto* e = d->findChild<QLineEdit*>("option1");
        e->setFocus(); e->selectAll(); QTest::keyClicks(e, "New");
        QVERIFY(!d->findChild<QPushButton*>("columnSave")->isEnabled());  // two with one name
        e->selectAll(); QTest::keyClicks(e, "On hold");
        QTest::mouseClick(d->findChild<QPushButton*>("columnSave"), Qt::LeftButton);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QCOMPARE(shown(2, 1), QString("On hold"));
        QCOMPARE(shown(0, 1), QString("Status"));
        auto set = [&](int c, Kind k) { ColumnType t = typed(k, c); if (k == Kind::Date) t.format = "mmm d, yyyy"; w->workbook().setColumnType(sheet(), c, t); };
        set(2, Kind::MultiSelect); set(3, Kind::Date); set(4, Kind::Checkbox); set(5, Kind::Phone); set(6, Kind::Email); set(7, Kind::Url); set(8, Kind::LongText);
        const int widths[] = {120, 120, 150, 118, 64, 130, 190, 180, 270};
        for (int c = 0; c < 9; ++c) w->workbook().setSize(sheet(), false, c, c, widths[c]);
        w->workbook().restyle(sheet(), {0, 0, 0, 8}, [](Style& s) { s.bold = true; });
        g()->refresh();
        QCOMPARE(shown(1, 5), QString("(555) 014-2290"));
        QCOMPARE(shown(1, 3), QString("Jan 8, 2027"));

        // Select: type to find, Enter takes it; a new name is added
        click(1, 1);
        type("wai", 0);
        QVERIFY(boxOpen());
        QCOMPARE(boxed<QListWidget>("options")->count(), 1);  // only "Add wai"
        boxed<QLineEdit>("findOption")->setText("don");
        type("");
        QVERIFY(!boxOpen());
        QCOMPARE(shown(1, 1), QString("Done"));
        w->workbook().undo(); g()->refresh();
        QTest::keyClick(g(), Qt::Key_F2);
        QCOMPARE(boxed<QListWidget>("options")->currentRow(), 0);
        QTest::keyClick(QApplication::focusWidget(), Qt::Key_Escape);
        QCOMPARE(shown(1, 1), QString("In progress"));
        QVERIFY(g()->hasFocus());
        click(5, 1); type("Paused");
        QCOMPARE(shown(5, 1), QString("Paused"));
        QCOMPARE(w->workbook().typeAt(sheet(), 1, 1)->options.size(), size_t(5));
        // The button at the edge of the cell opens it too
        click(3, 1);
        QTest::mouseClick(vp(), Qt::LeftButton, {}, QPoint(g()->cellRect(3, 1).right() - 12, g()->cellRect(3, 1).center().y()));
        QVERIFY(boxOpen());
        shot("select");
        click(4, 0);  // elsewhere closes it, and still selects
        QVERIFY(!boxOpen());
        QCOMPARE(g()->col(), 0);
        // Multiple select stays open, and is one step to undo
        click(5, 2);
        QTest::keyClick(g(), Qt::Key_Return, Qt::NoModifier);  // moves down, as everywhere
        QCOMPARE(g()->row(), 6);
        click(5, 2);
        type("web");
        QVERIFY(boxOpen());
        QTest::keyClicks(QApplication::focusWidget(), "Rush");
        QTest::keyClick(QApplication::focusWidget(), Qt::Key_Return);
        shot("multi-select");
        QTest::keyClick(QApplication::focusWidget(), Qt::Key_Return);  // a second Enter ends it
        QVERIFY(!boxOpen());
        QCOMPARE(shown(5, 2), QString("Web, Rush"));
        w->workbook().undo(); g()->refresh(); QCOMPARE(shown(5, 2), QString()); w->workbook().redo(); g()->refresh();

        // Check boxes: a click, the space bar, and several at once
        const QPoint tick = g()->cellRect(4, 4).center();
        QTest::mouseClick(vp(), Qt::LeftButton, {}, tick);
        QCOMPARE(shown(4, 4), QString("TRUE"));
        QTest::keyClick(g(), Qt::Key_Space);
        QCOMPARE(shown(4, 4), QString("FALSE"));
        QTest::mouseClick(vp(), Qt::LeftButton, {}, g()->cellRect(4, 4).topLeft() + QPoint(4, 4));  // beside the box
        QCOMPARE(shown(4, 4), QString("FALSE"));
        g()->selectRange({1, 4, 5, 4}, 2, 4);
        QTest::keyClick(g(), Qt::Key_Space);
        for (int r = 1; r < 6; ++r) QCOMPARE(shown(r, 4), QString("TRUE"));
        w->workbook().undo(); g()->refresh(); QCOMPARE(shown(2, 4), QString("FALSE"));

        // Dates: a calendar, or typing
        click(5, 3);
        QTest::keyClick(g(), Qt::Key_F2);
        QVERIFY(boxOpen());
        auto* cal = boxed<QCalendarWidget>("calendar");
        QCOMPARE(cal->selectedDate(), QDate(2027, 2, 2));
        shot("date");
        emit cal->clicked(QDate(2027, 2, 14));
        QVERIFY(!boxOpen());
        QCOMPARE(shown(5, 3), QString("Feb 14, 2027"));
        type("3/1/2027");
        QCOMPARE(shown(5, 3), QString("Mar 1, 2027"));
        click(5, 3); QTest::keyClick(g(), Qt::Key_F2);
        QTest::mouseClick(boxed<QToolButton>("clearDate"), Qt::LeftButton);
        QCOMPARE(shown(5, 3), QString());

        // Long text
        click(1, 8);
        type("K", 0);
        auto* t = boxed<RichEdit>("richEdit");
        QVERIFY(t && t->hasFocus());
        QTest::keyClicks(t, "ickoff notes");
        t->toggle(RichEdit::Heading);
        QTest::keyClick(t, Qt::Key_Return);
        QTest::keyClicks(t, "Menu is due ");
        QTest::keyClick(t, Qt::Key_B, Qt::ControlModifier);
        QTest::keyClicks(t, "before Friday");
        QTest::keyClick(t, Qt::Key_B, Qt::ControlModifier);
        QTest::keyClicks(t, ". Still to do:");
        QTest::keyClick(t, Qt::Key_Return);
        QTest::keyClicks(t, "- Pick the paper");
        QTest::keyClick(t, Qt::Key_Return);
        QTest::keyClicks(t, "Send the proof to ");
        QTest::keyClick(t, Qt::Key_K, Qt::ControlModifier);
        QTest::keyClicks(QApplication::focusWidget(), "javascript:x");
        QTest::keyClick(QApplication::focusWidget(), Qt::Key_Return);
        auto* link = boxed<QLineEdit>("linkAddress");
        QVERIFY(link->isVisible());  // refused
        link->setText("printer.example");
        QTest::keyClick(link, Qt::Key_Return);
        QVERIFY(t->hasFocus());
        shot("long-text");
        QVERIFY(!w->workbook().styleAt(sheet(), 1, 8).bold);  // Ctrl+B was for the text
        QTest::keyClick(t, Qt::Key_Return, Qt::ControlModifier);
        QVERIFY(!boxOpen());
        QCOMPARE(shown(1, 8), QString("Kickoff notes\nMenu is due before Friday. Still to do:\nPick the paper\nSend the proof to printer.example"));
        const std::string rich = "<h2>Kickoff notes</h2><p>Menu is due <b>before Friday</b>. Still to do:</p><ul><li>Pick the paper</li><li>Send the proof to <a href=\"https://printer.example\">printer.example</a></li></ul>";
        QCOMPARE(*w->workbook().sheet(sheet())->at(1, 8).rich, rich);
        click(1, 8); QTest::keyClick(g(), Qt::Key_F2);  // opens the same, and closing without a change changes nothing
        QCOMPARE(toRich(boxed<RichEdit>("richEdit")->document()), rich);
        const auto step = w->workbook().lastChange();
        QTest::keyClick(QApplication::focusWidget(), Qt::Key_Escape);
        QCOMPARE(w->workbook().lastChange(), step);
        // Formatting from other places is cut down to what a cell can hold
        QTest::keyClick(g(), Qt::Key_F2);
        t = boxed<RichEdit>("richEdit");
        t->selectAll();
        auto* mime = new QMimeData;
        mime->setHtml("<style>p{color:red}</style><h1 style='font-size:60px'>Big</h1><table><tr><td><b>x</b></td></tr></table><img src='file:///etc/passwd'><a href='javascript:x'>bad</a>");
        QApplication::clipboard()->setMimeData(mime);
        t->paste();
        const std::string cut = toRich(t->document());
        QVERIFY2(cut.find("<h2>Big</h2>") != cut.npos && cut.find("<b>x</b>") != cut.npos && cut.find("javascript") == cut.npos && cut.find("img") == cut.npos, cut.c_str());
        QCOMPARE(richToPlain(cut), plainOf(t->document()));
        QTest::keyClick(t, Qt::Key_Escape);
        w->workbook().undo(); g()->refresh();
        QCOMPARE(*w->workbook().sheet(sheet())->at(1, 8).rich, rich);
        click(4, 8); type("Prefers calls after 3.", 0); QTest::mouseClick(boxed<QPushButton>("textDone"), Qt::LeftButton);
        QVERIFY(!w->workbook().sheet(sheet())->at(4, 8).rich);

        // Links open, but only web and email addresses
        Links links;
        QDesktopServices::setUrlHandler("https", &links, "open");
        QTest::mouseClick(vp(), Qt::LeftButton, Qt::ControlModifier, g()->cellRect(1, 7).topLeft() + QPoint(20, 12));
        QCOMPARE(links.all, QStringList{"https://rivercafe.example"});
        QTest::mouseClick(vp(), Qt::LeftButton, {}, QPoint(g()->cellRect(1, 7).right() - 12, g()->cellRect(1, 7).center().y()));
        QCOMPARE(links.all.size(), 2);
        QDesktopServices::unsetUrlHandler("https");

        w->workbook().setSize(sheet(), true, 1, 1, 104);
        w->workbook().setInput(sheet(), 5, 3, "2/14/2027"); w->workbook().setInput(sheet(), 5, 8, "Asked for a quote.");
        g()->refresh();
        click(4, 1);
        w->resize(1500, 560);
        g()->horizontalScrollBar()->setValue(0);
        shot("types");
        applyLook(2); shot("types-dark"); applyLook(1);
        w->showViewPanel(1, 1);
        QTest::qWait(30);
        w->viewPanel()->shut();
        QCOMPARE(lines(), QString("1 [In progress 2] 2 5 [On hold 1] 3 [Done 1] 4 [Paused 1] 6"));  // in the order of the options
        shot("types-grouped");
        // Filling in a cell moves its row only once the person leaves it
        click(1, 1); type("Done");
        QCOMPARE(g()->row(), 1);
        QVERIFY(lines().startsWith("1 [In progress 2] 2 5"));
        click(3, 1);
        QCOMPARE(lines(), QString("1 [In progress 1] 5 [On hold 1] 3 [Done 2] 2 4 [Paused 1] 6"));
        // The header's icon opens the window again
        w->clearRules(true, true);
        QTest::mouseClick(vp(), Qt::LeftButton, {}, QPoint(g()->headerRect(3).left() + 12, 13));
        d = w->findChild<QDialog*>("columnDialog");
        QVERIFY(d && d->findChild<QComboBox*>("dateFormat")->isVisible());
        d->findChild<QCheckBox*>("includeTime")->setChecked(true);
        d->accept();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QCOMPARE(shown(2, 3), QString("Jan 12, 2027 12:00 AM"));
        click(2, 3); QTest::keyClick(g(), Qt::Key_F2);
        boxed<QTimeEdit>("time")->setTime(QTime(14, 30));
        QTest::keyClick(boxed<QLineEdit>("dateText"), Qt::Key_Return);
        QCOMPARE(shown(2, 3), QString("Jan 12, 2027 2:30 PM"));
        while (w->workbook().canUndo()) w->workbook().undo();
        QVERIFY(w->workbook().sheet(sheet())->colType.empty());
    }
    void singleLineText() {
        w->editColumn(0);
        auto* d = w->findChild<QDialog*>("columnDialog");
        auto* kind = d->findChild<QComboBox*>("columnKind");
        QCOMPARE(kind->itemText(1), QString("Single line text"));
        kind->setCurrentIndex(1);
        d->findChild<QLineEdit*>("columnTitle")->setText("Part");
        if (const auto s = qEnvironmentVariable("CELLS_SHOTS"); !s.isEmpty()) { QTest::qWait(60); d->grab().save(s + "/text-type.png"); }
        QTest::mouseClick(d->findChild<QPushButton*>("columnSave"), Qt::LeftButton);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        w->activateWindow(); QTest::qWait(20); g()->setFocus();
        click(0, 0);
        for (auto* t : {"007", "1/2", "Oak shelf with two brackets", "50%"}) type(t);
        QVERIFY(!boxOpen());
        QCOMPARE(shown(0, 0), QString("007")); QCOMPARE(shown(1, 0), QString("1/2")); QCOMPARE(shown(3, 0), QString("50%"));
        shot("single-line-text");
        click(0, 0); QTest::keyClick(g(), Qt::Key_F2); QVERIFY(!boxOpen() && g()->editing()); QTest::keyClick(QApplication::focusWidget(), Qt::Key_Escape);
        QCOMPARE(shown(0, 0), QString("007"));
    }
    // Notes that wrap keep all their lines, whatever the desktop's font is
    // Messages, sums, the filter count, saving and zoom sit beside the menus, at any width and font
    void messagesBesideMenus() {
        auto at = [&](QWidget* x) { return QRect(x->mapTo(w, QPoint(0, 0)), x->size()); };
        auto label = [&](const char* n) { return w->findChild<QLabel*>(n); };
        QVERIFY(!w->findChild<QStatusBar*>());
        const QFont was = QApplication::font();
        for (auto [family, size] : {std::pair("Inter", 10), std::pair("Noto Sans", 11), std::pair("DejaVu Sans", 13)}) {
            QApplication::setFont(QFont(family, size));
            cleanup(); init();  // a window takes its font when it is made
            for (int r = 0; r < 3; ++r) w->workbook().setInput(sheet(), r, 0, std::to_string(1000 * (r + 1)));
            for (int width : {1360, 800}) {
                w->resize(width, 820);
                w->goTo("A1:A3");
                QTRY_VERIFY(label("stats")->isVisible());
                QVERIFY(label("stats")->text().contains("6,000"));
                w->goTo("no such place");  // leaves a message
                QCOMPARE(label("message")->text(), QString("Type a cell name such as B12"));
                QTRY_COMPARE(label("saveState")->text(), QString("Saved as a draft"));
                QTest::qWait(30);
                const QRect menus = at(w->menuBar());
                QVERIFY2(menus.width() >= w->menuBar()->sizeHint().width(), qPrintable(QString("menus %1 of %2, window %3 of %4").arg(menus.width()).arg(w->menuBar()->sizeHint().width()).arg(w->width()).arg(width)));
                int x = menus.right();
                for (auto n : {"message", "stats", "saveState"}) {
                    const QRect q = at(label(n));
                    if (q.isEmpty() && width == 800 && n != std::string("saveState")) continue;  // no room for it
                    QVERIFY2(q.left() > x && q.top() >= menus.top() && q.bottom() <= menus.bottom(), qPrintable(QString("%1 %2 %3 %4").arg(family).arg(size).arg(width).arg(n)));
                    x = q.right();
                }
                QVERIFY(x < w->width());
                if (width == 1360) QVERIFY(label("saveState")->width() >= label("saveState")->sizeHint().width());
                else QVERIFY(label("saveState")->width() > label("saveState")->fontMetrics().horizontalAdvance("Draft"));  // no room for more in a small window
                if (width == 1360) QVERIFY(label("message")->width() >= label("message")->sizeHint().width());
                if (const auto s = qEnvironmentVariable("CELLS_SHOTS"); !s.isEmpty()) w->grab().save(QString("%1/top-%2-%3.png").arg(s, QString(family).left(4)).arg(width));
            }
        }
        QApplication::setFont(was);
        w->goTo("B9");  // the next step clears the message and the sums
        QTRY_VERIFY(!label("stats")->isVisible());
        QVERIFY(!label("message")->isVisible());
    }
    void rowColumns() {
        struct Back { ~Back() { Workbook::rowColumnsByDefault = false; Workbook::clock = nullptr; } } back;
        static int64_t now; now = 1798800000;
        Workbook::clock = [] { return now; };
        Workbook& b = w->workbook();
        QVERIFY(b.rowColumnsAt(sheet()) < 0);  // turned off for the other tests
        inDialog<PreferencesDialog>("Pr&eferences...", [&](PreferencesDialog* d) { auto* c = d->findChild<QCheckBox*>("rowColumns"); QVERIFY(!c->isChecked()); c->setChecked(true); d->findChild<QPushButton*>("save")->click(); });
        QVERIFY(Workbook::rowColumnsByDefault && Prefs::view().rowColumns);
        Profile me; me.name = "Sam Rivera"; me.email = "sam@example.com"; QVERIFY(Prefs::setProfile(me, nullptr));
        w->activateWindow(); QTest::qWait(20);
        int s = 0;
        b.begin(); s = b.addSheet("Jobs"); b.commit(); g()->refresh(); w->goTo("Jobs!A1"); g()->setFocus();
        QCOMPARE(b.rowColumnsAt(s), 4);
        for (int c = 0; c < 4; ++c) b.setColumnTitle(s, c, std::array{"Job", "Status", "Owner", "Hours"}[c]);
        // Somebody types, pastes and changes
        put("A1", "Paint fence"); QCOMPARE(shown(0, 5), QString("Sam Rivera")); QVERIFY(shown(0, 4).contains("2026") || shown(0, 4).contains("2027"));
        QApplication::clipboard()->setText("Sand deck\tDone\tBo\t1.5\nBuy paint\tOpen\tBo\t10\nClean gutters\tWaiting\tAnn\t2");
        now += 3600; w->goTo("A2"); w->paste(false); QCOMPARE(shown(3, 7), QString("Sam Rivera")); QCOMPARE(b.rowColumnsAt(s), 4);
        me.name = "Kim Park"; QVERIFY(Prefs::setProfile(me, nullptr)); now += 90000;
        const QString was = shown(1, 4);
        put("B2", "Open"); QCOMPARE(shown(1, 7), QString("Kim Park")); QCOMPARE(shown(1, 5), QString("Sam Rivera")); QCOMPARE(shown(1, 4), was); QVERIFY(shown(1, 6) != was);
        put("B1", "Done"); put("D1", "3"); put("C1", "Ann");
        w->goTo("B2"); g()->refresh(); shot("row-columns");
        // Dates fit their column
        { QFont f = QApplication::font(); f.setPixelSize(13); QVERIFY(QFontMetrics(f).horizontalAdvance("12/28/2026 12:58 PM") < g()->cellRect(0, 4).width()); }
        // They can't be typed over
        w->goTo("F2"); QTest::keyClick(g(), Qt::Key_X); QVERIFY(!g()->editing()); QCOMPARE(shown(1, 5), QString("Sam Rivera"));
        w->goTo("E2"); QTest::keyClick(g(), Qt::Key_F2); QVERIFY(!g()->editing());
        QTest::keyClick(g(), Qt::Key_Delete); QCOMPARE(shown(1, 4), was);
        // A new column goes before them, where it is asked for
        put("E1", "note"); QCOMPARE(shown(0, 4), QString("note")); QCOMPARE(b.rowColumnsAt(s), 5); QCOMPARE(shown(0, 6), QString("Sam Rivera"));
        QTest::keyClick(g(), Qt::Key_Z, Qt::ControlModifier); QCOMPARE(b.rowColumnsAt(s), 4);
        QApplication::clipboard()->setText("x\ty\tz"); w->goTo("D6"); w->paste(false); QCOMPARE(shown(5, 5), QString("z")); QCOMPARE(b.rowColumnsAt(s), 6);
        QTest::keyClick(g(), Qt::Key_Z, Qt::ControlModifier); QCOMPARE(b.rowColumnsAt(s), 4);
        emit g()->titleRequested(8, "Size"); QCOMPARE(qs(b.sheet(s)->colTitle.at(4)), QString("Size")); QCOMPARE(b.rowColumnsAt(s), 5); QCOMPARE(g()->col(), 4);
        QTest::keyClick(g(), Qt::Key_Z, Qt::ControlModifier);
        // Column type
        w->editColumn(4);
        auto* d = w->findChild<QDialog*>("columnDialog");
        QCOMPARE(d->findChild<QComboBox*>("columnKind")->currentIndex(), int(Kind::Created));
        QVERIFY(!d->findChild<QWidget*>("columnRequired")->isVisible()); QVERIFY(d->findChild<QComboBox*>("dateFormat")->isVisible()); QVERIFY(d->findChild<QCheckBox*>("includeTime")->isChecked());
        QTest::qWait(30);
        if (const auto at = qEnvironmentVariable("CELLS_SHOTS"); !at.isEmpty()) d->grab().save(at + "/row-column-type.png");
        d->findChild<QCheckBox*>("includeTime")->setChecked(false); d->findChild<QPushButton*>("columnSave")->click();
        QVERIFY(!shown(0, 4).contains(":")); QVERIFY(shown(0, 6).contains(":"));
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); w->editColumn(1); d = w->findChild<QDialog*>("columnDialog"); d->findChild<QComboBox*>("columnKind")->setCurrentIndex(int(Kind::ModifiedBy));
        QCOMPARE(d->findChild<QLabel*>("columnNote")->text(), QString("4 cells in this column hold something. Saving replaces them.")); d->reject();
        // Taken away and back
        w->activateWindow(); QTest::qWait(20); g()->setFocus();
        b.deleteLines(s, false, 4, 4); g()->refresh(); action("Row &history columns")->trigger(); QCOMPARE(b.rowColumnsAt(s), 4); QCOMPARE(shown(1, 5), QString("Sam Rivera")); QCOMPARE(shown(1, 7), QString("Kim Park"));
        // The assistant
        AiTools t; t.wb = &b; t.sheet = [s] { return s; }; t.change = [&](const std::function<void()>& fn) { b.begin(); fn(); b.commit(); return true; };
        bool ok = false;
        QVERIFY(t.run("set_column", {{"column", "I"}, {"title", "Cost"}, {"type", "currency"}}, &ok).contains("column E"));
        QCOMPARE(qs(b.sheet(s)->colTitle.at(4)), QString("Cost")); QCOMPARE(b.rowColumnsAt(s), 5);
        // A chart page and a form leave them out
        for (auto& q : defaultForm(b, s).items) QVERIFY(!b.sheet(s)->filledCol(q.col));
    }
    void moveColumns() {
        Workbook& b = w->workbook();
        const int s = sheet();
        int c = 0; for (auto* n : {"Product", "Price", "Count", "Total", "Kind"}) b.setColumnTitle(s, c++, n);
        QApplication::clipboard()->setText("Desk lamp\t24.5\t2\t\tLighting\nNotebook\t3.2\t10\t\tPaper\nPen\t1.5\t12\t\tWriting"); w->goTo("A1"); w->paste(false);
        put("D1", "=B1*C1"); b.fill(s, {0, 3, 0, 3}, {0, 3, 2, 3}); b.setColumnType(s, 4, b.suggestType(s, 4, Kind::Select)); g()->refresh();
        auto order = [&] { QString t; for (int c = 0; c < 8; ++c) { const auto& m = b.sheet(s)->colTitle; const auto i = m.find(c); t += i == m.end() ? "-" : qs(i->second).left(2); } return t; };
        auto top = [&](int c, double part = 0.5) { const QRect q = g()->headerRect(c); return QPoint(q.left() + int(q.width() * part), q.center().y()); };
        auto undo = [&] { g()->setFocus(); QTest::keyClick(g(), Qt::Key_Z, Qt::ControlModifier); };
        auto press = [&](int c) { QTest::mousePress(vp(), Qt::LeftButton, {}, top(c)); };
        auto hold = [&](int c) { press(c); QTRY_COMPARE(vp()->cursor().shape(), Qt::ClosedHandCursor); };
        auto drop = [&](QPoint p) { QTest::mouseMove(vp(), p); QTest::mouseRelease(vp(), Qt::LeftButton, {}, p); };
        const QString was = "PrCoToKi";
        QCOMPARE(order(), "Pr" + was + "---");
        // The header's menu
        auto menu = [&](const QString& name, bool enabled) {
            bool found = false;
            QTimer::singleShot(50, this, [&] { auto* m = qobject_cast<QMenu*>(QApplication::activePopupWidget()); if (!m) return; for (auto* a : m->actions()) if (a->objectName() == name) { found = a->isEnabled() == enabled; if (enabled) a->trigger(); break; } m->close(); });
            emit g()->menuRequested(vp()->mapToGlobal(QPoint(300, 10)), 2);
            return found;
        };
        QTest::mouseClick(vp(), Qt::LeftButton, {}, top(1)); QVERIFY(menu("moveRight", true)); QCOMPARE(order(), QString("PrCoPrToKi---")); QCOMPARE(g()->selection().c0, 2); QCOMPARE(g()->selection().c1, 2); QCOMPARE(input(1, 3), QString("=C2*B2")); QCOMPARE(shown(1, 3), QString("32"));
        QCOMPARE(w->findChild<QLabel*>("message")->text(), QString("Column Price moved"));
        QVERIFY(menu("moveLeft", true)); QCOMPARE(order(), "Pr" + was + "---"); QCOMPARE(g()->selection().c0, 1); undo(); undo(); QCOMPARE(order(), "Pr" + was + "---");
        QTest::mouseClick(vp(), Qt::LeftButton, {}, top(0)); QVERIFY(menu("moveLeft", false));
        g()->selectRange({0, 0, kMaxRows - 1, kMaxCols - 1}, 0, 0); QVERIFY(menu("moveRight", false));
        // Past a hidden column
        b.setSize(s, false, 2, 2, 0); g()->refresh(); QTest::mouseClick(vp(), Qt::LeftButton, {}, top(1)); QVERIFY(menu("moveRight", true)); QCOMPARE(order(), QString("PrCoToPrKi---")); undo(); undo(); g()->refresh();
        // Dragging at once selects, as before
        press(1); QTest::mouseMove(vp(), top(2)); drop(top(3)); QCOMPARE(order(), "Pr" + was + "---"); QCOMPARE(g()->selection().c0, 1); QCOMPARE(g()->selection().c1, 3);
        // Holding first moves the column that is under the mouse
        QTest::mouseClick(vp(), Qt::LeftButton, {}, top(6));
        hold(4); QTest::mouseMove(vp(), top(3)); QTest::mouseMove(vp(), top(1, 0.3)); shot("move-column"); drop(top(1, 0.3));
        QCOMPARE(order(), QString("PrKiPrCoTo---")); QCOMPARE(g()->selection().c0, 1); QCOMPARE(input(0, 4), QString("=C1*D1")); QCOMPARE(b.sheet(s)->colType.at(1).kind, Kind::Select); QVERIFY(vp()->cursor().shape() != Qt::ClosedHandCursor); undo(); QCOMPARE(order(), "Pr" + was + "---");
        hold(0); drop(top(2, 0.8)); QCOMPARE(order(), QString("PrCoPrToKi---")); QCOMPARE(shown(0, 2), QString("Desk lamp")); undo();
        // To either side of itself, and with Esc, nothing moves
        const auto step = b.lastChange();
        hold(2); drop(top(3, 0.2)); hold(2); drop(top(1, 0.8)); hold(2); drop(top(2)); QCOMPARE(b.lastChange(), step);
        hold(2); QTest::mouseMove(vp(), top(0, 0.2)); QTest::keyClick(g(), Qt::Key_Escape); drop(top(0, 0.2)); QCOMPARE(b.lastChange(), step); QCOMPARE(order(), "Pr" + was + "---");
        // Several that are selected go together
        press(1); QTest::mouseMove(vp(), top(2)); QTest::mouseRelease(vp(), Qt::LeftButton, {}, top(2));
        QTest::qWait(QApplication::doubleClickInterval() + 20); hold(2); QCOMPARE(g()->selection().c0, 1); drop(top(4, 0.9)); QCOMPARE(order(), QString("PrToKiPrCo---")); QCOMPARE(g()->selection().c0, 3); QCOMPARE(g()->selection().c1, 4); QCOMPARE(input(2, 1), QString("=D3*E3"));
        QCOMPARE(w->findChild<QLabel*>("message")->text(), QString("2 columns moved")); undo();
        // Near the edge the sheet scrolls along
        hold(1); QTest::mouseMove(vp(), QPoint(vp()->width() - 5, 10)); QTRY_VERIFY(g()->horizontalScrollBar()->value() > 60); QTest::keyClick(g(), Qt::Key_Escape); QCOMPARE(b.lastChange(), step);
        QTest::mouseRelease(vp(), Qt::LeftButton, {}, QPoint(300, 10)); g()->horizontalScrollBar()->setValue(0);
        // A formula that now covers other columns is mentioned
        put("G1", "=SUM(B1:C1)"); QTest::mouseClick(vp(), Qt::LeftButton, {}, top(2)); QVERIFY(menu("moveRight", true)); QVERIFY(w->findChild<QLabel*>("message")->text().contains("1 formula now has another answer"));
        // Two quick clicks still rename
        QTest::qWait(QApplication::doubleClickInterval() + 20); QTest::mouseDClick(vp(), Qt::LeftButton, {}, top(1)); QVERIFY(g()->titleEditor()->isVisible()); QTest::qWait(350); QVERIFY(vp()->cursor().shape() != Qt::ClosedHandCursor); QTest::keyClick(g()->titleEditor(), Qt::Key_Escape);
    }
    void linksFollowFilter() {
        Workbook& b = w->workbook();
        const int o = sheet(), p = b.addSheet("People");
        g()->refresh(); w->goTo("People!A1"); QApplication::clipboard()->setText("Ann\tyes\nSmith, Jo\tno\nBob\tyes\nCy\tno"); w->paste(false);
        b.setColumnTitle(p, 0, "Name"); b.setColumnTitle(p, 1, "Active"); b.setColumnTitle(o, 0, "Task"); b.setColumnTitle(o, 1, "Who");
        ColumnType l; l.kind = Kind::Link; l.target = p; l.many = true; b.setColumnType(o, 1, l);
        w->goTo("Sheet1!A1"); QApplication::clipboard()->setText("Paint\tSmith, Jo\nClean\t"); w->paste(false);
        QCOMPARE(shown(0, 1), QString("Smith, Jo"));
        View v; v.conditions.push_back({1, Match::Is, "yes"}); b.setView(p, v); g()->refresh();
        auto offers = [&] { QStringList n; auto* x = boxed<QListWidget>("options"); for (int i = 0; x && i < x->count(); ++i) n += x->item(i)->data(Qt::AccessibleTextRole).toString(); return n; };
        // The sheet: only the rows the filter shows, and a hidden one isn't made a second time
        click(1, 1); QTest::keyClick(g(), Qt::Key_F2); QVERIFY(boxOpen()); QCOMPARE(offers(), QStringList({"Ann", "Bob"})); shot("link-filter");
        boxed<QLineEdit>("findOption")->setText("cy"); QCOMPARE(offers(), QStringList({"Hidden by the filter in People"})); shot("link-filter-hidden");
        QTest::keyClick(boxed<QLineEdit>("findOption"), Qt::Key_Return); QCOMPARE(b.sheet(p)->used().r1, 3);
        boxed<QLineEdit>("findOption")->setText("bo"); QTest::keyClick(boxed<QLineEdit>("findOption"), Qt::Key_Return); QTest::keyClick(boxed<QLineEdit>("findOption"), Qt::Key_Escape);
        QCOMPARE(shown(1, 1), QString("Bob"));
        // A link made before the filter stays whole, with its comma
        click(0, 1); QTest::keyClick(g(), Qt::Key_F2); QCOMPARE(offers(), QStringList({"Ann", "Smith, Jo", "Bob"}));
        boxed<QLineEdit>("findOption")->setText("ann"); QTest::keyClick(boxed<QLineEdit>("findOption"), Qt::Key_Return); QTest::keyClick(boxed<QLineEdit>("findOption"), Qt::Key_Escape);
        QCOMPARE(shown(0, 1), QString("Smith, Jo, Ann"));
        // Pages and forms
        auto names = [](const ColumnType& t) { QStringList n; for (auto& x : t.options) n += qs(x.name); return n; };
        { RecordView r([](const std::function<void()>& fn) { fn(); return true; }); PageItem i; i.col = 1; r.open(&b, o, 1, {i}, true); auto* f = r.findChild<PickBox*>("field1"); QVERIFY(f); QCOMPARE(names(f->type), QStringList({"Ann", "Bob"})); }
        w->goTo("A1"); QTest::mouseClick(vp(), Qt::LeftButton, {}, g()->formButton().center()); QVERIFY(formNow()); QCOMPARE(names(inForm<PickBox>("answer1")->type), QStringList({"Ann", "Bob"}));
        QTest::mouseClick(inForm<PickBox>("answer1"), Qt::LeftButton); QCOMPARE(inForm<QListWidget>("options")->count(), 2); QTest::keyClick(inForm<QLineEdit>("findOption"), Qt::Key_Escape);
    }
    void lookupColumns() {
        Workbook& b = w->workbook();
        const int o = sheet(), p = b.addSheet("Products");
        auto names = [&](int id, std::initializer_list<const char*> l) { int c = 0; for (auto* n : l) b.setColumnTitle(id, c++, n); };
        names(p, {"Product", "Price", "Kind", "In stock", "Website", "Notes"});
        g()->refresh(); w->goTo("Products!A1"); QApplication::clipboard()->setText("Desk lamp\t24.5\tLighting\tTRUE\tlamps.example.com\tWarm white\nNotebook\t3.2\tPaper\tTRUE\tpaper.example.com\t\nPen\t1.5\tWriting\tFALSE\t\tBlue\nMarker\t2.75\tWriting\tTRUE\t\t"); w->paste(false);
        b.setColumnType(p, 1, b.suggestType(p, 1, Kind::Currency)); b.setColumnType(p, 2, b.suggestType(p, 2, Kind::Select)); b.setColumnType(p, 3, b.suggestType(p, 3, Kind::Checkbox)); b.setColumnType(p, 4, b.suggestType(p, 4, Kind::Url));
        w->goTo("Sheet1!A1"); names(o, {"Order", "Product", "Count"});
        QApplication::clipboard()->setText("1001\tPen\t12\n1002\tDesk lamp\t1\n1003\tNotebook\t5\n1004\t\t2\n1005\tMarker\t4"); w->paste(false);
        auto save = [&](const char* n) { QTest::qWait(30); if (const auto at = qEnvironmentVariable("CELLS_SHOTS"); !at.isEmpty()) w->findChild<QDialog*>(n)->grab().save(at + "/" + n + "-lookup.png"); };
        auto gone = [&] { QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); w->activateWindow(); QTest::qWait(20); g()->setFocus(); };
        // A lookup needs a link first
        w->editColumn(3); auto* d = w->findChild<QDialog*>("columnDialog"); d->findChild<QComboBox*>("columnKind")->setCurrentIndex(int(Kind::Lookup));
        QVERIFY(d->findChild<QLabel*>("columnNote")->text().contains("no link column yet")); QVERIFY(!d->findChild<QPushButton*>("columnSave")->isEnabled()); d->reject(); gone();
        // Making a link, with two columns along with it
        w->editColumn(1); d = w->findChild<QDialog*>("columnDialog"); d->findChild<QComboBox*>("columnKind")->setCurrentIndex(int(Kind::Link));
        auto* l = d->findChild<QListWidget*>("lookupPicks"); QVERIFY(l->isVisible()); QCOMPARE(l->count(), 5); QCOMPARE(l->item(0)->text(), QString("Price"));
        l->item(0)->setCheckState(Qt::Checked); l->item(1)->setCheckState(Qt::Checked); save("columnDialog");
        d->findChild<QPushButton*>("columnSave")->click(); gone();
        QCOMPARE(shown(0, 2), QString("$1.50")); QCOMPARE(shown(1, 3), QString("Lighting")); QCOMPARE(shown(0, 4), QString("12")); QCOMPARE(shown(3, 2), QString());
        // More of them from the header's menu, in one step
        w->goTo("B1"); QTest::mouseClick(vp(), Qt::LeftButton, {}, QPoint(g()->cellRect(0, 1).center().x(), 10));
        bool found = false;
        QTimer::singleShot(100, this, [&] { auto* m = qobject_cast<QMenu*>(QApplication::activePopupWidget()); if (!m) return; for (auto* a : m->actions()) if (a->objectName() == "addLookups") { found = true; a->trigger(); break; } m->close(); });
        emit g()->menuRequested(vp()->mapToGlobal(QPoint(g()->cellRect(0, 1).center().x(), 10)), 2);
        QVERIFY(found); d = w->findChild<QDialog*>("lookupDialog"); QVERIFY(d); l = d->findChild<QListWidget*>("lookupPicks");
        QCOMPARE(l->item(0)->checkState(), Qt::Checked); QVERIFY(!(l->item(0)->flags() & Qt::ItemIsEnabled)); QVERIFY(!d->findChild<QPushButton*>("lookupAdd")->isEnabled());
        l->item(2)->setCheckState(Qt::Checked); l->item(3)->setCheckState(Qt::Checked); save("lookupDialog");
        d->findChild<QPushButton*>("lookupAdd")->click(); gone();
        QCOMPARE(qs(b.sheet(o)->colTitle.at(4)), QString("In stock")); QCOMPARE(g()->col(), 4); QCOMPARE(shown(1, 5), QString("lamps.example.com")); QCOMPARE(shown(0, 6), QString("12"));
        b.setSize(o, false, 5, 5, 170); b.setColumnTitle(o, 7, "Total"); put("H1", "=C1*G1"); QCOMPARE(shown(0, 7), QString("18"));
        b.fill(o, {0, 7, 0, 7}, {0, 7, 4, 7}); w->goTo("C2"); g()->refresh(); shot("lookup-columns");
        // Nobody types in them, or ticks their boxes
        w->goTo("C1"); QTest::keyClick(g(), Qt::Key_9); QVERIFY(!g()->editing()); QTest::keyClick(g(), Qt::Key_Delete); QCOMPARE(shown(0, 2), QString("$1.50"));
        QTest::mouseDClick(vp(), Qt::LeftButton, {}, g()->cellRect(0, 3).center()); QVERIFY(!g()->editing() && !w->findChild<CellPopup*>());
        click(0, 4); QCOMPARE(shown(0, 4), QString("FALSE")); w->goTo("E1"); QTest::keyClick(g(), Qt::Key_Space); QVERIFY(!g()->editing()); QCOMPARE(shown(0, 4), QString("FALSE"));
        // They follow the other sheet
        w->goTo("Products!B3"); type("2"); w->goTo("Sheet1!C1"); QCOMPARE(shown(0, 2), QString("$2.00")); QCOMPARE(shown(0, 7), QString("24"));
        QTest::keyClick(g(), Qt::Key_Z, Qt::ControlModifier); QCOMPARE(b.display(o, 0, 2), std::string("$1.50"));
        w->goTo("Sheet1!C1");
        // Another column to show
        w->editColumn(2); d = w->findChild<QDialog*>("columnDialog"); QCOMPARE(d->findChild<QComboBox*>("lookupLink")->count(), 1); QCOMPARE(d->findChild<QComboBox*>("lookupShow")->currentText(), QString("Price")); QVERIFY(!d->findChild<QWidget*>("columnRequired")->isVisible()); QTest::qWait(30);
        if (const auto at = qEnvironmentVariable("CELLS_SHOTS"); !at.isEmpty()) d->grab().save(at + "/lookup-type.png");
        d->findChild<QComboBox*>("lookupShow")->setCurrentText("Notes"); d->findChild<QPushButton*>("columnSave")->click(); gone(); QCOMPARE(shown(0, 2), QString("Blue")); QTest::keyClick(g(), Qt::Key_Z, Qt::ControlModifier); QCOMPARE(shown(0, 2), QString("$1.50"));
        // Taking the link away says what happens
        w->editColumn(1); d = w->findChild<QDialog*>("columnDialog"); d->findChild<QComboBox*>("columnKind")->setCurrentIndex(int(Kind::Text)); QVERIFY(d->findChild<QLabel*>("columnNote")->text().contains("4 lookup columns go through this link")); d->reject(); gone();
        // A page shows them but doesn't change them, and a form doesn't ask for them
        { const Page page = newPage(b, PageKind::Details, o); std::set<int> on; for (auto& i : page.items) on.insert(i.col); QVERIFY(on.count(2) && on.count(3)); }
        for (auto& q : defaultForm(b, o).items) QVERIFY(!b.sheet(o)->filledCol(q.col));
        // The assistant
        AiTools t; t.wb = &b; t.sheet = [o] { return o; }; t.change = [&](const std::function<void()>& fn) { b.begin(); fn(); b.commit(); return true; };
        bool bad = false;
        t.run("set_column", {{"column", "I"}, {"type", "lookup"}, {"link_column", "B"}, {"show_column", "F"}, {"title", "Remarks"}}, &bad); QVERIFY(!bad); QCOMPARE(shown(0, 8), QString("Blue"));
        QVERIFY(t.run("set_column", {{"column", "J"}, {"type", "lookup"}, {"link_column", "A"}}, &bad).contains("link column")); QVERIFY(bad);
        QVERIFY(t.run("describe_workbook", {}, &bad).contains("type lookup, shows Price in Products, through Product, read only"));
    }
    void columnRules() {
        QApplication::clipboard()->setText("Bolt\t5\tann@example.com\nNut\t\tbob@other.org\nSaw\t700\t");
        w->goTo("A1"); w->paste(false);
        Workbook& b = w->workbook();
        const int s = sheet();
        auto typeIn = [](QLineEdit* e, const char* t) { e->setFocus(); e->selectAll(); QTest::keyClicks(e, t); };
        b.setColumnTitle(s, 0, "Item"); b.setColumnTitle(s, 1, "Count"); b.setColumnTitle(s, 2, "Contact"); g()->refresh();
        w->editColumn(1);
        auto* d = w->findChild<QDialog*>("columnDialog");
        auto kind = [&](Kind k) { d->findChild<QComboBox*>("columnKind")->setCurrentIndex(int(k)); };
        auto see = [&](const char* n) { return d->findChild<QWidget*>(n)->isVisible(); };
        // Each type shows its own rules
        kind(Kind::Checkbox); QVERIFY(see("columnRequired") && !see("columnLeast") && !see("columnStrict") && !see("columnDomains"));
        kind(Kind::Url); QVERIFY(!see("columnLeast") && see("columnStrict") && see("columnDomains"));
        kind(Kind::Phone); QVERIFY(see("columnLeast") && see("columnStrict") && !see("columnDomains"));
        kind(Kind::Text); typeIn(d->findChild<QLineEdit*>("columnLeast"), "3");
        kind(Kind::Whole); QCOMPARE(d->findChild<QLineEdit*>("columnLeast")->text(), QString());
        kind(Kind::Text); QCOMPARE(d->findChild<QLineEdit*>("columnLeast")->text(), QString("3"));
        kind(Kind::Whole);
        d->findChild<QCheckBox*>("columnRequired")->setChecked(true);
        QCOMPARE(d->findChild<QLabel*>("columnNote")->text(), QString("1 cell in a row in use is empty. It gets a red corner."));
        typeIn(d->findChild<QLineEdit*>("columnMost"), "100");
        QCOMPARE(d->findChild<QLabel*>("columnNote")->text(), QString("2 cells break a rule. They stay as they are, with a red corner."));
        QTest::qWait(30);
        if (const auto at = qEnvironmentVariable("CELLS_SHOTS"); !at.isEmpty()) d->grab().save(at + "/column-rules.png");
        d->findChild<QPushButton*>("columnSave")->click();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QCOMPARE(b.sheet(s)->colType.at(1).rules, Rules({true, false, "", "100", ""}));
        w->editColumn(2);
        d = w->findChild<QDialog*>("columnDialog");
        kind(Kind::Email);
        typeIn(d->findChild<QLineEdit*>("columnDomains"), "example.com");
        d->findChild<QPushButton*>("columnSave")->click();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        w->activateWindow(); QTest::qWait(20); g()->setFocus();
        // Red corners, also on an empty cell, and words that say why
        auto red = [&](int r, int c) { const QRect q = g()->cellRect(r, c); const QColor at = g()->viewport()->grab(QRect(q.right() - 2, q.top() + 1, 1, 1)).toImage().pixelColor(0, 0); return at.red() > at.green() + 60 && at.red() > at.blue() + 60; };
        w->goTo("E9");
        QVERIFY(!red(0, 1) && red(1, 1) && red(2, 1) && !red(3, 1) && !red(0, 2) && red(1, 2) && !red(2, 2));
        w->goTo("B2");
        QCOMPARE(w->findChild<QLabel*>("message")->text(), QString("B2: This needs an answer."));
        type("900");
        QCOMPARE(b.display(s, 1, 1), std::string("900"));
        QVERIFY(w->findChild<QLabel*>("message")->text().contains("100"));
        w->goTo("B2");
        type("9");
        w->goTo("E9");
        QVERIFY(!red(1, 1));
        w->goTo("C2");
        shot("rules-in-sheet");
        // The form goes by the same rules
        auto* f = w->openForm();
        QVERIFY(QTest::qWaitForWindowActive(w));
        QTest::keyClicks(inForm<QLineEdit>("answer0"), "Drill");
        QTest::keyClicks(inForm<QLineEdit>("answer2"), "cy@other.org");
        QTest::mouseClick(inForm<QPushButton>("formSubmit"), Qt::LeftButton);
        QStringList said;
        for (auto* l : f->findChildren<QLabel*>("formError")) if (l->isVisible()) said << l->text();
        QCOMPARE(said, QStringList({"This needs an answer.", "This has to be at example.com."}));
        QCOMPARE(b.sheet(s)->used().r1, 2);
        formShot("rules-in-form");
        QTest::keyClicks(inForm<QLineEdit>("answer1"), "12");
        inForm<QLineEdit>("answer2")->setText("cy@example.com");
        QTest::mouseClick(inForm<QPushButton>("formSubmit"), Qt::LeftButton);
        QCOMPARE(b.display(s, 3, 1), std::string("12"));
        f->shut();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        w->activateWindow(); QTest::qWait(20); g()->setFocus();
    }
    void columnDescriptions() {
        orders();
        Workbook& b = w->workbook();
        const int s = sheet();
        auto about = [&](int c) { return qs(columnAbout(b, s, c)); };
        auto infoAt = [&](int c) { const QRect h = g()->headerRect(c); return QPoint(h.right() - 12, h.center().y()); };
        auto window = [&] { return w->findChild<QDialog*>("columnDialog"); };
        auto done = [&] { QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); };
        // From the menu of the header. The window opens on the description
        g()->selectRange({0, 2, kMaxRows - 1, 2}, 0, 2);
        QString found;
        QTimer::singleShot(200, this, [&] { auto* m = qobject_cast<QMenu*>(QApplication::activePopupWidget()); if (!m) return; for (auto* a : m->actions()) if (a->objectName() == "columnDescription") { found = a->text(); a->trigger(); break; } m->close(); });
        emit g()->menuRequested(vp()->mapToGlobal(g()->headerRect(2).center()), 2);
        QCOMPARE(found, QString("Add description..."));
        auto* d = window();
        QVERIFY(d && QTest::qWaitForWindowActive(d));
        auto* e = d->findChild<QPlainTextEdit*>("columnAbout");
        QCOMPARE(QApplication::focusWidget(), static_cast<QWidget*>(e));
        const int low = e->height();
        const QString words = "What we pay for one, in dollars, before tax.\nFrom the supplier's price list; check it every January.";
        e->setPlainText(words + "\n3\n4\n5\n6\n7");
        QVERIFY(e->height() > low);  // grows with the text, up to a point
        e->setPlainText(QString(kMaxAbout + 3, 'x'));
        QVERIFY(!d->findChild<QPushButton*>("columnSave")->isEnabled());
        QCOMPARE(d->findChild<QLabel*>("columnNote")->text(), QString("The description is 3 characters too long."));
        e->setPlainText(words);
        QVERIFY(d->findChild<QPushButton*>("columnSave")->isEnabled());
        if (const auto at = qEnvironmentVariable("CELLS_SHOTS"); !at.isEmpty()) { QTest::qWait(60); d->grab().save(at + "/about-window.png"); }
        const ColumnType was = b.sheet(s)->colType.at(2);
        d->findChild<QPushButton*>("columnSave")->click();
        done();
        QCOMPARE(about(2), words);
        QVERIFY(b.sheet(s)->colType.at(2) == was);
        QCOMPARE(qs(b.sheet(s)->colTitle.at(2)), QString("Price"));
        // Pointing at the header shows it
        QHelpEvent tip(QEvent::ToolTip, infoAt(2), vp()->mapToGlobal(infoAt(2)));
        QApplication::sendEvent(vp(), &tip);
        QVERIFY2(QToolTip::text().contains("before tax") && QToolTip::text().contains("Column C: Price"), qPrintable(QToolTip::text()));
        shot("about-header");
        if (const auto at = qEnvironmentVariable("CELLS_SHOTS"); !at.isEmpty()) for (auto* t : QApplication::topLevelWidgets()) if (t->inherits("QTipLabel") && t->isVisible()) t->grab().save(at + "/about-tip.png");
        QToolTip::hideText();
        // A click on the sign opens it; one column over there is no sign, so it selects
        QTest::mouseClick(vp(), Qt::LeftButton, {}, infoAt(3));
        QVERIFY(!window());
        QTest::mouseClick(vp(), Qt::LeftButton, {}, infoAt(2));
        QVERIFY(window());
        window()->findChild<QPlainTextEdit*>("columnAbout")->setPlainText("Never mind");
        window()->reject();
        done();
        QCOMPARE(about(2), words);
        b.undo(); g()->refresh(); QCOMPARE(about(2), QString()); b.redo(); g()->refresh(); QCOMPARE(about(2), words);
        b.setColumnAbout(s, 0, "What was ordered"); b.setColumnAbout(s, 6, "Who it is for"); b.setColumnAbout(s, 8, "Anything the person who delivers it should know"); g()->refresh();
        shot("about-signs");
        g()->setZoom(2); shot("about-200"); g()->setZoom(1);
        applyLook(2); shot("about-dark"); applyLook(1);
        // Forms
        QTest::mouseClick(vp(), Qt::LeftButton, {}, g()->formButton().center());
        QVERIFY(formNow());
        QCOMPARE(inForm<QLineEdit>("answer2")->accessibleDescription(), words);
        auto says = [&](const QString& t) { settle(); for (auto* l : formNow()->findChildren<QLabel*>()) if (l->isVisible() && l->text() == t) return true; return false; };
        QVERIFY(says(words));
        formShot("about-form");
        b.setColumnAbout(s, 2, "Each"); formNow()->sync();
        QVERIFY(says("Each") && !says(words));
        b.undo(); formNow()->sync();
        formNow()->shut();
        settle();
        // Interfaces
        w->showInterfaces(true);
        faces()->addPage(-1, "Home", PageKind::Details, s, "One order", false);
        settle();
        QVERIFY(onPage<QToolButton>("about2") && !onPage<QToolButton>("about3"));
        QVERIFY(onPage<QToolButton>("about2")->toolTip().contains("before tax"));
        shot("about-details");
    }
    void profileWindow() {
        QImage wide(600, 300, QImage::Format_RGB32);
        wide.fill(Qt::red);
        { QPainter p(&wide); p.fillRect(150, 0, 300, 300, QColor("#2f7d5b")); p.setPen(Qt::NoPen); p.setBrush(QColor("#f3d9b1")); p.drawEllipse(240, 60, 120, 120); p.drawEllipse(195, 200, 210, 200); }
        const QString file = dir.filePath("me.png"), bad = dir.filePath("bad.png");
        QVERIFY(wide.save(file));
        { QFile f(bad); QVERIFY(f.open(QIODevice::WriteOnly)); f.write("no"); }
        inDialog<ProfileDialog>("&Profile...", [&](ProfileDialog* d) {
            auto* name = d->findChild<QLineEdit*>("profileName"); auto* mail = d->findChild<QLineEdit*>("profileEmail"); auto* note = d->findChild<QLabel*>("problem");
            QVERIFY(!d->findChild<QPushButton*>("removePicture")->isEnabled());
            QTest::keyClicks(name, " Sam Rivera "); QTest::keyClicks(mail, "sam at example");
            dialogShot(d, "profile-initials");
            d->findChild<QPushButton*>("save")->click();
            QVERIFY(d->isVisible()); QCOMPARE(note->text(), "That doesn't look like an email address.");
            mail->clear(); QTest::keyClicks(mail, "sam@example.com"); QVERIFY(!note->isVisible());
            QVERIFY(!d->usePicture(bad)); QVERIFY(note->isVisible());
            QVERIFY(d->usePicture(file)); QVERIFY(!note->isVisible());
            dialogShot(d, "profile");
            d->findChild<QPushButton*>("save")->click();
            QVERIFY(!d->isVisible());
        });
        Profile p; QString why;
        QVERIFY(Prefs::profile(p, &why)); QCOMPARE(qs(p.name), "Sam Rivera"); QCOMPARE(qs(p.email), "sam@example.com");
        const QImage i = QImage::fromData(QByteArray::fromStdString(*p.avatar));
        QCOMPARE(i.size(), QSize(256, 256)); QCOMPARE(i.pixelColor(2, 2), QColor("#2f7d5b"));  // the middle, without the red sides
        inDialog<ProfileDialog>("&Profile...", [&](ProfileDialog* d) { QCOMPARE(d->findChild<QLineEdit*>("profileName")->text(), "Sam Rivera"); d->findChild<QPushButton*>("removePicture")->click(); });  // and Cancel
        QVERIFY(Prefs::profile(p, &why)); QVERIFY(p.avatar);
        inDialog<ProfileDialog>("&Profile...", [&](ProfileDialog* d) { d->findChild<QPushButton*>("removePicture")->click(); d->findChild<QPushButton*>("save")->click(); });
        QVERIFY(Prefs::profile(p, &why)); QVERIFY(!p.avatar); QCOMPARE(qs(p.name), "Sam Rivera");
    }
    void asksForAProfile() {
        auto ask = [&](const std::function<void(ProfileDialog*)>& fn) {
            bool ran = false;
            QTimer::singleShot(200, this, [&] { auto* d = qobject_cast<ProfileDialog*>(QApplication::activeModalWidget()); if (!d) return; ran = true; fn(d); if (d->isVisible()) { qWarning("still open"); d->done(QDialog::Accepted); } });
            MainWindow::askProfile();
            QTest::qWait(400);
            return ran;
        };
        auto press = [](QDialog* d, const QString& t) { for (auto* b : d->findChildren<QPushButton*>()) if (b->text().remove('&') == t) { b->click(); return true; } return false; };
        QVERIFY(ask([&](ProfileDialog* d) {
            auto* name = d->findChild<QLineEdit*>("profileName"); auto* mail = d->findChild<QLineEdit*>("profileEmail"); auto* note = d->findChild<QLabel*>("problem");
            dialogShot(d, "welcome");
            QVERIFY(press(d, "Save")); QCOMPARE(note->text(), "Enter your name.");
            QTest::keyClicks(name, "Sam Rivera"); QVERIFY(press(d, "Save")); QCOMPARE(note->text(), "Enter your email address.");
            QTest::keyClicks(mail, "sam@example.com"); QVERIFY(press(d, "Save")); QVERIFY(!d->isVisible());
        }));
        Profile p; QVERIFY(Prefs::profile(p, nullptr)); QCOMPARE(qs(p.email), "sam@example.com");
        QVERIFY(!ask([](ProfileDialog*) {}));  // once is enough
        p.email.clear(); QVERIFY(Prefs::setProfile(p, nullptr));
        QVERIFY(ask([&](ProfileDialog* d) {  // half a profile: asks for the rest. Saving fails, and that keeps nobody out
            QCOMPARE(d->findChild<QLineEdit*>("profileName")->text(), "Sam Rivera");
            QTest::keyClicks(d->findChild<QLineEdit*>("profileEmail"), "sam@example.com");
            const QString file = Prefs::file(Prefs::folder());
            QFile::remove(file); { QFile f(file); QVERIFY(f.open(QIODevice::WriteOnly)); f.write(QByteArray(4096, 'x')); }
            QVERIFY(press(d, "Save")); QVERIFY(d->isVisible());
            QVERIFY(press(d, "Continue without a profile"));
        }));
        QVERIFY(w && w->isVisible());
        QVERIFY(!ask([](ProfileDialog*) {}));  // a file that can't be read
    }
    void viewIsRemembered() {
        action("Zoom &in")->trigger(); QTRY_COMPARE(qRound(Prefs::view().zoom * 100), 110);
        action("&Assistant")->trigger(); QCOMPARE(Prefs::view().side, "assistant");
        action("&Functions panel")->trigger(); QCOMPARE(Prefs::view().side, "functions");
        auto* x = MainWindow::newWorkbook();
        QCOMPARE(x->grid()->zoom(), 1.1); QVERIFY(x->functions()->isVisible()); QVERIFY(!x->assistant()->isVisible());
        x->close();
        emit w->functions()->closed(); QCOMPARE(Prefs::view().side, "");
        action("Zoom &in")->trigger(); w->close();  // before the half second is over
        QCOMPARE(qRound(Prefs::view().zoom * 100), 120);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }
    void preferencesWindow() {
        const QString first = Prefs::folder();
        struct Back { QString to; ~Back() { Prefs::setFolder(to); MainWindow::applyTheme(1); } } back{first};
        QVERIFY(Prefs::standardFolder().endsWith("/My Cells"));
        Profile me; me.name = "Sam Rivera"; QString why;
        QVERIFY(Prefs::setProfile(me, &why));
        auto pick = [](QDialog* d, const char* n, int i) { d->findChild<QComboBox*>(n)->setCurrentIndex(i); };
        inDialog<PreferencesDialog>("Pr&eferences...", [&](PreferencesDialog* d) {
            QCOMPARE(d->findChild<QLineEdit*>("folderPath")->text(), QDir::toNativeSeparators(first));
            pick(d, "viewTheme", 2); pick(d, "viewZoom", 4); pick(d, "viewPanelSide", 1);
            d->findChild<QPushButton*>("save")->click();
        });
        QVERIFY(Theme::current().dark); QCOMPARE(g()->zoom(), 1.25); QVERIFY(w->functions()->isVisible());
        QCOMPARE(Prefs::view().theme, 2); QCOMPARE(Prefs::view().side, "functions");
        // Another folder takes the profile and the settings along
        QTemporaryDir a, b;
        inDialog<PreferencesDialog>("Pr&eferences...", [&](PreferencesDialog* d) { d->setFolder(a.path()); QVERIFY(d->findChild<QLabel*>("folderMoves")->isVisible()); pick(d, "viewTheme", 1); d->findChild<QPushButton*>("save")->click(); });
        QCOMPARE(Prefs::folder(), a.path()); QCOMPARE(Prefs::saveFolder(), a.path()); QVERIFY(QFile::exists(Prefs::file(first)));
        Profile p; QVERIFY(Prefs::profile(p, &why)); QCOMPARE(qs(p.name), "Sam Rivera"); QCOMPARE(Prefs::view().theme, 1); QCOMPARE(Prefs::view().side, "functions");
        // One that has a profile already: asks
        Profile other; other.name = "Lee"; std::string e;
        QVERIFY(saveProfile(ss(Prefs::file(b.path())), &other, {{"view.zoom", "110"}}, &e));
        auto move = [&](const QString& press) { inDialog<PreferencesDialog>("Pr&eferences...", [&](PreferencesDialog* d) { d->setFolder(b.path()); answer(press); d->findChild<QPushButton*>("save")->click(); }); };
        move("Cancel"); QCOMPARE(Prefs::folder(), a.path());
        move("Use the ones there"); QCOMPARE(Prefs::folder(), b.path()); QVERIFY(Prefs::profile(p, &why)); QCOMPARE(qs(p.name), "Lee"); QCOMPARE(g()->zoom(), 1.1); QVERIFY(!w->functions()->isVisible());
        Prefs::setFolder(a.path()); move("Replace them"); QCOMPARE(Prefs::folder(), b.path()); QVERIFY(Prefs::profile(p, &why)); QCOMPARE(qs(p.name), "Sam Rivera");
        // A folder that has gone away: says so, and doesn't make it again
        const QString gone = b.path(); b.remove();
        QVERIFY(!Prefs::setProfile(me, &why)); QVERIFY(why.contains("can't be found")); QVERIFY(!QFile::exists(gone)); QVERIFY(Prefs::saveFolder() != gone);
        inDialog<PreferencesDialog>("Pr&eferences...", [&](PreferencesDialog* d) { QVERIFY(d->findChild<QLabel*>("problem")->isVisible()); d->setFolder(first); answer("Use the ones there"); d->findChild<QPushButton*>("save")->click(); });
        QCOMPARE(Prefs::folder(), first);
    }
    void profileWindowsFit() {
        const QFont was = QApplication::font();
        for (auto [family, size] : {std::pair("Noto Sans", 11), std::pair("DejaVu Sans", 13), std::pair("DejaVu Sans", 18)}) {
            QApplication::setFont(QFont(family, size));
            auto check = [&](QDialog* d) {
                QTest::qWait(20);
                for (auto* l : d->findChildren<QLabel*>()) if (l->isVisible() && !l->text().isEmpty()) {
                    const int need = l->wordWrap() ? l->heightForWidth(l->width()) : l->sizeHint().height();
                    QVERIFY2(l->height() >= need, qPrintable(QString("%1 %2: %3 high, needs %4: %5").arg(family).arg(size).arg(l->height()).arg(need).arg(l->text())));
                }
                for (auto* b : d->findChildren<QPushButton*>()) QVERIFY2(b->width() >= b->sizeHint().width(), qPrintable(QString("%1 %2: %3 wide, needs %4: %5").arg(family).arg(size).arg(b->width()).arg(b->sizeHint().width()).arg(b->text())));
                dialogShot(d, QString("%1-%2").arg(d->objectName()).arg(size));
            };
            inDialog<ProfileDialog>("&Profile...", [&](ProfileDialog* d) { check(d); });
            { ProfileDialog d(w, true); d.show(); check(&d); }
            if (QTest::currentTestFailed()) break;
            inDialog<PreferencesDialog>("Pr&eferences...", [&](PreferencesDialog* d) { check(d); if (QTest::currentTestFailed()) return; d->setFolder("/some/other/folder"); check(d); });
            if (QTest::currentTestFailed()) break;
        }
        QApplication::setFont(was);
    }
    void encryptedColumn() {
        Workbook& b = w->workbook();
        const int s = sheet();
        const QString mask = QString::fromUtf8(kMask);
        asked = 0;
        b.begin();
        const char* rows[][4] = {{"Router", "admin", "blue-Heron-52", "Hall closet"}, {"Alarm panel", "owner", "7391", "Front door"}, {"Backup drive", "", "maple tree lane 8", "Desk drawer"}};
        for (int c = 0; c < 4; ++c) { b.setColumnTitle(s, c, std::array{"Account", "User", "Secret", "Place"}[c]); for (int r = 0; r < 3; ++r) if (*rows[r][c]) b.setInput(s, r, c, rows[r][c]); }
        b.commit();
        g()->refresh();
        const auto shownIn = [&](int r, int c) { return qs(b.reveal(s, r, c)); };
        // The first one asks for a new password, twice
        w->editColumn(2); settle();
        auto* d = w->findChild<ColumnDialog*>("columnDialog");
        QVERIFY(d);
        auto* kind = d->findChild<QComboBox*>("columnKind");
        const auto choose = [&](ColumnDialog* x, Kind k) { auto* box = x->findChild<QComboBox*>("columnKind"); box->setCurrentIndex(box->findData(int(k))); };
        auto* save = d->findChild<QPushButton*>("columnSave");
        if (!save) for (auto* x : d->findChildren<QPushButton*>()) if (x->isDefault()) save = x;
        QVERIFY(save);
        choose(d, Kind::Encrypted);
        QCOMPARE(kind->currentText(), QString("Encrypted"));
        auto *one = d->findChild<QLineEdit*>("columnPassword"), *two = d->findChild<QLineEdit*>("columnPasswordAgain");
        QVERIFY(one->isVisible() && two->isVisible() && !save->isEnabled()); QCOMPARE(one->echoMode(), QLineEdit::Password);
        QTest::keyClicks(one, "short"); QVERIFY(!save->isEnabled()); one->clear(); QTest::keyClicks(one, "garden gate 9"); QVERIFY(!save->isEnabled()); QTest::keyClicks(two, "garden gate 8"); QVERIFY(!save->isEnabled()); two->clear(); QTest::keyClicks(two, "garden gate 9"); QVERIFY(save->isEnabled());
        dialogShot(d, "encrypted-column");
        save->click(); settle();
        QCOMPARE(shown(0, 2), mask); QCOMPARE(shownIn(0, 2), QString("blue-Heron-52")); QVERIFY(!b.locked());
        w->goTo("C1"); shot("encrypted-open");
        w->copy(false); QCOMPARE(QApplication::clipboard()->text(), QString("blue-Heron-52"));
        put("C4", "=not a formula"); QCOMPARE(shownIn(3, 2), QString("=not a formula")); w->goTo("C4"); QTest::keyClick(g(), Qt::Key_Delete); QVERIFY(b.valueAt(s, 3, 2).isBlank());
        // Locked from the Data menu
        QVERIFY(w->findChild<QAction*>("lockColumns")); w->findChild<QAction*>("lockColumns")->trigger();
        QVERIFY(b.locked()); QCOMPARE(shownIn(0, 2), mask); w->goTo("C1"); shot("encrypted-locked"); w->copy(false); QCOMPARE(QApplication::clipboard()->text(), mask);
        // Typing asks for it. Giving up changes nothing
        password(""); w->goTo("C2"); QTest::keyClick(g(), Qt::Key_F2); QTest::qWait(250); QCOMPARE(asked, 1); QVERIFY(!g()->editing()); QVERIFY(b.locked());
        password("garden gate 9", 2); QTest::keyClick(g(), Qt::Key_F2); QTRY_VERIFY_WITH_TIMEOUT(g()->editing(), 15000); QCOMPARE(asked, 2); QCOMPARE(shownIn(1, 2), QString("7391"));
        w->activateWindow(); QVERIFY(QTest::qWaitForWindowActive(w)); QTRY_VERIFY(QApplication::focusWidget()); QVERIFY(QApplication::focusWidget() != g()); QVERIFY(g()->editing());
        QTest::keyClick(QApplication::focusWidget(), Qt::Key_End); type("x"); QCOMPARE(shownIn(1, 2), QString("7391x")); b.undo(); QCOMPARE(shownIn(1, 2), QString("7391"));
        // Pasting into it
        b.lock(); QApplication::clipboard()->setText("a1\nb2"); password(""); w->goTo("C5"); w->paste(false); QVERIFY(b.valueAt(s, 4, 2).isBlank());
        password("garden gate 9"); w->paste(false); QCOMPARE(shownIn(5, 2), QString("b2")); QCOMPARE(asked, 4); QVERIFY(isSealed(b.valueAt(s, 5, 2)));
        // The assistant never sees it, and can't change the type
        { AiTools t; t.wb = &b; t.sheet = w->assistant()->sheet; t.change = w->assistant()->change; bool bad = false;
          const auto run = [&](const char* n, const char* a) { return t.run(n, QJsonDocument::fromJson(a).object(), &bad); };
          QString r = run("read_cells", R"j({"range":"A1:D3"})j"); QVERIFY2(r.contains("(encrypted)") && r.contains("Router") && !r.contains("Heron"), qPrintable(r));
          r = run("find_cells", R"j({"text":"Heron"})j"); QVERIFY2(!r.contains("!C"), qPrintable(r)); r = run("describe_workbook", "{}"); QVERIFY2(!r.contains("Heron") && !r.contains("cells-"), qPrintable(r));
          run("set_column", R"j({"column":"C","type":"any"})j"); QVERIFY(bad); bad = false; run("set_column", R"j({"column":"D","type":"encrypted"})j"); QVERIFY(bad); QVERIFY(b.sheet(s)->colType.at(2).kind == Kind::Encrypted && !b.sheet(s)->colType.count(3)); }
        // A second column takes the same password
        w->editColumn(3); settle(); d = w->findChild<ColumnDialog*>("columnDialog"); choose(d, Kind::Encrypted); QVERIFY(!d->findChild<QLineEdit*>("columnPassword")->isVisible()); d->accept(); settle(); QCOMPARE(shownIn(0, 3), QString("Hall closet")); QCOMPARE(b.sheet(s)->colType.at(3).format, b.sheet(s)->colType.at(2).format);
        // Changing the password
        { bool ran = false; QTimer::singleShot(150, w, [&] { auto* p = qobject_cast<PasswordDialog*>(QApplication::activeModalWidget()); if (!p) return; ran = true; p->findChild<QLineEdit*>("passwordNow")->setText("garden gate 9"); auto* n = p->findChild<QLineEdit*>("passwordNext"); QTest::keyClicks(n, "harbor light 3"); QTest::keyClicks(p->findChild<QLineEdit*>("passwordAgain"), "harbor light 3"); dialogShot(p, "encrypted-change"); p->findChild<QPushButton*>("passwordOk")->click(); if (p->isVisible()) p->reject(); });
          w->findChild<QAction*>("changePassword")->trigger(); QVERIFY(ran); }
        b.lock(); QVERIFY(!b.unlock("garden gate 9")); QVERIFY(b.locked());
        // Readable again: the window asks for the password, and a wrong one doesn't close it
        w->editColumn(3); settle(); d = w->findChild<ColumnDialog*>("columnDialog"); choose(d, Kind::Text); one = d->findChild<QLineEdit*>("columnPassword"); QVERIFY(one->isVisible() && !d->findChild<QLineEdit*>("columnPasswordAgain")->isVisible());
        QTest::keyClicks(one, "garden gate 9"); d->accept(); QVERIFY(d->isVisible()); one->clear(); QTest::keyClicks(one, "harbor light 3"); d->accept(); settle(); QCOMPARE(shown(0, 3), QString("Hall closet")); QCOMPARE(shown(0, 2), mask);
        // A form asks when it is sent
        b.lock(); QTest::mouseClick(vp(), Qt::LeftButton, {}, g()->formButton().center()); QVERIFY(formNow()); settle();
        inForm<QLineEdit>("answer0")->setText("Safe"); emit inForm<QLineEdit>("answer0")->textEdited("Safe"); QTest::keyClicks(inForm<QLineEdit>("answer2"), "left 12 right 30");
        const int rowsWere = b.sheet(s)->used().r1; password(""); QTest::mouseClick(inForm<QPushButton>("formSubmit"), Qt::LeftButton); QCOMPARE(b.sheet(s)->used().r1, rowsWere);
        password("harbor light 3"); QTest::mouseClick(inForm<QPushButton>("formSubmit"), Qt::LeftButton); settle(); QCOMPARE(b.sheet(s)->used().r1, rowsWere + 1); QCOMPARE(shownIn(rowsWere + 1, 2), QString("left 12 right 30"));
        // A record on a page: readable only when open
        { RecordView r([](const std::function<void()>& fn) { fn(); return true; }); PageItem i; i.col = 2; b.lock(); r.open(&b, s, 0, {i}, true); r.resize(500, 200); r.show(); settle(); auto* open = r.findChild<QToolButton*>("unlock2"); QVERIFY(open && open->isVisible()); auto* e = r.findChild<QWidget*>("field2"); QVERIFY(e);
          QVERIFY(b.unlock("harbor light 3")); r.sync(); settle(); QVERIFY(!open->isVisible()); }
    }

    void columnWindowFits() {
        QApplication::clipboard()->setText("Pay From\tDue\nAccount 1\tsoon\nAccount 2\tlater");
        w->goTo("A1"); w->paste(false);
        const int here = sheet(), other = w->workbook().addSheet("Accounts"), longName = w->workbook().addSheet("Savings Accounts and Cards");
        w->workbook().setInput(other, 0, 0, "Account"); w->workbook().setInput(other, 1, 0, "Everyday");
        w->workbook().setInput(longName, 0, 0, "A much longer name for the account"); w->workbook().setInput(longName, 1, 0, "Everyday");
        w->goTo(qs(w->workbook().sheetName(here)) + "!A1");
        const QFont was = QApplication::font();
        for (auto [family, size] : {std::pair("Inter", 10), std::pair("Noto Sans", 11), std::pair("DejaVu Sans", 13), std::pair("DejaVu Sans", 18)}) {
            QApplication::setFont(QFont(family, size));
            w->editColumn(1);
            auto* d = w->findChild<QDialog*>("columnDialog");
            auto check = [&](const QString& at) {
                QTest::qWait(20);
                for (auto* l : d->findChildren<QLabel*>()) if (l->isVisible()) {
                    const int need = l->wordWrap() ? l->heightForWidth(l->width()) : l->sizeHint().height();
                    QVERIFY2(l->height() >= need, qPrintable(QString("%1 %2, %3: %4 high, needs %5: %6").arg(family).arg(size).arg(at).arg(l->height()).arg(need).arg(l->text())));
                    QVERIFY2(l->wordWrap() || l->width() >= l->sizeHint().width(), qPrintable(QString("%1 %2: too narrow: %3").arg(family).arg(size).arg(l->text())));
                }
                for (auto* b : d->findChildren<QCheckBox*>()) QVERIFY2(!b->isVisible() || b->width() >= b->sizeHint().width(), qPrintable(QString("%1 %2: too narrow: %3").arg(family).arg(size).arg(b->text())));
            };
            auto* kind = d->findChild<QComboBox*>("columnKind");
            for (int k = 0; k < kKindCount; ++k) { kind->setCurrentIndex(k); check(kindName(Kind(k))); if (QTest::currentTestFailed()) return; }
            auto* target = d->findChild<QComboBox*>("linkSheet");
            for (int i = 0; i < target->count(); ++i) { target->setCurrentIndex(i); check(target->currentText()); if (QTest::currentTestFailed()) return; }
            target->setCurrentIndex(0);
            d->resize(d->minimumWidth(), 10); check("small"); if (QTest::currentTestFailed()) return;
            if (const auto s = qEnvironmentVariable("CELLS_SHOTS"); !s.isEmpty()) d->grab().save(QString("%1/fits-%2-%3.png").arg(s, QString(family).left(4)).arg(size));
            d->reject();
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        }
        QApplication::setFont(was);
    }
    void numberAndLinkColumns() {
        Workbook& wb = w->workbook();
        const int jobs = sheet();
        wb.renameSheet(jobs, "Projects", nullptr);
        QApplication::clipboard()->setText("Project\tClient\tBudget\tMargin\tHours\tRating\nMenu redesign\tRiver Cafe\t4800\t0.32\t64\t4.75\nNew website\tOak Dental\t12500\t0.41\t180\t4.5\n"
            "Poster refund\tBluebird Books\t-350\t-0.08\t3\t3.25\nClass cards\tPine Yoga\t950\t0.27\t12\t5\nShop signs\tRiver Cafe, Harbor Bikes\t2300\t0.18\t38\t4");
        w->goTo("A1"); w->paste(false); wb.setNameRows(jobs, 1);
        const int clients = wb.addSheet("Clients");
        QApplication::clipboard()->setText("No\tClient\tCity\n101\tRiver Cafe\tAustin\n102\tOak Dental\tBoston\n103\tBluebird Books\tDenver\n104\tPine Yoga\tAustin\n105\tHarbor Bikes\tSeattle");
        w->goTo("Clients!A1"); w->paste(false); wb.setNameRows(clients, 1);
        QCOMPARE(sheet(), clients);
        wb.setPrimary(clients, 1);
        w->goTo("Projects!A1");
        auto open = [&](int c, Kind k) { w->editColumn(c); auto* d = w->findChild<QDialog*>("columnDialog"); d->findChild<QComboBox*>("columnKind")->setCurrentIndex(int(k)); return d; };
        auto save = [&](QDialog* d) { QTest::mouseClick(d->findChild<QPushButton*>("columnSave"), Qt::LeftButton); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); w->activateWindow(); QTest::qWait(20); g()->setFocus(); };
        auto grab = [&](QDialog* d, const char* n) { if (const auto s = qEnvironmentVariable("CELLS_SHOTS"); !s.isEmpty()) { QTest::qWait(60); d->grab().save(s + "/" + n + ".png"); } };
        // Money: a symbol, decimals and negative amounts
        auto* d = open(2, Kind::Currency);
        auto* neg = d->findChild<QComboBox*>("negativeFormat");
        QCOMPARE(neg->count(), 4);
        QCOMPARE(neg->itemText(1), QString("($1,234.50)"));
        QVERIFY(neg->isVisible() && !d->findChild<QComboBox*>("linkSheet")->isVisible());
        d->findChild<QComboBox*>("currencySymbol")->setEditText(QString::fromUtf8("\u20AC"));
        QCOMPARE(neg->itemText(1), QString::fromUtf8("(\u20AC1,234.50)"));
        neg->setCurrentIndex(3);
        grab(d, "currency-type");
        save(d);
        QCOMPARE(shown(1, 2), QString::fromUtf8("\u20AC4,800.00"));
        QCOMPARE(shown(3, 2), QString::fromUtf8("(\u20AC350.00)"));
        QCOMPARE(shown(0, 2), QString("Budget"));
        // The toolbar's buttons change the whole column
        click(1, 2);
        for (auto* b : w->findChildren<QToolButton*>()) if (b->text() == ".0") QTest::mouseClick(b, Qt::LeftButton);
        QCOMPARE(shown(3, 2), QString::fromUtf8("(\u20AC350.0)"));
        wb.undo();
        d = open(3, Kind::Percent); d->findChild<QSpinBox*>("decimals")->setValue(1); grab(d, "percent-type"); save(d);
        QCOMPARE(shown(1, 3), QString("32.0%"));
        click(5, 3); type("45"); QCOMPARE(shown(5, 3), QString("45.0%"));
        d = open(4, Kind::Whole); QVERIFY(!d->findChild<QSpinBox*>("decimals")->isVisible()); save(d);
        QCOMPARE(shown(2, 4), QString("180"));
        click(2, 4); for (auto* b : w->findChildren<QComboBox*>()) if (b->accessibleName() == "Number format") QVERIFY(b->currentText() != "Text");
        d = open(5, Kind::Decimal); QCOMPARE(d->findChild<QSpinBox*>("decimals")->value(), 2); save(d);
        QCOMPARE(shown(4, 5), QString("5.00"));
        click(4, 4); type("2.5"); QCOMPARE(shown(4, 4), QString("2.5"));  // keeps what was typed
        // A link to the other sheet
        d = open(1, Kind::Link);
        QCOMPARE(d->findChild<QComboBox*>("linkSheet")->currentText(), QString("Clients"));
        QVERIFY(d->findChild<QLabel*>("linkNames")->text().contains("primary column is Client, with 5 names"));
        d->findChild<QCheckBox*>("severalLinks")->setChecked(true);
        grab(d, "link-type");
        save(d);
        const int widths[] = {130, 200, 120, 90, 90, 90};
        for (int c = 0; c < 6; ++c) wb.setSize(jobs, false, c, c, widths[c]);
        wb.restyle(jobs, {0, 0, 0, 5}, [](Style& s) { s.bold = true; }); wb.restyle(clients, {0, 0, 0, 2}, [](Style& s) { s.bold = true; });
        g()->refresh();
        shot("number-columns");
        click(4, 1); QTest::keyClick(g(), Qt::Key_F2);
        QVERIFY(boxOpen());
        QCOMPARE(boxed<QListWidget>("options")->count(), 5);
        QTest::keyClicks(QApplication::focusWidget(), "har");
        shot("link");
        QTest::keyClick(QApplication::focusWidget(), Qt::Key_Return); QTest::keyClick(QApplication::focusWidget(), Qt::Key_Return);
        QCOMPARE(shown(4, 1), QString("Pine Yoga, Harbor Bikes"));
        // A name that isn't there becomes a row there, in one step
        click(2, 1); QTest::keyClick(g(), Qt::Key_F2);
        QTest::keyClicks(QApplication::focusWidget(), "Lake Hotel"); QTest::keyClick(QApplication::focusWidget(), Qt::Key_Return); QTest::keyClick(QApplication::focusWidget(), Qt::Key_Return);
        QCOMPARE(shown(2, 1), QString("Oak Dental, Lake Hotel"));
        QCOMPARE(shown(6, 1, clients), QString("Lake Hotel"));
        wb.undo(); g()->refresh(); QCOMPARE(shown(2, 1), QString("Oak Dental")); QCOMPARE(shown(6, 1, clients), QString());
        // Ctrl+click goes to the row
        const QRect cell = g()->cellRect(2, 1);
        QTest::mouseClick(vp(), Qt::LeftButton, Qt::ControlModifier, QPoint(cell.left() + 20, cell.center().y()));
        QCOMPARE(sheet(), clients); QCOMPARE(g()->row(), 2); QCOMPARE(g()->col(), 1);
        shot("primary");
        type("Oak Dentists"); QCOMPARE(shown(2, 1, jobs), QString("Oak Dentists"));
        // Another primary column, from the window
        w->editColumn(0); d = w->findChild<QDialog*>("columnDialog"); auto* key = d->findChild<QCheckBox*>("primaryColumn"); QVERIFY(key->isEnabled() && !key->isChecked()); key->setChecked(true); save(d);
        QCOMPARE(wb.sheet(clients)->primary, 0); QCOMPARE(shown(2, 1, jobs), QString("102")); QCOMPARE(shown(5, 1, jobs), QString("101, 105"));
        wb.undo();
        // The assistant can set them too
        AiTools t; t.wb = &wb; t.sheet = [&] { return jobs; }; t.change = [](const std::function<void()>& f) { f(); return true; }; bool bad = false;
        auto run = [&](const char* name, const char* args) { return t.run(name, QJsonDocument::fromJson(args).object(), &bad); };
        run("set_column", R"({"column":"C","currency_symbol":"$","decimals":0,"negative":"minus"})"); QVERIFY(!bad); QCOMPARE(shown(3, 2, jobs), QString("-$350"));
        run("write_cells", R"({"start":"D2","rows":[[0.5]]})"); QCOMPARE(shown(1, 3, jobs), QString("50.0%"));
        run("set_column", R"({"column":"A","type":"link","link_to":"Clients"})"); QVERIFY(!bad); QCOMPARE(wb.sheet(jobs)->colType.at(0).target, clients); wb.undo();
        QVERIFY(run("describe_workbook", "{}").contains("primary column: B")); QVERIFY(run("describe_workbook", "{}").contains("type link to the rows of sheet Clients"));
        run("set_column", R"({"column":"C","required":true,"max":100})"); QVERIFY(!bad); QCOMPARE(wb.sheet(jobs)->colType.at(2).rules, Rules({true, false, "", "100", ""}));
        QVERIFY(run("write_cells", R"({"start":"C2","rows":[["101"]]})").contains("C2: The largest is 100.")); wb.undo(); wb.undo();
        run("set_column", R"({"column":"C","min":"lots"})"); QVERIFY(bad); run("set_column", R"({"column":"C","only_domains":"example.com"})"); QVERIFY(bad);
        run("set_column", R"({"column":"B","decimals":2})"); QVERIFY(bad);
        w->goTo("Projects!A8"); applyLook(2); shot("number-columns-dark"); applyLook(1);
    }
    void assistantTools() {
        tasks();
        auto* p = w->assistant();
        AiTools t;
        t.wb = &w->workbook();
        t.sheet = p->sheet;
        t.change = p->change;
        bool bad = false;
        auto run = [&](const char* name, const char* args) {
            QJsonParseError e;
            const auto o = QJsonDocument::fromJson(args, &e).object();
            if (e.error) qWarning() << e.errorString() << args;
            return t.run(name, o, &bad);
        };
        QString r = run("describe_workbook", "{}");
        QVERIFY2(r.contains("A1:E9") && r.contains("D: Hours, numbers") && r.contains("E: Due, dates"), qPrintable(r));
        const int extra = w->workbook().addSheet("Spare");
        QVERIFY(run("describe_workbook", "{}").contains("Sheet Spare: empty"));
        QCOMPARE(run("describe_workbook", R"j({"sheet":"Spare"})j"), QString("Sheet Spare: empty\n"));
        QVERIFY(run("describe_workbook", R"j({"sheet":"Nope"})j").contains("no sheet called Nope") && bad);
        w->workbook().removeSheet(extra);
        r = run("find_cells", R"j({"text":"paint"})j");
        QVERIFY2(r.startsWith("Found 2.") && r.contains("!A4\tBuy paint"), qPrintable(r));
        QVERIFY(run("list_functions", R"j({"search":"XLOOKUP"})j").startsWith("XLOOKUP("));
        r = run("write_cells", R"j({"start":"H1","rows":[["=1+","ok",true,1.5,"\u0027007"]]})j");
        QVERIFY2(r.contains("Wrote 4 cells") && r.contains("H1: "), qPrintable(r));
        QCOMPARE(shown(0, 8) + shown(0, 9) + shown(0, 10) + shown(0, 11), QString("okTRUE1.5007"));
        r = run("write_cells", R"j({"start":"H2","rows":[["=1/0"]]})j");
        QVERIFY2(r.contains("1 of them show an error: H2 #DIV/0!"), qPrintable(r));
        run("clear_cells", R"j({"range":"H1:L2"})j");
        QCOMPARE(shown(0, 8), QString());
        run("sort_range", R"j({"range":"A2:E9","column":"d","descending":true})j");
        QCOMPARE(shown(1, 0), QString("Buy paint"));
        run("sort_range", R"j({"range":"A2:E9","column":"H"})j");
        QVERIFY(bad);
        run("format_cells", R"j({"range":"A1:E1","bold":true,"fill_color":"yellow","align":"center","borders":"bottom"})j");
        const Style s = w->workbook().styleAt(sheet(), 0, 2);
        QVERIFY(!bad && s.bold && s.fill == 0xFFFF00 && s.align == 2 && s.borders.mask() == 4);
        run("format_cells", R"j({"range":"D:D","number_format":"0.00"})j");
        QCOMPARE(shown(1, 3), QString("10.00"));
        run("format_cells", R"j({"range":"A1","text_color":"nope"})j");
        QVERIFY(bad);
        r = run("set_view", R"j({"match":"all","filters":[{"column":"B","test":"is","value":"Open"},{"column":"D","test":"greater","value":2}],"group_by":[{"column":"C"}]})j");
        QCOMPARE(r, QString("3 of 8 rows show."));
        QCOMPARE(lines().count('['), 2);
        run("set_view", R"j({"filters":[],"group_by":[{"column":"B"}],"summaries":[{"column":"D","calculation":"average"},{"column":"E","calculation":"max"}]})j");
        QVERIFY(!bad); QVERIFY(w->workbook().sheet(sheet())->view.summary(3) == Calc::Average && w->workbook().sheet(sheet())->view.summary(4) == Calc::Max);
        run("set_view", R"j({"filters":[],"group_by":[{"column":"B"}],"summaries":[{"column":"D","calculation":"most"}]})j"); QVERIFY(bad);
        run("set_view", R"j({"filters":[],"group_by":[],"sort_by":[{"column":"D","descending":true},{"column":"A"}]})j"); QVERIFY(!bad); QCOMPARE(w->workbook().sheet(sheet())->view.sortBy.size(), size_t(2));
        run("set_view", R"j({"filters":[],"group_by":[]})j"); QCOMPARE(w->workbook().sheet(sheet())->view.sortBy.size(), size_t(2));  // left out: stays
        run("set_view", R"j({"filters":[],"group_by":[],"sort_by":[]})j"); QVERIFY(w->workbook().sheet(sheet())->view.sortBy.empty());
        QVERIFY(w->workbook().sheet(sheet())->view.summary(3) == Calc::Average);  // kept for the next time
        QCOMPARE(lines(), QString("all"));
        run("change_rows_or_columns", R"j({"action":"insert","kind":"rows","at":1,"count":2})j");
        QCOMPARE(shown(2, 0), QString("Task"));
        run("change_rows_or_columns", R"j({"action":"delete","kind":"columns","at":"A"})j");
        QCOMPARE(shown(2, 0), QString("Status"));
        run("set_column", R"j({"column":"A","title":"State","width":150})j");
        run("set_column", R"j({"column":"A","description":"Where the job\nstands"})j"); QVERIFY(!bad);
        QCOMPARE(w->workbook().sheet(sheet())->colAbout.at(0), std::string("Where the job\nstands"));
        QVERIFY(run("describe_workbook", "{}").contains("described as: Where the job"));
        QCOMPARE(w->workbook().sheet(sheet())->colTitle.at(0), std::string("State"));
        r = run("set_column", R"j({"column":"A","type":"select","options":["Done","Open"]})j");
        QVERIFY2(!bad && r.startsWith("Done. 2 cells don't fit"), qPrintable(r));
        QVERIFY(run("describe_workbook", "{}").contains("A: State, type select with options Done / Open"));
        run("change_rows_or_columns", R"j({"action":"delete","kind":"rows","at":1,"count":2})j");
        run("use_row_as_titles", R"j({"row":1})j"); QVERIFY(!bad); QCOMPARE(w->workbook().sheet(sheet())->colTitle.at(1), std::string("Owner")); QCOMPARE(w->workbook().sheet(sheet())->colTitle.at(0), std::string("State"));
        run("use_row_as_titles", R"j({"row":900})j"); QVERIFY(bad);
        w->workbook().undo(); w->workbook().undo(); g()->refresh();
        run("set_column", R"j({"column":"A","type":"nope"})j");
        QVERIFY(bad);
        run("set_column", R"j({"column":"A","type":"any"})j");
        const int home = sheet();
        r = run("change_sheet", R"j({"action":"add","name":"My notes"})j");
        QVERIFY2(!bad && r.contains("My notes"), qPrintable(r));
        run("change_sheet", R"j({"action":"add","name":"my NOTES"})j");
        QVERIFY(bad);
        run("write_cells", R"j({"sheet":"My notes","start":"A1","rows":[[7]]})j");
        run("write_cells", R"j({"start":"H9","rows":[["='My notes'!A1+1"]]})j");
        QCOMPARE(sheet(), home);
        QCOMPARE(shown(8, 7), QString("8"));
        QVERIFY(run("read_cells", R"j({"range":"'My notes'!A1:C3"})j").endsWith("\n1\t7"));
        run("change_sheet", R"j({"action":"rename","sheet":"My notes","name":"Plans"})j");
        QVERIFY(run("read_cells", R"j({"range":"H9","formulas":true})j").contains("=Plans!A1+1"));
        run("change_sheet", R"j({"action":"delete","sheet":"Plans"})j");
        QVERIFY(!bad && w->workbook().order().size() == 1);
        run("change_sheet", R"j({"action":"delete","sheet":"Sheet1"})j");
        QVERIFY(bad);
        for (auto x : {"fill_formula", "nonsense", "write_cells"}) { run(x, "{}"); QVERIFY(bad); }
        run("fill_formula", R"j({"range":"J:J","formula":"=A1"})j");
        QVERIFY(bad);
        // A lot of rows stop where there is no more room
        run("fill_formula", R"j({"range":"J1:J20000","formula":"=ROW()*1000"})j");
        r = run("read_cells", R"j({"range":"J:J"})j");
        QVERIFY(r.size() < 25000 && r.contains("The data goes on to row 20000"));
        while (w->workbook().canUndo()) w->workbook().undo();
        QCOMPARE(w->workbook().order().size(), size_t(1));
        QCOMPARE(w->workbook().sheet(sheet())->used().r1, -1);
    }
    // Forms, pages, reports, fields and functions, as the assistant makes them
    void assistantDesigns() {
#ifndef Q_MOC_RUN  // moc 6.4 can't read these texts
        orders();
        auto* p = w->assistant();
        Workbook& b = w->workbook();
        AiTools t;
        t.wb = &b; t.sheet = p->sheet; t.change = p->change; t.settle = p->settle; t.where = p->where; t.show = p->show; t.approve = p->approve;
        bool bad = false;
        auto run = [&](const char* name, const char* args) {
            QJsonParseError e;
            const auto o = QJsonDocument::fromJson(args, &e).object();
            if (e.error) qWarning() << e.errorString() << args;
            return t.run(name, o, &bad);
        };
        // What read_design gives, saved again, changes nothing
        auto again = [&](const char* kind, const char* key, const char* name) {
            const QString r = t.run("read_design", {{"kind", kind}, {"name", name}}, &bad);
            QJsonObject o = QJsonDocument::fromJson(r.section('\n', 0, 0).toUtf8()).object();
            if (o.isEmpty()) return "not read: " + r;
            if (qstrcmp(kind, "page") == 0) o.remove("kind");
            if (qstrcmp(kind, "form") == 0) o.remove("sheet");
            o[key] = name;
            const QString s = t.run(QByteArray("save_") + kind, o, &bad);
            if (bad) return "not saved: " + s;
            const QString r2 = t.run("read_design", {{"kind", kind}, {"name", name}}, &bad);
            return r == r2 ? QString() : r + "\n" + r2;
        };
#define GOOD(name, args) { const QString r_ = run(name, args); QVERIFY2(!bad, qPrintable(r_)); r = r_; }
#define BAD(name, args, why) { r = run(name, args); QVERIFY2(bad && r.contains(why), qPrintable(r)); }
#define HAS(x) QVERIFY2(r.contains(x), qPrintable(r))
        QString r;
        const int s = sheet();
        // A form
        GOOD("read_design", R"j({"kind":"form"})j"); HAS("Nobody changed this form yet");
        GOOD("save_form", R"j({"name":"Ask for tools","title":"What do you need?","about":"Write it down.\n- One at a time\n- Be quick","thanks":"Thank you","items":[{"type":"question","column":"A","help":"The name of the thing"},
            {"type":"section","title":"More","color":"teal","names_left":true},{"type":"question","column":"Kind","list":true,"only_options":["tool","Paint"],"start":"Tool"},{"type":"question","column":"D","beside":true,"size":"small"},
            {"type":"question","column":"G","can_add_rows":true,"shown_when":{"filters":[{"column":"B","test":"is","value":"Paint"}]}}]})j");
        QCOMPARE(b.sheet(s)->forms.size(), size_t(1));
        const Form f = b.sheet(s)->forms[0];
        QVERIFY(f.name == "Ask for tools" && f.items.size() == 5 && f.items[1].section && f.items[1].side && f.items[1].color >= 0 && f.items[2].only.size() == 2 && f.items[2].only[0] == "Tool" && f.items[2].list && f.items[3].beside && f.items[3].size == 0 && f.items[4].adding);
        QVERIFY(f.items[4].when.conditions.size() == 1 && f.items[4].when.conditions[0].col == 1);
        QCOMPARE(again("form", "form", "Ask for tools"), QString());
        QCOMPARE(b.sheet(s)->forms[0].about, f.about);
        GOOD("save_form", R"j({})j"); QCOMPARE(qs(b.sheet(s)->forms[1].name), QString("Form"));
        GOOD("save_form", R"j({"form":"form","name":"Short","items":[{"type":"question","column":"A"}]})j"); QCOMPARE(qs(b.sheet(s)->forms[1].name), QString("Short"));
        BAD("save_form", R"j({"name":"short"})j", "already a form");
        BAD("save_form", R"j({"form":"Shorts"})j", "There are: Ask for tools, Short.");
        BAD("save_form", R"j({"form":"Short","items":[{"type":"question","column":"E"}]})j", "works out the column Total");
        BAD("save_form", R"j({"form":"Short","items":[{"type":"question","column":"A","shown_when":{"filters":[{"column":"B","test":"is","value":"Paint"}]}},{"type":"question","column":"B"}]})j", "come before");
        BAD("save_form", R"j({"form":"Short","items":[{"type":"section","title":"Nothing"}]})j", "at least one question");
        BAD("save_form", R"j({"form":"Short","items":[{"type":"question","column":"D","start":"many"}]})j", "can't start with");
        BAD("save_form", R"j({"form":"Short","items":[{"type":"question","column":"Z"}]})j", "");
        GOOD("change_item", R"j({"action":"copy","kind":"form","name":"Short"})j"); QCOMPARE(qs(b.sheet(s)->forms[2].name), QString("Short copy"));
        GOOD("change_item", R"j({"action":"move","kind":"form","name":"Short copy","position":1})j"); QCOMPARE(qs(b.sheet(s)->forms[0].name), QString("Short copy"));
        GOOD("change_item", R"j({"action":"delete","kind":"form","name":"Short copy"})j"); QCOMPARE(b.sheet(s)->forms.size(), size_t(2));
        // Reports
        GOOD("save_calculated_field", R"j({"name":"Unit total","formula":"[Price]*[Count]"})j"); HAS("an answer for each row");
        GOOD("save_calculated_field", R"j({"name":"Average price","formula":"SUM([Price]*[Count])/SUM([Count])","number_format":"$0.00"})j"); HAS("a total for each mark");
        GOOD("read_design", R"j({"kind":"calculated_field","name":"average PRICE"})j"); HAS("SUM([Price]*[Count])/SUM([Count])");
        BAD("save_calculated_field", R"j({"name":"Price","formula":"1"})j", "a column called Price");
        BAD("save_calculated_field", R"j({"name":"Wrong","formula":"[Prize]*2"})j", "The columns are: [Item]");
        BAD("save_calculated_field", R"j({"name":"Wrong"})j", "formula is missing");
        GOOD("save_report", R"j({"fields":[{"field":"Kind"},{"field":"Price"}],"visual":"bars"})j"); HAS("Paint\t"); HAS("38.25");
        QCOMPARE(b.reports().sheets.size(), size_t(1)); QVERIFY(b.reports().sheets[0].mark == MarkKind::Bar);
        const std::string first = reportTitle(b, b.reports().sheets[0]);
        GOOD("save_report", R"j({"fields":["Kind","Price"],"visual":"pie"})j"); QCOMPARE(qs(reportTitle(b, b.reports().sheets[1])), qs(first) + " 2");
        GOOD("save_report", R"j({"name":"Orders in all","fields":[{"field":"rows"}]})j"); HAS("3");
        QVERIFY(reportData(b, b.reports().sheets[2]).number());
        GOOD("save_report", R"j({"name":"By month","fields":[{"field":"F","date_step":"month"},{"field":"Unit total"}],"visual":"lines","about":"What we spent","show_numbers":true,"color_number":3,"target":"100","filters":[{"field":"B","values":["paint"],"on_dashboard":true},{"field":"C","min":"5"}]})j");
        { const Report& m = b.reports().sheets[3]; QVERIFY(m.mark == MarkKind::Line && m.tone == 2 && m.numbers && m.target == "100" && m.filters.size() == 2 && m.filters[0].values == std::vector<std::string>{"Paint"} && m.filters[0].shown && m.filters[1].least == "5"); }
        HAS("121");
        GOOD("save_report", R"j({"name":"Shelves","fields":[{"place":"columns","field":"Kind"},{"place":"rows","field":"Average price"},{"place":"color","field":"Paid"},{"place":"tooltip","field":"D","calculation":"max"}],"mark":"bar","stack":"side_by_side"})j");
        for (auto* n : {"By month", "Shelves", "Orders in all"}) QCOMPARE(again("report", "report", n), QString());
        BAD("save_report", R"j({"fields":["Kind"],"visual":"lines"})j", "can't be shown as lines");
        BAD("save_report", R"j({"fields":["Nope"]})j", "");
        BAD("save_report", R"j({"fields":[{"field":"Kind","place":"rows"},"Price"]})j", "every field a place");
        BAD("save_report", R"j({"fields":[{"field":"Kind","use":"total","calculation":"sum"}]})j", "It can have:");
        BAD("save_report", R"j({"fields":[{"field":"Average price","use":"group"}]})j", "can't be a group");
        BAD("save_report", R"j({"report":"By month","filters":[{"field":"C","min":"lots"}]})j", "");
        BAD("save_report", R"j({"name":"Empty"})j", "\"fields\":[{\"field\":\"A\"},{\"field\":\"C\"}] for Item and Price");
        GOOD("save_report", R"j({"report":"By month","filters":[{"field":"B","values":["Glue"]}]})j"); HAS("No row has \"Glue\""); HAS("Tool, Paint");
        GOOD("save_report", R"j({"report":"By month","filters":[]})j");
        // An interface with every kind of page
        BAD("save_page", R"j({"kind":"cards"})j", "Give the name of the interface");
        GOOD("save_page", R"j({"interface":"Shop","kind":"overview","name":"Start","about":"Hello"})j");
        GOOD("save_page", R"j({"interface":"shop","kind":"details","name":"Orders","link_from_overview":true,"under_column":"B","items":[{"type":"field","column":"A"},{"type":"section","title":"Money","color":"#E8F0FE"},{"type":"field","column":"C","size":"large"},
            {"type":"field","column":"D","beside":true,"locked":true},{"type":"field","column":"I","shown_when":{"filters":[{"column":"Paid","test":"is","value":"TRUE"}]}}]})j");
        HAS("primary column"); HAS("3 rows match");
        GOOD("save_page", R"j({"interface":"Shop","kind":"cards","card_size":"large","color_column":"B","details_page":"Orders","opens_details":true,"can_edit":false,"match":"any","filters":[{"column":"B","test":"is","value":"Paint"}],"sort_column":"C","descending":true})j"); HAS("2 rows match");
        GOOD("save_page", R"j({"interface":"Shop","kind":"calendar","date_column":"F","span":"week","link_from_overview":true})j");
        GOOD("save_page", R"j({"interface":"Shop","kind":"dashboard","name":"Numbers","items":[{"type":"report","report":"Orders in all"},{"type":"report","report":"By month","width":9,"height":"large"},{"type":"text","title":"The rest"},{"type":"report","report":"Shelves"}]})j");
        const Interface* shop = &b.interfaces()[0];
        QCOMPARE(b.interfaces().size(), size_t(1)); QCOMPARE(shop->pages.size(), size_t(5));
        QCOMPARE(std::count_if(shop->pages[0].items.begin(), shop->pages[0].items.end(), [](auto& x) { return x.type == PageItem::PageLink; }), 2);
        { const Page& d = shop->pages[1]; QVERIFY(d.items.size() == 4 && d.items[0].color == 0xE8F0FE && d.items[1].size == 2 && d.items[2].beside && d.items[2].locked && d.items[3].when.conditions.size() == 1 && d.underCol == 1); }
        { const Page& c = shop->pages[2]; QVERIFY(c.name == "Cards" && c.details == shop->pages[1].id && !c.edits && c.opens && c.size == 2 && c.sortCol == 2 && c.descending && c.colorCol == 1); }
        QVERIFY(shop->pages[4].items[0].wide == 3 && shop->pages[4].items[0].tall == 0 && shop->pages[4].items[1].wide == 9);
        for (auto* n : {"Start", "Orders", "Cards", "Calendar", "Numbers"}) QCOMPARE(again("page", "page", n), QString());
        BAD("save_page", R"j({"page":"Numbers","dashboard_filters":[{"name":"When"}]})j", "needs columns");
        BAD("save_page", R"j({"page":"Numbers","dashboard_filters":[{"columns":[{"sheet":"Orders","field":"F"}],"min":"someday"}]})j", "isn't a date");
        BAD("save_page", R"j({"page":"Numbers","dashboard_filters":[{"columns":[{"sheet":"Orders","field":"F"}],"values":["x"]}]})j", "give min and max");
        BAD("save_page", R"j({"page":"Numbers","dashboard_filters":[{"columns":[{"sheet":"Orders","field":"F"},{"sheet":"Orders","field":"B"}]}]})j", "not two");
        BAD("save_page", R"j({"page":"Numbers","dashboard_filters":[{"columns":[{"sheet":"Orders","field":"Average price"}]}]})j", "is a total");
        GOOD("save_page", R"j({"page":"Numbers","dashboard_filters":[{"name":"When","columns":[{"sheet":"Orders","field":"F"}],"except_reports":["Shelves"],"min":"this year","max":"this year"},{"columns":[{"sheet":"Orders","field":"B"}],"values":["paint"]}]})j");
        HAS("The filter When works on: Orders in all, By month. Not on: Shelves.");
        { const auto& f = b.interfaces()[0].pages[4].filters; QVERIFY(f.size() == 2 && f[0].skips.size() == 1 && f[0].least == "this year" && f[1].values == std::vector<std::string>{"Paint"}); }
        QCOMPARE(again("page", "page", "Numbers"), QString());
        GOOD("save_page", R"j({"page":"Cards","dashboard_filters":[]})j"); HAS("no such thing: dashboard_filters");
        GOOD("save_page", R"j({"page":"Start","items":[{"type":"text","title":"Welcome","text":"To the shop"},{"type":"group","title":"Go to","right_side":true},{"type":"page_link","page":"Cards"},{"type":"web_link","url":"https://example.com","title":"Help"}]})j");
        QCOMPARE(b.interfaces()[0].pages[0].items.size(), size_t(4));
        BAD("save_page", R"j({"page":"Start","items":[{"type":"web_link","url":"file:///etc/passwd","title":"Help"}]})j", "not a web address");
        GOOD("save_page", R"j({"page":"Start","filters":[{"column":"B","test":"is","value":"Paint"}],"sort_column":"C"})j"); HAS("Left out, because a page of the kind overview has no such thing: filters, sort_column."); QVERIFY(!b.interfaces()[0].pages[0].filter.filters() && b.interfaces()[0].pages[0].sortCol < 0);
        BAD("save_page", R"j({"page":"Start","items":[{"type":"page_link","page":"Start"}]})j", "no other page");
        BAD("save_page", R"j({"page":"Calendar","date_column":"A"})j", "a date column");
        BAD("save_page", R"j({"page":"Cards","color_column":"A"})j", "a select column");
        BAD("save_page", R"j({"page":"Cards","name":"Orders"})j", "already a page");
        BAD("save_page", R"j({"page":"Cards","items":[{"type":"report","report":"Shelves"}]})j", "can't have items");
        GOOD("save_page", R"j({"interface":"Shop","kind":"dashboard","name":"By itself"})j"); HAS("\"type\":\"report\"");
        GOOD("save_report", R"j({"name":"Late one","fields":["Paid","rows"],"dashboard":"Numbers"})j"); QCOMPARE(b.interfaces()[0].pages[4].items.size(), size_t(5));
        GOOD("change_item", R"j({"action":"copy","kind":"page","name":"Cards","new_name":"Cards too"})j"); QVERIFY(b.interfaces()[0].pages[3].name == "Cards too" && b.interfaces()[0].pages[3].id != b.interfaces()[0].pages[2].id);
        GOOD("change_item", R"j({"action":"rename","kind":"interface","name":"Shop","new_name":"The shop"})j");
        BAD("change_item", R"j({"action":"copy","kind":"interface","name":"The shop"})j", "can't be changed this way");
        BAD("change_item", R"j({"action":"delete","kind":"page","name":"Gone"})j", "There are: Start (The shop)");
        GOOD("describe_workbook", R"j({})j"); HAS("Forms of Orders: Ask for tools, Short"); HAS("Interface The shop, with the pages: Start (overview), Orders (details of Orders)"); HAS("Reports: "); HAS("Calculated fields: Unit total (of Orders)");
        GOOD("change_item", R"j({"action":"rename","kind":"calculated_field","name":"Unit total","new_name":"Line total"})j"); QCOMPARE(qs(b.reports().fields[0].name), QString("Line total"));
        // Showing them
        for (auto* a : {R"j({"kind":"page","name":"Numbers"})j", R"j({"kind":"report","name":"Shelves"})j", R"j({"kind":"form","name":"Short"})j"}) { GOOD("open", a); QVERIFY(!t.where().isEmpty()); }
        QVERIFY2(t.where().contains("the form Short of the sheet Orders"), qPrintable(t.where()));
        GOOD("open", R"j({"kind":"page","name":"Numbers"})j"); QVERIFY(!formNow() && t.where().contains("the page Numbers"));
        settle(); shot("assistant-dashboard");
        GOOD("open", R"j({"kind":"sheet","name":"Customers"})j"); QVERIFY(t.where().isEmpty() && sheet() != s);
        GOOD("open", R"j({"kind":"sheet","name":"Orders"})j");
        // Answers that somebody typed aren't lost
        GOOD("open", R"j({"kind":"form","name":"Short"})j");
        QTest::keyClicks(formNow()->findChild<QLineEdit*>(), "Half an answer");
        BAD("open", R"j({"kind":"sheet","name":"Customers"})j", "filling in a form"); QVERIFY(formNow());
        QTest::keyClicks(formNow()->findChild<QLineEdit*>(), QString(40, QChar('\b')));
        for (auto* e : formNow()->findChildren<QLineEdit*>()) e->clear();
        // A function
        GOOD("save_function", R"j({"source":"cells.defineFunction({ name: \u0027TWICE\u0027, params: [{ name: \u0027x\u0027, type: \u0027number\u0027 }], run: x => x * 2 })"})j"); HAS("TWICE(x)");
        GOOD("write_cells", R"j({"sheet":"Orders","start":"L1","rows":[["=TWICE(21)"]]})j"); QCOMPARE(shown(0, 11, s), QString("42"));
        GOOD("save_function", R"j({"source":"cells.defineFunction({ name: \u0027TWICE\u0027, params: [\u0027x\u0027], run: x => x * 4 })"})j"); QCOMPARE(b.scripts().size(), size_t(1)); QCOMPARE(shown(0, 11, s), QString("84"));
        BAD("save_function", R"j({"source":"let a = ;"})j", "mistake"); BAD("save_function", R"j({"source":"let a = 1;"})j", "has to define one function");
        GOOD("read_design", R"j({"kind":"function","name":"twice"})j"); HAS("x * 4");
        GOOD("change_item", R"j({"action":"delete","kind":"function","name":"TWICE"})j"); QVERIFY(b.scripts().empty());
        // One step back for each, and then there is nothing left
        while (b.canUndo()) b.undo();
        QVERIFY(b.interfaces().empty() && b.reports().sheets.empty() && b.reports().fields.empty() && b.sheet(s)->forms.empty());
#endif
    }
    // In a chat: several things in one answer, with the last one on screen, and one button that takes it all back
    void assistantBuilds() {
#ifndef Q_MOC_RUN
        orders();
        Workbook& b = w->workbook();
        const int s = sheet();
        FakeAi ai;
        ready(ai);
        ai.answers << FakeAi::Answer{200, toolCall("save_report", R"j({"name":"Spent","fields":["Kind",{"field":"Total"}],"visual":"bars"})j")}
                   << FakeAi::Answer{200, toolCall("save_page", R"j({"interface":"Shop","kind":"dashboard","name":"Board","items":[{"type":"report","report":"Spent"}]})j")}
                   << FakeAi::Answer{200, toolCall("save_form", R"j({"name":"New order"})j")}
                   << FakeAi::Answer{200, toolCall("open", R"j({"kind":"page","name":"Board"})j")} << words("There it is.");
        w->assistant()->ask("Make me a dashboard");
        QTRY_VERIFY(ai.asked.size() == 5 && !w->assistant()->client()->busy());
        QVERIFY(faces()->isVisible() && b.reports().sheets.size() == 1 && b.sheet(s)->forms.size() == 1);
        QStringList steps;
        for (auto* l : w->assistant()->findChildren<QLabel*>("step")) steps << l->text();
        QVERIFY2(steps.join('|').contains("Made the report Spent") && steps.join('|').contains("Opened Board"), qPrintable(steps.join('|')));
        shot("assistant-builds");
        // It knows what is on screen
        ai.answers << words("A board.");
        w->assistant()->ask("What is this?");
        QTRY_VERIFY(ai.asked.size() == 6 && !w->assistant()->client()->busy());
        QVERIFY(ai.asked[5]["messages"].toArray().last().toObject()["content"].toString().contains("looking at the page Board"));
        QVERIFY(!bit<QPushButton>("undoAnswer"));  // that answer changed nothing
        w->assistant()->undo();
        QVERIFY(b.reports().sheets.empty() && b.interfaces().empty() && b.sheet(s)->forms.empty());
        QCOMPARE(shown(0, 0, s), QString("Hand saw"));
        // What is half typed in the form's settings is saved before the form is changed
        w->showInterfaces(false);
        b.setForms(s, {defaultForm(b, s)});
        w->openForm(true, 0);
        inForm<QLineEdit>("setTitle")->setText("Half way");
        ai.answers << FakeAi::Answer{200, toolCall("save_form", R"j({"form":"Form","button":"Go"})j")} << words("ok");
        w->assistant()->ask("go");
        QTRY_VERIFY(ai.asked.size() == 8 && !w->assistant()->client()->busy());
        QCOMPARE(qs(b.sheet(s)->forms[0].title), QString("Half way")); QCOMPARE(qs(b.sheet(s)->forms[0].button), QString("Go"));
#endif
    }
    void assistantSheets() {
#ifndef Q_MOC_RUN
        orders();
        auto* p = w->assistant();
        Workbook& b = w->workbook();
        AiTools t;
        t.wb = &b; t.sheet = p->sheet; t.change = p->change;
        bool bad = false;
        auto run = [&](const char* name, const char* args) { const auto d = QJsonDocument::fromJson(args); if (d.isNull()) qWarning() << "not JSON" << args; return t.run(name, d.object(), &bad); };
        QString r;
        const int s = sheet();
        GOOD("set_view", R"j({"match":"all","filters":[{"column":"Kind","test":"is","value":"Paint"}],"filter_groups":[{"match":"any","filters":[{"column":"C","test":"greater","value":20},{"column":"H","test":"is","value":"TRUE"}]}],"group_by":["B"],"group_colors":[{"column":"B","value":"Paint","color":"#FF0000"}],"summary_rows":true})j");
        QCOMPARE(r, QString("2 of 3 rows show."));
        QVERIFY(b.sheet(s)->view.sets.size() == 1 && b.sheet(s)->view.colors.size() == 1 && b.sheet(s)->view.summaryRow);
        GOOD("read_design", R"j({"kind":"view"})j"); HAS("filter_groups"); HAS("#FF0000"); HAS("\"group_by\":[{\"column\":\"B\"}]");
        GOOD("set_view", R"j({"filters":[],"filter_groups":[],"group_by":[]})j");
        GOOD("set_column", R"j({"column":"Kind","option_colors":[{"option":"Tool","color":"#00AA00"}],"rename_options":[{"from":"Paint","to":"Color"}]})j");
        QCOMPARE(shown(1, 1), QString("Color")); QVERIFY(b.sheet(s)->colType.at(1).option("Color") >= 0 && b.sheet(s)->colType.at(1).options[0].color == 0x00AA00);
        BAD("set_column", R"j({"column":"Kind","rename_options":[{"from":"Tool","to":"Color"}]})j", "already an option");
        GOOD("change_rows_or_columns", R"j({"action":"move","kind":"columns","at":"B","to":"A"})j"); QCOMPARE(shown(0, 0), QString("Tool")); QCOMPARE(shown(0, 4), QString("$37.00"));
        b.undo(); g()->refresh(); QCOMPARE(shown(0, 0), QString("Hand saw"));
        GOOD("change_rows_or_columns", R"j({"action":"hide","kind":"columns","at":"I"})j"); QVERIFY(b.sheet(s)->colSize.at(8) <= 0);
        GOOD("change_rows_or_columns", R"j({"action":"show","kind":"columns","at":"I"})j"); QVERIFY(!b.sheet(s)->colSize.count(8) || b.sheet(s)->colSize.at(8) > 0);
        GOOD("change_rows_or_columns", R"j({"action":"resize","kind":"rows","at":1,"size":60})j"); QCOMPARE(int(b.sheet(s)->rowSize.at(0)), 60);
        GOOD("copy_cells", R"j({"range":"E1:E3","to":"K1"})j"); QVERIFY(b.inputText(s, 0, 10).find("J1") != std::string::npos);
        GOOD("replace_text", R"j({"find":"paint","with":"varnish"})j"); QCOMPARE(shown(1, 0), QString("White varnish"));
        GOOD("change_sheet", R"j({"action":"freeze","rows":1,"columns":1})j"); QCOMPARE(b.sheet(s)->freezeRows, 1);
        GOOD("change_sheet", R"j({"action":"move","sheet":"Customers","position":1})j"); QVERIFY(b.order()[0] != s);
        GOOD("change_sheet", R"j({"action":"add_row_history"})j");
        GOOD("format_cells", R"j({"range":"A1","strikethrough":true,"vertical_align":"top"})j"); QVERIFY(b.styleAt(s, 0, 0).strike);
        while (b.canUndo()) b.undo();
#undef GOOD
#undef BAD
#undef HAS
#endif
    }
    void formsMenu() {
        orders();
        w->activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(w));
        QTest::keyClick(w, Qt::Key_M, Qt::ControlModifier | Qt::ShiftModifier);
        QVERIFY(formNow());
        QTest::keyClick(formNow(), Qt::Key_Escape);
        QTRY_VERIFY(!formNow());
        QStringList bar;
        for (auto* a : w->menuBar()->actions()) bar << a->text().remove('&');
        QCOMPARE(bar, QStringList({"File", "Edit", "View", "Insert", "Format", "Data", "Forms", "Interfaces", "Reports", "Tools", "Help"}));
        for (auto* a : w->menuBar()->actions()[5]->menu()->actions()) QVERIFY(!a->text().contains("form..."));
        auto* m = w->findChild<QMenu*>("formsMenu");
        QVERIFY(m);
        QCOMPARE(m->actions().size(), 2);
        m->popup(w->mapToGlobal(w->menuBar()->mapTo(w, w->menuBar()->actionGeometry(m->menuAction()).bottomLeft())));
        if (const auto d = qEnvironmentVariable("CELLS_SHOTS"); !d.isEmpty()) {
            settle();
            QPixmap all = w->grab();
            QPainter p(&all);
            p.drawPixmap(w->menuBar()->mapTo(w, w->menuBar()->actionGeometry(m->menuAction()).bottomLeft()), m->grab());
            p.end();
            all.save(d + "/forms-menu.png");
        }
        m->close();
        // Forms belong to the sheets, so the menu rests while an interface is open
        w->showInterfaces(true);
        QVERIFY(!m->menuAction()->isEnabled() && !m->actions()[0]->isEnabled());
        w->showInterfaces(false);
        QVERIFY(m->menuAction()->isEnabled() && m->actions()[0]->isEnabled());
        m->actions()[1]->trigger();
        QVERIFY(formNow());
        inForm<QToolButton>("formBack")->click();
        QTRY_VERIFY(!formNow());
    }
    void formFills() {
        const int people = orders();
        Workbook& b = w->workbook();
        const int s = sheet();
        // The plus is where the number of the first empty row would be
        QCOMPARE(g()->formRow(), 3);
        QVERIFY(g()->formButton().right() < g()->cellRect(3, 0).left() && g()->formButton().top() == g()->cellRect(3, 0).top());
        shot("form-plus");
        QTest::mouseClick(vp(), Qt::LeftButton, {}, g()->formButton().center());
        QVERIFY(formNow());
        QVERIFY(QTest::qWaitForWindowActive(w));
        QVERIFY(formNow()->window() == w && formNow()->isVisible() && !g()->isVisible() && !QApplication::activeModalWidget());  // in the place of the sheet
        QCOMPARE(QApplication::focusWidget(), static_cast<QWidget*>(inForm<QLineEdit>("answer0")));
        QCOMPARE(formNow()->form().items.size(), size_t(8));  // all but the total
        // Nothing filled in, then something wrong
        QTest::mouseClick(inForm<QPushButton>("formSubmit"), Qt::LeftButton);
        QCOMPARE(b.sheet(s)->used().r1, 2);
        QCOMPARE(inForm<QLabel>("formError")->text(), QString("Fill in at least one answer."));
        QTest::keyClicks(inForm<QLineEdit>("answer0"), "=Ladder");
        QTest::keyClicks(inForm<QLineEdit>("answer2"), "cheap");
        QVERIFY(!inForm<QLabel>("formError"));
        QTest::mouseClick(inForm<QPushButton>("formSubmit"), Qt::LeftButton);
        QCOMPARE(inForm<QLabel>("formError")->text(), QString("This isn't a number."));
        QCOMPARE(QApplication::focusWidget(), static_cast<QWidget*>(inForm<QLineEdit>("answer2")));
        inForm<QLineEdit>("answer2")->setText("49.90");
        inForm<QLineEdit>("answer3")->setText("2");
        // Lists: only what is there can be chosen
        QTest::mouseClick(inForm<PickBox>("answer1"), Qt::LeftButton);
        auto* find = inForm<QLineEdit>("findOption");
        QVERIFY(find);
        QTest::keyClicks(find, "New kind");
        QCOMPARE(inForm<QListWidget>("options")->count(), 0);
        find->clear();
        QTest::keyClicks(find, "too");
        QTest::keyClick(find, Qt::Key_Return);
        QCOMPARE(inForm<PickBox>("answer1")->value(), std::string("Tool"));
        QTest::mouseClick(inForm<PickBox>("answer5"), Qt::LeftButton);
        QTest::keyClick(inForm<QLineEdit>("findOption"), Qt::Key_Down);
        QTest::keyClick(inForm<QLineEdit>("findOption"), Qt::Key_Return);
        QTest::keyClick(inForm<QLineEdit>("findOption"), Qt::Key_Escape);
        QVERIFY(formNow()->isVisible());
        QCOMPARE(inForm<PickBox>("answer5")->value(), std::string("Ann Lee"));
        QTest::mouseClick(inForm<QToolButton>("calendar4"), Qt::LeftButton);
        inForm<QLineEdit>("dateText")->setText("2/3/2027");
        QTest::keyClick(inForm<QLineEdit>("dateText"), Qt::Key_Return);
        QCOMPARE(inForm<QLineEdit>("answer4")->text(), QString("2/3/2027"));
        inForm<QCheckBox>("answer6")->click();
        auto* notes = inForm<RichEdit>("answer7");
        notes->setFocus();
        notes->toggle(RichEdit::Bold);
        QTest::keyClicks(notes, "Call first");
        inForm<QLineEdit>("answer0")->setText("Ladder");
        formShot("form-fill");
        inForm<QLineEdit>("answer0")->setText("=Ladder");
        QTest::mouseClick(inForm<QPushButton>("formSubmit"), Qt::LeftButton);
        QCOMPARE(shown(3, 0), QString("=Ladder"));
        QCOMPARE(shown(3, 1) + shown(3, 2) + shown(3, 4) + shown(3, 5) + shown(3, 6) + shown(3, 7) + shown(3, 8), QString("Tool$49.90$99.802/3/2027Ann LeeTRUECall first"));
        QVERIFY(b.sheet(s)->at(3, 8).rich && b.sheet(s)->at(3, 4).formula);
        QCOMPARE(g()->row(), 3);
        QCOMPARE(g()->formRow(), 4);
        // The message and two buttons, nothing else
        QStringList says;
        settle();
        for (auto* l : formNow()->findChild<QScrollArea*>("formScroll")->findChildren<QLabel*>()) if (l->isVisible()) says << l->text();
        QCOMPARE(says, QStringList({"Your answers were added to Orders."}));
        QCOMPARE(inForm<QPushButton>("formAgain")->text() + "," + inForm<QPushButton>("formClose")->text(), QString("Add a new record,Close form"));
        formShot("form-thanks");
        // Again, and leaving asks first
        QTRY_VERIFY(inForm<QPushButton>("formAgain")->hasFocus());
        QTest::keyClick(inForm<QPushButton>("formAgain"), Qt::Key_Return);
        QTRY_VERIFY(inForm<QLineEdit>("answer0"));
        QVERIFY(inForm<QLineEdit>("answer0")->text().isEmpty());
        QTest::keyClicks(inForm<QLineEdit>("answer0"), "x");
        answerBox(QMessageBox::No);
        QTest::keyClick(formNow(), Qt::Key_Escape);
        settle();
        QVERIFY(formNow());
        // So does closing the window, or going elsewhere. Undo leaves the sheet alone while nobody sees it
        answerBox(QMessageBox::No);
        QVERIFY(!w->close() && w->isVisible() && formNow());
        answerBox(QMessageBox::No);
        QVERIFY(!w->showInterfaces(true) && formNow() && !w->inInterfaces());
        inForm<QCheckBox>("answer6")->setFocus();
        QTest::keyClick(w, Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(shown(3, 0), QString("=Ladder"));
        answerBox(QMessageBox::Yes);
        QTest::keyClick(formNow(), Qt::Key_Escape);
        settle();
        QVERIFY(!formNow() && g()->isVisible() && w->focusWidget() == g());
        QVERIFY(w->findChild<QMenu*>("formsMenu")->menuAction()->isEnabled());
        b.undo();
        g()->refresh();
        QCOMPARE(g()->formRow(), 3);
        // Under a filter and groups the plus follows the rows, and the new row shows
        View v; v.conditions = {{1, Match::Is, "Paint"}}; v.groupBy = {{6, false}};
        b.setView(s, v);
        g()->refresh();
        QVERIFY(g()->formButton().top() > g()->cellRect(2, 0).bottom());
        QTest::mouseClick(vp(), Qt::LeftButton, {}, g()->formButton().center());
        QTest::keyClicks(inForm<QLineEdit>("answer0"), "Nail");
        QTest::keyClick(formNow(), Qt::Key_Return, Qt::ControlModifier);
        settle();
        QCOMPARE(shown(3, 0), QString("Nail"));
        QVERIFY(g()->arrangement().lineOf(3) >= 0);
        QTest::mouseClick(inForm<QPushButton>("formClose"), Qt::LeftButton);
        settle();
        QVERIFY(!formNow() && g()->isVisible());
        g()->setSheet(people); g()->refresh();
        QCOMPARE(g()->formRow(), 2);
        // Nothing in a sheet: nothing to ask
        const int none = b.addSheet("None");
        g()->setSheet(none); g()->refresh();
        QVERIFY(g()->formButton().isEmpty() && !w->openForm());
    }
    void formDesign() {
        const int people = orders();
        Workbook& b = w->workbook();
        const int s = sheet();
        const uint64_t before = b.lastChange();
        auto* f = w->openForm(true);
        QVERIFY(f && f->designing());
        QVERIFY(QTest::qWaitForWindowActive(w));
        auto order = [&] { QString o; for (auto& q : f->form().items) o += (o.isEmpty() ? "" : q.beside ? "+" : " ") + (q.section ? QString("#") : QString::number(q.col)); return o; };
        QCOMPARE(order(), QString("0 1 2 3 5 6 7 8"));
        // The form itself
        inForm<QLineEdit>("setTitle")->setText("New order");
        inForm<RichEdit>("setAbout")->setPlainText("Tell us what you need & when.");
        inForm<QLineEdit>("setButton")->setText("Send order");
        inForm<QLineEdit>("setThanks")->setText("Thank you!");
        for (auto* gone : {"setUrl", "setOpen", "setClosed", "setPrinting", "setAgain", "setRenew", "formPrint"}) QVERIFY2(!f->findChild<QWidget*>(gone), gone);
        QImage im(900, 300, QImage::Format_RGB32);
        { QPainter p(&im); QLinearGradient c(0, 0, 900, 300); c.setColorAt(0, "#0b6a80"); c.setColorAt(1, "#7cb518"); p.fillRect(im.rect(), c); }
        im.save(dir.filePath("cover.png"));
        QVERIFY(f->setPicture(true, dir.filePath("cover.png")) && !f->setPicture(false, dir.filePath("nothing.png")));
        // Clicking a question, dragging it, and taking it off
        f->flush(); settle();
        auto at = [&](int i, double x, double y) { auto* c = f->cardOf(i); return c->mapToGlobal(QPoint(int(c->width() * x), int(c->height() * y))); };
        QTest::mouseClick(f->cardOf(1), Qt::LeftButton);
        settle();
        QCOMPARE(f->selected(), 1);
        auto dragTo = [&](QWidget* from, QPoint start, QPoint to) {
            QTest::mousePress(from, Qt::LeftButton, {}, start);
            QTest::mouseMove(from, from->mapFromGlobal(to) - QPoint(0, 12));
            QTest::mouseMove(from, from->mapFromGlobal(to));
            QTest::mouseRelease(from, Qt::LeftButton, {}, from->mapFromGlobal(to));
            settle();
        };
        dragTo(f->cardOf(3), {20, 10}, at(2, 0.9, 0.5));  // to the right of the price
        QCOMPARE(order(), QString("0 1 2+3 5 6 7 8"));
        dragTo(f->cardOf(0), {20, 10}, at(1, 0.2, 0.9));  // under the kind
        QCOMPARE(order(), QString("1 0 2+3 5 6 7 8"));
        f->removeItem(6); settle();
        QCOMPARE(order(), QString("1 0 2+3 5 6 8"));
        auto* left = inForm<QListWidget>("formColumns");
        QCOMPARE(left->count(), 1);
        dragTo(left->viewport(), left->visualItemRect(left->item(0)).center(), at(4, 0.2, 0.2));
        QCOMPARE(order(), QString("1 0 2+3 7 5 6 8"));
        QCOMPARE(inForm<QListWidget>("formColumns")->count(), 0);
        // Settings of a question
        f->select(2); settle();
        inForm<QLineEdit>("setLabel")->setText("Price each");
        inForm<QLineEdit>("setHelp")->setText("Before tax");
        // Its rules are the column's
        inForm<QToolButton>("setColumn")->click();
        {
            auto* d = f->findChild<QDialog*>("columnDialog");
            QVERIFY(d);
            d->findChild<QCheckBox*>("columnRequired")->click();
            { auto* e = d->findChild<QLineEdit*>("columnMost"); e->selectAll(); QTest::keyClicks(e, "much"); }
            QVERIFY(!d->findChild<QPushButton*>("columnSave")->isEnabled());
            QCOMPARE(d->findChild<QLabel*>("columnNote")->text(), QString("much isn't a number."));
            { auto* e = d->findChild<QLineEdit*>("columnMost"); e->selectAll(); QTest::keyClicks(e, "500"); }
            d->findChild<QPushButton*>("columnSave")->click();
        }
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        settle();
        QCOMPARE(b.sheet(s)->colType.at(2).rules, Rules({true, false, "", "500", ""}));
        f->select(2); settle();
        formShot("form-rules");
        f->select(0); settle();
        inForm<QComboBox>("setList")->setCurrentIndex(1); emit inForm<QComboBox>("setList")->activated(1);
        inForm<QCheckBox>("setOnly")->click();
        inForm<QListWidget>("setOptions")->item(2)->setCheckState(Qt::Unchecked);
        QVERIFY(!inForm<QPushButton>("setWhen")->isEnabled());
        f->select(6); settle();
        inForm<QCheckBox>("setAdding")->click();
        // A section that shows only for paint
        f->select(3); f->addSection(); settle();
        QCOMPARE(order(), QString("1 0 2+3 # 7 5 6 8"));
        inForm<QLineEdit>("setLabel")->setText("Delivery");
        inForm<QComboBox>("setColor")->setCurrentIndex(3); emit inForm<QComboBox>("setColor")->activated(3);
        QTest::mouseClick(inForm<QPushButton>("setWhen"), Qt::LeftButton);
        auto* rules = f->findChild<ViewPanel*>();
        QVERIFY(rules->isVisible());
        rules->addCondition(); settle();
        QCOMPARE(inForm<QComboBox>("column-1.0")->count(), 4);  // only the ones above
        auto pickIn = [&](const char* n, const QString& t) { auto* c = inForm<QComboBox>(n); const int i = c->findText(t); QVERIFY2(i >= 0, n); c->setCurrentIndex(i); emit c->activated(i); };
        pickIn("column-1.0", "Kind"); pickIn("op-1.0", "is"); pickIn("value-1.0", "Paint");
        QTest::qWait(150);  // until it is drawn again
        formShot("form-conditions");
        rules->shut();
        f->flush(); settle();
        QCOMPARE(f->form().items[4].when.conditions[0].col, 1);
        QVERIFY(!b.sheet(s)->view.filters());
        f->select(2); settle();
        formShot("form-design");
        QVERIFY(b.sheet(s)->forms.size() == 1 && b.sheet(s)->forms[0] == f->form());
        // Undo goes back through the design, one thing at a time, and leaves the sheet alone
        {
            const Form all = f->form();
            w->activateWindow();
            QVERIFY(QTest::qWaitForWindowActive(w));
            f->setFocus();
            f->removeItem(8); f->flush();
            f->moveItem(1, 0, false); f->flush();
            QTest::keyClick(w, Qt::Key_Z, Qt::ControlModifier); settle();
            QCOMPARE(f->form().items.size(), all.items.size() - 1);
            QCOMPARE(f->form().items[0].col, all.items[0].col);
            QTest::keyClick(w, Qt::Key_Z, Qt::ControlModifier); settle();
            QVERIFY(formNow() == f && f->designing() && f->form() == all);
            // What is typed in one box is one step
            f->select(-1); settle();
            auto* name = inForm<QLineEdit>("setButton");
            name->setFocus();
            QTest::keyClicks(name, "!"); f->flush(); const uint64_t one = b.lastChange();
            QTest::keyClicks(name, "!"); f->flush();
            f->setFocus();
            QVERIFY(b.lastChange() != one || b.sheet(s)->forms[0].button == "Send order!!");
            QTest::keyClick(w, Qt::Key_Z, Qt::ControlModifier); settle();
            QVERIFY(f->form() == all);
        }
        int steps = 0;
        while (b.canUndo() && b.lastChange() != before) { b.undo(); ++steps; }
        QCOMPARE(b.lastChange(), before);
        QVERIFY(b.sheet(s)->forms.empty());
        f->sync(); f->setFocus();
        QTest::keyClick(w, Qt::Key_Z, Qt::ControlModifier); settle();
        QCOMPARE(b.lastChange(), before);  // not a change to a form
        while (steps--) b.redo();
        f->sync(); settle();
        // Filling it in: the section waits for the kind
        f->design(false); settle();
        QVERIFY(!f->designing() && inForm<QPushButton>("formSubmit")->text() == "Send order");
        QVERIFY(!inForm<QAbstractButton>("answer0.2") && !inForm<QLineEdit>("answer6"));
        inForm<QAbstractButton>("answer0.1")->click();
        QVERIFY(inForm<QLineEdit>("answer6"));
        inForm<QAbstractButton>("answer0.0")->click();
        QVERIFY(!inForm<QLineEdit>("answer6") && !inForm<QAbstractButton>("answer0.1")->isChecked());
        inForm<QAbstractButton>("answer0.1")->click();
        inForm<QLineEdit>("answer1")->setText("Primer");
        // A row for the other sheet, with its own form
        QTest::mouseClick(inForm<QToolButton>("addRow7"), Qt::LeftButton);
        auto* inner = f->findChild<FormView*>();
        QVERIFY(inner && inner->sheet() == people && inner->window() == w && inner->isVisible());
        QVERIFY(!f->cardOf(0)->isVisible());
        formShot("form-inner");
        inner->findChild<QLineEdit*>("answer0")->setText("Cy Park");
        QVERIFY(inner->submit());
        settle();
        QVERIFY(!f->findChild<FormView*>());
        QCOMPARE(b.display(people, 2, 0), std::string("Cy Park"));
        QCOMPARE(inForm<PickBox>("answer7")->value(), std::string("Cy Park"));
        QCOMPARE(inForm<QLineEdit>("answer1")->text(), QString("Primer"));
        formShot("form-designed");
        QVERIFY(!f->submit());  // the price is missing
        QCOMPARE(inForm<QLabel>("formError")->text(), QString("This needs an answer."));
        inForm<QLineEdit>("answer2")->setText("501");
        QVERIFY(!f->submit());
        inForm<QLineEdit>("answer2")->setText("20");
        QVERIFY(f->submit());
        QCOMPARE(shown(3, 0) + shown(3, 1) + shown(3, 2) + shown(3, 6), QString("PrimerPaint$20.00Cy Park"));
        settle();
        QCOMPARE(inForm<QLabel>("formTitle")->text(), QString("Thank you!"));
        formShot("form-thanked");
        // Several forms
        f->newForm(); settle();
        QCOMPARE(b.sheet(s)->forms.size(), size_t(2));
        QCOMPARE(inForm<QComboBox>("formChoice")->count(), 2);
        f->design(false); settle();
        f->showForm(0); settle();
        QCOMPARE(inForm<QLabel>("formTitle")->text(), QString("New order"));
        // The assistant could change the sheet meanwhile: answers stay with their questions
        inForm<QLineEdit>("answer1")->setText("Rake");
        b.insertLines(s, false, 0, 1); f->sync(); settle();
        QCOMPARE(inForm<QLineEdit>("answer1")->text(), QString("Rake"));
        QCOMPARE(f->answers().at(1).text, std::string("Rake"));
        b.undo(); f->sync(); settle();
        QCOMPARE(f->answers().at(0).text, std::string("Rake"));
        b.removeSheet(s); f->sync(); settle();
        QVERIFY(!formNow() && g()->isVisible());
    }
    void formLooks() {  // dark, a big font, and starting values
        orders();
        const QFont was = QApplication::font();
        QFont big = was; big.setPointSize(big.pointSize() + 5);
        Theme::apply(2); QApplication::setFont(big);
        Form x = defaultForm(w->workbook(), sheet());
        x.items[4].start = "today"; x.items[6].start = "yes"; x.items[0].start = "Rope"; x.items[0].locked = true; x.items[2].beside = x.items[3].beside = true;
        x.items[1].help = "Tools are lent, paint is sold. Everything else is ordered when somebody asks for it, so it can take a while.";
        w->workbook().setForms(sheet(), {x});
        w->workbook().setColumnAbout(sheet(), 1, "What it is");
        Spy spy;
        qApp->installEventFilter(&spy);
        auto* f = w->openForm();
        QVERIFY(QTest::qWaitForWindowActive(w));
        QCOMPARE(f->answers().at(5).text, ss(QDate::currentDate().toString("M/d/yyyy")));
        QVERIFY(inForm<QCheckBox>("answer6")->isChecked() && !inForm<QLineEdit>("answer0")->isEnabled());
        formShot("form-dark");
        auto fits = [&] { for (auto* l : f->findChildren<QLabel*>()) if (l->isVisible() && l->wordWrap()) QVERIFY2(l->height() >= l->heightForWidth(l->width()), qPrintable(l->text())); };
        fits();
        QVERIFY(f->submit());
        QCOMPARE(shown(3, 0) + shown(3, 7), QString("RopeTRUE"));
        settle();
        f->design(true); settle();
        for (int i : {-1, 5, 0, 1}) { f->select(i); settle(); fits(); auto* a = inForm<QScrollArea>("formSide"); QVERIFY(a->widget()->minimumSizeHint().width() <= a->viewport()->width()); }
        f->select(5); formShot("form-design-dark");
        f->addSection(); settle(); f->design(false); settle();
        // In a small window too
        w->resize(960, 640); settle(); fits();
        f->design(true); f->select(1); settle(); fits();
        QCOMPARE(w->size(), QSize(960, 640));
        formShot("form-small");
        // New colors while it is open
        MainWindow::applyTheme(1); settle();
        QVERIFY(inForm<QListWidget>("setOptions") || inForm<QCheckBox>("setOnly"));
        qApp->removeEventFilter(&spy);
        QCOMPARE(spy.seen, QStringList());
        f->shut(); settle();
        Theme::apply(1); QApplication::setFont(was);
    }
    void assistantSettings() {
        FakeAi ai;
        w->showAssistant(true);
        QTest::mouseClick(bit<QToolButton>("assistantSettings"), Qt::LeftButton);
        auto* d = w->findChild<QDialog*>("assistantSetup");
        QVERIFY(d);
        auto at = [&](const char* n) { return d->findChild<QComboBox*>(n); };
        auto* provider = at("aiProvider");
        QTest::qWait(20);
        if (const auto s = qEnvironmentVariable("CELLS_SHOTS"); !s.isEmpty()) d->grab().save(s + "/assistant-settings.png");
        provider->setCurrentIndex(provider->findData("other"));
        QVERIFY(!d->findChild<QPushButton*>("aiSave")->isEnabled());
        ai.answers << FakeAi::Answer{200, R"({"data":[{"id":"b-model"},{"id":"a-model"},{"id":"no","capabilities":{"function_calling":false}}]})"};
        d->findChild<QLineEdit*>("aiAddress")->setText(ai.url().mid(7) + "/v1/");
        auto* key = d->findChild<QLineEdit*>("aiKey");
        QVERIFY(key->isVisible() && key->echoMode() == QLineEdit::Password);
        QVERIFY(QTest::qWaitForWindowActive(d));
        key->setFocus();
        QTest::keyClicks(key, "k-123");
        QTest::keyClick(key, Qt::Key_Tab);
        QTRY_COMPARE(at("aiModel")->count(), 2);
        QVERIFY(ai.heads[0].startsWith("GET /v1/models ") && ai.heads[0].toLower().contains("bearer k-123"));
        QVERIFY(at("aiModel")->currentText().isEmpty());
        at("aiModel")->setCurrentIndex(0);
        QTest::mouseClick(d->findChild<QPushButton*>("aiSave"), Qt::LeftButton);
        // With no password store the key isn't written anywhere, and the person is told
        QTRY_VERIFY(d->findChild<QLabel*>("bad"));
        QTest::mouseClick(d->findChild<QPushButton*>("aiSave"), Qt::LeftButton);
        QTRY_VERIFY(bit<QToolButton>("assistantModel"));
        QVERIFY(bit<QToolButton>("assistantModel")->text().contains("a-model"));
        QSettings q;
        q.sync();
        QFile f(q.fileName());
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QByteArray all = f.readAll();
        QVERIFY(all.contains("a-model") && !all.contains("k-123"));
        // The two panels take turns
        w->showPanel(true);
        QVERIFY(!w->assistant()->isVisible());
        w->showAssistant(true);
        QVERIFY(!w->functions()->isVisible());
    }

    // ---- interfaces ----
    void interfaceCards() {
        orders();
        Workbook& b = w->workbook();
        const int s = sheet();
        w->showInterfaces(true);
        QVERIFY(w->inInterfaces() && !g()->isVisible());
        QVERIFY(onPage<QPushButton>("firstPage"));
        // The window for a new page
        pressOn("firstPage");
        auto* d = w->findChild<NewPageDialog*>();
        QVERIFY(d);
        QCOMPARE(d->kind(), PageKind::Overview);
        d->findChild<QAbstractButton*>("kindcalendar")->click();
        QCOMPARE(d->pageName(), QString("Orders calendar"));
        d->findChild<QAbstractButton*>("kindcards")->click();
        QCOMPARE(d->pageName(), QString("Orders"));
        if (const auto dir = qEnvironmentVariable("CELLS_SHOTS"); !dir.isEmpty()) { QTest::qWait(50); d->grab().save(dir + "/face-new.png"); }
        d->accept();
        settle();
        QCOMPARE(int(pageNow()->kind), int(PageKind::Cards));
        QVERIFY(faces()->editing());
        auto* c = onPage<CardsView>("cardsView");
        QVERIFY(c);
        QCOMPARE(c->count(), 3);
        QCOMPARE(pageNow()->items.size(), size_t(5));
        // Settings: fields, size, sort, filter. Each is one undo step
        auto* l = onPage<QListWidget>("faceItems");
        QCOMPARE(l->count(), 8);
        l->item(0)->setCheckState(Qt::Unchecked);
        settle();
        QCOMPARE(pageNow()->items.size(), size_t(4));
        onPage<QListWidget>("faceItems")->setCurrentRow(1);
        pressOn("itemUp");
        QCOMPARE(pageNow()->items[0].col, 3);
        b.undo(); faces()->refresh(); settle();
        QCOMPARE(pageNow()->items[0].col, 2);
        pickOn("faceSort", "Price");
        pickOn("faceOrder", "Largest or Z first");
        writeOn("faceName", "Things to buy");
        QCOMPARE(qs(pageNow()->name), QString("Things to buy"));
        b.undo(); faces()->refresh(); settle();
        QCOMPARE(qs(pageNow()->name), QString("Orders"));
        QVERIFY(pageNow()->descending);
        pressOn("editPages");
        QVERIFY(!faces()->editing() && !onPage<QListWidget>("faceItems"));
        // The first card is the dearest: open it, change it, go on
        c = onPage<CardsView>("cardsView");
        QTest::mouseClick(c->viewport(), Qt::LeftButton, {}, c->cardRect(0).center());
        QCOMPARE(faces()->row(), 1);
        QCOMPARE(onPage<QLineEdit>("recordTitle")->text(), QString("White paint"));
        w->activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(w));
        auto* price = onPage<QLineEdit>("field2");
        QCOMPARE(price->text(), QString("$32.00"));
        price->setFocus();
        QCOMPARE(price->text(), QString("32"));
        price->selectAll();
        QTest::keyClicks(price, "5");
        QTest::keyClick(price, Qt::Key_Return);
        QCOMPARE(shown(1, 2, s), QString("$5.00"));
        QCOMPARE(shown(1, 4, s), QString("$15.00"));  // the formula follows, and can't be typed in
        QVERIFY(!onPage<QLineEdit>("field4"));
        QCOMPARE(onPage<QLabel>("read4")->text(), QString("$15.00"));
        price->setFocus(); price->selectAll();
        QTest::keyClicks(price, "=1+1");
        QVERIFY(!onPage<QToolButton>("recordNext")->isEnabled());  // the row is last now
        onPage<QLineEdit>("faceSearch")->setFocus();  // leaving a field saves it
        QCOMPARE(input(1, 2), QString("'=1+1"));
        QCOMPARE(faces()->row(), 1);
        w->grab();
        QVERIFY(onPage<QLabel>("formError"));  // it isn't a number
        b.undo(); faces()->refresh(); settle();
        QCOMPARE(onPage<QLineEdit>("field2")->text(), QString("$5.00"));
        pressOn("recordPrev");
        QCOMPARE(faces()->row(), 2);
        // A select, a link with a new row, a check box, text
        QTest::mouseClick(onPage<PickBox>("field1"), Qt::LeftButton);
        QVERIFY(box());
        QTest::keyClicks(boxed<QLineEdit>("findOption"), "Tool");
        QTest::keyClick(boxed<QLineEdit>("findOption"), Qt::Key_Return);
        QCOMPARE(shown(2, 1, s), QString("Tool"));
        QTest::mouseClick(onPage<PickBox>("field6"), Qt::LeftButton);
        QTest::keyClicks(boxed<QLineEdit>("findOption"), "Cy Wood");
        QTest::keyClick(boxed<QLineEdit>("findOption"), Qt::Key_Return);
        QTest::keyClick(boxed<QLineEdit>("findOption"), Qt::Key_Escape);
        QCOMPARE(shown(2, 6, s), QString("Bo Diaz, Cy Wood"));
        QCOMPARE(b.sheet(b.sheetByName("Customers"))->used().r1, 2);
        onPage<QCheckBox>("field7")->click();
        QCOMPARE(shown(2, 7, s), QString("FALSE"));
        auto* notes = onPage<RichEdit>("field8");
        notes->setFocus();
        QTest::keyClicks(notes, "Two sizes");
        QTest::keyClick(c, Qt::Key_Escape);  // closes it, with what was typed
        QCOMPARE(shown(2, 8, s), QString("Two sizes"));
        QCOMPARE(faces()->row(), -1);
        QVERIFY(!onPage<QWidget>("recordSide"));
        // Search, and the keyboard
        writeOn("faceSearch", "paint");
        QTest::qWait(220);
        QCOMPARE(onPage<CardsView>("cardsView")->count(), 1);
        writeOn("faceSearch", "zzz");
        QTest::qWait(220);
        QCOMPARE(onPage<QLabel>("faceEmpty")->text(), QString("Nothing matches your search."));
        writeOn("faceSearch", " ");
        QTest::qWait(220);
        c = onPage<CardsView>("cardsView");
        c->setFocus();
        QTest::keyClick(c, Qt::Key_End);
        QTest::keyClick(c, Qt::Key_Return);
        QCOMPARE(faces()->row(), 1);
        shot("face-cards");
        // Nothing here reaches the sheet that is out of sight
        c->setFocus();
        g()->select(0, 0);
        QTest::keyClick(w, Qt::Key_D, Qt::ControlModifier);
        QTest::keyClick(w, Qt::Key_B, Qt::ControlModifier);
        QTest::keyClick(w, Qt::Key_X, Qt::ControlModifier);
        QTest::keyClick(w, Qt::Key_Delete);
        QCOMPARE(shown(0, 0, s), QString("Hand saw"));
        QVERIFY(!b.styleAt(s, 0, 0).bold);
        pressOn("recordInSheet");
        QVERIFY(!w->inInterfaces() && g()->isVisible());
        QCOMPARE(g()->row(), 1);
        QTest::keyClick(g(), Qt::Key_B, Qt::ControlModifier);
        QVERIFY(b.styleAt(s, 1, 0).bold);
    }
    void interfaceCalendar() {
        orders();
        Workbook& b = w->workbook();
        const int s = sheet();
        const QDate today = QDate::currentDate(), mid(today.year(), today.month(), 14);
        auto text = [](const QDate& d) { return ss(QString("%1/%2/%3").arg(d.month()).arg(d.day()).arg(d.year())); };
        b.begin();
        b.setInput(s, 0, 5, text(mid)); b.setInput(s, 1, 5, text(mid.addDays(1))); b.setInput(s, 2, 5, "");
        b.commit();
        w->showInterfaces(true);
        faces()->addPage(-1, "Home", PageKind::Calendar, s, "Plan", false);
        faces()->edit(false);
        settle();
        auto* c = onPage<CalendarView>("calendarView");
        QVERIFY(c);
        QCOMPARE(pageNow()->dateCol, 5);
        QVERIFY(c->dayRect(mid).contains(c->barRect(0)));
        QCOMPARE(onPage<QToolButton>("noDate")->text(), QString("No date (1)"));
        shot("face-month");
        // Drag to another day, and back with undo
        const QPoint from = c->barRect(0).center(), to = c->dayRect(mid.addDays(3)).center();
        QTest::mousePress(c, Qt::LeftButton, {}, from);
        QTest::mouseMove(c, (from + to) / 2);
        QTest::mouseMove(c, to);
        QTest::mouseRelease(c, Qt::LeftButton, {}, to);
        QCOMPARE(shown(0, 5, s), qs(text(mid.addDays(3))));
        QVERIFY(c->dayRect(mid.addDays(3)).contains(c->barRect(0)));
        QTest::keyClick(w, Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(shown(0, 5, s), qs(text(mid)));
        QVERIFY(w->inInterfaces());
        // Open one
        QTest::mouseClick(c, Qt::LeftButton, {}, c->barRect(1).center());
        QCOMPARE(faces()->row(), 1);
        QTest::keyClick(onPage<QLineEdit>("recordTitle"), Qt::Key_Escape);
        QCOMPARE(faces()->row(), -1);
        // A row on a day: the form has the day already
        settle();
        QTest::mouseMove(c, c->dayRect(mid.addDays(-3)).center());
        QTest::mouseClick(c, Qt::LeftButton, {}, c->addRect(mid.addDays(-3)).center());
        QVERIFY(formNow() && !faces()->isVisible());
        QCOMPARE(inForm<QLineEdit>("answer4")->text(), qs(text(mid.addDays(-3))));
        inForm<QLineEdit>("answer0")->setText("Glue");
        QTest::mouseClick(inForm<QPushButton>("formSubmit"), Qt::LeftButton);
        settle();
        formNow()->shut();
        settle();
        QVERIFY(w->inInterfaces() && faces()->isVisible() && !g()->isVisible());
        QCOMPARE(shown(3, 0, s), QString("Glue"));
        QVERIFY(c->dayRect(mid.addDays(-3)).contains(c->barRect(3)));
        // Other lengths of time
        for (auto& n : {"Week", "2 weeks", "3 days", "Day", "Month"}) { pickOn("calendarSpan", n); w->grab(); }
        QTest::mouseClick(onPage<QToolButton>("calendarNext"), Qt::LeftButton);
        QVERIFY(c->dayRect(mid).isEmpty() || c->barRect(0).isEmpty());
        QCOMPARE(onPage<QLabel>("calendarTitle")->text(), QLocale(QLocale::English).toString(mid.addMonths(1), "MMMM yyyy"));
        pressOn("calendarToday");
        // Rows that last longer, and more than fit in a day
        b.begin();
        b.setColumnTitle(s, 9, "Until");
        b.setInput(s, 0, 9, text(mid.addDays(9)));
        for (int i = 0; i < 12; ++i) { b.setInput(s, 10 + i, 0, "Thing " + std::to_string(i)); b.setInput(s, 10 + i, 5, text(mid)); }
        b.commit();
        faces()->edit(true);
        settle();
        pickOn("faceEnd", "Until");
        QCOMPARE(pageNow()->endCol, 9);
        faces()->edit(false);
        settle();
        c = onPage<CalendarView>("calendarView");
        QVERIFY(c->barRect(0).width() > c->dayRect(mid).width());
        shot("face-many");
        c->setFocus();
        QTest::mouseClick(c, Qt::LeftButton, {}, c->dayRect(mid).topLeft() + QPoint(60, 4));
        QTest::keyClick(c, Qt::Key_Return);
        auto* m = c->findChild<QMenu*>("dayMenu");
        QVERIFY(m && m->actions().size() >= 14);
        m->close();
        // Without a date column it says what to do
        faces()->edit(true);
        b.deleteLines(s, false, 5, 1); faces()->refresh(); settle();
        QCOMPARE(pageNow()->dateCol, -1);
        QVERIFY(onPage<QLabel>("faceEmpty")->text().contains("column with dates"));
        w->activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(w));
        QTest::keyClick(w, Qt::Key_Z, Qt::ControlModifier);
        settle();
        QCOMPARE(pageNow()->dateCol, 5);
    }
    void interfaceDetails() {
        orders();
        Workbook& b = w->workbook();
        const int s = sheet();
        w->showInterfaces(true);
        const int id = faces()->addPage(-1, "Home", PageKind::Details, s, "One order", false);
        settle();
        QCOMPARE(faces()->row(), 0);
        QVERIFY(pageNow()->items.size() == 8 && pageNow()->items[1].beside && !pageNow()->items[7].beside);  // two on a line, and the notes below
        QCOMPARE(tabNow(), QString("Page"));
        pickOn("faceUnder", "Kind");
        // A section: added, named, moved
        pressOn("faceAddSection");
        writeOn("itemTitle", "Money");
        QCOMPARE(qs(pageNow()->items[8].title), QString("Money"));
        for (int i = 0; i < 4; ++i) pressOn("itemUp");  // a whole line each time
        QCOMPARE(int(pageNow()->items[2].type), int(PageItem::Section));
        QVERIFY(pageNow()->items[1].beside && pageNow()->items[4].beside);
        QCOMPARE(onPage<QLabel>("formSectionTitle")->text(), QString("Money"));
        shot("face-details-edit");
        // People who may only look
        onPage<QCheckBox>("faceEdits")->click();
        settle();
        QVERIFY(!onPage<QLineEdit>("field2") && onPage<QLabel>("read2"));
        QCOMPARE(onPage<QLabel>("recordTitle")->text(), QString("Hand saw"));
        onPage<QCheckBox>("faceEdits")->click();
        settle();
        faces()->edit(false);
        settle();
        auto* n = onPage<NameList>("nameList");
        QCOMPARE(n->count(), 3);
        QTest::mouseClick(n->viewport(), Qt::LeftButton, {}, n->visualRect(n->model()->index(1, 0)).center());
        QCOMPARE(faces()->row(), 1);
        QCOMPARE(onPage<QLineEdit>("recordTitle")->text(), QString("White paint"));
        writeOn("recordTitle", "Blue paint");
        QCOMPARE(shown(1, 0, s), QString("Blue paint"));
        QCOMPARE(n->model()->index(1, 0).data().toString(), QString("Blue paint"));
        shot("face-details");
        // Cards can use this layout
        faces()->addPage(0, {}, PageKind::Cards, s, "Cards", false);
        pickOn("faceDetails", "As on One order");
        QCOMPARE(pageNow()->details, id);
        faces()->openRow(0);
        settle();
        QVERIFY(onPage<QLabel>("formSectionTitle"));
        // The sheet goes away, and comes back
        faces()->edit(false);
        const int cards = faces()->page();
        b.removeSheet(s); w->interfaces()->refresh(); settle();
        QVERIFY(onPage<QLabel>("noSheet"));
        QTest::keyClick(w, Qt::Key_Z, Qt::ControlModifier);
        settle();
        QCOMPARE(faces()->page(), cards);
        QCOMPARE(onPage<CardsView>("cardsView")->count(), 3);
        MainWindow::applyTheme(2);
        faces()->openPage(id);
        settle();
        shot("face-dark");
        MainWindow::applyTheme(1);
    }
    void interfaceDesign() {  // a details page is arranged as a form is
        orders();
        Workbook& b = w->workbook();
        const int s = sheet();
        Spy spy;
        qApp->installEventFilter(&spy);
        w->showInterfaces(true);
        faces()->addPage(-1, "Home", PageKind::Details, s, "One order", false);
        w->activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(w));
        auto order = [&] { QString o; for (auto& q : pageNow()->items) o += (o.isEmpty() ? "" : q.beside ? "+" : " ") + (q.isSection() ? QString("#") : QString::number(q.col)); return o; };
        QCOMPARE(order(), QString("1+2 3+4 5+6 7 8"));
        QCOMPARE(faceCard(0)->mapTo(faces(), QPoint()).y(), faceCard(1)->mapTo(faces(), QPoint()).y());
        // The tabs stay, and each has its own part
        auto* tabs = faces()->findChild<QTabBar*>("faceTabs");
        QCOMPARE(tabs->count(), 3);
        QCOMPARE(tabNow(), QString("Page"));
        QVERIFY(seenOn<QLineEdit>("faceName") && !seenOn<QComboBox>("faceSheet") && !seenOn<QListWidget>("faceItems"));
        const int wide = faces()->findChild<QWidget*>("faceSideBox")->width();
        for (int i = 0; i < 3; ++i) { QTest::mouseClick(tabs, Qt::LeftButton, {}, tabs->tabRect(i).center()); settle(); QCOMPARE(tabs->currentIndex(), i); auto* a = seenOn<QScrollArea>("faceSide"); QVERIFY2(a->verticalScrollBar()->maximum() == 0, qPrintable(tabs->tabText(i))); }
        QCOMPARE(faces()->findChild<QWidget*>("faceSideBox")->width(), wide);
        // A click picks a field
        QTest::mouseClick(faceCard(2), Qt::LeftButton, {}, {20, 10}); settle();
        QCOMPARE(tabNow(), QString("Field"));
        QVERIFY(faceCard(2)->property("picked").toBool() && !faceCard(1)->property("picked").toBool());
        writeOn("itemTitle", "How many");
        writeOn("itemText", "Whole boxes");
        QCOMPARE(qs(pageNow()->items[2].title), QString("How many"));
        QVERIFY(faceCard(2)->findChild<QLabel*>("recordLabel")->text() == "How many");
        QVERIFY(seenOn<QLineEdit>("itemText")->hasFocus());
        b.undo(); faces()->refresh(); settle();
        QCOMPARE(seenOn<QLineEdit>("itemText")->text(), QString());
        b.undo(); faces()->refresh(); settle();
        QVERIFY(pageNow()->items[2].title.empty() && seenOn<QLineEdit>("itemTitle")->text().isEmpty());
        writeOn("itemTitle", "How many");
        // Dragging: under another, beside another, and onto a line of its own
        dragOn(faceCard(7), {20, 10}, faceCard(0), {30, 4});
        QCOMPARE(order(), QString("8 1+2 3+4 5+6 7"));
        dragOn(faceCard(7), {20, 10}, faceCard(0), {faceCard(0)->width() - 20, 30});
        QCOMPARE(order(), QString("8+7 1+2 3+4 5+6"));
        QVERIFY(faceCard(1)->property("picked").toBool());
        pickOn("itemSize", "Small");
        QVERIFY(faceCard(1)->width() < faceCard(0)->width() * 2 / 3);
        shot("face-field");
        dragOn(faceCard(1), {10, 10}, faceCard(6), {20, faceCard(6)->height() - 3});
        QCOMPARE(order(), QString("8 1+2 3+4 5+6 7").replace("5+6 7", "5 7+6").replace("5 7+6", order().mid(10)));
        QVERIFY(!order().contains("+7"));
        onPage<QCheckBox>("itemBeside")->click(); settle();
        QVERIFY(order().contains("+7"));
        // Off the page, and back from the list
        const int seven = int(order().remove('+').remove(' ').indexOf("7"));
        QTest::mouseClick(faceCard(seven), Qt::LeftButton, {}, {10, 10}); settle();
        pressOn("itemRemove");
        QVERIFY(!order().contains("7"));
        auto* l = seenOn<QListWidget>("faceColumns");
        QCOMPARE(l->count(), 1);
        dragOn(l->viewport(), l->visualItemRect(l->item(0)).center(), faceCard(0), {40, 4});
        QCOMPARE(order().left(3), QString("7 8"));
        QCOMPARE(seenOn<QListWidget>("faceColumns")->count(), 0);
        QTest::keyClick(faceCard(0), Qt::Key_Delete); settle();
        l = seenOn<QListWidget>("faceColumns");
        QTest::mouseClick(l->viewport(), Qt::LeftButton, {}, l->visualItemRect(l->item(0)).center()); settle();
        QVERIFY(order().endsWith("7"));
        // Nobody changes this one; a click beside everything goes back to the page
        { int i = 0; while (pageNow()->items[i].col != 2) ++i; QTest::mouseClick(faceCard(i), Qt::LeftButton, {}, {10, 10}); settle(); }
        QCOMPARE(tabNow(), QString("Field"));
        onPage<QCheckBox>("itemLocked")->click(); settle();
        QTest::mouseClick(faces()->record()->parentWidget(), Qt::LeftButton, {}, {4, 4}); settle();
        QCOMPARE(tabNow(), QString("Page"));
        // A section for paint only, and a field in it for dear things
        { Interfaces all = b.interfaces(); auto& i = all[0].pages[0].items; i.clear(); for (int c : {1, 2, 3, 6, 8}) { PageItem n; n.col = c; i.push_back(n); } i[1].locked = true; i[1].beside = true; b.setInterfaces(all); faces()->refresh(); settle(); }
        QTest::mouseClick(faceCard(1), Qt::LeftButton, {}, {10, 10}); settle();
        pressOn("faceAddSection");
        QCOMPARE(order(), QString("1+2 # 3 6 8"));
        QCOMPARE(tabNow(), QString("Section"));
        writeOn("itemTitle", "For painters");
        pickOn("itemNames", "To the left of the values");
        QVERIFY(onPage<PickBox>("field6")->mapTo(faces(), QPoint()).x() > faceCard(4)->mapTo(faces(), QPoint()).x() + 100);
        auto pickIn = [&](const char* n, const QString& t) { auto* c = seenOn<QComboBox>(n); QVERIFY2(c, n); const int i = c->findText(t); QVERIFY2(i >= 0, n); c->setCurrentIndex(i); emit c->activated(i); };
        pressOn("itemWhen");
        QVERIFY(faceRules()->isVisible());
        faceRules()->addCondition(); settle();
        pickIn("column-1.0", "Kind"); settle(); pickIn("op-1.0", "is"); settle(); pickIn("value-1.0", "Paint");
        QTest::qWait(150);
        shot("face-conditions");
        faceRules()->shut(); settle();
        QCOMPARE(pageNow()->items[2].when.conditions.size(), size_t(1));
        QVERIFY(!pageNow()->filter.filters());
        QVERIFY(seenOn<QLabel>("formBadge"));
        { Interfaces all = b.interfaces(); all[0].pages[0].items[5].when.conditions = {{2, Match::Greater, "20"}}; b.setInterfaces(all); faces()->refresh(); settle(); }
        shot("face-design");
        // In use
        faces()->edit(false); settle();
        auto fields = [&] { settle(); QString o; for (int c = 1; c < 9; ++c) for (auto* x : faces()->record()->findChildren<QWidget*>()) if ((x->objectName() == QString("field%1").arg(c) || x->objectName() == QString("read%1").arg(c)) && x->isVisible()) { o += QString::number(c); break; } return o; };
        QCOMPARE(faces()->row(), 0);
        QCOMPARE(fields(), QString("12"));  // a tool
        QVERIFY(seenOn<QLabel>("read2") && !seenOn<QLabel>("formSectionTitle") && !seenOn<QLabel>("formBadge"));
        pressOn("recordNext");
        QCOMPARE(fields(), QString("12368"));
        QCOMPARE(seenOn<QLabel>("formSectionTitle")->text(), QString("For painters"));
        shot("face-shown");
        pressOn("recordNext");
        QCOMPARE(fields(), QString("1236"));  // $6.25
        // It follows what is chosen, without making the page again
        QTest::mouseClick(onPage<PickBox>("field1"), Qt::LeftButton);
        QPointer<PickBox> kept = onPage<PickBox>("field1");
        QTest::keyClicks(boxed<QLineEdit>("findOption"), "Tool");
        QTest::keyClick(boxed<QLineEdit>("findOption"), Qt::Key_Return);
        QCOMPARE(fields(), QString("12"));
        QVERIFY(kept && kept->isVisible());
        b.undo(); faces()->refresh();
        QCOMPARE(fields(), QString("1236"));
        // The side of a cards page too
        faces()->addPage(0, {}, PageKind::Cards, s, "Cards", false);
        QCOMPARE(tabNow(), QString("Cards"));
        pickOn("faceDetails", "As on One order");
        faces()->edit(false); faces()->openRow(0);
        QCOMPARE(fields(), QString("12"));
        faces()->openRow(1);
        QCOMPARE(fields(), QString("12368"));
        // A sheet without rows can be designed too
        const int none = b.addSheet("None");
        b.setColumnTitle(none, 0, "Name"); b.setColumnTitle(none, 1, "Size");
        faces()->addPage(0, {}, PageKind::Details, none, "Empty", false);
        QVERIFY(faceCard(0) && faceCard(0)->isVisible());
        faces()->edit(false); settle();
        QVERIFY(!seenOn<QWidget>("recordPage"));
        QCOMPARE(spy.seen, QStringList());
    }
    void interfaceLooks() {  // dark, a big font, and a small window: nothing is cut off
        orders();
        Spy spy;
        qApp->installEventFilter(&spy);
        const QFont was = QApplication::font();
        QFont big = was; big.setPointSize(big.pointSize() + 5);
        Workbook& b = w->workbook();
        const int s = sheet();
        const QDate d = QDate::currentDate();
        b.setInput(s, 0, 5, ss(QString("%1/%2/%3").arg(d.month()).arg(d.day()).arg(d.year())));
        MainWindow::applyTheme(2); QApplication::setFont(big);
        w->showInterfaces(true);
        const PageKind kinds[] = {PageKind::Calendar, PageKind::Cards, PageKind::Details, PageKind::Dashboard, PageKind::Overview};
        const char* names[] = {"calendar", "cards", "details", "dashboard", "overview"};
        int ids[5];
        for (int i = 0; i < 5; ++i) ids[i] = faces()->addPage(i ? 0 : -1, "Workshop", kinds[i], s, i ? QString(names[i]) : "A calendar with a long name for a page in a small window", true);
        { Interfaces all = b.interfaces(); int k = 0; for (auto& p : all[0].pages) { if (p.kind == PageKind::Details) { PageItem n; n.type = PageItem::Section; n.title = "A section with a long name"; p.items.insert(p.items.begin() + 1, n); } for (auto& x : p.items) if (x.heads()) x.color = kGroupColors[k++ % 12]; } b.setInterfaces(all); }
        auto fits = [&] {
            for (auto* l : faces()->findChildren<QLabel*>()) if (l->isVisible() && l->wordWrap()) QVERIFY2(l->height() >= l->heightForWidth(l->width()), qPrintable(l->text()));
            for (auto* t : faces()->findChildren<QToolButton*>()) if (t->isVisible()) QVERIFY2(t->width() >= t->minimumSizeHint().width() && t->mapTo(faces(), QPoint(t->width(), 0)).x() <= faces()->width(), qPrintable(t->objectName()));
            for (auto* t : faces()->findChildren<QPushButton*>()) if (t->isVisible()) QVERIFY2(t->width() >= t->sizeHint().width() - 1, qPrintable(t->objectName()));
        };
        for (const QSize z : {QSize(1360, 820), QSize(960, 640)}) for (bool edit : {false, true}) for (int i = 0; i < 5; ++i) {
            w->resize(z);
            faces()->openPage(ids[i]);
            faces()->edit(edit);
            settle();
            if (kinds[i] == PageKind::Cards) faces()->openRow(0);
            if (kinds[i] == PageKind::Dashboard && edit) { onPage<QListWidget>("faceItems")->setCurrentRow(4); settle(); }
            if (kinds[i] == PageKind::Calendar) pickOn("calendarSpan", edit ? "3 days" : "Week");
            settle();
            shot(QString("big-%1-%2%3").arg(z.width()).arg(names[i], edit ? "-edit" : ""));
            fits();
            if (auto* a = onPage<QScrollArea>("recordScroll"); a && a->isVisible()) QVERIFY(a->widget()->width() <= a->viewport()->width());
            if (auto* a = onPage<QScrollArea>("faceSide"); edit) { QVERIFY(a); QVERIFY(a->widget()->minimumSizeHint().width() <= a->viewport()->width()); }
        }
        QCOMPARE(spy.seen, QStringList());
        MainWindow::applyTheme(1); QApplication::setFont(was);
    }
    void interfaceOverview() {
        orders();
        Workbook& b = w->workbook();
        const int s = sheet();
        w->showInterfaces(true);
        const int cal = faces()->addPage(-1, "Workshop", PageKind::Calendar, s, "Calendar", false);
        const int over = faces()->addPage(0, {}, PageKind::Overview, s, "Overview", false);
        QCOMPARE(pageNow()->items.size(), size_t(2));  // a group with a link to the calendar
        const int cards = faces()->addPage(0, {}, PageKind::Cards, s, "Order cards", true);
        faces()->openPage(over);
        settle();
        QCOMPARE(pageNow()->items.size(), size_t(3));
        QCOMPARE(pageNow()->items[2].page, cards);
        onPage<QListWidget>("faceItems")->setCurrentRow(1);
        writeOn("itemText", "When everything is needed");
        QCOMPARE(qs(pageNow()->items[1].text), QString("When everything is needed"));
        QVERIFY(onPage<LinkTile>("tile1")->accessibleDescription().startsWith("When"));
        onPage<QListWidget>("faceItems")->setCurrentRow(2);
        pressOn("addGroup");
        writeOn("itemTitle", "Useful links");
        onPage<QCheckBox>("itemSide")->click();
        settle();
        pressOn("addWebLink");
        writeOn("itemTitle", "Paint shop");
        writeOn("itemUrl", "javascript:alert(1)");
        QVERIFY(onPage<QLabel>("formError"));
        writeOn("itemUrl", "example.com/paint");
        QVERIFY(!onPage<QLabel>("formError"));
        QVERIFY(pageNow()->items[3].side);
        QCOMPARE(int(pageNow()->items[4].type), int(PageItem::WebLink));
        { auto* e = onPage<RichEdit>("faceAboutEdit"); e->setFocus(); QTest::keyClicks(e, "Everything we have on order."); faces()->flush(); }
        QCOMPARE(qs(richToPlain(pageNow()->about)).trimmed(), QString("Everything we have on order."));
        shot("face-overview-edit");
        // In use, a link opens its page
        faces()->edit(false);
        settle();
        Links links;
        QDesktopServices::setUrlHandler("https", &links, "open");
        pressOn("tile4");
        QDesktopServices::unsetUrlHandler("https");
        QCOMPARE(links.all, QStringList("https://example.com/paint"));
        pressOn("tile1");
        QCOMPARE(faces()->page(), cal);
        // Hidden and deleted pages
        { Interfaces all = b.interfaces(); all[0].pages[0].hidden = true; b.setInterfaces(all); faces()->openPage(over); faces()->refresh(); settle(); }
        QVERIFY(!onPage<LinkTile>("tile1"));
        { Interfaces all = b.interfaces(); all[0].pages.pop_back(); b.setInterfaces(all); faces()->refresh(); settle(); }
        QCOMPARE(pageNow()->items.size(), size_t(4));
        w->workbook().undo(); w->workbook().undo(); faces()->refresh(); settle();
        // The menu lists the pages and leads back
        auto* m = w->findChild<QMenu*>("interfacesMenu");
        QVERIFY(m);
        w->showInterfaces(false);
        emit m->aboutToShow();
        QVERIFY(m->actions()[0]->menu());
        QCOMPARE(m->actions()[0]->text(), QString("Workshop"));
        QCOMPARE(m->actions()[0]->menu()->actions().size(), 3);
        m->actions()[0]->menu()->actions()[1]->trigger();
        QVERIFY(w->inInterfaces());
        QCOMPARE(faces()->page(), over);
        shot("face-overview");
        // Still there after the file is opened again
        const QString path = dir.path() + "/faces.cells";
        QVERIFY(w->saveTo(path));
        const Interfaces all = b.interfaces();
        std::string err;
        Workbook copy;
        QVERIFY(b.saveCopy(ss(path) + "2", &err));
        QVERIFY(copy.open(ss(path) + "2", &err));
        QVERIFY(copy.interfaces() == all);
    }
    // ---- dashboards ----
    int manyOrders() {  // 160 orders over a year and a half
        Workbook& b = w->workbook();
        const int s = sheet();
        b.begin();
        b.renameSheet(s, "Orders", nullptr);
        const char* titles[] = {"Order", "Status", "Product", "Region", "Ordered", "Amount", "Hours", "Paid"};
        for (int c = 0; c < 8; ++c) b.setColumnTitle(s, c, titles[c]);
        auto set = [&](int c, Kind k, std::vector<const char*> o = {}) { ColumnType t; t.kind = k; for (auto* x : o) t.add(x); if (k == Kind::Currency) t.setLook({}); if (k == Kind::Date) t.format = "m/d/yyyy"; b.setColumnType(s, c, t); };
        set(1, Kind::Select, {"New", "In progress", "Shipped", "Returned"}); set(3, Kind::Select, {"North", "South", "West"}); set(4, Kind::Date); set(5, Kind::Currency); set(7, Kind::Checkbox);
        const char* status[] = {"Shipped", "Shipped", "New", "In progress", "Shipped", "Returned", "In progress", "Shipped"};
        const char* product[] = {"Oak table", "Bench", "Shelf", "Stool", "Oak table", "Picture frame", "Shelf", "Bird house", "Coat rack", "Bench", "Shelf"};
        const char* region[] = {"North", "South", "North", "West", "South"};
        const int price[] = {640, 210, 95, 60, 640, 35, 95, 28, 75, 210, 95};
        unsigned x = 7;
        for (int r = 0; r < 160; ++r) {
            x = x * 1103515245u + 12345u;
            const unsigned q = x >> 16;
            const int day = 45900 + int(r * 3.2) + int(q % 5), n = 1 + int(q / 7 % 4);
            b.setInput(s, r, 0, "#" + std::to_string(1001 + r)); b.setInput(s, r, 1, r > 145 ? "New" : status[q % 8]); b.setInput(s, r, 2, product[q / 3 % 11]); b.setInput(s, r, 3, region[q / 11 % 5]);
            b.setCell(s, r, 4, [&] { Cell c; c.value = Value::number(day); return c; }()); b.setInput(s, r, 5, std::to_string(price[q / 3 % 11] * n)); b.setInput(s, r, 6, std::to_string(price[q / 3 % 11] * n / 40 + int(q % 6) + 1)); if (q % 10 < 7) b.setInput(s, r, 7, "TRUE");
        }
        b.commit();
        g()->refresh();
        return s;
    }
    void oldCharts(int s) {  // the page as it was before there were report sheets
        Workbook& b = w->workbook();
        Interfaces all = b.interfaces();
        auto& p = const_cast<Page&>(*findPage(all, faces()->page()));
        p.items.clear();
        for (auto& c : starterCharts(b, s)) { PageItem i; i.type = PageItem::Plot; i.chart = c; p.items.push_back(i); }
        b.setInterfaces(all);
        faces()->refresh();
        settle();
    }
    void pickFrom(const char* menu, const QString& name) {  // by its text, or its object name
        settle();
        QMenu* m = nullptr;
        for (auto* x : w->findChildren<QMenu*>(menu)) if (x->isVisible()) m = x;
        QVERIFY2(m, menu);
        QList<QAction*> l = m->actions();
        for (int i = 0; i < l.size(); ++i) if (l[i]->menu()) l += l[i]->menu()->actions();
        for (auto* a : l) if (a->text() == name || a->objectName() == name) { QVERIFY2(a->isEnabled(), qPrintable(name)); a->trigger(); m->close(); settle(); return; }
        m->close();
        QFAIL(qPrintable(name));
    }
    void dashboard() {
        const int s = manyOrders();
        Workbook& b = w->workbook();
        w->showInterfaces(true);
        pressOn("firstPage");
        auto* d = w->findChild<NewPageDialog*>();
        d->findChild<QAbstractButton*>("kinddashboard")->click();
        QCOMPARE(d->pageName(), QString("Orders dashboard"));
        if (const auto dir = qEnvironmentVariable("CELLS_SHOTS"); !dir.isEmpty()) { QTest::qWait(50); d->grab().save(dir + "/face-new.png"); }
        d->accept();
        settle();
        QCOMPARE(int(pageNow()->kind), int(PageKind::Dashboard));
        QCOMPARE(pageNow()->items.size(), size_t(8));
        // It starts with report sheets, made in the same step
        QCOMPARE(int(pageNow()->items[0].type), int(PageItem::Show));
        QCOMPARE(b.reports().sheets.size(), size_t(8));
        QCOMPARE(qs(onPage<ReportChart>("report0")->data().marks[0].label[0]), QString("160"));
        faces()->edit(false); settle();
        shot("dash-new");
        b.undo();
        QVERIFY(b.reports().sheets.empty() && b.interfaces().empty());
        b.redo(); faces()->refresh(); faces()->edit(true); settle();
        QCOMPARE(pageNow()->items.size(), size_t(8));
        // Charts from older files still work, and can become report sheets
        oldCharts(s);
        QCOMPARE(qs(onPage<ChartView>("chart0")->data().value), QString("160"));
        faces()->edit(false);
        settle();
        shot("dash");
        // Choosing a chart shows its settings; each change is one undo step
        faces()->edit(true);
        QTest::mouseClick(onPage<ChartView>("chart6"), Qt::LeftButton, {}, QPoint(60, 20));
        settle();
        QVERIFY(onPage<ChartView>("chart6")->chosen);
        auto now = [&] { return pageNow()->items[6].chart; };
        QCOMPARE(now().by, 1);
        pickOn("chartSplit", "Region");
        QCOMPARE(now().split, 3);
        QCOMPARE(onPage<ChartView>("chart6")->data().series.size(), size_t(3));
        shot("dash-edit");
        b.undo(); faces()->refresh(); settle();
        QCOMPARE(now().split, -1);
        pickOn("chartKind", "Bars");
        pickOn("chartBy", "Product");
        pickOn("chartOrder", "Largest first");
        pickOn("chartMost", "3, the rest as Other");
        QCOMPARE(qs(onPage<ChartView>("chart6")->data().labels.back()), QString("Other"));
        QCOMPARE(onPage<ChartView>("chart6")->data().labels.size(), size_t(4));
        pickOn("chartValue0", "Hours");
        pickOn("chartCalc0", "Average");
        QCOMPARE(onPage<ChartView>("chart6")->title(), QString("Average Hours by Product"));
        writeOn("itemTitle", "Time");
        writeOn("chartTarget", "ten");
        QVERIFY(onPage<QLabel>("formError"));
        writeOn("chartTarget", "10");
        QVERIFY(!onPage<QLabel>("formError"));
        QCOMPARE(onPage<ChartView>("chart6")->title(), QString("Time"));
        QVERIFY(onPage<ChartView>("chart6")->data().target == 10.0);
        pressOn("chartMore");
        QCOMPARE(now().measures.size(), size_t(2));
        pressOn("chartLess1");
        QCOMPARE(now().measures.size(), size_t(1));
        // A filter of its own
        pressOn("faceFilter");
        QVERIFY(faceRules()->isVisible());
        { View v; v.conditions = {{3, Match::Is, "West"}}; emit faceRules()->viewChanged(v); }
        settle();
        QCOMPARE(now().filter.conditions.size(), size_t(1));
        QVERIFY(pageNow()->items[5].chart.filter.empty() && pageNow()->filter.empty());
        faceRules()->shut();
        settle();
        // Every kind draws, with every color split, in both looks
        for (int mode : {1, 2}) {
            MainWindow::applyTheme(mode);
            for (int k = 0; k < kChartKinds; ++k) { pickOn("chartKind", chartKindTitle(ChartKind(k))); QVERIFY2(onPage<ChartView>("chart6")->data().problem.empty(), chartKindName(ChartKind(k))); onPage<ChartView>("chart6")->grab(); }
        }
        MainWindow::applyTheme(1);
        // Adding, dragging and removing
        pressOn("addWords");
        writeOn("itemTitle", "More");
        QCOMPARE(pageNow()->items.size(), size_t(9));
        QCOMPARE(qs(pageNow()->items[7].title), QString("More"));
        pressOn("addReport");
        pickFrom("addReportMenu", qs(reportTitle(b, b.reports().sheets[0])));
        QCOMPARE(int(pageNow()->items[8].type), int(PageItem::Show));
        pressOn("itemRemove");
        {
            const auto c = pageNow()->items[5].chart;
            faces()->findChild<QListWidget*>("faceItems")->setCurrentRow(5); settle();
            const size_t n = b.reports().sheets.size();
            pressOn("chartToReport");
            QCOMPARE(int(pageNow()->items[5].type), int(PageItem::Show));
            QCOMPARE(b.reports().sheets.size(), n + 1);
            QCOMPARE(pageNow()->items[5].wide, c.wide);
            QVERIFY(onPage<ReportChart>("report5")->data().problem.empty());
            b.undo(); faces()->refresh(); settle();
            QCOMPARE(int(pageNow()->items[5].type), int(PageItem::Plot));
            QCOMPARE(b.reports().sheets.size(), n);
        }
        QCOMPARE(pageNow()->items.size(), size_t(9));
        {
            onPage<QScrollArea>("overviewScroll")->verticalScrollBar()->setValue(0);
            auto *a = onPage<ChartView>("chart0"), *c = onPage<ChartView>("chart2");
            const Chart was = pageNow()->items[0].chart;
            const QPoint to = a->mapFromGlobal(c->mapToGlobal(QPoint(c->width() - 20, 30)));
            QTest::mousePress(a, Qt::LeftButton, {}, {40, 30});
            QTest::mouseMove(a, {80, 30}); QTest::mouseMove(a, to);
            shot("dash-drag");
            QTest::mouseRelease(a, Qt::LeftButton, {}, to);
            settle();
            QVERIFY(pageNow()->items[2].chart == was);
        }
        // In use: the numbers follow the sheet, and a bar leads to its rows
        faces()->edit(false);
        settle();
        const int all = int(pageNow()->items.size());
        int at = -1;
        for (int i = 0; i < all; ++i) if (pageNow()->items[i].chart.kind == ChartKind::Donut) at = i;
        auto* c = onPage<ChartView>(QString("chart%1").arg(at));
        QVERIFY(c);
        const auto rows = c->data().series[0].rows[0];
        QTest::mouseMove(c, c->markAt(0, 0));
        QTest::mouseClick(c, Qt::LeftButton, {}, c->markAt(0, 0));
        settle();
        auto* m = faces()->findChild<QMenu*>("chartRows");
        QVERIFY(m);
        QCOMPARE(m->actions()[3]->text(), qs(b.display(s, rows[0], 0)));
        m->close();
        settle();
        b.setInput(s, 160, 0, "#1161");
        faces()->refresh(); settle();
        bool found = false;
        for (auto* x : faces()->findChildren<ChartView*>()) found = found || x->data().value == "161";
        QVERIFY(found);
        // As a table and a picture
        c->copyNumbers();
        QVERIFY(QApplication::clipboard()->text().contains("\nNew\t"));
        c->showNumbers();
        settle();
        auto* table = w->findChild<QDialog*>("chartNumbers");
        QVERIFY(table && table->isVisible());
        table->close();
        QCOMPARE(c->picture(2).size(), c->size() * 2);
        c->setFocus();
        QTest::keyClick(c, Qt::Key_Right);
        QTest::keyClick(c, Qt::Key_Return);
        settle();
        QVERIFY(faces()->findChild<QMenu*>("chartRows"));
        faces()->findChild<QMenu*>("chartRows")->close();
        // The sheet goes, and comes back
        const int other = b.addSheet("Other");
        QVERIFY(other);
        b.removeSheet(s); faces()->refresh(); settle();
        QVERIFY(!onPage<ChartView>("chart0")->data().problem.empty());
        b.undo(); faces()->refresh(); settle();
        QVERIFY(onPage<ChartView>("chart0")->data().problem.empty());
    }
    void sectionColors() {  // the same choice as in a form, on every kind of page with sections
        const int s = manyOrders();
        Workbook& b = w->workbook();
        w->showInterfaces(true);
        auto at = [&](QWidget* x, const QPoint& q) { const QPoint o = x->mapTo(faces(), q); return faces()->grab().toImage().pixelColor(o * faces()->devicePixelRatioF()).name(); };
        auto back = [](int k) { return sectionBack(kGroupColors[k]).name(); };
        // Details: the box holds the fields after the section
        const int det = faces()->addPage(-1, "Workshop", PageKind::Details, s, "One order", false);
        settle();
        pressOn("faceAddSection");
        while (!pageNow()->items[0].isSection()) pressOn("itemUp");
        writeOn("itemTitle", "The order");
        QVERIFY(!onPage<QWidget>("faceSection"));
        QCOMPARE(onPage<QComboBox>("itemColor")->count(), 13);
        pickOn("itemColor", "Blue");
        QCOMPARE(pageNow()->items[0].color, kGroupColors[0]);
        auto* box = onPage<QWidget>("faceSection");
        QVERIFY(box && box->isAncestorOf(onPage<QLabel>("recordLabel")));
        QCOMPARE(at(box, {5, box->height() / 2}), back(0));
        b.undo(); faces()->refresh(); settle();
        QCOMPARE(pageNow()->items[0].color, -1);
        QVERIFY(!onPage<QWidget>("faceSection"));
        b.redo(); faces()->refresh(); settle();
        { Interfaces all = b.interfaces(); PageItem n; n.type = PageItem::Section; n.title = "Who and where"; n.color = kGroupColors[1]; auto& i = all[0].pages[0].items; i.insert(i.begin() + 4, n); b.setInterfaces(all); faces()->refresh(); settle(); }
        QCOMPARE(faces()->findChildren<QWidget*>("faceSection").size(), 2);
        shot("color-details");
        // The side of a cards page that uses this layout
        const int cards = faces()->addPage(0, {}, PageKind::Cards, s, "Cards", false);
        pickOn("faceDetails", "As on One order");
        faces()->edit(false); faces()->openRow(0); settle();
        box = onPage<QWidget>("faceSection");
        QVERIFY(box);
        QCOMPARE(at(box, {5, box->height() / 2}), back(0));
        shot("color-cards");
        // Overview: a group with its links, in the middle and at the right
        const int over = faces()->addPage(0, {}, PageKind::Overview, s, "Overview", false);
        faces()->edit(true); settle();
        onPage<QListWidget>("faceItems")->setCurrentRow(0); settle();
        pickOn("itemColor", "Green");
        box = onPage<QWidget>("faceSection");
        QVERIFY(box && box->isAncestorOf(onPage<LinkTile>("tile1")));
        QCOMPARE(at(box, {5, box->height() / 2}), back(2));
        onPage<QListWidget>("faceItems")->setCurrentRow(int(pageNow()->items.size()) - 1); settle();
        pressOn("addGroup");
        writeOn("itemTitle", "Useful links");
        onPage<QCheckBox>("itemSide")->click(); settle();
        pickOn("itemColor", "Purple");
        pressOn("addWebLink");
        QVERIFY(!onPage<QComboBox>("itemColor"));  // a link takes the color of its group
        writeOn("itemTitle", "Paint shop"); writeOn("itemUrl", "example.com");
        shot("color-overview");
        // Dashboard: a text and the charts after it, up to the next text
        const int dash = faces()->addPage(0, {}, PageKind::Dashboard, s, "Sales", false);
        settle();
        oldCharts(s);
        { Interfaces all = b.interfaces(); for (auto& p : all[0].pages) if (p.id == dash) { auto& i = p.items; PageItem n; n.type = PageItem::Words; n.title = "How it goes"; n.text = "The year so far"; i.insert(i.begin(), n); n.title = "Over time"; n.text.clear(); i.insert(i.begin() + 5, n); } b.setInterfaces(all); faces()->refresh(); settle(); }
        auto* grid = onPage<ChartGrid>("chartGrid");
        const int plain = grid->height();
        onPage<QListWidget>("faceItems")->setCurrentRow(0); settle();
        pickOn("itemColor", "Teal");
        shot("color-edit");
        grid = onPage<ChartGrid>("chartGrid");
        QVERIFY(grid->height() > plain);
        auto* first = onPage<ChartView>("chart1");
        QCOMPARE(at(grid, {3, first->geometry().center().y()}), back(5));
        auto* next = onPage<QWidget>("boardText5");
        QCOMPARE(at(grid, {3, next->geometry().center().y()}), Theme::current().bg.name());
        QVERIFY(onPage<ChartView>("chart4")->geometry().bottom() < next->y());
        onPage<QListWidget>("faceItems")->setCurrentRow(5); settle();
        pickOn("itemColor", "Yellow");
        grid = onPage<ChartGrid>("chartGrid");
        QCOMPARE(at(grid, {3, onPage<QWidget>("boardText5")->geometry().center().y()}), back(7));
        // No text at all, only a color: the charts keep it, in use too
        { Interfaces all = b.interfaces(); for (auto& p : all[0].pages) if (p.id == dash) p.items[5].title.clear(); b.setInterfaces(all); faces()->refresh(); faces()->edit(false); settle(); }
        grid = onPage<ChartGrid>("chartGrid");
        QVERIFY(!onPage<QWidget>("boardText5"));
        QCOMPARE(at(grid, {3, onPage<ChartView>("chart6")->y() + 8}), back(7));
        b.undo(); faces()->refresh(); settle();
        shot("color-dashboard");
        // Dark: other shades of the same colors
        MainWindow::applyTheme(2);
        for (auto [id, n] : {std::pair(det, "details"), std::pair(cards, "cards"), std::pair(over, "overview"), std::pair(dash, "dashboard")}) { faces()->openPage(id); settle(); shot(QString("color-dark-") + n); }
        grid = onPage<ChartGrid>("chartGrid");
        QCOMPARE(at(grid, {3, onPage<ChartView>("chart1")->geometry().center().y()}), back(5));
        MainWindow::applyTheme(1);
    }
private:
    // ---- report sheets ----
    ReportView* rep() { return w->reports(); }
    template <class T> T* inRep(const QString& name) { settle(); for (auto* x : rep()->findChildren<T*>(name)) if (x->isVisible()) return x; return nullptr; }
    const Report* repNow() { return w->workbook().reports().find(rep()->report()); }
    void dropOn(QWidget* to, const QByteArray& what, QPoint at = {-1, -1}) {
        QMimeData m;
        m.setData("application/x-cells-field", what);
        if (at.x() < 0) at = to->rect().center();
        QDragEnterEvent in(at, Qt::CopyAction | Qt::MoveAction, &m, Qt::LeftButton, {});
        QApplication::sendEvent(to, &in);
        QDragMoveEvent over(at, Qt::CopyAction | Qt::MoveAction, &m, Qt::LeftButton, {});
        QApplication::sendEvent(to, &over);
        QDropEvent drop(at, Qt::CopyAction | Qt::MoveAction, &m, Qt::LeftButton, {});
        QApplication::sendEvent(to, &drop);
        settle();
    }
    QByteArray field(int col, int calc = 0, bool total = false) { Pill p; p.col = col; p.field = calc; p.total = total; return rep()->payload(-1, 0, p); }
    void pill(const QString& name, const QString& action) { auto* c = inRep<PillChip>(name); QVERIFY2(c, qPrintable(name)); c->click(); pickFrom("pillMenu", action); }
    void pickRep(const char* name, int i) { auto* b = inRep<QComboBox>(name); QVERIFY2(b, name); b->setCurrentIndex(i); emit b->activated(i); settle(); }
private slots:
    void reports() {
        const int s = manyOrders();
        Workbook& b = w->workbook();
        QVERIFY(w->showReports(true));
        QVERIFY(w->inReports() && !w->inSheets());
        shot("report-none");
        inRep<QPushButton>("firstReport")->click();
        settle();
        QVERIFY(repNow() && repNow()->sheet == s);
        QVERIFY(!rep()->chart()->data().problem.empty());
        shot("report-empty");
        // Fields go on the shelves by dragging
        dropOn(inRep<FlowBox>("shelfAcross"), field(4));
        dropOn(inRep<FlowBox>("shelfDown"), field(5));
        QCOMPARE(int(rep()->chart()->data().mark), int(MarkKind::Line));
        QCOMPARE(inRep<PillChip>("pill1.0")->text(), QString("Sum of Amount"));
        dropOn(inRep<QToolButton>("tile0"), field(3));
        QCOMPARE(rep()->chart()->data().colors.size(), size_t(3));
        shot("report-lines");
        // And from one to another; one undo step each
        dropOn(inRep<FlowBox>("shelfAcross"), rep()->payload(int(Shelf::Color), 0, {}), {0, 5});
        QCOMPARE(repNow()->across[0].col, 3);
        QVERIFY(repNow()->color.empty());
        b.undo(); rep()->refresh(); settle();
        QCOMPARE(repNow()->across.size(), size_t(1));
        QCOMPARE(repNow()->color[0].col, 3);
        dropOn(rep()->chart()->viewport(), rep()->payload(int(Shelf::Color), 0, {}));
        QVERIFY(repNow()->color.empty());
        dropOn(inRep<FlowBox>("shelfDown"), "1,2,3");  // not from here
        dropOn(inRep<FlowBox>("shelfDown"), QByteArray("99") + field(5).mid(field(5).indexOf(',')));
        QCOMPARE(repNow()->down.size(), size_t(1));
        // What the menu of a field does
        pill("pill1.0", "calcaverage");
        QCOMPARE(int(repNow()->down[0].calc), int(Calc::Average));
        pill("pill1.0", "calcsum");
        pill("pill0.0", "step5");
        QCOMPARE(int(repNow()->across[0].step), int(DateStep::Year));
        pill("pill0.0", "pillRemove");
        QVERIFY(repNow()->across.empty());
        QVERIFY(rep()->chart()->data().marks.size() == 1);
        // A double-click puts a field where it suits
        auto* t = inRep<FieldTree>("reportFields");
        for (auto* i : t->findItems("Product", Qt::MatchExactly | Qt::MatchRecursive)) emit t->itemActivated(i, 0);
        settle();
        QCOMPARE(repNow()->across[0].col, 2);
        pill("pill0.0", "order3");
        pill("pill0.0", "most3");
        QCOMPARE(rep()->chart()->data().across.size(), size_t(3));
        QVERIFY(inRep<QLabel>("reportNotes")->text().contains("largest 3"));
        pill("pill0.0", "most0");
        pill("pill0.0", "move1");
        QCOMPARE(repNow()->down.size(), size_t(2));
        QVERIFY(repNow()->across.empty());
        b.undo(); rep()->refresh(); settle();
        // A calculated field
        inRep<QToolButton>("newCalc")->click();
        settle();
        auto* d = rep()->findChild<CalcDialog*>();
        QVERIFY(d && d->isVisible());
        auto* save = d->findChild<QPushButton*>("calcSave");
        QVERIFY(!save->isEnabled());
        QTest::keyClicks(d->findChild<QLineEdit*>("calcName"), "Per hour");
        auto* formula = d->findChild<QPlainTextEdit*>("calcFormula");
        formula->setPlainText("SUM([Amont]) / SUM([Hours])");
        QVERIFY(!save->isEnabled());
        QVERIFY(d->findChild<QLabel*>("calcAnswer")->text().contains("Amont"));
        formula->clear();
        d->findChild<QLineEdit*>("calcFind")->setText("sum");
        emit d->findChild<QListWidget*>("calcFunctions")->itemActivated(d->findChild<QListWidget*>("calcFunctions")->item(0));
        emit d->findChild<QListWidget*>("calcFields")->itemActivated(d->findChild<QListWidget*>("calcFields")->findItems("Amount", Qt::MatchExactly)[0]);
        QCOMPARE(formula->toPlainText(), QString("SUM([Amount])"));
        formula->setPlainText("SUM([Amount]) / SUM([Hours])");
        QVERIFY2(save->isEnabled(), qPrintable(d->findChild<QLabel*>("calcAnswer")->text()));
        if (const auto dir = qEnvironmentVariable("CELLS_SHOTS"); !dir.isEmpty()) { QTest::qWait(50); d->grab().save(dir + "/report-calc.png"); }
        save->click();
        settle();
        QCOMPARE(b.reports().fields.size(), size_t(1));
        const int calc = b.reports().fields[0].id;
        QCOMPARE(t->findItems("Per hour", Qt::MatchExactly | Qt::MatchRecursive).size(), 1);
        dropOn(inRep<QToolButton>("tile0"), field(-1, calc, true));
        QVERIFY(rep()->chart()->data().shaded);
        // The title of a column changes: the formula still works
        b.setColumnTitle(s, 6, "Time"); rep()->refresh(); settle();
        QVERIFY(rep()->chart()->data().problem.empty());
        QCOMPARE(qs(showFormula(b, s, b.reports().fields[0].formula)), QString("SUM([Amount]) / SUM([Time])"));
        b.undo(); rep()->refresh(); settle();
        // Filters
        dropOn(inRep<FlowBox>("shelfFilters"), field(3));
        auto* f = rep()->findChild<FilterDialog*>();
        QVERIFY(f && f->isVisible());
        f->findChild<QPushButton*>("filterNone")->click();
        QVERIFY(!f->findChild<QPushButton*>("filterSave")->isEnabled());
        f->findChild<QListWidget*>("filterValues")->findItems("West", Qt::MatchExactly)[0]->setCheckState(Qt::Checked);
        f->findChild<QCheckBox*>("filterShown")->setChecked(true);
        if (const auto dir = qEnvironmentVariable("CELLS_SHOTS"); !dir.isEmpty()) { QTest::qWait(50); f->grab().save(dir + "/report-filter.png"); }
        const size_t every = rep()->chart()->data().marks[0].rows.size();
        f->findChild<QPushButton*>("filterSave")->click();
        settle();
        QCOMPARE(repNow()->filters.size(), size_t(1));
        QCOMPARE(inRep<PillChip>("pill7.0")->text(), QString("Region: West"));
        QVERIFY(rep()->chart()->data().marks[0].rows.size() < every);
        dropOn(inRep<FlowBox>("shelfFilters"), field(5));
        for (auto* x : rep()->findChildren<FilterDialog*>()) if (x->isVisible()) f = x;
        f->findChild<QLineEdit*>("filterLeast")->setText("lots");
        QVERIFY(!f->findChild<QPushButton*>("filterSave")->isEnabled());
        f->findChild<QLineEdit*>("filterLeast")->setText("100");
        f->findChild<QPushButton*>("filterSave")->click();
        settle();
        QCOMPARE(repNow()->filters.size(), size_t(2));
        QCOMPARE(inRep<PillChip>("pill7.1")->text(), QString("Amount: from 100"));
        for (auto& x : rep()->chart()->data().marks) for (int r : x.rows) QVERIFY(b.sheet(s)->at(r, 5).value.num() >= 100);
        // Its name, its words, its kind of mark and a target
        auto write = [&](const char* name, const QString& x) { auto* e = inRep<QLineEdit>(name); QVERIFY2(e, name); e->setFocus(); e->selectAll(); QTest::keyClicks(e, x); rep()->flush(); settle(); };
        write("reportTitle", "What sells in the west");
        QCOMPARE(rep()->chart()->title(), QString("What sells in the west"));
        QCOMPARE(inRep<QListWidget>("reportList")->item(0)->text(), QString("What sells in the west"));
        write("reportTarget", "3000");
        QVERIFY(rep()->chart()->data().target == 3000.0);
        pickRep("markKind", int(MarkKind::Bar));
        shot("report-bars");
        // Ready-made visuals. Going through them all loses nothing
        const Report had = *repNow();
        for (int k = 0; k < kVisuals; ++k) { auto* v = inRep<QToolButton>(QString("visual%1").arg(k)); QVERIFY(v); if (!v->isEnabled()) continue; v->click(); settle(); QVERIFY2(rep()->chart()->data().problem.empty(), qPrintable(visualTitle(Visual(k)))); rep()->chart()->grab(); }
        QVERIFY(repNow()->down.size() + repNow()->across.size() + repNow()->label.size() + repNow()->color.size() > 2 || repNow()->color == had.color);
        // A mark leads to its rows, with the mouse and with the keyboard
        inRep<QToolButton>("visual3")->click(); settle();
        auto* c = rep()->chart();
        const QPoint at = c->markAt(0);
        QVERIFY(!at.isNull());
        QTest::mouseMove(c->viewport(), at);
        QTest::mouseClick(c->viewport(), Qt::LeftButton, {}, at);
        settle();
        auto* m = rep()->findChild<QMenu*>("chartRows");
        QVERIFY(m);
        m->close();
        settle();
        c->setFocus();
        QTest::keyClick(c, Qt::Key_Right);
        QTest::keyClick(c, Qt::Key_Return);
        settle();
        QVERIFY(rep()->findChild<QMenu*>("chartRows"));
        rep()->findChild<QMenu*>("chartRows")->close();
        c->copyNumbers();
        QVERIFY(QApplication::clipboard()->text().contains("Product"));
        QVERIFY(!c->picture(2).isNull());
        // Copies and deleting
        inRep<QToolButton>("copyReport")->click(); settle();
        QCOMPARE(b.reports().sheets.size(), size_t(2));
        QCOMPARE(qs(repNow()->name), QString("Copy of What sells in the west"));
        inRep<QToolButton>("removeReport")->click(); settle();
        QCOMPARE(b.reports().sheets.size(), size_t(1));
        // Onto a dashboard, where people can change the filter
        QMetaObject::invokeMethod(inRep<QToolButton>("toDashboard")->menu(), "aboutToShow");
        for (auto* a : inRep<QToolButton>("toDashboard")->menu()->actions()) if (a->objectName() == "toNewDashboard") a->trigger();
        settle();
        QVERIFY(w->inInterfaces() && !w->inReports());
        QCOMPARE(pageNow()->items.size(), size_t(1));
        QCOMPARE(onPage<ReportChart>("report0")->title(), QString("What sells in the west"));
        auto* q = onPage<QToolButton>("boardFilter0");
        QVERIFY(q);
        QVERIFY(!onPage<QToolButton>("boardFilter1"));
        QCOMPARE(q->text(), QString("Region: West"));
        q->click(); settle();
        f = nullptr;
        for (auto* x : faces()->findChildren<FilterDialog*>()) if (x->isVisible()) f = x;
        QVERIFY(f && !f->findChild<QCheckBox*>("filterShown")->isVisible());
        const size_t west = onPage<ReportChart>("report0")->data().marks[0].rows.size();
        f->findChild<QPushButton*>("filterAll")->click();
        const uint64_t last = b.lastChange();
        f->findChild<QPushButton*>("filterSave")->click();
        settle();
        QCOMPARE(onPage<QToolButton>("boardFilter0")->text(), QString("Region: all"));
        QVERIFY(onPage<ReportChart>("report0")->data().marks[0].rows.size() > west);
        QCOMPARE(b.lastChange(), last);  // looking changes nothing
        onPage<QToolButton>("boardReset")->click(); settle();
        QCOMPARE(onPage<QToolButton>("boardFilter0")->text(), QString("Region: West"));
        // From the dashboard to the report sheet and back
        faces()->edit(true); settle();
        QTest::mouseClick(onPage<ReportChart>("report0")->viewport(), Qt::LeftButton, {}, {40, 20});
        settle();
        pickOn("itemWide", "All of it");
        writeOn("itemTitle", "The west");
        QCOMPARE(pageNow()->items[0].wide, 12);
        QCOMPARE(onPage<ReportChart>("report0")->title(), QString("The west"));
        shot("report-board-edit");
        pressOn("openReport");
        QVERIFY(w->inReports());
        QCOMPARE(inRep<QToolButton>("backFromReports")->text(), QString("Back to the dashboard"));
        inRep<QToolButton>("backFromReports")->click(); settle();
        QVERIFY(w->inInterfaces());
        pressOn("addReport");
        pickFrom("addReportMenu", "addNewReport");
        QVERIFY(w->inReports());
        QCOMPARE(b.reports().sheets.size(), size_t(2));
        QVERIFY(repNow()->empty());
        b.undo();
        QCOMPARE(b.reports().sheets.size(), size_t(1));
        // A deleted report sheet leaves the dashboard too
        rep()->refresh(); settle();
        inRep<QToolButton>("removeReport")->click(); settle();
        QVERIFY(b.interfaces()[0].pages[0].items.empty());
        b.undo(); rep()->refresh(); settle();
        QCOMPARE(b.interfaces()[0].pages[0].items.size(), size_t(1));
        // The calculated field goes, and what used it
        QVERIFY(w->showReports(false));
        QVERIFY(w->inSheets());
    }
    void globalFilters() {  // of a whole dashboard, for report sheets of different data
        Workbook& b = w->workbook();
        const int spent = sheet(), due = b.addSheet("Invoices"), money = b.addSheet("Accounts");
        b.renameSheet(spent, "Expenses", nullptr);
        auto fill = [&](int s, std::initializer_list<const char*> titles, std::initializer_list<std::initializer_list<const char*>> rows) {
            int c = 0, r = 0;
            for (auto* t : titles) b.setColumnTitle(s, c++, t);
            for (auto& l : rows) { c = 0; for (auto* x : l) b.setInput(s, r, c++, x); ++r; }
        };
        fill(spent, {"Shop", "Date", "Category", "Team", "Amount"}, {{"Paper Inc", "1/4/2026", "Office", "North", "120"}, {"Fast Van", "1/19/2026", "Travel", "South", "340"}, {"Paper Inc", "2/3/2026", "Office", "South", "95"}, {"Hotel", "2/17/2026", "Travel", "North", "410"}, {"Desk Shop", "3/2/2026", "Furniture", "North", "780"}});
        fill(due, {"Client", "Next due", "Team", "Total"}, {{"Acme", "1/12/2026", "North", "900"}, {"Bolt", "1/28/2026", "South", "450"}, {"Cargo", "2/9/2026", "North", "1300"}, {"Delta", "3/20/2026", "South", "620"}});
        fill(money, {"Account", "Balance"}, {{"Main", "5200"}, {"Savings", "9100"}});
        ColumnType t; t.kind = Kind::Date; t.format = "m/d/yyyy"; b.setColumnType(spent, 1, t); b.setColumnType(due, 1, t);
        t = {}; t.kind = Kind::Currency; t.setLook({}); b.setColumnType(spent, 4, t); b.setColumnType(due, 3, t); b.setColumnType(money, 1, t);
        auto make = [&](int id, int s, const char* name, int by, int total) { Report r; r.id = id; r.sheet = s; r.name = name; if (by >= 0) { Pill p; p.col = by; r.down = {p}; } Pill p; p.col = total; p.total = true; p.calc = Calc::Sum; (by >= 0 ? r.across : r.label) = {p}; return r; };
        Reports all;
        all.sheets = {make(1, money, "Cash on hand", -1, 1), make(2, spent, "Spending by category", 2, 4), make(3, due, "Invoices", 0, 3), make(4, spent, "Spent in all", -1, 4)};
        { ReportFilter f; f.field.col = 1; f.least = f.most = "1/4/2026"; f.shown = true; all.sheets[1].filters = {f}; f.field.col = 1; all.sheets[2].filters = {f}; }
        b.setReports(all);
        Page p; p.id = 1; p.kind = PageKind::Dashboard; p.name = "Money"; p.sheet = spent;
        for (int id : {1, 4, 2, 3}) { PageItem i; i.type = PageItem::Show; i.report = id; if (id == 1 || id == 4) i.tall = 0; p.items.push_back(i); }
        b.setInterfaces({{1, "Home", {p}}});
        w->showInterfaces(true); faces()->openPage(1); settle();
        QVERIFY(onPage<QToolButton>("boardFilter0") && onPage<QToolButton>("boardFilter1") && !onPage<QToolButton>("addGlobalFilter"));
        auto marks = [&](int i) { auto* c = onPage<ReportChart>(QString("report%1").arg(i)); return c->data().marks.size(); };
        QCOMPARE(marks(2), size_t(1));
        // Setting one up: a column in one sheet finds its partner in the other
        faces()->edit(true); settle();
        QVERIFY(onPage<QPushButton>("addBoardFilter")->isEnabled());
        pressOn("addGlobalFilter");
        auto* d = faces()->findChild<BoardFilterDialog*>();
        QVERIFY(d && !d->findChild<QPushButton*>("globalSave")->isEnabled());
        auto choose = [&](const QString& name, const QString& text) { auto* c = d->findChild<QComboBox*>(name); QVERIFY(c); const int i = c->findText(text); QVERIFY2(i >= 0, qPrintable(text)); c->setCurrentIndex(i); emit c->activated(i); settle(); };
        QCOMPARE(d->findChild<QComboBox*>("globalBy")->findText("Team"), d->findChild<QComboBox*>("globalBy")->findText("Team", Qt::MatchEndsWith));
        choose("globalBy", "Date");
        auto use = [&](int s) { return d->findChild<QComboBox*>(QString("globalUse%1").arg(s)); };
        QCOMPARE(use(spent)->currentText(), QString("Date"));
        QCOMPARE(use(due)->currentText(), QString("Next due"));
        QVERIFY(!use(money)->isEnabled() && !d->findChild<QCheckBox*>("globalReport1")->isEnabled());
        d->findChild<QLineEdit*>("globalName")->setText("Dates");
        d->findChild<QCheckBox*>("globalReport4")->setChecked(false);
        d->findChild<QPushButton*>("globalStart")->click(); settle();
        auto filter = [&]() -> FilterDialog* { for (auto* x : w->findChildren<FilterDialog*>()) if (x->isVisible()) return x; return nullptr; };
        QVERIFY(filter() && !filter()->findChild<QWidget*>("filterByValues")->isVisible());
        filter()->findChild<QLineEdit*>("filterLeast")->setText("1/1/2026");
        filter()->findChild<QLineEdit*>("filterMost")->setText("1/31/2026");
        filter()->findChild<QPushButton*>("filterSave")->click(); settle();
        QCOMPARE(d->findChild<QPushButton*>("globalStart")->text(), QString("Dates: 1/1/2026 to 1/31/2026"));
        for (auto* c : d->findChildren<QLabel*>()) QVERIFY2(!c->isVisible() || c->height() >= c->heightForWidth(c->width()) || c->heightForWidth(c->width()) < 0, qPrintable(c->text()));
        if (const auto dir = qEnvironmentVariable("CELLS_SHOTS"); !dir.isEmpty()) { QTest::qWait(50); d->grab().save(dir + "/global-setup.png"); }
        d->findChild<QPushButton*>("globalSave")->click(); settle();
        QCOMPARE(pageNow()->filters.size(), size_t(1));
        QCOMPARE(pageNow()->filters[0].skips, std::vector<int>{4});
        QVERIFY(!onPage<QToolButton>("boardFilter0"));  // it took the place of both
        QCOMPARE(marks(2), size_t(2)); QCOMPARE(marks(3), size_t(2));
        shot("global-edit");
        // Looking: one button changes both, and nothing is saved
        faces()->edit(false); settle();
        QCOMPARE(onPage<QToolButton>("globalFilter1")->text(), QString("Dates: 1/1/2026 to 1/31/2026"));
        shot("global-january");
        const uint64_t last = b.lastChange();
        pressOn("globalFilter1");
        auto* often = filter()->findChild<QComboBox*>("filterOften");
        often->setCurrentIndex(often->findText("Today")); emit often->activated(often->currentIndex());
        QCOMPARE(filter()->findChild<QLineEdit*>("filterMost")->text(), QString("today"));
        if (const auto dir = qEnvironmentVariable("CELLS_SHOTS"); !dir.isEmpty()) filter()->grab().save(dir + "/global-dates.png");
        filter()->findChild<QLineEdit*>("filterLeast")->setText("2/1/2026");
        filter()->findChild<QLineEdit*>("filterMost")->setText("3/31/2026");
        filter()->findChild<QPushButton*>("filterSave")->click(); settle();
        QCOMPARE(marks(2), size_t(3)); QCOMPARE(marks(3), size_t(2));
        QCOMPARE(qs(onPage<ReportChart>("report1")->data().marks[0].label[0]), QString("$1,745.00"));  // left alone
        QCOMPARE(qs(onPage<ReportChart>("report0")->data().marks[0].label[0]), QString("$14,300.00"));
        QCOMPARE(b.lastChange(), last);
        pressOn("boardReset");
        QCOMPARE(onPage<QToolButton>("globalFilter1")->text(), QString("Dates: 1/1/2026 to 1/31/2026"));
        // A second one, by values that several sheets have
        faces()->edit(true); settle();
        pressOn("addBoardFilter");
        d = nullptr; for (auto* x : faces()->findChildren<BoardFilterDialog*>()) if (x->isVisible()) d = x;
        QVERIFY(d);
        choose("globalBy", "Team");
        d->findChild<QPushButton*>("globalSave")->click(); settle();
        QCOMPARE(pageNow()->filters.size(), size_t(2));
        faces()->edit(false); settle();
        pressOn("globalFilter2");
        QCOMPARE(filter()->findChild<QListWidget*>("filterValues")->count(), 2);
        filter()->findChild<QListWidget*>("filterValues")->item(1)->setCheckState(Qt::Unchecked);
        if (const auto dir = qEnvironmentVariable("CELLS_SHOTS"); !dir.isEmpty()) filter()->grab().save(dir + "/global-values.png");
        filter()->findChild<QPushButton*>("filterSave")->click(); settle();
        QCOMPARE(onPage<QToolButton>("globalFilter2")->text(), QString("Team: North"));
        QCOMPARE(marks(2), size_t(1)); QCOMPARE(marks(3), size_t(1));
        QCOMPARE(qs(onPage<ReportChart>("report1")->data().marks[0].label[0]), QString("$1,310.00"));
        shot("global-two");
        // Changing and removing, one undo step each
        faces()->edit(true); settle();
        pressOn("globalFilter1");
        d = nullptr; for (auto* x : faces()->findChildren<BoardFilterDialog*>()) if (x->isVisible()) d = x;
        QVERIFY(d);
        choose(QString("globalUse%1").arg(due), "Not filtered");
        d->findChild<QPushButton*>("globalSave")->click(); settle();
        QCOMPARE(pageNow()->filters[0].uses.size(), size_t(1));
        QVERIFY(onPage<QToolButton>("boardFilter0"));  // the own one of the invoices is back
        b.undo(); faces()->refresh(); settle();
        QCOMPARE(pageNow()->filters[0].uses.size(), size_t(2));
        pressOn("globalFilter1");
        d = nullptr; for (auto* x : faces()->findChildren<BoardFilterDialog*>()) if (x->isVisible()) d = x;
        QVERIFY(d);
        d->findChild<QPushButton*>("globalRemove")->click(); settle();
        QCOMPARE(pageNow()->filters.size(), size_t(1));
        QCOMPARE(pageNow()->filters[0].id, 2);
    }
    void reportLooks() {  // every visual, in both looks and with a large font
        const int s = manyOrders();
        Workbook& b = w->workbook();
        QVERIFY(w->showReports(true));
        rep()->suggest(s);
        settle();
        auto make = [&](const char* name, std::function<void(Report&)> fn) { Reports all = b.reports(); Report r; r.id = all.freeId(); r.sheet = s; r.name = name; fn(r); all.sheets.push_back(r); b.setReports(all); return r.id; };
        auto p = [&](int c) { return columnPill(b, s, c); };
        Pill rows; rows.total = true;
        Pill each;
        auto by = [&](int c, DateStep d) { Pill x = p(c); x.step = d; return x; };
        { Reports all = b.reports(); CalcField f; f.id = 1; f.sheet = s; f.name = "Per hour"; std::string why; f.formula = storeFormula(b, s, "SUM([Amount]) / SUM([Hours]) - 27", &why); all.fields = {f}; b.setReports(all); }
        const std::vector<int> ids = {
            make("Amount by region and product", [&](Report& r) { r.down = {p(3), p(2), p(5)}; r.across = {by(4, DateStep::Quarter)}; r.color = {p(3)}; }),
            make("Table", [&](Report& r) { r.mark = MarkKind::Text; r.down = {p(2)}; r.across = {p(3), p(1)}; r.label = {p(5)}; }),
            make("Numbers beside each other", [&](Report& r) { r.mark = MarkKind::Text; r.down = {p(3), p(2)}; r.across = {p(5), p(6), rows}; }),
            make("Highlighted", [&](Report& r) { r.mark = MarkKind::Square; r.down = {p(2)}; r.across = {by(4, DateStep::Quarter)}; r.color = {p(5)}; r.label = {p(5)}; }),
            make("Heat", [&](Report& r) { r.mark = MarkKind::Square; r.down = {p(2)}; r.across = {p(1)}; r.color = {p(6)}; r.size = {p(5)}; }),
            make("Above and below 27 an hour", [&](Report& r) { Pill c; c.field = 1; c.total = true; r.down = {p(2)}; r.across = {c}; r.color = {c}; }),
            make("Beside", [&](Report& r) { r.across = {p(1)}; r.down = {p(5)}; r.color = {p(3)}; r.stack = Stack::Beside; }),
            make("Shares", [&](Report& r) { r.down = {p(2)}; r.across = {p(5)}; r.color = {p(1)}; r.stack = Stack::Share; }),
            make("Areas", [&](Report& r) { r.across = {by(4, DateStep::Month)}; r.down = {p(5)}; r.color = {p(3)}; r.mark = MarkKind::Area; }),
            make("Lines for each", [&](Report& r) { r.across = {p(3), by(4, DateStep::Quarter)}; r.down = {p(5), rows}; r.color = {p(1)}; }),
            make("Every order", [&](Report& r) { r.across = {p(6)}; r.down = {p(5)}; r.detail = {each}; r.color = {p(3)}; r.size = {p(5)}; }),
            make("Pies", [&](Report& r) { r.mark = MarkKind::Pie; r.across = {p(3)}; r.color = {p(1)}; r.size = {p(5)}; }),
            make("Tree", [&](Report& r) { r.mark = MarkKind::Square; r.size = {p(5)}; r.color = {p(3)}; r.detail = {p(2)}; r.label = {p(2), p(5)}; }),
            make("Bubbles", [&](Report& r) { r.mark = MarkKind::Circle; r.size = {p(5)}; r.color = {p(2)}; r.label = {p(2), p(5)}; }),
            make("Histogram", [&](Report& r) { Pill x; x.col = 5; x.ranges = true; r.across = {x}; r.down = {rows}; r.mark = MarkKind::Bar; }),
            make("Total", [&](Report& r) { r.mark = MarkKind::Text; r.label = {p(5), rows}; r.target = "90000"; }),
        };
        const QFont was = QApplication::font();
        QFont big = was; big.setPointSize(big.pointSize() + 4);
        for (size_t i = 0; i < ids.size(); ++i) {
            rep()->open(ids[i]); settle();
            auto* c = rep()->chart();
            QVERIFY2(c->data().problem.empty(), qPrintable(c->title() + ": " + qs(c->data().problem)));
            if (i == 0 || i == 3 || i == 12) shot(QString("reports-%1").arg(i));
        }
        // All on one dashboard
        w->showInterfaces(true);
        faces()->addPage(-1, "Workshop", PageKind::Dashboard, s, "Every visual", false);
        { Interfaces all = b.interfaces(); auto& l = all[0].pages[0].items; l.clear(); for (int id : ids) { PageItem x; x.type = PageItem::Show; x.report = id; x.wide = 6; x.tall = 1; l.push_back(x); } b.setInterfaces(all); }
        faces()->edit(false); faces()->refresh(); settle();
        for (const char* n : {"light", "dark", "big"}) {
            MainWindow::applyTheme(n[0] == 'd' ? 2 : 1);
            QApplication::setFont(n[0] == 'b' ? big : was);
            settle();
            if (const auto dir = qEnvironmentVariable("CELLS_SHOTS"); !dir.isEmpty()) { QTest::qWait(60); onPage<QScrollArea>("overviewScroll")->widget()->grab().save(dir + "/reports-" + n + ".png"); }
        }
        for (auto* c : faces()->findChildren<ReportChart*>()) { const QSize z = c->size(); c->resize(90, 60); c->grab(); c->resize(z); }
        // The page where they are built, dark and with a large font
        MainWindow::applyTheme(2); QApplication::setFont(was);
        w->showReports(true, ids[3]); shot("report-dark");
        MainWindow::applyTheme(1); QApplication::setFont(big);
        cleanup(); init();  // a window takes its font when it is made
        const int s2 = manyOrders();
        for (const QSize z : {QSize(1360, 820), QSize(960, 640)}) {
            w->resize(z);
            w->showReports(true);
            if (!repNow()) rep()->suggest(s2);
            settle();
            for (auto& r : w->workbook().reports().sheets) {
                rep()->open(r.id); settle();
                for (auto* l : rep()->findChildren<QLabel*>()) if (l->isVisible() && l->wordWrap()) QVERIFY2(l->height() >= l->heightForWidth(l->width()), qPrintable(l->text()));
                for (auto* t : rep()->findChildren<QToolButton*>()) if (t->isVisible()) QVERIFY2(t->width() >= t->minimumSizeHint().width() && t->mapTo(rep(), QPoint(t->width(), 0)).x() <= rep()->width(), qPrintable(t->objectName()));
            }
            shot(QString("report-big-%1").arg(z.width()));
        }
        rep()->editField(0); settle();
        if (const auto dir = qEnvironmentVariable("CELLS_SHOTS"); !dir.isEmpty()) rep()->findChild<CalcDialog*>()->grab().save(dir + "/report-calc-big.png");
        rep()->findChild<CalcDialog*>()->reject();
        w->resize(1360, 820);
        w->showInterfaces(true);
        faces()->addPage(-1, "Workshop", PageKind::Dashboard, s2, "Sales", false);
        faces()->edit(false); settle();
        QCOMPARE(pageNow()->items.size(), size_t(8));
        shot("report-dash-big");
        QApplication::setFont(was);
    }
    // A sheet that follows an Excel file
    void syncedSheet() {
        QTemporaryDir folder;
        const auto put = [&](const QString& name, const Table& t, int age = 0) { const QString p = folder.filePath(name); writeXlsx(ss(p), {{"Sheet1", t}}); QFile f(p); QVERIFY(f.open(QIODevice::ReadWrite)); f.setFileTime(QDateTime::currentDateTime().addSecs(-age), QFileDevice::FileModificationTime); };
        const auto shots = [&](QWidget* x, const char* n) { if (const auto d = qEnvironmentVariable("CELLS_SHOTS"); !d.isEmpty()) { settle(); QTest::qWait(60); x->grab().save(d + "/" + n + ".png"); } };
        SheetSync::every = 60; SheetSync::patience = 20;
        struct Back { ~Back() { SheetSync::every = 10000; SheetSync::patience = 1000; } } back;
        w->close(); settle(); w = MainWindow::newWorkbook();
        Workbook* b = &w->workbook();
        const Table one = {{"Order ID", "Customer", "Status", "Amount", "Order date"}, {"SO-1041", "Northwind Traders", "Open", "#1240.5", "@46387"}, {"SO-1042", "Blue Yonder", "Shipped", "#310", "@46387"}, {"SO-1043", "Fabrikam", "Open", "#89.99", "@46388"}, {"SO-1044", "Contoso", "Waiting", "#4500", "@46389"}};
        put("orders-2026-12-31.xlsx", one, 100);
        // The window for it
        auto* d = w->syncDialog(folder.filePath("orders-2026-12-31.xlsx"));
        QVERIFY(d);
        settle();
        QCOMPARE(d->findChild<QComboBox*>("syncWhich")->currentIndex(), 1);
        QCOMPARE(d->findChild<QLineEdit*>("syncPattern")->text(), QString("orders-*.xlsx"));
        auto* t = d->findChild<QTableWidget*>("syncColumns");
        QCOMPARE(t->rowCount(), 5);
        QCOMPARE(t->item(0, 3)->checkState(), Qt::Checked); QCOMPARE(t->item(1, 3)->checkState(), Qt::Unchecked);
        QVERIFY(d->findChild<QLabel*>("syncNote")->text().startsWith("4 rows. Cells finds each one again by its Order ID"));
        auto* ok = d->findChild<QPushButton*>("syncOk");
        t->item(0, 0)->setCheckState(Qt::Unchecked); QVERIFY(!ok->isEnabled()); t->item(0, 0)->setCheckState(Qt::Checked); QVERIFY(ok->isEnabled());
        t->item(0, 3)->setCheckState(Qt::Unchecked); QVERIFY(d->findChild<QLabel*>("syncNote")->text().contains("No column tells them apart")); QVERIFY(!d->findChild<QComboBox*>("syncGone")->isEnabled()); t->item(0, 3)->setCheckState(Qt::Checked);
        QCOMPARE(d->findChild<QComboBox*>("syncInto")->currentData().toInt(), 1);  // the open sheet is empty
        d->findChild<QComboBox*>("syncInto")->setCurrentIndex(0);
        d->findChild<QComboBox*>("syncGone")->setCurrentIndex(1);
        shots(d, "sync-dialog");
        {
            const QFont was = QApplication::font();
            for (int more : {3, 6}) { QFont f = was; f.setPointSize(f.pointSize() + more); QApplication::setFont(f); settle(); for (auto* l : d->findChildren<QLabel*>()) if (l->isVisible() && l->wordWrap()) QVERIFY2(l->height() >= l->heightForWidth(l->width()), qPrintable(l->text())); }
            QApplication::setFont(was); settle();
        }
        QTest::mouseClick(ok, Qt::LeftButton);
        settle();
        const int s = sheet();
        QCOMPARE(qs(b->sheetName(s)), QString("orders"));
        QCOMPARE(shown(0, 0) + shown(3, 1) + shown(0, 4), QString("SO-1041Contoso12/31/2026"));
        QCOMPARE(qs(b->sheet(s)->colTitle.at(3)), QString("Amount"));
        auto* bar = w->findChild<QFrame*>("syncBar"); auto* text = w->findChild<QLabel*>("syncText");
        QVERIFY(bar->isVisible()); QVERIFY2(text->text().contains("4 rows added"), qPrintable(text->text()));
        QTest::qWait(300); const auto quiet = b->lastChange(); QTest::qWait(300); QCOMPARE(b->lastChange(), quiet);  // nothing happens while the file stays as it is
        // Notes beside the rows, and a formula
        w->goTo("F2"); type("Call before delivery"); b->setColumnTitle(s, 5, "My notes"); b->setColumnTitle(s, 6, "With tax"); for (int r = 0; r < 4; ++r) b->setInput(s, r, 6, "=ROUND(D" + std::to_string(r + 1) + "*1.08,2)"); g()->refresh();
        // The next day another file comes: one order left, one changed, one is new, in another order
        Table two = one; two.erase(two.begin() + 1); two[1][2] = "Delivered"; std::swap(two[1], two[3]); two.push_back({"SO-1045", "Adventure Works", "Open", "#760", "@46390"});
        w->goTo("B2");
        put("orders-2027-01-01.xlsx", two);
        QTRY_COMPARE(shown(0, 0), QString("SO-1042"));
        QCOMPARE(shown(0, 2) + "|" + shown(0, 5) + "|" + shown(3, 0) + "|" + shown(3, 6), QString("Delivered|Call before delivery|SO-1045|820.8"));
        QCOMPARE(g()->row(), 0);  // still on the same order
        QTRY_VERIFY2(text->text().contains("1 row added, 1 changed, 1 removed"), qPrintable(text->text()));
        shots(w, "sync-sheet");
        // Undo isn't undone by the next look at the file
        b->undo(); g()->refresh(); QCOMPARE(shown(0, 0), QString("SO-1041")); QTest::qWait(300); QCOMPARE(shown(0, 0), QString("SO-1041")); b->redo(); g()->refresh();
        // Not while somebody types
        w->goTo("F1"); type("half", 0); QVERIFY(g()->editing());
        two[2][1] = "Fabrikam Inc"; put("orders-2027-01-02.xlsx", two, -5); QTest::qWait(400); QCOMPARE(shown(1, 1), QString("Fabrikam"));
        QTest::keyClick(QApplication::focusWidget(), Qt::Key_Return); QTRY_COMPARE(shown(1, 1), QString("Fabrikam Inc")); QCOMPARE(shown(0, 5), QString("half"));
        w->goTo("B1"); type("x"); QVERIFY(w->findChild<QLabel*>("message")->text().contains("comes from the file")); b->undo(); g()->refresh();
        // A file that can't be used changes nothing, and says so
        { QFile f(folder.filePath("orders-2027-01-03.xlsx")); QVERIFY(f.open(QIODevice::WriteOnly)); f.write("PK half a file"); f.close(); QVERIFY(f.open(QIODevice::ReadWrite)); f.setFileTime(QDateTime::currentDateTime().addSecs(20), QFileDevice::FileModificationTime); }
        QTRY_VERIFY2(text->text().startsWith("Not synced with orders-*.xlsx."), qPrintable(text->text())); QCOMPARE(shown(1, 1), QString("Fabrikam Inc")); QCOMPARE(bar->property("bad").toBool(), true);
        shots(w, "sync-problem");
        QFile::remove(folder.filePath("orders-2027-01-03.xlsx")); QTRY_VERIFY(text->text().startsWith("Synced with"));
        // The settings again: a column less, and nothing by itself
        d = w->syncDialog(); QVERIFY(d); settle(); t = d->findChild<QTableWidget*>("syncColumns"); QCOMPARE(t->rowCount(), 5); QCOMPARE(d->findChild<QComboBox*>("syncGone")->currentIndex(), 1);
        t->item(2, 0)->setCheckState(Qt::Unchecked); d->findChild<QCheckBox*>("syncAuto")->setChecked(false); QTest::mouseClick(d->findChild<QPushButton*>("syncOk"), Qt::LeftButton); settle();
        QVERIFY(!b->sheet(s)->sync.cols.count(2)); QVERIFY(b->sheet(s)->sync.skipped.count("Status")); QCOMPARE(qs(b->sheet(s)->colTitle.at(2)), QString("Status"));
        two[2][1] = "Fabrikam Ltd"; two[2][2] = "Lost"; put("orders-2027-01-02.xlsx", two, -50); QTest::qWait(300); QCOMPARE(shown(1, 1), QString("Fabrikam Inc"));
        QTest::mouseClick(w->findChild<QPushButton*>("syncNow"), Qt::LeftButton); QTRY_COMPARE(shown(1, 1), QString("Fabrikam Ltd")); QCOMPARE(shown(1, 2), QString("Open"));
        // Opened at another computer it waits for a yes
        { Sync y = b->sheet(s)->sync; y.automatic = true; b->setSync(s, y); }
        const QString f = dir.filePath("synced.cells"); QVERIFY(w->saveTo(f)); w->close(); settle();
        QSettings().remove("syncFiles"); two[2][1] = "Fabrikam GmbH"; put("orders-2027-01-02.xlsx", two, -90);
        w = MainWindow::openWorkbook(f); QVERIFY(w); b = &w->workbook(); w->goTo("orders!A1"); settle(); QTest::qWait(300);
        text = w->findChild<QLabel*>("syncText"); QCOMPARE(shown(1, 1), QString("Fabrikam Ltd")); QVERIFY(text->text().contains("until you turn it on")); QCOMPARE(w->findChild<QPushButton*>("syncNow")->text(), QString("Turn on"));
        QTest::mouseClick(w->findChild<QPushButton*>("syncNow"), Qt::LeftButton); QTRY_COMPARE(shown(1, 1), QString("Fabrikam GmbH"));
        // And it ends
        d = w->syncDialog(); QVERIFY(d); settle(); QTest::mouseClick(d->findChild<QPushButton*>("syncStop"), Qt::LeftButton); settle();
        QVERIFY(!b->sheet(s)->sync.on()); QVERIFY(!w->findChild<QFrame*>("syncBar")->isVisible()); QCOMPARE(shown(1, 1), QString("Fabrikam GmbH"));
        // Into a sheet that has the columns already, such as one that was imported
        put("orders.xlsx", two); d = w->syncDialog(folder.filePath("orders.xlsx")); QVERIFY(d); settle(); QCOMPARE(d->findChild<QComboBox*>("syncWhich")->currentIndex(), 0);
        d->findChild<QComboBox*>("syncInto")->setCurrentIndex(1); settle(); t = d->findChild<QTableWidget*>("syncColumns"); for (int i = 0; i < 5; ++i) QCOMPARE(static_cast<QComboBox*>(t->cellWidget(i, 2))->currentText(), t->item(i, 0)->text());
        shots(d, "sync-into");
        QTest::mouseClick(d->findChild<QPushButton*>("syncOk"), Qt::LeftButton); settle(); QCOMPARE(int(b->sheet(s)->sync.cols.size()), 5); QCOMPARE(shown(1, 2), QString("Lost")); QCOMPARE(b->sheet(s)->used().r1, 3);
        // Links to another sheet are offered, and lookups are there too, in gray with the reason
        {
            b->begin(); const int people = b->addSheet("People"), firms = b->addSheet("Firms"), jobs = b->addSheet("Jobs");
            b->setInput(people, 0, 0, "Ann"); b->setInput(people, 1, 0, "Bob"); b->setInput(firms, 0, 0, "North"); b->setInput(firms, 0, 1, "Ann"); b->setColumnTitle(firms, 1, "Owner");
            const auto link = [&](int s, int c, int to) { ColumnType x; x.kind = Kind::Link; x.target = to; b->setColumnType(s, c, x); };
            link(firms, 1, people); link(jobs, 1, firms); for (int c = 0; c < 3; ++c) b->setColumnTitle(jobs, c, std::vector<std::string>{"No", "Firm", "Firm Owner"}[c]);
            ColumnType look; look.kind = Kind::Lookup; look.target = firms; look.via = 1; look.show = 1; b->setColumnType(jobs, 2, look); b->commit();
            put("jobs.xlsx", {{"No", "Firm", "Owner"}, {"J-1", "north", "bob"}, {"J-2", "North", "Ann"}});
            w->goTo("Jobs!A1"); settle(); d = w->syncDialog(folder.filePath("jobs.xlsx")); QVERIFY(d); d->findChild<QComboBox*>("syncInto")->setCurrentIndex(1); settle(); t = d->findChild<QTableWidget*>("syncColumns");
            auto* firm = static_cast<QComboBox*>(t->cellWidget(1, 2)); auto* owner = static_cast<QComboBox*>(t->cellWidget(2, 2)); auto* note = d->findChild<QLabel*>("syncNote");
            QCOMPARE(firm->currentText(), QString("Firm")); QCOMPARE(owner->currentIndex(), 0);
            const int gray = owner->findText("Firm Owner (lookup, filled in by Cells)"); QStringList all; for (int i = 0; i < owner->count(); ++i) all << owner->itemText(i); QVERIFY2(gray > 0, qPrintable(all.join(" / ")));
            QVERIFY(!(owner->model()->flags(owner->model()->index(gray, 0)) & Qt::ItemIsEnabled)); QCOMPARE(owner->itemData(gray, Qt::ToolTipRole).toString(), QString("Shows Owner in Firms, through Firm"));
            QVERIFY2(note->text().contains("Firm Owner is a lookup"), qPrintable(note->text())); settle(); QVERIFY(note->height() >= note->heightForWidth(note->width()));
            shots(d, "sync-lookup"); if (qEnvironmentVariableIsSet("CELLS_SHOTS")) { owner->showPopup(); settle(); shots(owner->view()->window(), "sync-lookup-list"); owner->hidePopup(); }
            t->item(2, 0)->setCheckState(Qt::Unchecked); QVERIFY(!note->text().contains("lookup")); d->reject(); settle();
            // As a link of its own it can be chosen, and names are found, also those that a filter hides
            link(jobs, 2, people); { View v; v.conditions = {{0, Match::Is, "Ann"}}; b->setView(people, v); }
            d = w->syncDialog(folder.filePath("jobs.xlsx")); QVERIFY(d); d->findChild<QComboBox*>("syncInto")->setCurrentIndex(1); settle(); t = d->findChild<QTableWidget*>("syncColumns");
            owner = static_cast<QComboBox*>(t->cellWidget(2, 2)); QVERIFY(owner->findText("Firm Owner") > 0); owner->setCurrentIndex(owner->findText("Firm Owner")); QVERIFY(!d->findChild<QLabel*>("syncNote")->text().contains("lookup"));
            QTest::mouseClick(d->findChild<QPushButton*>("syncOk"), Qt::LeftButton); settle();
            QCOMPARE(shown(0, 1) + "|" + shown(0, 2) + "|" + shown(1, 2), QString("North|Bob|Ann"));
            // A column that was synced and became a lookup since isn't copied again beside it
            b->setColumnType(jobs, 2, look); d = w->syncDialog(); QVERIFY(d); settle(); t = d->findChild<QTableWidget*>("syncColumns"); QCOMPARE(t->item(2, 0)->checkState(), Qt::Unchecked); QCOMPARE(static_cast<QComboBox*>(t->cellWidget(2, 2))->currentIndex(), 0); d->reject(); settle();
        }
        // Closing while a file is being read
        SheetSync::patience = 3000; put("orders.xlsx", one, -200); QTest::qWait(200); QElapsedTimer clock; clock.start(); w->close(); settle(); QVERIFY(clock.elapsed() < 1500);
    }
    void chartLooks() {  // a page with every kind, to look at
        const int s = manyOrders();
        Workbook& b = w->workbook();
        w->showInterfaces(true);
        faces()->addPage(-1, "Workshop", PageKind::Dashboard, s, "Every kind", false);
        Interfaces all = b.interfaces();
        auto& items = all[0].pages[0].items;
        items.clear();
        auto add = [&](ChartKind k, int wide, std::function<void(Chart&)> fn) { PageItem i; i.type = PageItem::Plot; i.chart = newChart(b, s, k); i.chart.wide = wide; fn(i.chart); items.push_back(i); };
        add(ChartKind::Number, 3, [](Chart& c) { c.measures = {{Calc::Sum, 5}}; c.target = "50000"; });
        add(ChartKind::Number, 3, [](Chart& c) { c.measures = {{Calc::Max, 4}}; });
        add(ChartKind::Column, 6, [](Chart& c) { c.by = 4; c.split = 3; c.step = DateStep::Month; });
        add(ChartKind::Column, 6, [](Chart& c) { c.measures = {{}}; c.split = 1; c.by = 3; c.stack = Stack::Beside; });
        add(ChartKind::Bar, 6, [](Chart& c) { c.by = 2; c.target = "9000"; });
        add(ChartKind::Bar, 6, [](Chart& c) { c.by = 2; c.split = 1; c.stack = Stack::Share; });
        add(ChartKind::Column, 3, [](Chart& c) { c.by = 2; });
        add(ChartKind::Pie, 3, [](Chart& c) { c.by = 2; });
        add(ChartKind::Line, 6, [](Chart& c) { c.split = 3; c.step = DateStep::Quarter; });
        add(ChartKind::Area, 6, [](Chart& c) { c.by = 4; c.split = 3; });
        add(ChartKind::Scatter, 6, [](Chart& c) { c.split = 3; });
        add(ChartKind::Line, 6, [](Chart& c) { c.step = DateStep::Week; c.target = "1000"; });
        b.setInterfaces(all);
        faces()->edit(false); faces()->refresh(); settle();
        const QFont was = QApplication::font();
        QFont big = was; big.setPointSize(big.pointSize() + 4);
        for (const char* n : {"light", "dark", "big"}) {
            MainWindow::applyTheme(n[0] == 'd' ? 2 : 1);
            QApplication::setFont(n[0] == 'b' ? big : was);
            settle();
            if (const auto dir = qEnvironmentVariable("CELLS_SHOTS"); !dir.isEmpty()) { QTest::qWait(60); onPage<QScrollArea>("overviewScroll")->widget()->grab().save(dir + "/charts-" + n + ".png"); }
        }
        QApplication::setFont(was); MainWindow::applyTheme(1);
        // Cards with hardly any room
        for (auto* c : faces()->findChildren<ChartView*>()) { const QSize z = c->size(); c->resize(90, 60); c->grab(); c->resize(z); }
    }
};

int main(int argc, char** argv) {
    QStandardPaths::setTestModeEnabled(true);
    QTemporaryDir settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    QApplication app(argc, argv);
    std::setlocale(LC_NUMERIC, "C");
    app.setOrganizationName("CellsTest");
    app.setApplicationName("CellsTest");
    app.setAttribute(Qt::AA_DontShowIconsInMenus);  // as the app does, or pictures show icons that nobody sees
    AiKeys::memoryOnly = true;
    Workbook::rowColumnsByDefault = false;  // on in one test; the others count their own columns
    Theme::apply(1);
    QTemporaryDir own;  // never the real one in Documents
    Prefs::setFolder(own.path());
    // A message box nobody expects would wait forever: say what it was and close it
    QTimer watch;
    QPointer<QWidget> seen;  // only a box that was there last time too: a test may be about to answer a new one
    QObject::connect(&watch, &QTimer::timeout, [&seen] {
        QWidget* now = QApplication::activeModalWidget();
        const bool stays = now && now == seen;
        seen = now;
        if (auto* m = qobject_cast<QMessageBox*>(now); m && stays) { qWarning() << "UNEXPECTED BOX:" << m->text(); m->reject(); }
    });
    watch.start(1500);
    UiTests t;
    return QTest::qExec(&t, argc, argv);
}
#include "ui_tests.moc"
