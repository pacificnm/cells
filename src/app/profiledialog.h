// The person's profile and preferences: where they are kept, and the two windows that change them.
#pragma once
#include <QDialog>

#include "profile.h"

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;

// How the app looks for this person, whatever workbook is open.
struct AppView {
    int theme = 0;       // as in Theme::apply
    double zoom = 1;
    QString side;        // the panel on the right: "functions", "assistant" or none
    bool rowColumns = true;  // sheets get Created, Created By, Last Modified and Modified By
};

namespace Prefs {
QString standardFolder();             // My Cells, in the person's documents
QString folder();                     // where workbooks go, and where profile.db is
QString saveFolder();                 // the same, made if need be, or the documents if it can't be used
QString file(const QString& folder);  // its profile.db
bool start(QString* why);             // makes the folder and the file the first time
void setFolder(const QString& folder);
AppView view();
bool setView(const AppView& v, QString* why = nullptr);
bool profile(cells::Profile& p, QString* why);
bool setProfile(const cells::Profile& p, QString* why);
}

QPixmap avatarPicture(const cells::Profile& p, int size, qreal dpr);  // round; the initials without a picture

class FitDialog : public QDialog {  // always tall enough for its notes, whatever the font
public:
    using QDialog::QDialog;

protected:
    bool event(QEvent* e) override;
};

class ProfileDialog : public FitDialog {
    Q_OBJECT
public:
    explicit ProfileDialog(QWidget* parent, bool first = false);  // first: Cells has just started, and needs one
    bool stuck() const { return stuck_; }  // it couldn't be saved
    bool usePicture(const QString& file);
    void accept() override;

private:
    void showFace();
    cells::Profile now_;
    QLabel *face_, *note_;
    QLineEdit *name_, *email_;
    QPushButton *remove_, *cancel_;
    bool first_, stuck_ = false;
};

class PreferencesDialog : public FitDialog {
    Q_OBJECT
public:
    PreferencesDialog(QWidget* parent, const AppView& now);
    void setFolder(const QString& folder);
    AppView view() const;
    void accept() override;

private:
    AppView was_;
    QString folder_;
    QLineEdit* path_;
    QLabel *note_, *moves_;
    QPushButton* standard_;
    QComboBox *theme_, *zoom_, *side_;
    QCheckBox* columns_;
};
