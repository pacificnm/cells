#include <QApplication>
#include <QFileOpenEvent>
#include <QNetworkProxyFactory>
#include <clocale>

#include "mainwindow.h"
#include "profiledialog.h"

// Opens files that macOS hands over when one is double-clicked.
class App : public QApplication {
public:
    using QApplication::QApplication;
    bool event(QEvent* e) override {
        if (e->type() == QEvent::FileOpen) { MainWindow::openWorkbook(static_cast<QFileOpenEvent*>(e)->file()); return true; }
        return QApplication::event(e);
    }
};

int main(int argc, char** argv) {
    App app(argc, argv);
    std::setlocale(LC_NUMERIC, "C");  // Qt picks the system's; the formula engine always uses "."
    App::setOrganizationName("Cells");
    App::setApplicationName("Cells");
    App::setApplicationVersion(CELLS_VERSION);
    App::setDesktopFileName("org.cells.Cells");
    App::setAttribute(Qt::AA_DontShowIconsInMenus);
    QNetworkProxyFactory::setUseSystemConfiguration(true);
    MainWindow::applyTheme(Prefs::view().theme);
    MainWindow::restoreSession(App::arguments().mid(1));
    MainWindow::askProfile();
    return app.exec();
}
