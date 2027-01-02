#include "columndialog.h"

#include <QApplication>
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSpinBox>
#include <QTimer>
#include <QToolButton>
#include <QWidgetAction>
#include <cmath>
#include <set>

#include "arrange.h"
#include "celleditors.h"
#include "format.h"
#include "form.h"
#include "interface.h"
#include "passworddialog.h"
#include "theme.h"

using namespace cells;

static constexpr const char* kDates[] = {"m/d/yyyy", "d/m/yyyy", "yyyy-mm-dd", "mmm d, yyyy", "mmmm d, yyyy", "d mmm yyyy", "dddd, mmmm d, yyyy"};
static QPixmap swatch(int color, qreal dpr, bool ticked = false) {
    QPixmap px(QSize(20, 20) * dpr);
    px.setDevicePixelRatio(dpr);
    px.fill(Qt::transparent);
    QPainter p(&px);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(QRgb(color)));
    p.drawRoundedRect(QRectF(1, 1, 18, 18), 5, 5);
    if (ticked) { p.setPen(QPen(Qt::white, 2.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin)); p.setBrush(Qt::NoBrush); p.drawPolyline(QPolygonF({QPointF(6, 10.5), QPointF(9, 13.5), QPointF(14.5, 7)})); }
    return px;
}

// A column that somebody asked for after the ones that Cells fills in goes before them, and what it refers to moves along
int makeColumn(Workbook& wb, int sheet, int col, ColumnType& t, std::vector<int>& lookups) {
    const auto& types = wb.sheet(sheet)->colType;
    const int last = types.empty() ? 0 : types.rbegin()->first, c = wb.openColumn(sheet, col);
    if (c == col) return c;
    const int more = wb.sheet(sheet)->colType.rbegin()->first - last;
    if (t.target == sheet && t.kind == Kind::Lookup && t.show >= c) t.show += more;
    if (t.target == sheet && t.kind == Kind::Link) for (int& x : lookups) if (x >= c) x += more;
    return c;
}
void openColumn(QWidget* parent, Workbook* wb, int sheet, int col, bool add, const std::function<bool(const std::function<void()>&)>& change, const std::function<void(int)>& done) {
    if (parent->findChild<ColumnDialog*>() || col >= kMaxCols) return;
    auto* d = new ColumnDialog(parent, *wb, sheet, col);
    d->setAttribute(Qt::WA_DeleteOnClose);
    QObject::connect(d, &QDialog::accepted, parent, [=] {
        const Sheet* s = wb->sheet(sheet);
        if (!s) return;
        int c = col;
        const auto now = s->colType.find(c);
        ColumnType t = d->type();
        auto more = d->lookups();
        const bool same = (now == s->colType.end() ? ColumnType() : now->second) == t;
        if (!same && !takePassword(*wb, *d, t)) return;
        change([&] {
            if (add) c = makeColumn(*wb, sheet, c, t, more);
            wb->setColumnTitle(sheet, c, ss(d->title()));
            wb->setColumnAbout(sheet, c, ss(d->about()));
            if (!same) wb->setColumnType(sheet, c, t, d->renamed());
            if (d->primary()) wb->setPrimary(sheet, c);
            wb->addLookups(sheet, c, more);
        });
        done(c);
    });
    d->open();
}
// The columns of the sheet that are worth showing beside a link to it. Those that are there already stay ticked
static void fillPicks(QListWidget* l, const Workbook& wb, int sheet, int link, int target) {
    l->clear();
    std::set<int> had;
    const auto now = wb.sheet(sheet)->colType.find(link);
    if (now != wb.sheet(sheet)->colType.end() && now->second.kind == Kind::Link && now->second.target == target) for (int c : wb.lookupsOf(sheet, link)) had.insert(wb.sheet(sheet)->colType.at(c).show);
    if (wb.sheet(target)) for (int c : pageColumns(wb, target)) {
        if (target == sheet && (c == link || (wb.sheet(sheet)->lookupCol(c) && wb.sheet(sheet)->colType.at(c).via == link))) continue;
        auto* i = new QListWidgetItem(icon(kindIcon(formType(wb, target, c).kind)), qs(columnLabel(wb, target, c)), l);
        i->setData(Qt::UserRole, c);
        i->setCheckState(had.count(c) ? Qt::Checked : Qt::Unchecked);
        i->setFlags(had.count(c) ? Qt::ItemIsUserCheckable : Qt::ItemIsEnabled | Qt::ItemIsUserCheckable | Qt::ItemIsSelectable);
        if (had.count(c)) i->setToolTip(QCoreApplication::translate("LookupDialog", "This column is there already"));
    }
    const int rows = std::clamp(l->count(), 1, 6);
    l->setFixedHeight(rows * std::max(l->sizeHintForRow(0), l->fontMetrics().height() + 6) + 2 * l->frameWidth() + 4);
}
static std::vector<int> ticked(const QListWidget* l) {
    std::vector<int> out;
    for (int i = 0; i < l->count(); ++i) if ((l->item(i)->flags() & Qt::ItemIsEnabled) && l->item(i)->checkState() == Qt::Checked) out.push_back(l->item(i)->data(Qt::UserRole).toInt());
    return out;
}
static QListWidget* picksList() {
    auto* l = new QListWidget;
    l->setObjectName("lookupPicks");
    l->setSelectionMode(QAbstractItemView::NoSelection);
    l->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    l->setTextElideMode(Qt::ElideRight);
    return l;
}
LookupDialog::LookupDialog(QWidget* parent, const Workbook& wb, int sheet, int link) : QDialog(parent) {
    setObjectName("lookupDialog");
    setWindowTitle(tr("Add lookup columns"));
    setMinimumWidth(400);
    const int target = wb.sheet(sheet)->colType.at(link).target;
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(18, 16, 18, 16);
    v->setSpacing(8);
    auto* about = new QLabel(tr("Choose what to show from %1 for the rows that %2 links to. Lookup columns can't be typed in and follow every change in %1.").arg(qs(wb.sheetName(target)), qs(columnLabel(wb, sheet, link))));
    about->setWordWrap(true);
    v->addWidget(about);
    picks_ = picksList();
    picks_->ensurePolished();
    fillPicks(picks_, wb, sheet, link, target);
    v->addWidget(picks_);
    if (!picks_->count()) { picks_->hide(); auto* none = new QLabel(tr("%1 has no other columns yet.").arg(qs(wb.sheetName(target)))); none->setObjectName("muted"); none->setWordWrap(true); v->addWidget(none); }
    v->addStretch();
    auto* box = new QDialogButtonBox(QDialogButtonBox::Cancel);
    auto* add = box->addButton(tr("Add"), QDialogButtonBox::AcceptRole);
    add->setObjectName("lookupAdd");
    add->setProperty("primary", true);
    add->setDefault(true);
    add->setEnabled(false);
    connect(picks_, &QListWidget::itemChanged, this, [this, add] { add->setEnabled(!lookups().empty()); });
    connect(box, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    v->addWidget(box);
}
std::vector<int> LookupDialog::lookups() const { return ticked(picks_); }

ColumnDialog::ColumnDialog(QWidget* parent, const Workbook& wb, int sheet, int col) : QDialog(parent), wb_(wb), sheet_(sheet), col_(col) {
    setObjectName("columnDialog");
    const Sheet* s = wb.sheet(sheet);
    const auto now = s->colType.find(col);
    if (now != s->colType.end()) had_ = now->second;
    setWindowTitle(tr("Column %1").arg(qs(columnLabel(wb, sheet, col))));
    setMinimumWidth(430);
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(18, 16, 18, 14);
    v->setSpacing(8);
    auto label = [&](QLayout* to, const QString& t, QWidget* of) { auto* l = new QLabel(t); l->setObjectName("muted"); l->setBuddy(of); to->addWidget(l); return l; };
    const auto t = s->colTitle.find(col);
    title_ = new QLineEdit(t == s->colTitle.end() ? QString() : qs(t->second));
    title_->setObjectName("columnTitle");
    title_->setMaxLength(200);
    label(v, tr("&Title"), title_);
    v->addWidget(title_);
    details_ = new QPlainTextEdit(qs(columnAbout(wb, sheet, col)));
    details_->setObjectName("columnAbout");
    details_->setTabChangesFocus(true);
    details_->setPlaceholderText(tr("What belongs here, or where it comes from"));
    v->addSpacing(4);
    label(v, tr("Descript&ion"), details_);
    v->addWidget(details_);
    connect(details_, &QPlainTextEdit::textChanged, this, [this, was = false]() mutable {
        const int h = details_->height();
        fitDetails();
        if (details_->height() != h) QTimer::singleShot(0, this, [this] { fit(true); });
        if (const bool over = about().size() > kMaxAbout; over || was) { was = over; check(); }
    });
    kind_ = new QComboBox;
    kind_->setObjectName("columnKind");
    kind_->setMaxVisibleItems(kKindCount);
    kind_->setIconSize({18, 18});
    for (int i = 0; i < kKindCount; ++i) kind_->addItem(icon(kindIcon(Kind(i))), kindTitle(Kind(i)), i);
    kind_->setCurrentIndex(int(had_.kind));
    v->addSpacing(4);
    label(v, tr("T&ype"), kind_);
    v->addWidget(kind_);
    about_ = new QLabel;
    about_->setObjectName("muted");
    about_->setWordWrap(true);
    v->addWidget(about_);

    // Options
    optionPart_ = new QWidget;
    auto* ov = new QVBoxLayout(optionPart_);
    ov->setContentsMargins(0, 4, 0, 0);
    ov->setSpacing(6);
    scroll_ = new QScrollArea;
    scroll_->setObjectName("optionRows");
    scroll_->setFrameShape(QFrame::NoFrame);
    scroll_->setWidgetResizable(true);
    scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    ov->addWidget(scroll_, 1);
    auto* add = new QPushButton(icon("plus"), tr("Add option"));
    add->setObjectName("addOption");
    add->setAutoDefault(false);
    connect(add, &QPushButton::clicked, this, &ColumnDialog::addOption);
    ov->addWidget(add, 0, Qt::AlignLeft);
    v->addWidget(optionPart_, 1);

    // Dates
    datePart_ = new QWidget;
    auto* dv = new QVBoxLayout(datePart_);
    dv->setContentsMargins(0, 4, 0, 0);
    date_ = new QComboBox;
    date_->setObjectName("dateFormat");
    const double today = std::floor(nowSerial());
    for (auto* f : kDates) date_->addItem(qs(formatValue(Value::number(today), f)), QString(f));
    time_ = new QCheckBox(tr("Include the &time"));
    time_->setObjectName("includeTime");
    label(dv, tr("&Format"), date_);
    dv->addWidget(date_);
    dv->addWidget(time_);
    v->addWidget(datePart_);

    // Phone numbers
    phonePart_ = new QWidget;
    auto* pv = new QVBoxLayout(phonePart_);
    pv->setContentsMargins(0, 4, 0, 0);
    phone_ = new QComboBox;
    phone_->setObjectName("phoneFormat");
    for (auto* f : kPhoneFormats) phone_->addItem(*f ? qs(tidyPhone("5551234567", f)) : tr("As typed"), QString(f));
    label(pv, tr("&Format"), phone_);
    pv->addWidget(phone_);
    v->addWidget(phonePart_);

    // Numbers
    numberPart_ = new QWidget;
    auto* nv = new QVBoxLayout(numberPart_);
    nv->setContentsMargins(0, 4, 0, 0);
    nv->setSpacing(8);
    moneyPart_ = new QWidget;
    auto* mv = new QVBoxLayout(moneyPart_);
    mv->setContentsMargins(0, 0, 0, 0);
    mv->setSpacing(8);
    symbol_ = new QComboBox;
    symbol_->setObjectName("currencySymbol");
    symbol_->setEditable(true);
    symbol_->setInsertPolicy(QComboBox::NoInsert);
    symbol_->setMaxVisibleItems(12);
    symbol_->lineEdit()->setMaxLength(8);
    for (auto* s : {"$", "\u20AC", "\u00A3", "\u00A5", "\u20B9", "\u20A9", "\u20BA", "\u20AA", "\u20B1", "\u20AB", "\u20BF", "R$", "CA$", "A$", "CHF", "kr", "z\u0142"}) symbol_->addItem(QString::fromUtf8(s));
    label(mv, tr("&Symbol (choose one or type your own)"), symbol_);
    mv->addWidget(symbol_);
    negative_ = new QComboBox;
    negative_->setObjectName("negativeFormat");
    label(mv, tr("&Negative amounts"), negative_);
    for (int i = 0; i < 4; ++i) negative_->addItem({}, i);
    mv->addWidget(negative_);
    nv->addWidget(moneyPart_);
    auto* dh = new QHBoxLayout;
    decimals_ = new QSpinBox;
    decimals_->setObjectName("decimals");
    decimals_->setRange(0, 10);
    decimals_->setFixedWidth(84);
    label(dh, tr("&Decimal places"), decimals_);
    dh->addWidget(decimals_);
    nv->addLayout(dh);
    commas_ = new QCheckBox(tr("Commas between t&housands"));
    commas_->setObjectName("thousands");
    nv->addWidget(commas_);
    sample_ = new QLabel;
    sample_->setObjectName("numberSample");
    nv->addWidget(sample_);
    v->addWidget(numberPart_);

    // Links
    linkPart_ = new QWidget;
    auto* lv = new QVBoxLayout(linkPart_);
    lv->setContentsMargins(0, 4, 0, 0);
    lv->setSpacing(8);
    target_ = new QComboBox;
    target_->setObjectName("linkSheet");
    for (int pass = 0; pass < 2; ++pass) for (int id : wb.order()) if ((id == sheet) == bool(pass)) target_->addItem(pass ? tr("%1 (this sheet)").arg(qs(wb.sheetName(id))) : qs(wb.sheetName(id)), id);
    if (had_.kind == Kind::Link && !wb.sheet(had_.target)) target_->insertItem(0, tr("(a sheet that is gone)"), had_.target);
    label(lv, tr("&Sheet"), target_);
    lv->addWidget(target_);
    names_ = new QLabel;
    names_->setObjectName("linkNames");
    names_->setWordWrap(true);
    lv->addWidget(names_);
    many_ = new QCheckBox(tr("Allow &several links in one cell"));
    many_->setObjectName("severalLinks");
    lv->addWidget(many_);
    picks_ = picksList();
    picksName_ = label(lv, tr("Also s&how from that sheet"), picks_);
    lv->addWidget(picks_);
    v->addWidget(linkPart_);

    // Lookups
    lookupPart_ = new QWidget;
    auto* uv = new QVBoxLayout(lookupPart_);
    uv->setContentsMargins(0, 4, 0, 0);
    via_ = new QComboBox;
    via_->setObjectName("lookupLink");
    for (auto& [c, t] : s->colType) if (c != col && t.kind == Kind::Link && wb.sheet(t.target)) via_->addItem(tr("%1 (to %2)").arg(qs(columnLabel(wb, sheet, c)), qs(wb.sheetName(t.target))), c);
    label(uv, tr("&Link column"), via_);
    uv->addWidget(via_);
    show_ = new QComboBox;
    show_->setObjectName("lookupShow");
    label(uv, tr("Column to s&how"), show_);
    uv->addWidget(show_);
    v->addWidget(lookupPart_);

    // Encrypted columns
    secretPart_ = new QWidget;
    auto* sv = new QVBoxLayout(secretPart_);
    sv->setContentsMargins(0, 4, 0, 0);
    sv->setSpacing(6);
    password_ = passwordLine("columnPassword");
    passwordName_ = label(sv, {}, password_);
    sv->addWidget(password_);
    again_ = passwordLine("columnPasswordAgain");
    againName_ = label(sv, tr("Password a&gain"), again_);
    sv->addWidget(again_);
    secretNote_ = new QLabel;
    secretNote_->setObjectName("secretNote");
    secretNote_->setWordWrap(true);
    sv->addWidget(secretNote_);
    for (auto* e : {password_, again_}) connect(e, &QLineEdit::textChanged, this, &ColumnDialog::check);
    v->addWidget(secretPart_);

    // Rules
    v->addSpacing(6);
    auto* rulesHead = new QLabel(tr("Rules"));
    rulesHead->setObjectName("columnRules");
    v->addWidget(rulesHead);
    required_ = new QCheckBox;
    required_->setObjectName("columnRequired");
    required_->setChecked(had_.rules.required);
    v->addWidget(required_);
    strict_ = new QCheckBox;
    strict_->setObjectName("columnStrict");
    strict_->setChecked(!had_.rules.loose);
    v->addWidget(strict_);
    limitPart_ = new QWidget;
    auto* gl = new QGridLayout(limitPart_);
    gl->setContentsMargins(0, 0, 0, 0);
    gl->setHorizontalSpacing(12);
    gl->setVerticalSpacing(4);
    auto limit = [&](int c, QLabel*& name, QLineEdit*& e, const std::string& s, const char* id) {
        e = new QLineEdit(qs(s));
        e->setObjectName(id);
        e->setMaxLength(60);
        e->setPlaceholderText(tr("No limit"));
        name = new QLabel;
        name->setObjectName("muted");
        name->setBuddy(e);
        gl->addWidget(name, 0, c);
        gl->addWidget(e, 1, c);
        gl->setColumnStretch(c, 1);
        connect(e, &QLineEdit::textEdited, this, &ColumnDialog::check);
    };
    limit(0, leastName_, least_, had_.rules.least, "columnLeast");
    limit(1, mostName_, most_, had_.rules.most, "columnMost");
    limits_ = had_.limits();
    v->addWidget(limitPart_);
    domainPart_ = new QWidget;
    auto* dl = new QVBoxLayout(domainPart_);
    dl->setContentsMargins(0, 0, 0, 0);
    dl->setSpacing(4);
    domains_ = new QLineEdit(qs(had_.rules.domains));
    domains_->setObjectName("columnDomains");
    domains_->setPlaceholderText(tr("Any. Or, for example: example.com, example.org"));
    label(dl, tr("&Only these domains"), domains_);
    dl->addWidget(domains_);
    v->addWidget(domainPart_);
    connect(domains_, &QLineEdit::textEdited, this, &ColumnDialog::check);
    for (auto* b : {required_, strict_}) connect(b, &QCheckBox::toggled, this, &ColumnDialog::check);
    v->addSpacing(6);

    primary_ = new QCheckBox(tr("&Primary column: it names each row when another sheet links here"));
    primary_->setObjectName("primaryColumn");
    primary_->setChecked(s->primary == col);
    primary_->setEnabled(s->primary != col);
    if (s->primary == col) primary_->setToolTip(tr("To change it, make another column the primary one"));
    v->addWidget(primary_);
    note_ = new QLabel;
    note_->setObjectName("columnNote");
    note_->setWordWrap(true);
    v->addWidget(note_);
    v->addStretch();
    auto* box = new QDialogButtonBox(QDialogButtonBox::Cancel);
    save_ = box->addButton(tr("Save"), QDialogButtonBox::AcceptRole);
    save_->setObjectName("columnSave");
    save_->setProperty("primary", true);
    save_->setDefault(true);
    v->addWidget(box);
    connect(box, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);

    for (auto& o : had_.options) rows_.push_back({o.name, o.name, o.color});
    auto start = [&](Kind k) { return had_.kind == k ? had_.format : wb_.suggestType(sheet_, col_, k).format; };
    std::string f = start(had_.filled() && had_.dated() ? had_.kind : Kind::Date);
    if (const size_t at = f.find(" h"); at != f.npos) { time_->setChecked(true); f.erase(at); }
    if (date_->findData(qs(f)) < 0) date_->addItem(qs(formatValue(Value::number(today), f)), qs(f));
    date_->setCurrentIndex(date_->findData(qs(f)));
    phone_->setCurrentIndex(std::max(0, phone_->findData(qs(start(Kind::Phone)))));
    connect(kind_, &QComboBox::currentIndexChanged, this, &ColumnDialog::changed);
    if (had_.numeric()) showLook(had_.look());
    if (had_.kind == Kind::Link) { target_->setCurrentIndex(std::max(0, target_->findData(had_.target))); many_->setChecked(had_.many); }
    else target_->setCurrentIndex(std::max(0, target_->findData(wb_.suggestType(sheet_, col_, Kind::Link).target)));
    {
        const ColumnType t = had_.kind == Kind::Lookup ? had_ : wb_.suggestType(sheet_, col_, Kind::Lookup);
        via_->setCurrentIndex(via_->findData(t.via));
        listShown();
        show_->setCurrentIndex(show_->findData(t.show));
        connect(via_, &QComboBox::currentIndexChanged, this, [this] { listShown(); check(); });
        connect(show_, &QComboBox::currentIndexChanged, this, &ColumnDialog::check);
        listPicks();
        connect(target_, &QComboBox::currentIndexChanged, this, [this] { listPicks(); fit(true); });
    }
    connect(kind_, &QComboBox::currentIndexChanged, this, [this] {
        ColumnType t = had_;
        t.kind = Kind(kind_->currentData().toInt());
        if (t.filled() && t.dated() && !had_.dated()) time_->setChecked(true);
        if (t.numeric()) showLook(t.kind == had_.kind ? had_.look() : wb_.suggestType(sheet_, col_, t.kind).look());
    });
    connect(symbol_, &QComboBox::editTextChanged, this, &ColumnDialog::check);
    connect(negative_, &QComboBox::currentIndexChanged, this, &ColumnDialog::check);
    connect(decimals_, &QSpinBox::valueChanged, this, &ColumnDialog::check);
    connect(commas_, &QCheckBox::toggled, this, &ColumnDialog::check);
    connect(target_, &QComboBox::currentIndexChanged, this, &ColumnDialog::check);
    connect(many_, &QCheckBox::toggled, this, &ColumnDialog::changed);
    for (auto* b : {date_, phone_}) connect(b, &QComboBox::activated, this, &ColumnDialog::check);
    connect(time_, &QCheckBox::toggled, this, &ColumnDialog::check);
    changed();
    kind_->setFocus();
}
bool ColumnDialog::primary() const { return primary_->isChecked(); }
ColumnDialog::Ask ColumnDialog::asks() const {
    const bool to = Kind(kind_->currentData().toInt()) == Kind::Encrypted, from = had_.kind == Kind::Encrypted;
    if (to == from) return Ask::Nothing;
    if (from) return wb_.canOpen(sheet_, col_) ? Ask::Nothing : Ask::Enter;
    return !wb_.encrypts() ? Ask::New : wb_.unlocked() ? Ask::Nothing : Ask::Enter;
}
void ColumnDialog::accept() {
    if (!save_->isEnabled()) return;
    if (asks() == Ask::Enter) {
        QApplication::setOverrideCursor(Qt::WaitCursor);
        const bool ok = Vault::fits(had_.kind == Kind::Encrypted ? had_.format : wb_.lockNow(), passwordText(password_->text()));
        QApplication::restoreOverrideCursor();
        if (!ok) { note_->setText(tr("That isn't the password.")); note_->show(); fit(false); password_->setFocus(); password_->selectAll(); return; }
    }
    QDialog::accept();
}
bool takePassword(Workbook& wb, const ColumnDialog& d, ColumnType& t) {
    const auto asks = d.asks();
    if (asks == ColumnDialog::Ask::Nothing) return true;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    bool ok = true;
    if (asks == ColumnDialog::Ask::Enter) ok = wb.unlock(passwordText(d.password_->text()));
    else ok = !(t.format = wb.newLock(passwordText(d.password_->text()))).empty();
    QApplication::restoreOverrideCursor();
    if (!ok) QMessageBox::warning(d.parentWidget(), ColumnDialog::tr("Encrypted column"), ColumnDialog::tr("The column wasn't changed: there isn't enough free memory to work out the key."));
    return ok;
}
void ColumnDialog::showLook(const NumberLook& l) {
    symbol_->setEditText(qs(l.symbol));
    decimals_->setValue(l.decimals);
    negative_->setCurrentIndex(int(l.negative));
    commas_->setChecked(l.commas);
}
void ColumnDialog::setKind(Kind k) { kind_->setCurrentIndex(int(k)); }
QString ColumnDialog::about() const { return details_->toPlainText().trimmed(); }
void ColumnDialog::editAbout() { details_->setFocus(); details_->moveCursor(QTextCursor::End); }
void ColumnDialog::fitDetails() {
    const int lines = std::clamp(int(details_->document()->size().height()), 2, 5);  // a plain text editor counts in lines
    const int h = lines * details_->fontMetrics().lineSpacing() + int(2 * details_->document()->documentMargin()) + details_->height() - details_->viewport()->height() + 4;
    if (details_->height() != h || details_->minimumHeight() != h) details_->setFixedHeight(h);
}
QString ColumnDialog::title() const {  // a lookup without a title gets that of the column it shows
    return Kind(kind_->currentData().toInt()) == Kind::Lookup && title_->text().trimmed().isEmpty() && show_->currentIndex() >= 0 ? show_->currentText() : title_->text();
}
std::vector<int> ColumnDialog::lookups() const { return Kind(kind_->currentData().toInt()) == Kind::Link ? ticked(picks_) : std::vector<int>(); }
void ColumnDialog::listPicks() {
    fillPicks(picks_, wb_, sheet_, col_, target_->currentData().toInt());
    picks_->setVisible(picks_->count());
    picksName_->setVisible(picks_->count());
}
void ColumnDialog::listShown() {
    const QSignalBlocker quiet(show_);
    show_->clear();
    const auto t = wb_.sheet(sheet_)->colType.find(via_->currentIndex() < 0 ? -1 : via_->currentData().toInt());
    const Sheet* to = t == wb_.sheet(sheet_)->colType.end() ? nullptr : wb_.sheet(t->second.target);
    if (!to) return;
    std::vector<int> all = pageColumns(wb_, to->id);
    all.insert(all.begin(), to->primary);
    for (int c : all) if (to->id != sheet_ || c != col_) show_->addItem(icon(kindIcon(formType(wb_, to->id, c).kind)), qs(columnLabel(wb_, to->id, c)), c);
    show_->setCurrentIndex(show_->count() > 1 ? 1 : 0);
}
ColumnType ColumnDialog::type() const {
    ColumnType t;
    t.kind = Kind(kind_->currentData().toInt());
    if (t.dated()) t.format = ss(date_->currentData().toString()) + (time_->isChecked() ? " h:mm AM/PM" : "");
    if (t.kind == Kind::Encrypted && had_.kind == t.kind) t.format = had_.format;
    if (t.kind == Kind::Phone) t.format = ss(phone_->currentData().toString());
    if (t.numeric()) t.setLook({ss(symbol_->currentText()), decimals_->value(), Negative(std::max(0, negative_->currentIndex())), commas_->isChecked()});
    if (t.kind == Kind::Link) { t.target = target_->currentData().toInt(); t.many = many_->isChecked(); }
    if (t.kind == Kind::Lookup) {
        t.via = via_->currentIndex() < 0 ? -1 : via_->currentData().toInt();
        t.show = show_->currentIndex() < 0 ? -1 : show_->currentData().toInt();
        if (const auto l = wb_.sheet(sheet_)->colType.find(t.via); l != wb_.sheet(sheet_)->colType.end()) t.target = l->second.target;
    }
    if (t.picks()) for (auto& r : rows_) t.options.push_back({r.name, r.color});
    t.rules = {required_->isChecked(), t.looks() && !strict_->isChecked(), ss(least_->text()), ss(most_->text()), ss(domains_->text())};
    t.tidy();
    return t;
}
std::map<std::string, std::string> ColumnDialog::renamed() const {
    std::map<std::string, std::string> m;
    if (type().picks()) for (auto& r : rows_) if (!r.was.empty() && !trim(r.name).empty() && r.was != trim(r.name)) m[r.was] = trim(r.name);
    return m;
}
void ColumnDialog::fit(bool shrink) {
    if (!layout()) return;
    layout()->activate();
    if (const int w = std::max(430, layout()->totalMinimumSize().width()); w != minimumWidth()) setMinimumWidth(w);
    const int h = layout()->hasHeightForWidth() ? layout()->totalHeightForWidth(width()) : layout()->totalMinimumSize().height();
    if (h != minimumHeight()) setMinimumHeight(h);
    if (shrink || height() < h) resize(width(), h);
}
bool ColumnDialog::event(QEvent* e) {
    const bool done = QDialog::event(e);
    if (e->type() == QEvent::LayoutRequest || e->type() == QEvent::Resize || e->type() == QEvent::Show || e->type() == QEvent::FontChange) { fitDetails(); fit(false); }
    return done;
}
void ColumnDialog::changed() {
    const Kind k = Kind(kind_->currentData().toInt());
    const ColumnType t = type();
    static const char* const about[kKindCount] = {QT_TR_NOOP("Numbers, text, dates or formulas, as in any spreadsheet."), QT_TR_NOOP("Short text, kept as typed: 007 stays 007."), QT_TR_NOOP("One option from a list, shown as a colored tag."), QT_TR_NOOP("Any number of options from a list, shown as colored tags."),
        QT_TR_NOOP("Notes with bold text, headings, lists and links, in an editor that opens on the cell."), QT_TR_NOOP("Dates, with a calendar to choose from."), QT_TR_NOOP("A box to check. In formulas it is TRUE or FALSE."),
        QT_TR_NOOP("Phone numbers, all written the same way."), QT_TR_NOOP("Email addresses that open a new message."), QT_TR_NOOP("Web addresses that open in your browser."),
        QT_TR_NOOP("Amounts of money."), QT_TR_NOOP("Percentages. Typing 45 gives 45%."), QT_TR_NOOP("Numbers without decimals."), QT_TR_NOOP("Numbers with a fixed number of decimals."),
        QT_TR_NOOP("Rows of another sheet, shown by the name in its primary column."),
        QT_TR_NOOP("Text that is saved encrypted. It can be read only after the password is entered, and the password is not kept."),
        QT_TR_NOOP("When the row was added. Cells fills it in."), QT_TR_NOOP("Who added the row, by the name in their profile. Cells fills it in."),
        QT_TR_NOOP("When somebody last changed the row. Cells fills it in."), QT_TR_NOOP("Who last changed the row, by the name in their profile. Cells fills it in."),
        QT_TR_NOOP("A column of the rows that a link column links to. It follows them, and can't be typed in.")};
    about_->setText(tr(about[int(k)]));
    if (const Limits l = t.limits(); l != limits_) {  // 5 characters isn't 5 choices
        typed_[limits_] = {least_->text(), most_->text()};
        least_->setText(typed_[l].first);
        most_->setText(typed_[l].second);
        limits_ = l;
    }
    required_->setVisible(!t.filled());
    findChild<QLabel*>("columnRules")->setVisible(!t.filled());
    required_->setText(k == Kind::Checkbox ? tr("&Required: it has to be checked in every row in use") : tr("&Required: no empty cells in rows in use"));
    strict_->setVisible(t.looks());
    strict_->setText(k == Kind::Email ? tr("Has to &look like an email address") : k == Kind::Url ? tr("Has to &look like a web address") : tr("Has to &look like a phone number"));
    const QString low = limits_ == Limits::Dates ? tr("&Earliest") : limits_ == Limits::Numbers ? tr("S&mallest") : limits_ == Limits::Characters ? tr("&Fewest characters") : limits_ == Limits::Digits ? tr("Fewest di&gits") : tr("Fewest &choices");
    const QString high = limits_ == Limits::Dates ? tr("L&atest") : limits_ == Limits::Numbers ? tr("L&argest") : limits_ == Limits::Characters ? tr("Most ch&aracters") : limits_ == Limits::Digits ? tr("Most di&gits") : tr("Most c&hoices");
    leastName_->setText(k == Kind::Any ? tr("S&mallest number") : low);
    mostName_->setText(k == Kind::Any ? tr("L&argest number") : high);
    limitPart_->setVisible(limits_ != Limits::None);
    domainPart_->setVisible(k == Kind::Email || k == Kind::Url);
    optionPart_->setVisible(t.picks());
    datePart_->setVisible(t.dated());
    phonePart_->setVisible(k == Kind::Phone);
    numberPart_->setVisible(t.numeric());
    moneyPart_->setVisible(k == Kind::Currency);
    for (auto* w : numberPart_->findChildren<QWidget*>(QString(), Qt::FindDirectChildrenOnly)) if (auto* l = qobject_cast<QLabel*>(w); w == decimals_ || (l && l->buddy() == decimals_)) w->setVisible(k != Kind::Whole);
    linkPart_->setVisible(k == Kind::Link);
    lookupPart_->setVisible(k == Kind::Lookup && via_->count());
    const Ask ask = asks();
    secretPart_->setVisible(ask != Ask::Nothing || (k == Kind::Encrypted && had_.kind != k));
    for (QWidget* w : std::initializer_list<QWidget*>{password_, passwordName_}) w->setVisible(ask != Ask::Nothing);
    for (QWidget* w : std::initializer_list<QWidget*>{again_, againName_}) w->setVisible(ask == Ask::New);
    passwordName_->setText(ask == Ask::New ? tr("Pass&word, for all encrypted columns of this workbook") : tr("Pass&word of the encrypted columns"));
    secretNote_->setVisible(k == Kind::Encrypted);
    secretNote_->setText((ask == Ask::New ? tr("If you forget this password, nobody can read the column again.") + " " : QString()) + tr("Formulas, filters, search and the assistant can't read it. Encrypting clears the undo history. Copies of the workbook that you made earlier stay readable."));
    primary_->setVisible(k != Kind::Encrypted);
    if (t.picks() && rows_.empty()) {
        for (auto& o : wb_.suggestType(sheet_, col_, k).options) rows_.push_back({o.name, o.name, o.color});
        if (rows_.empty()) rows_.push_back({{}, {}, kGroupColors[0]});
    }
    rebuild();
    check();
    fit(true);
}
void ColumnDialog::rebuild() {
    const int at = scroll_->verticalScrollBar()->value();
    auto* body = new QWidget;
    body->setObjectName("viewBody");
    auto* v = new QVBoxLayout(body);
    v->setContentsMargins(0, 0, 4, 0);
    v->setSpacing(4);
    for (int i = 0; i < int(rows_.size()); ++i) {
        auto* h = new QHBoxLayout;
        h->setSpacing(2);
        auto* color = new QToolButton;
        color->setObjectName(QString("optionColor%1").arg(i));
        color->setIconSize({20, 20});
        color->setIcon(swatch(rows_[i].color, devicePixelRatioF()));
        color->setToolTip(tr("Color"));
        color->setAccessibleName(tr("Color of option %1").arg(i + 1));
        color->setPopupMode(QToolButton::InstantPopup);
        auto* m = new QMenu(color);
        auto* box = new QWidget;
        auto* g = new QGridLayout(box);
        g->setContentsMargins(6, 4, 6, 4);
        g->setSpacing(2);
        auto set = [this, i, color](int c) { rows_[i].color = c; color->setIcon(swatch(c, devicePixelRatioF())); };
        for (int k = 0; k < int(std::size(kGroupColors)); ++k) {
            const int c = kGroupColors[k];
            auto* b = new QToolButton;
            b->setObjectName(QString("swatch%1").arg(k));
            b->setIconSize({20, 20});
            b->setIcon(swatch(c, devicePixelRatioF(), c == rows_[i].color));
            b->setAccessibleName(QColor(QRgb(c)).name());
            b->setStyleSheet("padding: 3px;");
            connect(b, &QToolButton::clicked, m, [m, set, c] { m->close(); set(c); });
            g->addWidget(b, k / 6, k % 6);
        }
        auto* wa = new QWidgetAction(m);
        wa->setDefaultWidget(box);
        m->addAction(wa);
        m->addAction(tr("More colors..."), this, [this, i, set] { const QColor c = QColorDialog::getColor(QColor(QRgb(rows_[i].color)), this, tr("Option color")); if (c.isValid()) set(int(c.rgb() & 0xFFFFFF)); });
        color->setMenu(m);
        h->addWidget(color);
        auto* name = new QLineEdit(qs(rows_[i].name));
        name->setObjectName(QString("option%1").arg(i));
        name->setPlaceholderText(tr("Option"));
        name->setAccessibleName(tr("Name of option %1").arg(i + 1));
        name->setMaxLength(200);
        connect(name, &QLineEdit::textEdited, this, [this, i](const QString& t) { rows_[i].name = ss(t); check(); });
        h->addWidget(name, 1);
        auto small = [&](const char* ic, const QString& tip, const QString& id, bool on, std::function<void()> fn) {
            auto* b = new QToolButton;
            b->setIcon(icon(ic));
            b->setIconSize({16, 16});
            b->setObjectName(id + QString::number(i));
            b->setToolTip(tip);
            b->setAccessibleName(tip);
            b->setEnabled(on);
            connect(b, &QToolButton::clicked, this, [this, fn] { fn(); QTimer::singleShot(0, this, [this] { rebuild(); check(); }); });
            h->addWidget(b);
        };
        small("up", tr("Move up"), "optionUp", i > 0, [this, i] { std::swap(rows_[i], rows_[i - 1]); });
        small("down", tr("Move down"), "optionDown", i + 1 < int(rows_.size()), [this, i] { std::swap(rows_[i], rows_[i + 1]); });
        small("bin", tr("Delete this option"), "optionRemove", true, [this, i] { rows_.erase(rows_.begin() + i); });
        v->addLayout(h);
    }
    v->addStretch();
    scroll_->setWidget(body);
    scroll_->setMinimumHeight(std::clamp(int(rows_.size()), 2, 7) * 37);
    scroll_->verticalScrollBar()->setValue(at);
    fit(true);
}
void ColumnDialog::addOption() {
    ColumnType t;
    for (auto& r : rows_) t.options.push_back({r.name, r.color});
    rows_.push_back({{}, {}, t.nextColor()});
    rebuild();
    if (auto* e = findChild<QLineEdit*>(QString("option%1").arg(rows_.size() - 1))) { e->setFocus(); QTimer::singleShot(0, e, [this, e] { scroll_->ensureWidgetVisible(e); }); }
}
void ColumnDialog::check() {
    const ColumnType t = type();
    std::vector<std::string> names;
    QString bad;
    if (t.picks()) for (auto& r : rows_) if (const std::string n = cells::lower(trim(r.name)); !n.empty()) { if (std::find(names.begin(), names.end(), n) != names.end()) bad = tr("Two options are called %1. Give one of them another name.").arg(qs(trim(r.name))); names.push_back(n); }
    if (t.kind == Kind::Lookup && !via_->count()) bad = tr("This sheet has no link column yet. Make one first, with the type Link to another sheet.");
    else if (t.kind == Kind::Lookup && (t.via < 0 || t.show < 0)) bad = tr("Choose a link column and the column to show.");
    if (t.kind == Kind::Encrypted && had_.kind != t.kind) bad = qs(wb_.whyNotEncrypt(sheet_, col_));
    bool wait = false;  // for a password
    if (const Ask ask = asks(); bad.isEmpty() && ask != Ask::Nothing) {
        const QString a = password_->text(), b = again_->text();
        if (ask == Ask::New && !a.isEmpty() && a.size() < kShortestPassword) bad = tr("The password needs at least %1 characters.").arg(kShortestPassword);
        else if (ask == Ask::New && !b.isEmpty() && a != b) bad = tr("The two passwords aren't the same.");
        wait = a.isEmpty() || (ask == Ask::New && a != b);
    }
    if (bad.isEmpty()) bad = qs(t.badRules());
    if (const auto n = about().size(); bad.isEmpty() && n > kMaxAbout) bad = tr("The description is %1 characters too long.").arg(n - kMaxAbout);
    save_->setEnabled(bad.isEmpty() && !wait);
    if (asks() != Ask::Nothing && had_.kind == Kind::Encrypted) { note_->setText(bad); note_->setVisible(!bad.isEmpty()); fit(false); return; }  // what the cells hold isn't known yet
    if (t.numeric()) {
        for (int i = 0; i < 4; ++i) {
            ColumnType q = t;
            NumberLook l = q.look();
            l.negative = Negative(i);
            q.setLook(l);
            const QString s = qs(formatValue(Value::number(-1234.5), q.format));
            negative_->setItemText(i, i >= 2 ? tr("%1 in red").arg(s) : s);
        }
        auto show = [&](double n) {
            bool red = false;
            const QString s = qs(formatValue(Value::number(n), t.format, &red)).toHtmlEscaped();
            return red ? QString("<span style='color:%1'>%2</span>").arg(Theme::current().neg.name(), s) : s;
        };
        const double n = t.kind == Kind::Percent ? 0.12345 : t.kind == Kind::Whole ? 1234 : 1234.5;
        sample_->setText(tr("Looks like: %1 and %2").arg("<b>" + show(n) + "</b>", "<b>" + show(-n) + "</b>"));
    }
    if (t.kind == Kind::Link) {
        const Sheet* s = wb_.sheet(t.target);
        const auto rows = s ? wb_.names(t.target)->list.size() : 0;
        const std::string title = s ? columnTitle(wb_, t.target, s->primary) : std::string();
        const QString col = !s ? QString() : title.empty() ? tr("column %1").arg(qs(colName(s->primary))) : qs(title);
        const QString less = s && s->view.filters() ? " " + tr("A filter is on there, so %1 of them can be chosen.").arg(linkChoices(wb_, t).size()) : QString();
        names_->setText(!s ? tr("Choose a sheet to link to.") : tr("Its primary column is %1, with %2 names. To use another one, right-click that column in %3.").arg(col).arg(rows).arg(qs(wb_.sheetName(t.target))) + less);
    }
    if (const Sheet* s = wb_.sheet(sheet_); s && t.filled() && !had_.filled()) {
        int n = 0;
        s->each({s->nameRows, col_, kMaxRows - 1, col_}, [&](int, int, const Cell& x) { n += !x.value.isBlank() || x.formula; });
        if (n) { note_->setText(!bad.isEmpty() ? bad : n == 1 ? tr("1 cell in this column holds something. Saving replaces it.") : tr("%1 cells in this column hold something. Saving replaces them.").arg(n)); return; }
    }
    int left = 0, broken = 0;
    if (bad.isEmpty() && !(t == ColumnType())) {
        ColumnType q = t;  // cells follow an option to its new name
        for (auto& [was, name] : renamed()) if (q.option(was) < 0) q.options.push_back({was, 0});
        left = wb_.misfits(sheet_, col_, q);
        broken = wb_.ruleBreakers(sheet_, col_, q);
    }
    note_->setText(!bad.isEmpty() ? bad : !left ? QString() : t.kind == Kind::Link ? (left == 1 ? tr("1 cell has a name that isn't in that sheet. It keeps its text, in gray.") : tr("%1 cells have a name that isn't in that sheet. They keep their text, in gray.").arg(left)) : t.picks() ? (left == 1 ? tr("1 cell holds something that isn't an option. It keeps its text, in gray.") : tr("%1 cells hold something that isn't an option. They keep their text, in gray.").arg(left))
                                                             : left == 1 ? tr("1 cell doesn't fit this type. It stays as it is, with a red corner.") : tr("%1 cells don't fit this type. They stay as they are, with a red corner.").arg(left));
    if (broken) note_->setText(note_->text() + (left ? "\n" : "") + (t.rules == Rules{true, false, {}, {}, {}} && t.kind != Kind::Checkbox ? (broken == 1 ? tr("1 cell in a row in use is empty. It gets a red corner.") : tr("%1 cells in rows in use are empty. They get a red corner.").arg(broken))
                                                                       : broken == 1 ? tr("1 cell breaks a rule. It stays as it is, with a red corner.") : tr("%1 cells break a rule. They stay as they are, with a red corner.").arg(broken)));
    note_->setVisible(!note_->text().isEmpty());
    fit(false);
    if (const int n = int(wb_.lookupsOf(sheet_, col_).size()); n && had_.kind == Kind::Link && (t.kind != Kind::Link || t.target != had_.target))
        note_->setText((note_->text().isEmpty() ? QString() : note_->text() + "\n") + (n == 1 ? tr("1 lookup column goes through this link. It shows an error until you choose something else for it.") : tr("%1 lookup columns go through this link. They show an error until you choose something else for them.").arg(n)));
}
