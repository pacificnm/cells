// Chooses what a column holds, with the options, colors and formats that go with it.
#pragma once
#include <QDialog>
#include <map>
#include <string>

#include "workbook.h"

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QScrollArea;
class QSpinBox;
class QVBoxLayout;

class ColumnDialog : public QDialog {
    Q_OBJECT
public:
    ColumnDialog(QWidget* parent, const cells::Workbook& wb, int sheet, int col);
    cells::ColumnType type() const;
    std::map<std::string, std::string> renamed() const;  // options with a new name, by their old one
    QString title() const;
    void setKind(cells::Kind k);
    bool primary() const;  // whether it should be the sheet's primary column

protected:
    bool event(QEvent* e) override;

private:
    void fit(bool shrink);  // tall enough for every line of the notes, which depends on the width and the font
    struct Row { std::string was, name; int color; };
    void changed();     // another kind of column
    void rebuild();     // the rows of options
    void check();       // says what will happen to the cells
    void addOption();
    void showLook(const cells::NumberLook& l);
    const cells::Workbook& wb_;
    int sheet_, col_;
    cells::ColumnType had_;
    std::vector<Row> rows_;
    QLineEdit* title_;
    QComboBox *kind_, *date_, *phone_, *header_, *symbol_, *negative_, *target_;
    QSpinBox* decimals_;
    QCheckBox *time_, *commas_, *many_, *primary_;
    QWidget *optionPart_, *datePart_, *phonePart_, *rowsPart_, *numberPart_, *moneyPart_, *linkPart_;
    QScrollArea* scroll_;
    QLabel *about_, *note_, *sample_, *names_;
    QPushButton* save_;
};
