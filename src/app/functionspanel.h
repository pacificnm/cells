// The panel for writing, testing and saving custom JavaScript functions.
#pragma once
#include <QWidget>
#include <functional>

#include "workbook.h"

class QComboBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;

// The person's own functions, kept as .js files next to the app's settings.
namespace Library {
QString dir();
std::vector<cells::Script> load();
bool save(const std::string& name, const std::string& source, QString* error);
bool remove(const std::string& name);
}

class FunctionsPanel : public QWidget {
    Q_OBJECT
public:
    explicit FunctionsPanel(QWidget* parent = nullptr);
    void setWorkbook(cells::Workbook* wb);
    void refresh();       // after the workbook's functions changed elsewhere
    bool leaveDraft();    // asks about unsaved changes; false means stay
    void newFunction();
    void runTest();
    bool saveDraft();
    QPlainTextEdit* code() const { return code_; }
    QLabel* result() const { return result_; }

signals:
    void workbookScripts(const std::vector<cells::Script>& s);
    void libraryChanged();
    void closed();

private:
    struct Item { bool library; int id; std::string name; };  // id 0: not saved yet
    void rebuildList();
    void show(int index);
    void updateTests();
    void removeCurrent();
    std::string source(const Item& i) const;
    // Loads the draft next to the other functions, to try it before saving.
    std::string loadDraft();

    cells::Workbook* wb_ = nullptr;
    cells::ScriptEngine trial_;
    std::vector<cells::Script> library_;
    std::vector<Item> items_;
    Item now_{false, 0, {}};
    QString saved_;
    bool quiet_ = false;
    bool asked_ = false;  // "New function" was pressed, so the example stays until it is saved
    QListWidget* list_;
    QPlainTextEdit* code_;
    QComboBox *where_, *which_;
    QWidget* tests_;
    QFormLayout* form_;
    std::vector<std::pair<std::string, QLineEdit*>> inputs_;
    QLabel *result_, *blocked_;
    QPushButton *run_, *save_, *delete_;
    QTimer* wait_;
};
