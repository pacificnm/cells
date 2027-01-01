// The windows for sharing a workbook and for joining one, and the faces of the people who are in it.
#pragma once
#include <QToolButton>

#include "profiledialog.h"
#include "sharenet.h"

class QPlainTextEdit;
class QRadioButton;
class QVBoxLayout;

class ShareDialog : public FitDialog {  // stays open beside the workbook
    Q_OBJECT
public:
    explicit ShareDialog(QWidget* parent);
    void setSession(ShareSession* s);  // null: not shared
    void sync();

signals:
    void startWanted();
    void stopWanted();
    void leaveWanted();

private:
    QWidget* person(const QString& name, int color, const QString& what, const QByteArray& remove);
    void show_(bool edits);
    QPointer<ShareSession> s_;
    QWidget *off_, *on_;
    QLabel *about_, *title_, *note_, *firewall_;
    QWidget* inviteBox_;
    QRadioButton *edit_, *view_;
    QLineEdit* invite_;
    QPushButton *copy_, *renew_, *stop_, *again_;
    QVBoxLayout* people_;
    QString drawn_;
};

class JoinDialog : public FitDialog {
    Q_OBJECT
public:
    JoinDialog(QWidget* parent, const QString& me);
    void setInvite(const QString& t);
    std::function<cells::Workbook*(ShareClient* c, const QByteArray& file)> opened;  // makes a window for it, which then keeps the client
    void accept() override;

private:
    void tell(const QString& t, bool bad);
    QString me_;
    QPlainTextEdit* text_;
    QLabel* note_;
    QPushButton* join_;
    std::unique_ptr<ShareClient> client_;
};

// Who else is here, as circles with their initials, in the row of the menus
class Faces : public QToolButton {
    Q_OBJECT
public:
    explicit Faces(QWidget* parent = nullptr);
    void setPeople(const std::vector<cells::Person>& all, bool shared);
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent*) override;

private:
    std::vector<cells::Person> all_;
};
