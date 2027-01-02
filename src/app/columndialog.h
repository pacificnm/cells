// Chooses what a column holds, with the options, colors and formats that go with it.
#pragma once
#include <QDialog>
#include <functional>
#include <map>
#include <string>

#include "workbook.h"

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QScrollArea;
class QSpinBox;
class QVBoxLayout;

class ColumnDialog;
// After the window closed: opens the encrypted columns, or makes the key for the first one. False if that fails.
bool takePassword(cells::Workbook& wb, const ColumnDialog& d, cells::ColumnType& t);

class ColumnDialog : public QDialog {
    Q_OBJECT
public:
    ColumnDialog(QWidget* parent, const cells::Workbook& wb, int sheet, int col);
    cells::ColumnType type() const;
    std::map<std::string, std::string> renamed() const;  // options with a new name, by their old one
    QString title() const;
    QString about() const;  // the description
    void editAbout();       // starts there
    void setKind(cells::Kind k);
    std::vector<int> lookups() const;  // for links: columns of the other sheet to add beside it
    enum class Ask { Nothing, New, Enter };
    Ask asks() const;      // whether the chosen type needs a password: a new one, or the one that encrypted columns have
    void accept() override;
    bool primary() const;  // whether it should be the sheet's primary column

protected:
    bool event(QEvent* e) override;

private:
    void fit(bool shrink);  // tall enough for every line of the notes, which depends on the width and the font
    struct Row { std::string was, name; int color; };
    void changed();     // another kind of column
    void rebuild();     // the rows of options
    void fitDetails();  // as many lines as the description needs, up to a few
    void check();       // says what will happen to the cells
    void addOption();
    void listShown();   // the columns a lookup can show
    void listPicks();
    void showLook(const cells::NumberLook& l);
    const cells::Workbook& wb_;
    int sheet_, col_;
    cells::ColumnType had_;
    std::vector<Row> rows_;
    QLineEdit *title_, *least_, *most_, *domains_;
    QPlainTextEdit* details_;
    QComboBox *kind_, *date_, *phone_, *symbol_, *negative_, *target_, *via_, *show_;
    QSpinBox* decimals_;
    QCheckBox *time_, *commas_, *many_, *primary_, *required_, *strict_;
    QWidget *optionPart_, *datePart_, *phonePart_, *numberPart_, *moneyPart_, *linkPart_, *lookupPart_, *secretPart_, *limitPart_, *domainPart_;
    QLabel *leastName_, *mostName_, *passwordName_, *againName_, *secretNote_;
    QLineEdit *password_, *again_;
    friend bool takePassword(cells::Workbook& wb, const ColumnDialog& d, cells::ColumnType& t);
    cells::Limits limits_ = cells::Limits::None;                          // what the limits are about now
    std::map<cells::Limits, std::pair<QString, QString>> typed_;          // limits of other types, in case the person goes back
    QScrollArea* scroll_;
    QLabel *about_, *note_, *sample_, *names_;
    QPushButton* save_;
    QListWidget* picks_;
    QLabel* picksName_;
};

// Ticks columns of the sheet that a link column links to, to show them beside it.
class LookupDialog : public QDialog {
    Q_OBJECT
public:
    LookupDialog(QWidget* parent, const cells::Workbook& wb, int sheet, int link);
    std::vector<int> lookups() const;

private:
    QListWidget* picks_;
};

// The window for a column, which puts what was chosen in the sheet with `change` and then calls `done`
void openColumn(QWidget* parent, cells::Workbook* wb, int sheet, int col, bool add, const std::function<bool(const std::function<void()>&)>& change, const std::function<void(int)>& done);
int makeColumn(cells::Workbook& wb, int sheet, int col, cells::ColumnType& t, std::vector<int>& lookups);  // where it is
