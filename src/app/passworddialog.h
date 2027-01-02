// The windows that ask for the password of encrypted columns. See vault.h: the password is used at once and not kept.
#pragma once
#include <string>

#include "profiledialog.h"

class QWidget;
namespace cells { class Workbook; }

std::string passwordText(const QString& typed);  // accents are written the same way on every system
QLineEdit* passwordLine(const char* name);

// Asks until it is right or the person gives up. True: encrypted columns can be read now. Asks nothing if they could be already.
bool askPassword(QWidget* parent, cells::Workbook* wb);
// Before something is written in this column. Asks only if it is encrypted and locked.
bool readyToWrite(QWidget* parent, cells::Workbook* wb, int sheet, int col);

class PasswordDialog : public FitDialog {
    Q_OBJECT
public:
    PasswordDialog(QWidget* parent, cells::Workbook* wb, bool change);
    void accept() override;

private:
    void check();
    cells::Workbook* wb_;
    bool change_;
    QLineEdit *now_, *next_ = nullptr, *again_ = nullptr;
    QLabel* note_;
    QPushButton* ok_;
};
