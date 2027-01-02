#include "passworddialog.h"

#include <QAction>
#include <QApplication>
#include <QDialogButtonBox>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
#include <QPushButton>
#include <QVBoxLayout>

#include "theme.h"
#include "workbook.h"

using namespace cells;

std::string passwordText(const QString& typed) { return ss(typed.normalized(QString::NormalizationForm_C)); }
QLineEdit* passwordLine(const char* name) {
    auto* e = new QLineEdit;
    e->setObjectName(name);
    e->setEchoMode(QLineEdit::Password);
    e->setMaxLength(1000);
    e->setInputMethodHints(Qt::ImhSensitiveData | Qt::ImhNoPredictiveText | Qt::ImhNoAutoUppercase);
    return e;
}

PasswordDialog::PasswordDialog(QWidget* parent, Workbook* wb, bool change) : FitDialog(parent), wb_(wb), change_(change) {
    setObjectName("passwordDialog");
    setWindowTitle(change ? tr("Change encryption password") : tr("Unlock encrypted columns"));
    setMinimumWidth(400);
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(18, 16, 18, 14);
    v->setSpacing(8);
    auto words = [&](const QString& t) { auto* l = new QLabel(t); l->setObjectName("muted"); l->setWordWrap(true); v->addWidget(l); return l; };
    auto line = [&](const QString& t, const char* name) {
        auto* e = passwordLine(name);
        auto* l = new QLabel(t);
        l->setObjectName("muted");
        l->setBuddy(e);
        v->addWidget(l);
        v->addWidget(e);
        connect(e, &QLineEdit::textChanged, this, &PasswordDialog::check);
        return e;
    };
    if (!change) words(tr("The encrypted columns of this workbook can be read until you lock them or close it. Cells doesn't keep the password."));
    now_ = line(change ? tr("&Password now") : tr("&Password"), "passwordNow");
    if (change) {
        next_ = line(tr("&New password"), "passwordNext");
        again_ = line(tr("New password &again"), "passwordAgain");
        words(tr("If you forget it, nobody can read these columns again. Copies of the workbook that you made earlier keep the old password. Changing it clears the undo history."));
    }
    note_ = new QLabel;
    note_->setObjectName("formError");
    note_->setWordWrap(true);
    note_->hide();
    v->addWidget(note_);
    v->addSpacing(6);
    auto* box = new QDialogButtonBox(QDialogButtonBox::Cancel);
    ok_ = box->addButton(change ? tr("Change password") : tr("Unlock"), QDialogButtonBox::AcceptRole);
    ok_->setObjectName("passwordOk");
    ok_->setProperty("primary", true);
    ok_->setDefault(true);
    connect(box, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    v->addWidget(box);
    check();
    now_->setFocus();
}
void PasswordDialog::check() {
    QString bad;
    if (change_ && !next_->text().isEmpty()) {
        if (next_->text().size() < kShortestPassword) bad = tr("The new password needs at least %1 characters.").arg(kShortestPassword);
        else if (!again_->text().isEmpty() && again_->text() != next_->text()) bad = tr("The two new passwords aren't the same.");
    }
    note_->setText(bad);
    note_->setVisible(!bad.isEmpty());
    ok_->setEnabled(bad.isEmpty() && !now_->text().isEmpty() && (!change_ || (!next_->text().isEmpty() && next_->text() == again_->text())));
}
void PasswordDialog::accept() {
    if (!ok_->isEnabled()) return;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const bool ok = change_ ? wb_->changePassword(passwordText(now_->text()), passwordText(next_->text())) : wb_->unlock(passwordText(now_->text()));
    QApplication::restoreOverrideCursor();
    if (ok) { QDialog::accept(); return; }
    note_->setText(tr("That isn't the password."));
    note_->show();
    now_->setFocus();
    now_->selectAll();
}

bool askPassword(QWidget* parent, Workbook* wb) {
    if (!wb || !wb->locked()) return bool(wb);
    QPointer<PasswordDialog> d = new PasswordDialog(parent, wb, false);
    const bool ok = d->exec() == QDialog::Accepted;
    delete d;
    return ok;
}
bool readyToWrite(QWidget* parent, Workbook* wb, int sheet, int col) { return wb && (wb->canOpen(sheet, col) || (askPassword(parent, wb) && wb->canOpen(sheet, col))); }
