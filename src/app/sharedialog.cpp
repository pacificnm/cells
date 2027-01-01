#include "sharedialog.h"

#include <QApplication>
#include <QClipboard>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QRadioButton>

#include "parts.h"

static QPushButton* push(const QString& t, const char* name) { auto* b = new QPushButton(t); b->setObjectName(name); b->setAutoDefault(false); return b; }
static QString initials(const QString& name) {
    const QStringList l = name.simplified().split(' ', Qt::SkipEmptyParts);
    if (l.isEmpty()) return "?";
    auto first = [](const QString& s) { return s.left(s[0].isHighSurrogate() ? 2 : 1).toUpper(); };
    return first(l.first()) + (l.size() > 1 ? first(l.last()) : QString());
}
static void circle(QPainter& p, const QRectF& q, const QString& name, int color) {
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(Theme::person(color));
    p.drawEllipse(q);
    QFont f = QApplication::font();
    f.setPixelSize(std::max(8, int(q.height() * 0.42)));
    f.setWeight(QFont::DemiBold);
    p.setFont(f);
    p.setPen(Qt::white);
    p.drawText(q, Qt::AlignCenter, initials(name));
}

// ---- share ----

ShareDialog::ShareDialog(QWidget* parent) : FitDialog(parent) {
    setObjectName("shareDialog");
    setWindowTitle(tr("Share"));
    setMinimumWidth(480);
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(18, 16, 18, 14);
    v->setSpacing(8);

    off_ = new QWidget;
    auto* o = new QVBoxLayout(off_);
    o->setContentsMargins(0, 0, 0, 0);
    o->setSpacing(8);
    o->addWidget(words(tr("Work on this workbook together"), "formSectionTitle"));
    o->addWidget(words(tr("People with Cells on the same network can open this workbook and change it at the same time as you. You give them an invite.")));
    o->addWidget(words(tr("The workbook stays on this computer. While it is closed here, the others can read their copy but not change it."), "muted"));
    auto* start = push(tr("&Share this workbook"), "shareStart");
    start->setProperty("primary", true);
    start->setDefault(true);
    o->addSpacing(4);
    o->addWidget(start, 0, Qt::AlignLeft);
    v->addWidget(off_);

    on_ = new QWidget;
    auto* n = new QVBoxLayout(on_);
    n->setContentsMargins(0, 0, 0, 0);
    n->setSpacing(8);
    about_ = words({});
    n->addWidget(about_);
    inviteBox_ = new QWidget;
    auto* i = new QVBoxLayout(inviteBox_);
    i->setContentsMargins(0, 0, 0, 0);
    i->setSpacing(8);
    i->addWidget(words(tr("Invite"), "formHead"));
    auto* which = new QHBoxLayout;
    edit_ = new QRadioButton(tr("Can &edit"));
    edit_->setObjectName("shareEdit");
    view_ = new QRadioButton(tr("Can &view"));
    view_->setObjectName("shareView");
    edit_->setChecked(true);
    which->addWidget(edit_);
    which->addWidget(view_);
    which->addStretch();
    i->addLayout(which);
    auto* line = new QHBoxLayout;
    invite_ = new QLineEdit;
    invite_->setObjectName("shareInvite");
    invite_->setReadOnly(true);
    invite_->setAccessibleName(tr("Invite"));
    copy_ = push(tr("&Copy"), "shareCopy");
    copy_->setProperty("primary", true);
    line->addWidget(invite_, 1);
    line->addWidget(copy_);
    i->addLayout(line);
    i->addWidget(words(tr("Send it only to people you want in this workbook. Anyone on your network who has it can join, with Join in the File menu."), "muted"));
    renew_ = push(tr("Cancel this invite and make a &new one"), "shareRenew");
    i->addWidget(renew_, 0, Qt::AlignLeft);
    firewall_ = words({}, "muted");
    i->addWidget(firewall_);
    i->addSpacing(8);
    n->addWidget(inviteBox_);
    title_ = words(tr("People"), "formHead");
    n->addWidget(title_);
    auto* list = new QWidget;
    people_ = new QVBoxLayout(list);
    people_->setContentsMargins(0, 0, 0, 0);
    people_->setSpacing(4);
    n->addWidget(list);
    note_ = words({}, "problem");
    n->addWidget(note_);
    auto* row = new QHBoxLayout;
    stop_ = push({}, "shareStop");
    again_ = push(tr("&Try again"), "shareAgain");
    row->addWidget(stop_);
    row->addWidget(again_);
    row->addStretch();
    auto* done = push(tr("Close"), "shareClose");
    row->addWidget(done);
    n->addSpacing(6);
    n->addLayout(row);
    v->addWidget(on_);
    v->addStretch();

    connect(start, &QPushButton::clicked, this, &ShareDialog::startWanted);
    connect(done, &QPushButton::clicked, this, &QDialog::close);
    connect(edit_, &QRadioButton::toggled, this, [this](bool on) { show_(on); });
    connect(copy_, &QPushButton::clicked, this, [this] {
        QApplication::clipboard()->setText(invite_->text());
        copy_->setText(tr("Copied"));
        QTimer::singleShot(2000, this, [this] { copy_->setText(tr("&Copy")); });
    });
    connect(renew_, &QPushButton::clicked, this, [this] { if (auto* h = qobject_cast<ShareServer*>(s_)) { h->renew(edit_->isChecked()); show_(edit_->isChecked()); } });
    connect(again_, &QPushButton::clicked, this, [this] { if (auto* c = qobject_cast<ShareClient*>(s_)) c->again(); });
    connect(stop_, &QPushButton::clicked, this, [this] {
        const bool host = qobject_cast<ShareServer*>(s_);
        QMessageBox ask(QMessageBox::Question, windowTitle(), host ? tr("Stop sharing this workbook?") : tr("Leave this shared workbook?"), QMessageBox::Cancel, this);
        ask.setObjectName("shareAsk");
        ask.setInformativeText(host ? tr("Nobody else can change it any more, and the invites stop working. People keep the copy they have.") : tr("You keep this copy, and it becomes a workbook of your own. To come back you need a new invite."));
        auto* yes = ask.addButton(host ? tr("Stop sharing") : tr("Leave"), QMessageBox::AcceptRole);
        ask.exec();
        if (ask.clickedButton() == yes) host ? emit stopWanted() : emit leaveWanted();
    });
    setSession(nullptr);
}
void ShareDialog::setSession(ShareSession* s) {
    if (s_) s_->disconnect(this);
    s_ = s;
    if (s) connect(s, &ShareSession::people, this, &ShareDialog::sync);
    drawn_.clear();
    off_->setVisible(!s);
    on_->setVisible(s);
    inviteBox_->setVisible(qobject_cast<ShareServer*>(s));
    if (qobject_cast<ShareServer*>(s)) show_(edit_->isChecked());
    sync();
}
void ShareDialog::show_(bool edits) {
    auto* h = qobject_cast<ShareServer*>(s_);
    if (!h) return;
    invite_->setText(h->invite(edits).text());
    invite_->setCursorPosition(0);
    firewall_->setText(tr("If nobody can join, a firewall on this computer may be in the way. It has to let in TCP port %1.").arg(h->port()));
}
QWidget* ShareDialog::person(const QString& name, int color, const QString& what, const QByteArray& remove) {
    auto* w = new QWidget;
    auto* l = new QHBoxLayout(w);
    l->setContentsMargins(0, 2, 0, 2);
    l->setSpacing(10);
    auto* face = new QLabel;
    const qreal d = devicePixelRatioF();
    QPixmap px(QSize(28, 28) * d);
    px.setDevicePixelRatio(d);
    px.fill(Qt::transparent);
    { QPainter p(&px); if (color < 0) p.setOpacity(0.45); circle(p, QRectF(0, 0, 28, 28), name, std::max(0, color)); }
    face->setPixmap(px);
    l->addWidget(face);
    auto* t = new QVBoxLayout;
    t->setSpacing(0);
    t->addWidget(words(name.isEmpty() ? tr("Somebody") : name));
    t->addWidget(words(what, "muted"));
    l->addLayout(t, 1);
    if (!remove.isEmpty()) {
        auto* b = push(tr("Remove"), "sharePersonRemove");
        b->setAccessibleName(tr("Remove %1").arg(name));
        l->addWidget(b);
        connect(b, &QPushButton::clicked, this, [this, remove] { QMetaObject::invokeMethod(this, [this, remove] { if (auto* h = qobject_cast<ShareServer*>(s_)) { h->remove(remove); show_(edit_->isChecked()); } }, Qt::QueuedConnection); });
    }
    return w;
}
void ShareDialog::sync() {
    if (!s_) return;
    struct Row { QString name; int color; QString what; QByteArray remove; };
    std::vector<Row> rows;
    QString note;
    if (auto* h = qobject_cast<ShareServer*>(s_)) {
        about_->setText(tr("This workbook is shared. Others can change it while it is open on this computer."));
        for (auto& m : h->members()) rows.push_back({m.name, m.person ? m.color : -1, (m.edits ? tr("Can edit") : tr("Can view")) + (m.person ? QString() : tr(", not here now")), m.id});
        stop_->setText(tr("St&op sharing..."));
        again_->hide();
    } else if (auto* c = qobject_cast<ShareClient*>(s_)) {
        const bool live = c->state() == ShareClient::Live, over = c->state() == ShareClient::Over;
        about_->setText(over ? tr("This is your own copy of a workbook that was shared with you.")
                             : tr("%1 shares this workbook. This is a copy, which Cells keeps the same as theirs.").arg(c->hostName()) + " " + (c->canEdit() ? tr("You can edit it while they have it open.") : tr("You can view it, but not change it.")));
        for (auto& p : c->others()) rows.push_back({qs(p.name), p.color, p.id == 0 ? tr("Shares the workbook") : p.edits ? tr("Can edit") : tr("Can view"), {}});
        if (!live) note = c->problem();
        stop_->setText(over ? tr("Keep as my &own workbook...") : tr("&Leave..."));
        again_->setVisible(!live);
        again_->setEnabled(c->state() != ShareClient::Connecting);
    }
    note_->setText(note);
    note_->setVisible(!note.isEmpty());
    QString now;
    for (auto& r : rows) now += r.name + "\n" + QString::number(r.color) + r.what + "\n" + QString::fromLatin1(r.remove.toHex()) + "\n";
    now += QString::number(rows.size());
    if (now == drawn_) return;
    drawn_ = now;
    while (auto* x = people_->takeAt(0)) { if (x->widget()) { x->widget()->hide(); x->widget()->deleteLater(); } delete x; }
    for (auto& r : rows) people_->addWidget(person(r.name, r.color, r.what, r.remove));
    if (rows.empty()) people_->addWidget(words(qobject_cast<ShareServer*>(s_) ? tr("Nobody has joined yet.") : tr("Nobody else is here now."), "muted"));
}

// ---- join ----

JoinDialog::JoinDialog(QWidget* parent, const QString& me) : FitDialog(parent), me_(me) {
    setObjectName("joinDialog");
    setWindowTitle(tr("Join a shared workbook"));
    setMinimumWidth(480);
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(18, 16, 18, 14);
    v->setSpacing(8);
    v->addWidget(words(tr("Paste the invite you were given. The other computer has to be on the same network, with the workbook open.")));
    text_ = new QPlainTextEdit;
    text_->setObjectName("joinInvite");
    text_->setAccessibleName(tr("Invite"));
    text_->setTabChangesFocus(true);
    text_->setFixedHeight(text_->fontMetrics().lineSpacing() * 5 + 16);
    text_->setPlaceholderText("cells:...");
    v->addWidget(text_);
    note_ = words({});
    v->addWidget(note_);
    v->addStretch();
    auto* box = new QDialogButtonBox(QDialogButtonBox::Cancel);
    join_ = box->addButton(tr("Join"), QDialogButtonBox::AcceptRole);
    join_->setObjectName("joinNow");
    join_->setProperty("primary", true);
    join_->setDefault(true);
    v->addSpacing(6);
    v->addWidget(box);
    connect(box, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(text_, &QPlainTextEdit::textChanged, this, [this] { client_.reset(); join_->setEnabled(true); tell({}, false); });
    tell({}, false);
}
void JoinDialog::setInvite(const QString& t) { text_->setPlainText(t); }
void JoinDialog::tell(const QString& t, bool bad) {
    note_->setObjectName(bad ? "problem" : "muted");
    note_->style()->unpolish(note_);
    note_->style()->polish(note_);
    note_->setText(t);
    note_->setVisible(!t.isEmpty());
}
void JoinDialog::accept() {
    Invite i;
    if (!Invite::read(text_->toPlainText(), i)) {
        tell(text_->toPlainText().trimmed().isEmpty() ? tr("Paste an invite first.") : tr("That isn't a whole invite. Copy it again, from \"cells:\" to the end."), true);
        text_->setFocus();
        return;
    }
    join_->setEnabled(false);
    tell(tr("Connecting..."), false);
    client_ = std::make_unique<ShareClient>(i, me_);
    ShareClient* c = client_.get();
    // The workbook comes while this window is open, so it can't wait for it to close
    c->open = [this, c](const QByteArray& file) -> cells::Workbook* {
        auto* wb = opened ? opened(c, file) : nullptr;
        if (wb) { c->disconnect(this); client_.release(); QDialog::accept(); return wb; }
        QMetaObject::invokeMethod(this, [this] { client_.reset(); join_->setEnabled(true); }, Qt::QueuedConnection);
        return nullptr;
    };
    connect(c, &ShareSession::people, this, [this, c] {
        if (client_.get() != c) return;
        if (c->state() == ShareClient::Over) { tell(c->problem(), true); join_->setEnabled(true); }
        else if (c->state() == ShareClient::Away) tell(tr("The other computer can't be reached yet. Cells keeps trying. Check that it is on, on the same network, and has the workbook open."), true);
    });
    c->start();
}

// ---- faces ----

static constexpr int kFace = 24, kShown = 5;
Faces::Faces(QWidget* parent) : QToolButton(parent) {
    setObjectName("faces");
    setAutoRaise(true);
    setCursor(Qt::PointingHandCursor);
    hide();
}
void Faces::setPeople(const std::vector<cells::Person>& all, bool shared) {
    const bool on = shared && !all.empty();
    if (on == isHidden()) setVisible(on);
    bool same = all.size() == all_.size();
    for (size_t i = 0; same && i < all.size(); ++i) same = all[i].name == all_[i].name && all[i].color == all_[i].color;
    if (same) return;
    all_ = all;
    QStringList names;
    for (auto& p : all_) names << (p.name.empty() ? tr("Somebody") : qs(p.name));
    setToolTip(tr("Also here: %1").arg(names.join(", ")).toHtmlEscaped());
    setAccessibleName(tr("Also here: %1").arg(names.join(", ")));
    updateGeometry();
    update();
}
QSize Faces::sizeHint() const {
    const int n = std::min(int(all_.size()), kShown) + (int(all_.size()) > kShown);
    return {n ? kFace + (n - 1) * (kFace - 5) + 10 : 0, kFace + 4};
}
void Faces::paintEvent(QPaintEvent*) {
    QPainter p(this);
    const int y = (height() - kFace) / 2, n = std::min(int(all_.size()), kShown);
    for (int k = n; k >= 0; --k) {  // from the right, so that each lies over the next
        const bool more = k == n;
        if (more && int(all_.size()) <= kShown) continue;
        const QRectF q(5 + k * (kFace - 5), y, kFace, kFace);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(Theme::current().bar);
        p.drawEllipse(q.adjusted(-1.5, -1.5, 1.5, 1.5));
        if (!more) { circle(p, q, qs(all_[size_t(k)].name), all_[size_t(k)].color); continue; }
        p.setBrush(Theme::current().tint);
        p.drawEllipse(q);
        p.setPen(Theme::current().acc);
        QFont f = font();
        f.setPixelSize(10);
        f.setWeight(QFont::DemiBold);
        p.setFont(f);
        p.drawText(q, Qt::AlignCenter, "+" + QString::number(all_.size() - kShown));
    }
}
