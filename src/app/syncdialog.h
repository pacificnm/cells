// The settings of a sheet that follows an Excel file: which file, which columns, and what tells its rows apart.
#pragma once
#include "profiledialog.h"
#include "sheetsync.h"

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
class QTableWidget;
class QWidget;

class SyncDialog : public FitDialog {
    Q_OBJECT
public:
    SyncDialog(QWidget* parent, const cells::Workbook& wb, int sheet);  // the sheet that is open
    bool setFile(const QString& file, QString* why = nullptr);  // reads it and fills in the rest

    bool fresh() const;        // into a new sheet
    bool stopped() const { return stopped_; }
    QString sheetName() const;  // for a new one
    cells::Sync sync() const;   // columns that don't exist yet aren't in it; they are in added()
    std::vector<std::string> added() const;
    const cells::SourceTable& table() const { return table_; }
    const SourceFile& file() const { return file_; }

private:
    bool read(QString* why);
    void fillTabs();
    void fillTable(bool again = false);
    void show();
    void judge();  // what is still missing, and what the choices mean
    void browse();
    const cells::Workbook& wb_;
    int sheet_;
    bool had_, stopped_ = false, quiet_ = false;
    cells::Sync was_;
    QString picked_;  // the file that the person chose
    SourceFile file_;
    std::unique_ptr<cells::Workbook> book_;
    cells::SourceTable table_;
    QLineEdit *path_, *pattern_;
    QComboBox *which_, *tab_, *into_, *gone_;
    QSpinBox* head_;
    QLabel *newest_, *note_, *own_;
    QTableWidget* cols_;
    QCheckBox *auto_, *grows_;
    QPushButton *ok_;
};
