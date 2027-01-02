// Sets up a filter of a whole dashboard: which field it uses in each data sheet, and which report sheets follow it.
#pragma once
#include <QDialog>
#include <vector>

#include "interface.h"
#include "workbook.h"

class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QVBoxLayout;
class QScrollArea;

class BoardFilterDialog : public QDialog {
    Q_OBJECT
public:
    BoardFilterDialog(QWidget* parent, const cells::Workbook& wb, const cells::Page& page, const cells::BoardFilter& f);  // id 0: a new one
    cells::BoardFilter filter() const;
    bool removed() const { return removed_; }

private:
    void by(int i);    // another field to filter by
    void fill();       // the data sheets and their report sheets
    void check();
    const cells::Workbook& wb_;
    std::vector<int> reports_, sheets_;  // on the page, and where their rows come from
    std::vector<cells::BoardFilter::Use> fields_;  // to choose from, one of each name
    cells::BoardFilter f_;
    bool removed_ = false;
    QComboBox* by_;
    QLineEdit* name_;
    QScrollArea* uses_;
    QLabel* bad_;
    QPushButton *start_, *ok_;
};
