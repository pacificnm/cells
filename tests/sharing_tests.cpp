// Two windows that share a workbook over this computer's own network.
#include <QApplication>
#include <QClipboard>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QSettings>
#include <QStandardPaths>
#include <QTabBar>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QWebSocket>
#include <QtTest>
#include <clocale>

#include "gridview.h"
#include "interfaceview.h"
#include "mainwindow.h"
#include "formulaedit.h"
#include "sharedialog.h"
#include "striplabel.h"
#include "theme.h"

using namespace cells;

class SharingTests : public QObject {
    Q_OBJECT
    QTemporaryDir dir;
    QPointer<MainWindow> a, b;  // a shares
    int files = 0;
    void name(const QString& n) { Profile p; p.name = ss(n); p.email = "someone@example.com"; QVERIFY(Prefs::setProfile(p, nullptr)); }
    void shot(QWidget* w, const QString& n) { if (const auto d = qEnvironmentVariable("CELLS_SHOTS"); !d.isEmpty()) { QTest::qWait(60); w->grab().save(d + "/" + n + ".png"); } }
    static int first(MainWindow* w) { return w->workbook().order()[0]; }
    static QString at(MainWindow* w, int r, int c) { return qs(w->workbook().display(first(w), r, c)); }
    static void put(MainWindow* w, int r, int c, const QString& t) { w->workbook().setInput(first(w), r, c, ss(t)); }
    static ShareServer* server(MainWindow* w) { return qobject_cast<ShareServer*>(w->sharing()); }
    static ShareClient* client(MainWindow* w) { return qobject_cast<ShareClient*>(w->sharing()); }
    static bool same(MainWindow* x, MainWindow* y) { return x->workbook().digest() == y->workbook().digest(); }
    static QString message(MainWindow* w) { return w->findChild<QLabel*>("message")->text(); }
    static QString state(MainWindow* w) { return w->findChild<QLabel*>("shareState")->text(); }
    static void key(QWidget* w, const QString& t) { QTest::keyClicks(w, t); }
    void answer(const QString& button) {  // the next question
        QTimer::singleShot(150, this, [button] { auto* m = qobject_cast<QMessageBox*>(QApplication::activeModalWidget()); QVERIFY(m); for (auto* x : m->buttons()) if (x->text().remove('&') == button) { x->click(); return; } QFAIL("no such button"); });
    }
    void open() {
        name("Hanna Lind");
        a = MainWindow::newWorkbook();
        QVERIFY(a->saveTo(dir.filePath(QString("Orders %1.cells").arg(++files))));
        a->workbook().setColumnTitle(first(a), 0, "Item"); a->workbook().setColumnTitle(first(a), 1, "Price");
        for (int k = 0; k < 8; ++k) { put(a, k, 0, "Item " + QString::number(k + 1)); put(a, k, 1, QString::number(k + 1)); }
        put(a, 0, 3, "=SUM(B1:B8)");
        a->grid()->refresh();
        QVERIFY(a->startSharing());
    }
    MainWindow* join(const QString& who, bool edits = true) {
        name(who);
        const QWidgetList had = QApplication::topLevelWidgets();
        QPointer<MainWindow> from = MainWindow::newWorkbook();
        auto* d = from->joinDialog();
        d->setInvite(server(a)->invite(edits).text());
        d->findChild<QPushButton*>("joinNow")->click();
        for (int k = 0; k < 250 && (!client(from) || client(from)->state() != ShareClient::Live); ++k) QTest::qWait(20);
        return from;  // an empty draft: the workbook opens in its place
    }
    void openBoth() { open(); b = join("Ann Berg"); QVERIFY(client(b)); QTRY_VERIFY(b->workbook().readOnly == false); QVERIFY(same(a, b)); }

private slots:
    void cleanup() {
        for (QPointer<MainWindow> w : {b, a}) if (w) { w->cancelEdit(); if (w->sharing()) w->stopSharing(); w->close(); delete w; }
        QList<QPointer<QWidget>> rest;
        for (auto* w : QApplication::topLevelWidgets()) rest << w;
        for (auto& w : rest) if (auto* m = qobject_cast<MainWindow*>(w.data())) { m->close(); delete m; }
    }

    void invites() {
        Invite i{{"192.168.1.20", "fe80::1", "büro"}, 47821, QByteArray(8, 'i'), QByteArray(32, 's')}, o;
        QVERIFY(Invite::read(i.text(), o));
        QCOMPARE(o.hosts, i.hosts); QCOMPARE(o.port, i.port); QCOMPARE(o.id, i.id); QCOMPARE(o.secret, i.secret);
        QString t = i.text();
        QVERIFY(Invite::read("Here it is:\n " + t.left(40) + "\r\n  " + t.mid(40) + "\n", o)); QCOMPARE(o.secret, i.secret);
        QVERIFY(Invite::read("<" + t + ">", o));
        QVERIFY(!Invite::read(t.left(t.size() - 4), o)); QVERIFY(!Invite::read("", o)); QVERIFY(!Invite::read("cells:", o)); QVERIFY(!Invite::read("cells:" + QString(200, 'A'), o));
        for (int k = 7; k < t.size(); k += 3) { QString x = t; x[k] = x[k] == 'A' ? 'B' : 'A'; QVERIFY(!Invite::read(x, o)); }
    }

    // Somebody in the middle sees nothing readable, and can't change anything
    void secrets() {
        openBoth();
        QTcpServer middle;
        QVERIFY(middle.listen(QHostAddress::LocalHost));
        QByteArray seen;
        bool spoil = false;
        connect(&middle, &QTcpServer::newConnection, this, [&] {
            auto* in = middle.nextPendingConnection();
            auto* out = new QTcpSocket(in);
            out->connectToHost(QHostAddress::LocalHost, server(a)->port());
            QVERIFY(out->waitForConnected());
            connect(in, &QTcpSocket::readyRead, out, [&, in, out] { const QByteArray x = in->readAll(); seen += x; out->write(x); });
            connect(out, &QTcpSocket::readyRead, in, [&, in, out] { QByteArray x = out->readAll(); seen += x; if (spoil && x.size() > 60) x[x.size() - 20] = char(x[x.size() - 20] ^ 1); in->write(x); });
            connect(out, &QTcpSocket::disconnected, in, [in] { in->disconnectFromHost(); });
            connect(in, &QTcpSocket::disconnected, out, [out] { out->disconnectFromHost(); });
        });
        Invite i = server(a)->invite(true);
        const QByteArray secret = i.secret;
        i.hosts = QStringList{"127.0.0.1"};
        i.port = middle.serverPort();
        {
            ShareClient c(i, "Marker Name");
            QByteArray file;
            c.open = [&](const QByteArray& f) -> Workbook* { file = QByteArray(f.data(), f.size()); return nullptr; };
            c.start();
            QTRY_VERIFY(file.startsWith("SQLite"));
            QTRY_VERIFY(!server(a)->members().back().name.isEmpty());
        }
        QVERIFY(seen.size() > 1000);
        for (const QByteArray& x : {QByteArray("SQLite"), QByteArray("Item"), QByteArray("Hanna"), QByteArray("Orders"), secret, secret.left(8)}) QVERIFY2(!seen.contains(x), x.constData());
        spoil = true;
        {
            ShareClient c(i, "X");
            bool came = false;
            c.open = [&](const QByteArray&) -> Workbook* { came = true; return nullptr; };
            c.start();
            QTRY_COMPARE(c.state(), ShareClient::Away);
            QVERIFY(!came);
        }
        // Without the secret, or with something else than Cells
        spoil = false;
        const auto members = server(a)->members().size();
        Invite wrong = server(a)->invite(true);
        wrong.hosts = QStringList{"127.0.0.1"};
        wrong.secret[3] = char(wrong.secret[3] ^ 1);
        { ShareClient c(wrong, "X"); c.start(); QTRY_COMPARE(c.state(), ShareClient::Away); }
        wrong.id[0] = char(wrong.id[0] ^ 1);
        { ShareClient c(wrong, "X"); c.start(); QTRY_COMPARE(c.state(), ShareClient::Over); QVERIFY(c.problem().contains("doesn't work any more")); }
        QWebSocket s;
        s.setProxy(QNetworkProxy::NoProxy);
        bool closed = false;
        connect(&s, &QWebSocket::connected, &s, [&] { s.sendBinaryMessage(QByteArray(3000, 'x')); });
        connect(&s, &QWebSocket::disconnected, &s, [&] { closed = true; });
        s.open(QUrl(QString("ws://127.0.0.1:%1").arg(server(a)->port())));
        QTRY_VERIFY(closed);
        QCOMPARE(server(a)->members().size(), members);
        put(b, 9, 0, "still fine"); QTRY_COMPARE(at(a, 9, 0), QString("still fine"));
    }

    // Windows drops what hasn't been read yet when the other end closes, so the host may not close right after its last words
    void lastWords() {
        openBoth();
        const auto port = server(a)->port();
        QTcpServer middle;
        QVERIFY(middle.listen(QHostAddress::LocalHost));
        connect(&middle, &QTcpServer::newConnection, this, [&] {
            auto* in = middle.nextPendingConnection();
            auto* out = new QTcpSocket(in);
            out->connectToHost(QHostAddress::LocalHost, port);
            if (!out->waitForConnected()) { in->abort(); return; }  // no longer shared
            connect(in, &QTcpSocket::readyRead, out, [in, out] { out->write(in->readAll()); });
            connect(out, &QTcpSocket::readyRead, in, [in, out] { QTimer::singleShot(150, in, [in, x = out->readAll()] { in->write(x); }); });
            connect(out, &QTcpSocket::disconnected, in, [in] { in->abort(); });
            connect(in, &QTcpSocket::disconnected, out, [out] { out->disconnectFromHost(); });
        });
        Invite i = server(a)->invite(true);
        i.hosts = QStringList{"127.0.0.1"};
        i.port = middle.serverPort();
        Workbook copy;
        ShareClient c(i, "Cem Oz");
        c.open = [&](const QByteArray& f) -> Workbook* { QFile o(dir.filePath("slow.cells")); if (!o.open(QIODevice::WriteOnly)) return nullptr; o.write(f); o.close(); std::string why; return copy.open(ss(o.fileName()), &why) ? &copy : nullptr; };
        c.start();
        QTRY_COMPARE(c.state(), ShareClient::Live);
        a->stopSharing();
        QTRY_COMPARE(c.state(), ShareClient::Over); QVERIFY(c.problem().contains("no longer shared"));
        QTRY_COMPARE(client(b)->state(), ShareClient::Over);
    }

    // A workbook that is closed keeps its port, or the people it is shared with would end up at another one
    void ownPort() {
        openBoth();
        const QString file = dir.filePath(QString("Orders %1.cells").arg(files));
        const auto port = server(a)->port();
        a->close(); delete a;
        QPointer<MainWindow> other;
        { open(); other = a; QVERIFY(server(other)->port() != port); }
        a = MainWindow::openWorkbook(file); QVERIFY(server(a)); QCOMPARE(server(a)->port(), port);
        QTRY_VERIFY_WITH_TIMEOUT(!b->workbook().readOnly, 15000); QVERIFY(same(a, b));
        other->stopSharing();
    }

    void bothWays() {
        openBoth();
        QCOMPARE(at(b, 0, 3), QString("36"));
        put(a, 0, 1, "11"); put(b, 1, 1, "12");
        QTRY_COMPARE(at(b, 0, 3), QString("56")); QTRY_COMPARE(at(a, 0, 3), QString("56"));
        QTRY_VERIFY(same(a, b));
        QCOMPARE(state(a), QString("Shared")); QCOMPARE(state(b), QString());
        // Undo there takes back what was done there
        b->workbook().undo(); b->grid()->refresh(); QTRY_COMPARE(at(a, 1, 1), QString("2")); QCOMPARE(at(a, 0, 1), QString("11"));
        // Pages, sheets and columns
        b->workbook().addSheet("Plan"); QTRY_COMPARE(a->tabs()->count(), 2); QCOMPARE(a->tabs()->tabText(1), QString("Plan"));
        a->workbook().insertLines(first(a), false, 0, 1); QTRY_COMPARE(at(b, 0, 1), QString("Item 1"));
        QTRY_VERIFY(same(a, b));
        // The filter is everybody's own until it is sent
        View v; v.conditions = {{2, Match::Greater, "5"}};
        b->workbook().setView(first(b), v); put(b, 20, 1, "x"); QTRY_COMPARE(at(a, 20, 1), QString("x")); QVERIFY(a->workbook().sheet(first(a))->view.conditions.empty());
        b->findChild<QAction*>("viewForAll")->trigger(); QTRY_COMPARE(int(a->workbook().sheet(first(a))->view.conditions.size()), 1);
        // The copy is a file of its own, and the way in isn't in it
        QVERIFY(QFile::exists(Prefs::saveFolder() + "/" + QString("Orders %1 (shared).cells").arg(files)));
    }

    // What a person is at stays the same cell while others move things
    void staysPut() {
        openBoth();
        const int s = first(b);
        a->goTo("B6"); b->goTo("A5");
        b->grid()->setFocus();
        key(b->grid(), "t"); QVERIFY(b->grid()->editing()); key(b->grid()->editor(), "yp");
        a->workbook().insertLines(first(a), true, 1, 2); a->grid()->refresh();
        QTRY_COMPARE(at(b, 6, 0), QString("Item 5"));
        QCOMPARE(b->grid()->row(), 6); QVERIFY(b->grid()->editing()); QCOMPARE(b->grid()->editor()->text(), QString("typ"));
        key(b->grid()->editor(), "ing"); QTest::keyClick(b->grid()->editor(), Qt::Key_Return);
        QTRY_COMPARE(at(a, 6, 0), QString("typing")); QCOMPARE(at(a, 4, 0), QString("Item 3"));
        // The copied cells, too
        b->goTo("A4"); b->copy(false);
        a->workbook().insertLines(first(a), true, 0, 1); QTRY_COMPARE(at(b, 1, 0), QString("")); QTRY_COMPARE(at(b, 4, 0), QString("Item 2"));
        b->goTo("F1"); b->paste(false); QTRY_COMPARE(at(a, 0, 5), QString("Item 2"));
        // The row goes while somebody types in it
        b->goTo("A9"); b->grid()->setFocus(); key(b->grid(), "g"); QVERIFY(b->grid()->editing());
        a->workbook().deleteLines(first(a), true, 8, 1);
        QTRY_VERIFY(!b->grid()->editing()); QTRY_VERIFY(message(b).contains("deleted"));
        QTRY_VERIFY(same(a, b));
        // A question about a column has to be answered before the column moves
        b->goTo("B2");
        QMessageBox box(b); box.setText("?"); box.open();
        a->workbook().insertLines(first(a), false, 0, 1);
        QTest::qWait(300); QCOMPARE(at(b, 1, 1), at(a, 1, 2)); QCOMPARE(b->grid()->col(), 1);
        box.close(); QTRY_COMPARE(b->grid()->col(), 2); QTRY_VERIFY(same(a, b));
        // The sheet goes
        const int two = a->workbook().addSheet("Two"); QTRY_COMPARE(b->tabs()->count(), 2);
        b->goTo("Two!B2"); QCOMPARE(b->grid()->sheet(), two);
        b->grid()->setFocus(); key(b->grid(), "g");
        a->workbook().removeSheet(two); QTRY_COMPARE(b->tabs()->count(), 1); QVERIFY(!b->grid()->editing()); QCOMPARE(b->grid()->sheet(), s);
        QTRY_VERIFY(same(a, b));
    }

    void whoIsThere() {
        openBoth();
        a->show(); b->show();
        auto* faces = a->findChild<QToolButton*>("faces"); QTRY_VERIFY(!faces->isHidden()); QCOMPARE(faces->toolTip(), QString("Also here: Ann Berg"));
        QCOMPARE(b->findChild<QToolButton*>("faces")->toolTip(), QString("Also here: Hanna Lind"));
        b->goTo("B3"); QTRY_COMPARE(a->grid()->people().size(), size_t(1)); QTRY_COMPARE(a->grid()->people()[0].row, 2); QCOMPARE(a->grid()->people()[0].col, 1);
        QCOMPARE(a->grid()->people()[0].name, std::string("Ann Berg"));
        a->goTo("A7"); QTRY_COMPARE(b->grid()->people()[0].row, 6);
        QPointer<MainWindow> c = join("Cem Oz", false); QVERIFY(client(c)); c->goTo("D1");
        QTRY_COMPARE(a->grid()->people().size(), size_t(2)); QTRY_COMPARE(b->grid()->people().size(), size_t(2)); QTRY_COMPARE(b->grid()->people()[1].col, 3);
        QVERIFY(a->grid()->people()[0].color != a->grid()->people()[1].color);
        const QColor color = Theme::person(a->grid()->people()[0].color);
        const QRect q = a->grid()->cellRect(2, 1);
        QCOMPARE(a->grid()->viewport()->grab().toImage().pixelColor(q.left() + q.width() / 2, q.bottom()).name(), color.name());
        // Insert above: the outline goes along
        a->workbook().insertLines(first(a), true, 0, 1); a->grid()->refresh(); QTRY_COMPARE(a->grid()->people()[0].row, 3);
        shot(a, "share-window"); shot(b, "share-guest");
        auto* d = a->shareDialog(); QTRY_COMPARE(d->findChildren<QPushButton*>("sharePersonRemove").size(), 2); shot(d, "share-dialog");
        shot(b->shareDialog(), "share-dialog-guest");
        // Somebody who can only look
        QCOMPARE(state(c), QString("View only"));
        c->goTo("A2"); c->grid()->setFocus(); key(c->grid(), "n"); QVERIFY(!c->grid()->editing()); QVERIFY(message(c).contains("not change it"));
        put(c, 1, 0, "no"); QCOMPARE(at(c, 1, 0), QString("Item 1")); QTest::qWait(50); QCOMPARE(at(a, 1, 0), QString("Item 1"));
        // Removing one leaves the others, and the invite they used no longer works
        const QString invite = server(a)->invite(false).text();
        QByteArray id; for (auto& m : server(a)->members()) if (m.name == "Cem Oz") id = m.id;
        server(a)->remove(id);
        QTRY_COMPARE(client(c)->state(), ShareClient::Over); QVERIFY(client(c)->problem().contains("no longer have access")); QVERIFY(c->workbook().readOnly); QCOMPARE(state(c), QString("No longer shared"));
        QVERIFY(server(a)->invite(false).text() != invite);
        put(b, 11, 0, "here"); QTRY_COMPARE(at(a, 11, 0), QString("here"));
        answer("Leave"); auto* mine = c->shareDialog(); shot(mine, "share-dialog-over"); mine->findChild<QPushButton*>("shareStop")->click();
        QVERIFY(!c->sharing()); put(c, 1, 0, "mine now"); QCOMPARE(at(c, 1, 0), QString("mine now"));
        Invite i; QVERIFY(Invite::read(invite, i));
        ShareClient again(i, "Cem Oz"); again.start(); QTRY_COMPARE(again.state(), ShareClient::Over);
    }

    // The host closes the workbook and opens it again
    void breaks() {
        openBoth();
        const QString file = dir.filePath(QString("Orders %1.cells").arg(files));
        b->goTo("B4");
        a->close(); delete a;
        QTRY_VERIFY(b->workbook().readOnly); QCOMPARE(state(b), QString("Read only until Hanna Lind is back")); QCOMPARE(at(b, 0, 0), QString("Item 1"));
        put(b, 0, 0, "no"); QCOMPARE(at(b, 0, 0), QString("Item 1")); b->workbook().undo(); QCOMPARE(at(b, 0, 0), QString("Item 1"));
        shot(b, "share-away");
        name("Hanna Lind");
        a = MainWindow::openWorkbook(file); QVERIFY(a); QVERIFY(server(a));
        put(a, 0, 0, "Back");
        QTRY_VERIFY_WITH_TIMEOUT(!b->workbook().readOnly, 15000); QTRY_COMPARE(at(b, 0, 0), QString("Back")); QCOMPARE(b->grid()->row(), 3); QCOMPARE(b->grid()->col(), 1); QVERIFY(same(a, b));
        put(b, 0, 1, "99"); QTRY_COMPARE(at(a, 0, 1), QString("99"));
        QCOMPARE(server(a)->members().size(), size_t(1));  // the same person
        // The one who joined closes it, and opens the copy later
        const QString copy = b->windowFilePath();
        b->close(); delete b;
        QTRY_COMPARE(server(a)->members()[0].person, 0);
        put(a, 2, 0, "Meanwhile");
        b = MainWindow::openWorkbook(copy); QVERIFY(client(b)); QTRY_COMPARE(client(b)->state(), ShareClient::Live); QTRY_COMPARE(at(b, 2, 0), QString("Meanwhile")); QVERIFY(same(a, b));
        QCOMPARE(server(a)->members().size(), size_t(1));
        // No longer shared
        a->stopSharing(); QTRY_COMPARE(client(b)->state(), ShareClient::Over); QVERIFY(b->workbook().readOnly); QVERIFY(client(b)->problem().contains("no longer shared"));
        put(a, 0, 0, "Alone"); QTest::qWait(50); QCOMPARE(at(b, 0, 0), QString("Back"));
        a->close(); delete a; a = MainWindow::openWorkbook(file); QVERIFY(a && !a->sharing());
    }

    // The network goes away for a moment while both go on
    void blips() {
        openBoth();
        for (int k = 0; k < 4; ++k) {
            for (auto* l : client(b)->findChildren<QWebSocket*>()) l->abort();
            put(a, 10 + k, 0, "a" + QString::number(k));
            QTRY_COMPARE(client(b)->state(), ShareClient::Live);
            put(b, 10 + k, 1, "b" + QString::number(k));
            QTRY_VERIFY(same(a, b) && at(a, 10 + k, 1) == "b" + QString::number(k));
        }
        QCOMPARE(server(a)->members().size(), size_t(1));
    }

    // An interface: the open row stays open, and what is typed in it goes to that row
    void pages() {
        openBoth();
        Interfaces f(1); f[0].id = freeInterfaceId(f); f[0].name = "Shop"; Page g = newPage(a->workbook(), PageKind::Details, first(a)); g.id = freePageId(f); g.name = "Items"; g.edits = true; f[0].pages = {g};
        a->workbook().setInterfaces(f);
        QTRY_COMPARE(int(b->workbook().interfaces().size()), 1);
        b->show(); QVERIFY(b->showInterfaces(true, g.id)); auto* v = b->interfaces(); v->openRow(3);
        QTRY_COMPARE(a->grid()->people()[0].row, -1);
        // The window gets its size now, and the fields may be made again for it
        QPointer<QLineEdit> e;
        b->activateWindow();
        QTRY_VERIFY([&] { for (auto* x : v->record()->findChildren<QLineEdit*>()) if (x->text() == "4") { e = x; x->setFocus(); return x->hasFocus(); } return false; }());
        QTest::qWait(100); QVERIFY(e && e->hasFocus());
        QPointer<QLineEdit> keep = e;
        e->selectAll(); key(e, "4");
        a->workbook().insertLines(first(a), true, 0, 2);
        QTest::qWait(400); QCOMPARE(at(b, 0, 0), QString("Item 1"));  // not in the middle of typing
        key(e, "4");
        QTRY_COMPARE_WITH_TIMEOUT(v->row(), 5, 6000); QTRY_COMPARE(at(a, 5, 1), QString("44")); QCOMPARE(at(a, 3, 1), QString("2")); QVERIFY(keep);
        a->workbook().deleteLines(first(a), true, 5, 1); QTRY_VERIFY(v->row() != 5 || at(b, 5, 0) != "Item 4"); QTRY_VERIFY(same(a, b));
        shot(b, "share-page");
    }

    // Both at once, as fast as they can
    void busy() {
        openBoth();
        QPointer<MainWindow> c = join("Cem Oz"); QVERIFY(client(c));
        for (int k = 0; k < 400; ++k) {
            MainWindow* w = k % 3 == 0 ? a : k % 3 == 1 ? b : c;
            Workbook& x = w->workbook();
            const int s = first(w), r = (k * 7) % 15, col = (k * 5) % 6;
            switch (k % 11) {
                case 3: x.insertLines(s, true, r, 1); break;
                case 6: x.deleteLines(s, true, r, 1); break;
                case 8: x.undo(); break;
                case 9: if (k % 22 == 9) x.insertLines(s, false, col, 1); else x.deleteLines(s, false, col, 1); break;
                default: x.setInput(s, r, col, std::to_string(k)); break;
            }
            w->grid()->refresh();
            if (k % 4 == 0) QTest::qWait(1);
            if (k % 90 == 50) for (auto* l : client(k % 180 == 50 ? b : c)->findChildren<QWebSocket*>()) l->abort();
        }
        QTRY_VERIFY(client(b)->state() == ShareClient::Live && client(c)->state() == ShareClient::Live && client(b)->settle(0) && client(c)->settle(0));
        QTRY_VERIFY(same(a, b) && same(a, c));
        QVERIFY(a->workbook().sheet(first(a))->used().r1 > 3);
    }

    // The one who shares is in the middle of something
    void hostIsBusy() {
        openBoth();
        QMessageBox box(a); box.setText("?"); box.open();
        put(b, 0, 0, "waits"); QCOMPARE(at(b, 0, 0), QString("waits"));
        QTRY_COMPARE_WITH_TIMEOUT(state(b), QString("Waiting for Hanna Lind"), 8000); QCOMPARE(at(a, 0, 0), QString("Item 1")); QVERIFY(!b->workbook().readOnly);
        box.close(); QTRY_COMPARE(at(a, 0, 0), QString("waits")); QTRY_COMPARE(state(b), QString());
    }

    // What others change waits until the tab is dropped, and they get the new order once
    void draggedTabs() {
        openBoth();
        for (int k = 0; k < 2; ++k) for (auto* x : a->findChildren<QAbstractButton*>()) if (x->toolTip() == "New sheet") x->click();
        QCOMPARE(a->tabs()->count(), 3); QTRY_COMPARE(b->tabs()->count(), 3); QTRY_VERIFY(same(a, b));
        for (auto* w : {a.data(), b.data()}) {
            auto* other = w == a ? b.data() : a.data();
            auto* t = w->tabs();
            const auto was = w->workbook().order();
            const std::vector<int> then{was[1], was[2], was[0]};
            const int y = t->height() / 2, x = t->tabRect(0).center().x(), z = t->tabRect(2).center().x();
            QTest::mousePress(t, Qt::LeftButton, {}, {x, y});
            for (int k = 1; k <= 30; ++k) { const QPointF p(x + (z - x) * k / 30, y); QMouseEvent e(QEvent::MouseMove, p, t->mapToGlobal(p), Qt::NoButton, Qt::LeftButton, {}); QApplication::sendEvent(t, &e); }
            const int s = was[1]; const std::string text = w == a ? "first" : "second";
            other->workbook().setInput(s, 0, 0, text); QTest::qWait(300);
            QVERIFY(w->workbook().display(s, 0, 0) != text); QCOMPARE(other->workbook().order(), was);
            QTest::mouseRelease(t, Qt::LeftButton, {}, {z, y});
            QCOMPARE(w->workbook().order(), then);
            QTRY_COMPARE(w->workbook().display(s, 0, 0), text); QTRY_COMPARE(other->workbook().order(), then); QTRY_VERIFY(same(a, b));
            QTRY_COMPARE(other->tabs()->tabData(2).toInt(), was[0]); QCOMPARE(t->tabData(2).toInt(), was[0]);
        }
    }

    void functions() {
        openBoth();
        b->workbook().setScripts({{0, "TWICE", "cells.defineFunction({name:'TWICE', params:['x'], run: x => x * 2})"}}); b->workbook().setScriptsAllowed(true);
        put(b, 0, 5, "=TWICE(B8)"); QTRY_COMPARE(a->workbook().scripts().size(), size_t(1));
        QVERIFY(!a->workbook().scriptsAllowed()); QTRY_VERIFY(!a->findChild<QFrame*>("notice")->isHidden());
        QTRY_COMPARE(qs(a->workbook().inputText(first(a), 0, 5)), QString("=TWICE(B8)"));
        put(a, 7, 1, "10"); QCOMPARE(at(a, 0, 5), QString("16"));  // what came with it, and nothing runs
        a->allowScripts(); QCOMPARE(at(a, 0, 5), QString("20")); QTRY_COMPARE(at(b, 0, 5), QString("20"));
    }

    void windows() {
        open();
        auto* d = a->shareDialog();
        d->findChild<QRadioButton*>("shareView")->click();
        const QString view = d->findChild<QLineEdit*>("shareInvite")->text();
        QCOMPARE(view, server(a)->invite(false).text()); QVERIFY(view != server(a)->invite(true).text());
        d->findChild<QPushButton*>("shareCopy")->click(); QCOMPARE(QApplication::clipboard()->text(), view);
        d->findChild<QPushButton*>("shareRenew")->click(); QVERIFY(d->findChild<QLineEdit*>("shareInvite")->text() != view);
        b = MainWindow::newWorkbook();
        auto* j = b->joinDialog();
        QCOMPARE(j->findChild<QPlainTextEdit*>("joinInvite")->toPlainText(), view);  // from the clipboard
        shot(j, "share-join");
        j->findChild<QPushButton*>("joinNow")->click(); QTRY_VERIFY(j->findChild<QLabel*>("problem")); QTRY_VERIFY(j->findChild<QLabel*>("problem")->text().contains("any more"));
        j->setInvite("cells:abc"); j->findChild<QPushButton*>("joinNow")->click(); QVERIFY(j->findChild<QLabel*>("problem")->text().contains("isn't a whole invite"));
        j->reject();
        answer("Stop sharing"); d->findChild<QPushButton*>("shareStop")->click(); QVERIFY(!a->sharing());
        shot(d, "share-dialog-start");
        d->findChild<QPushButton*>("shareStart")->click(); QVERIFY(a->sharing());
        // Every text fits, also with large letters
        const QFont was = QApplication::font();
        for (int size : {9, 13, 18}) {
            QFont f = was; f.setPointSize(size); QApplication::setFont(f);
            QTest::qWait(20);
            for (QDialog* x : {static_cast<QDialog*>(a->shareDialog())}) { x->adjustSize(); QTest::qWait(20); for (auto* l : x->findChildren<QLabel*>()) if (l->isVisible() && l->wordWrap()) QVERIFY2(l->height() >= l->heightForWidth(l->width()), qPrintable(l->text())); }
        }
        QApplication::setFont(was);
        // The list of who may come in is only for this person to read
        const QDir s(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/sharing");
        const auto all = s.entryInfoList(QDir::Files); QVERIFY(!all.isEmpty());
#ifndef Q_OS_WIN
        for (auto& f : all) QVERIFY(!(f.permissions() & (QFile::ReadGroup | QFile::ReadOther)));
#endif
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
    app.setApplicationName("CellsSharingTest");
    app.setQuitOnLastWindowClosed(false);
    app.setAttribute(Qt::AA_DontShowIconsInMenus);
    Workbook::rowColumnsByDefault = false;
    Theme::apply(1);
    QTemporaryDir own;
    Prefs::setFolder(own.path());
    SharingTests t;
    return QTest::qExec(&t, argc, argv);
}
#include "sharing_tests.moc"
