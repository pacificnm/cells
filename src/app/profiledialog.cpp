#include "profiledialog.h"

#include <QApplication>
#include <QBuffer>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QSettings>
#include <QStandardPaths>
#include <QVBoxLayout>

#include "coltype.h"
#include "parts.h"
#include "theme.h"
#include "workbook.h"

using namespace cells;

// ---- where it is kept ----

static QString documents() { return QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation); }
static bool same(const QString& a, const QString& b) { return samePath(QDir::cleanPath(a), QDir::cleanPath(b)); }
QString Prefs::standardFolder() { return QDir::cleanPath(documents() + "/My Cells"); }
static void sign();
// Only the way to the folder is kept outside it
QString Prefs::folder() { const QString f = QSettings().value("folder").toString(); return f.isEmpty() ? standardFolder() : f; }
void Prefs::setFolder(const QString& f) { QSettings s; if (same(f, standardFolder())) s.remove("folder"); else s.setValue("folder", QDir::cleanPath(f)); sign(); }
QString Prefs::file(const QString& folder) { return folder + "/profile.db"; }
// A folder of the person's own isn't made again: it may be on a drive that isn't there right now
static bool there(QString* why) {
    const QString f = Prefs::folder();
    if (QFileInfo(f).isDir() || (same(f, Prefs::standardFolder()) && QDir().mkpath(f))) return true;
    if (why) *why = QObject::tr("Your default folder can't be found: %1").arg(QDir::toNativeSeparators(f));
    return false;
}
QString Prefs::saveFolder() { return there(nullptr) ? folder() : documents(); }
static bool save(const Profile* p, const Settings& s, QString* why) {
    std::string e;
    if (!there(why)) return false;
    if (saveProfile(ss(Prefs::file(Prefs::folder())), p, s, &e)) return true;
    if (why) *why = qs(e);
    return false;
}
static Settings settingsOf(const AppView& v) { return {{"view.theme", std::to_string(v.theme)}, {"view.zoom", std::to_string(qRound(v.zoom * 100))}, {"view.panel", ss(v.side)}, {"sheet.row_columns", v.rowColumns ? "1" : "0"}}; }
// The name that goes on a person's changes
static void sign() { Profile p; if (Prefs::profile(p, nullptr)) Workbook::person = trim(p.name); }
bool Prefs::start(QString* why) {
    if (!there(why)) return false;
    const bool ok = QFile::exists(file(folder())) || setView(view(), why);
    sign();
    return ok;
}
AppView Prefs::view() {
    AppView v;
    v.theme = QSettings().value("theme", 0).toInt();  // where it was before 0.19
    Profile p;
    Settings s;
    if (readProfile(ss(file(folder())), p, s, nullptr)) {
        auto number = [&](const char* k, int& to) { bool ok = false; const int n = s.count(k) ? qs(s[k]).toInt(&ok) : 0; if (ok) to = n; };
        int z = 100;
        number("view.theme", v.theme);
        number("view.zoom", z);
        v.zoom = std::clamp(z, 50, 300) / 100.0;
        if (const QString x = qs(s["view.panel"]); x == "functions" || x == "assistant") v.side = x;
        v.rowColumns = s["sheet.row_columns"] != "0";
    }
    if (v.theme < 0 || v.theme > 2) v.theme = 0;
    return v;
}
bool Prefs::setView(const AppView& v, QString* why) { return save(nullptr, settingsOf(v), why); }
bool Prefs::profile(Profile& p, QString* why) {
    Settings s;
    std::string e;
    if (!there(why)) return false;
    if (readProfile(ss(file(folder())), p, s, &e)) return true;
    if (why) *why = qs(e);
    return false;
}
bool Prefs::setProfile(const Profile& p, QString* why) { if (!save(&p, {}, why)) return false; Workbook::person = trim(p.name); return true; }

// ---- the profile ----

QPixmap avatarPicture(const Profile& p, int size, qreal dpr) {
    QPixmap px(QSize(size, size) * dpr);
    px.setDevicePixelRatio(dpr);
    px.fill(Qt::transparent);
    QPainter g(&px);
    g.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    QPainterPath round;
    round.addEllipse(QRectF(0, 0, size, size));
    g.setClipPath(round);
    const QImage i = picture(p.avatar);
    g.fillRect(0, 0, size, size, Theme::current().tint);
    if (!i.isNull()) { g.drawImage(QRectF(0, 0, size, size), i); return px; }
    g.setPen(Theme::current().acc);
    const QStringList parts = qs(p.name).simplified().split(' ', Qt::SkipEmptyParts);
    if (parts.isEmpty()) {  // nobody yet: a head and shoulders
        g.setPen(Qt::NoPen);
        g.setBrush(Theme::current().acc);
        g.drawEllipse(QRectF(size * .34, size * .2, size * .32, size * .32));
        g.drawEllipse(QRectF(size * .2, size * .6, size * .6, size * .6));
        return px;
    }
    auto first = [](const QString& s) { return s.left(s[0].isHighSurrogate() ? 2 : 1).toUpper(); };
    QFont f = QApplication::font();
    f.setPixelSize(size * 2 / 5);
    f.setWeight(QFont::DemiBold);
    g.setFont(f);
    g.drawText(QRectF(0, 0, size, size), Qt::AlignCenter, first(parts.first()) + (parts.size() > 1 ? first(parts.last()) : QString()));
    return px;
}

bool FitDialog::event(QEvent* e) {
    if (e->type() == QEvent::DeferredDelete) return QDialog::event(e);  // nothing is left after that
    const bool r = QDialog::event(e);
    if (layout() && (e->type() == QEvent::Show || e->type() == QEvent::Resize || e->type() == QEvent::LayoutRequest)) {
        if (const int w = layout()->totalMinimumSize().width(); w > minimumWidth()) setMinimumWidth(w);
        if (const int h = layout()->totalHeightForWidth(width()); h > 0 && h != minimumHeight()) setMinimumHeight(h);
    }
    return r;
}
static QVBoxLayout* page(QDialog* d, int width) {
    d->setMinimumWidth(width);
    auto* v = new QVBoxLayout(d);
    v->setContentsMargins(18, 16, 18, 14);
    v->setSpacing(8);
    return v;
}
static QLabel* label(const QString& t, QWidget* of) { auto* l = new QLabel(t); l->setObjectName("muted"); l->setBuddy(of); return l; }
static QPushButton* saveOrCancel(QDialog* d, QVBoxLayout* v) {
    auto* box = new QDialogButtonBox(QDialogButtonBox::Cancel);
    auto* ok = box->addButton(QObject::tr("Save"), QDialogButtonBox::AcceptRole);
    ok->setObjectName("save");
    ok->setProperty("primary", true);
    ok->setDefault(true);
    QObject::connect(box, &QDialogButtonBox::accepted, d, &QDialog::accept);
    QObject::connect(box, &QDialogButtonBox::rejected, d, &QDialog::reject);
    v->addSpacing(6);
    v->addWidget(box);
    return box->button(QDialogButtonBox::Cancel);
}
static void tell(QLabel* note, const QString& t) { note->setText(t); note->setVisible(!t.isEmpty()); }
static QPushButton* push(const QString& t, const char* name) { auto* b = new QPushButton(t); b->setObjectName(name); b->setAutoDefault(false); return b; }

ProfileDialog::ProfileDialog(QWidget* parent, bool first) : FitDialog(parent), first_(first) {
    setObjectName("profileDialog");
    setWindowTitle(first ? tr("Welcome to Cells") : tr("Profile"));
    auto* v = page(this, 420);
    if (first) {
        v->addWidget(words(tr("Welcome to Cells"), "formSectionTitle"));
        v->addWidget(words(tr("Enter your name and email address to start. You can add a picture now or later, with Profile in the File menu."), "muted"));
        v->addSpacing(8);
    }
    auto* top = new QHBoxLayout;
    top->setSpacing(16);
    face_ = new QLabel;
    face_->setObjectName("profileFace");
    face_->setFixedSize(88, 88);
    top->addWidget(face_);
    auto* side = new QVBoxLayout;
    side->addStretch();
    auto* row = new QHBoxLayout;
    auto* choose = push(tr("&Choose picture..."), "choosePicture");
    remove_ = push(tr("&Remove"), "removePicture");
    row->addWidget(choose);
    row->addWidget(remove_);
    row->addStretch();
    side->addLayout(row);
    side->addWidget(words(tr("A PNG or JPEG. The middle of it is used."), "muted"));
    side->addStretch();
    top->addLayout(side, 1);
    v->addLayout(top);
    v->addSpacing(6);
    name_ = new QLineEdit;
    name_->setObjectName("profileName");
    name_->setMaxLength(200);
    v->addWidget(label(tr("&Name"), name_));
    v->addWidget(name_);
    email_ = new QLineEdit;
    email_->setObjectName("profileEmail");
    email_->setMaxLength(254);
    v->addWidget(label(tr("&Email address"), email_));
    v->addWidget(email_);
    v->addWidget(words(tr("Kept in your default folder. People you share a workbook with see your name. Your email address isn't sent anywhere."), "muted"));
    note_ = words({}, "problem");
    v->addWidget(note_);
    v->addStretch();
    cancel_ = saveOrCancel(this, v);
    if (first) cancel_->setText(tr("Quit"));
    QString why;
    Prefs::profile(now_, &why);
    name_->setText(qs(now_.name));
    email_->setText(qs(now_.email));
    tell(note_, why);
    showFace();
    connect(name_, &QLineEdit::textChanged, this, [this](const QString& t) { now_.name = ss(t); tell(note_, {}); showFace(); });
    connect(email_, &QLineEdit::textChanged, this, [this] { tell(note_, {}); });
    connect(remove_, &QPushButton::clicked, this, [this] { now_.avatar.reset(); showFace(); });
    connect(choose, &QPushButton::clicked, this, [this] {
        const QString f = QFileDialog::getOpenFileName(this, tr("Profile picture"), QStandardPaths::writableLocation(QStandardPaths::PicturesLocation), tr("Pictures (*.png *.jpg *.jpeg)"));
        if (!f.isEmpty()) usePicture(f);
    });
    name_->setFocus();
}
void ProfileDialog::showFace() {
    face_->setPixmap(avatarPicture(now_, 88, devicePixelRatioF()));
    remove_->setEnabled(bool(now_.avatar));
}
bool ProfileDialog::usePicture(const QString& file) {
    QFile d(file);
    QImage i;
    if (d.open(QIODevice::ReadOnly)) i = readPicture(&d);
    if (i.isNull()) { tell(note_, tr("That file can't be used as a picture.")); return false; }
    const int side = std::min(i.width(), i.height());
    i = i.copy((i.width() - side) / 2, (i.height() - side) / 2, side, side);
    if (side > 256) i = i.scaled(256, 256, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    QImage clean(i.size(), QImage::Format_ARGB32);  // only the picture, not where or when a camera took it
    clean.fill(Qt::transparent);
    { QPainter p(&clean); p.drawImage(QRect(QPoint(), i.size()), i); }
    QByteArray b;
    QBuffer o(&b);
    o.open(QIODevice::WriteOnly);
    if (!clean.save(&o, "PNG")) { tell(note_, tr("That file can't be used as a picture.")); return false; }
    now_.avatar = std::make_shared<const std::string>(b.constData(), b.size());
    tell(note_, {});
    showFace();
    return true;
}
void ProfileDialog::accept() {
    now_.name = ss(name_->text().trimmed());
    if (now_.name.empty()) { tell(note_, tr("Enter your name.")); name_->setFocus(); return; }
    QString mail = email_->text().trimmed();
    if (mail.startsWith("mailto:", Qt::CaseInsensitive)) mail.remove(0, 7);
    if (linkOf(Kind::Email, ss(mail)).empty()) {
        tell(note_, mail.isEmpty() ? tr("Enter your email address.") : tr("That doesn't look like an email address."));
        email_->setFocus();
        return;
    }
    now_.email = ss(mail);
    if (QString why; !Prefs::setProfile(now_, &why)) {
        tell(note_, why);
        if (first_) { stuck_ = true; cancel_->setText(tr("Continue without a profile")); }
        return;
    }
    QDialog::accept();
}

// ---- preferences ----

PreferencesDialog::PreferencesDialog(QWidget* parent, const AppView& now) : FitDialog(parent), was_(now) {
    setObjectName("preferencesDialog");
    setWindowTitle(tr("Preferences"));
    auto* v = page(this, 500);
    v->addWidget(words(tr("Files"), "formHead"));
    path_ = new QLineEdit;
    path_->setObjectName("folderPath");
    path_->setReadOnly(true);
    auto* row = new QHBoxLayout;
    auto* choose = push(tr("&Choose..."), "chooseFolder");
    row->addWidget(path_, 1);
    row->addWidget(choose);
    v->addWidget(label(tr("Default &folder"), path_));
    v->addLayout(row);
    v->addWidget(words(tr("New workbooks are saved here unless you choose another place. Your profile and these preferences are kept here too, in profile.db."), "muted"));
    moves_ = words(tr("Your profile and preferences are copied to this folder when you save. Workbooks stay where they are."));
    moves_->setObjectName("folderMoves");
    v->addWidget(moves_);
    standard_ = push(tr("&Use My Cells in Documents"), "standardFolder");
    v->addWidget(standard_, 0, Qt::AlignLeft);
    v->addSpacing(10);
    v->addWidget(words(tr("Sheets"), "formHead"));
    columns_ = new QCheckBox(tr("&Row history columns in every sheet"));
    columns_->setObjectName("rowColumns");
    columns_->setChecked(now.rowColumns);
    v->addWidget(columns_);
    v->addWidget(words(tr("Created, Created By, Last Modified and Modified By. Turning this off leaves the sheets that have them as they are."), "muted"));
    v->addSpacing(10);
    v->addWidget(words(tr("View"), "formHead"));
    auto pick = [&](const QString& t, const char* name) { auto* b = new QComboBox; b->setObjectName(name); v->addWidget(label(t, b)); v->addWidget(b); return b; };
    theme_ = pick(tr("&Appearance"), "viewTheme");
    theme_->addItems({tr("Same as the system"), tr("Light"), tr("Dark")});
    theme_->setCurrentIndex(now.theme);
    zoom_ = pick(tr("&Zoom"), "viewZoom");
    const int z = qRound(now.zoom * 100);
    QList<int> all{50, 75, 90, 100, 125, 150, 200, 300};
    if (!all.contains(z)) { all << z; std::sort(all.begin(), all.end()); }
    for (int n : all) zoom_->addItem(QString("%1%").arg(n), n);
    zoom_->setCurrentIndex(int(all.indexOf(z)));
    side_ = pick(tr("&Panel on the right"), "viewPanelSide");
    side_->addItem(tr("None"), "");
    side_->addItem(tr("Functions"), "functions");
    side_->addItem(tr("Assistant"), "assistant");
    side_->setCurrentIndex(std::max(0, side_->findData(now.side)));
    v->addWidget(words(tr("Cells also remembers these when you change them in the View menu."), "muted"));
    note_ = words({}, "problem");
    v->addWidget(note_);
    v->addStretch();
    saveOrCancel(this, v);
    setFolder(Prefs::folder());
    if (!QFileInfo(folder_).isDir()) tell(note_, tr("This folder can't be found. Connect its drive, or choose another one."));
    connect(choose, &QPushButton::clicked, this, [this] {
        const QString f = QFileDialog::getExistingDirectory(this, tr("Default folder"), QFileInfo(folder_).isDir() ? folder_ : documents());
        if (!f.isEmpty()) setFolder(f);
    });
    connect(standard_, &QPushButton::clicked, this, [this] { setFolder(Prefs::standardFolder()); });
    theme_->setFocus();
}
void PreferencesDialog::setFolder(const QString& f) {
    folder_ = QDir::cleanPath(f);
    path_->setText(QDir::toNativeSeparators(folder_));
    path_->setToolTip(path_->text());
    path_->setCursorPosition(0);
    standard_->setEnabled(!same(folder_, Prefs::standardFolder()));
    moves_->setVisible(!same(folder_, Prefs::folder()));
    tell(note_, {});
}
AppView PreferencesDialog::view() const { return {theme_->currentIndex(), zoom_->currentData().toInt() / 100.0, side_->currentData().toString(), columns_->isChecked()}; }
void PreferencesDialog::accept() {
    QString why;
    const bool moves = !same(folder_, Prefs::folder());
    if (!moves) {
        if (!Prefs::setView(view(), &why)) { tell(note_, why); return; }
        QDialog::accept();
        return;
    }
    if (same(folder_, Prefs::standardFolder())) QDir().mkpath(folder_);
    const std::string to = ss(Prefs::file(folder_));
    Profile mine, theirs;
    Settings old, s;
    std::string e;
    if (QFile::exists(qs(to))) {
        if (!readProfile(to, theirs, s, &e)) { tell(note_, qs(e)); return; }
        QMessageBox ask(QMessageBox::Question, tr("Default folder"), tr("That folder already has a profile%1.").arg(theirs.name.empty() ? QString() : tr(", for %1").arg(qs(theirs.name))), {}, this);
        ask.setTextFormat(Qt::PlainText);
        ask.setInformativeText(tr("Use the profile and preferences that are there, or replace them with the ones you have now?"));
        auto* use = ask.addButton(tr("Use the ones there"), QMessageBox::AcceptRole);
        auto* mineToo = ask.addButton(tr("Replace them"), QMessageBox::DestructiveRole);
        ask.addButton(QMessageBox::Cancel);
        ask.setDefaultButton(use);
        ask.exec();
        if (ask.clickedButton() == use) {
            Prefs::setFolder(folder_);
            const AppView v = Prefs::view();
            theme_->setCurrentIndex(v.theme);
            if (zoom_->findData(qRound(v.zoom * 100)) < 0) zoom_->addItem({}, qRound(v.zoom * 100));
            zoom_->setCurrentIndex(zoom_->findData(qRound(v.zoom * 100)));
            side_->setCurrentIndex(std::max(0, side_->findData(v.side)));
            columns_->setChecked(v.rowColumns);
            QDialog::accept();
            return;
        }
        if (ask.clickedButton() != mineToo) return;
    }
    // With the old folder out of reach there is nothing to copy but what is in this window
    if (QFileInfo(Prefs::folder()).isDir() && !readProfile(ss(Prefs::file(Prefs::folder())), mine, old, &e)) { tell(note_, qs(e)); return; }
    for (auto& [k, x] : settingsOf(view())) old[k] = x;
    if (!saveProfile(to, &mine, old, &e)) { tell(note_, qs(e)); return; }
    Prefs::setFolder(folder_);
    QDialog::accept();
}
