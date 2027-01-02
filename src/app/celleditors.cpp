#include "celleditors.h"

#include <QApplication>
#include <QCalendarWidget>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QStyledItemDelegate>
#include <QTextCharFormat>
#include <QTimeEdit>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

#include "format.h"
#include "richtext.h"
#include "theme.h"

using namespace cells;

QString kindTitle(Kind k) {
    static const char* const n[kKindCount] = {QT_TRANSLATE_NOOP("Kind", "Anything"), QT_TRANSLATE_NOOP("Kind", "Single line text"), QT_TRANSLATE_NOOP("Kind", "Single select"), QT_TRANSLATE_NOOP("Kind", "Multiple select"), QT_TRANSLATE_NOOP("Kind", "Long text"),
        QT_TRANSLATE_NOOP("Kind", "Date"), QT_TRANSLATE_NOOP("Kind", "Checkbox"), QT_TRANSLATE_NOOP("Kind", "Phone number"), QT_TRANSLATE_NOOP("Kind", "Email"), QT_TRANSLATE_NOOP("Kind", "URL"),
        QT_TRANSLATE_NOOP("Kind", "Currency"), QT_TRANSLATE_NOOP("Kind", "Percent"), QT_TRANSLATE_NOOP("Kind", "Whole number"), QT_TRANSLATE_NOOP("Kind", "Decimal number"), QT_TRANSLATE_NOOP("Kind", "Link to another sheet"), QT_TRANSLATE_NOOP("Kind", "Encrypted"),
        QT_TRANSLATE_NOOP("Kind", "Created"), QT_TRANSLATE_NOOP("Kind", "Created by"), QT_TRANSLATE_NOOP("Kind", "Last modified"), QT_TRANSLATE_NOOP("Kind", "Modified by"), QT_TRANSLATE_NOOP("Kind", "Lookup")};
    return QCoreApplication::translate("Kind", n[int(k)]);
}
QString calcTitle(Calc c, ColumnKind k, bool brief) {
    auto t = [](const char* s) { return QCoreApplication::translate("Calc", s); };
    if (k == ColumnKind::Date && c == Calc::Min) return t(QT_TRANSLATE_NOOP("Calc", "Earliest"));
    if (k == ColumnKind::Date && c == Calc::Max) return t(QT_TRANSLATE_NOOP("Calc", "Latest"));
    if (k == ColumnKind::Date && c == Calc::Spread) return brief ? t(QT_TRANSLATE_NOOP("Calc", "Days")) : t(QT_TRANSLATE_NOOP("Calc", "Days between"));
    static const char* const full[kCalcCount] = {QT_TRANSLATE_NOOP("Calc", "None"), QT_TRANSLATE_NOOP("Calc", "Sum"), QT_TRANSLATE_NOOP("Calc", "Average"), QT_TRANSLATE_NOOP("Calc", "Median"), QT_TRANSLATE_NOOP("Calc", "Min"), QT_TRANSLATE_NOOP("Calc", "Max"),
        QT_TRANSLATE_NOOP("Calc", "Range"), QT_TRANSLATE_NOOP("Calc", "Standard deviation"), QT_TRANSLATE_NOOP("Calc", "Filled"), QT_TRANSLATE_NOOP("Calc", "Empty"), QT_TRANSLATE_NOOP("Calc", "Unique"),
        QT_TRANSLATE_NOOP("Calc", "Percent filled"), QT_TRANSLATE_NOOP("Calc", "Percent empty"), QT_TRANSLATE_NOOP("Calc", "Checked"), QT_TRANSLATE_NOOP("Calc", "Not checked"), QT_TRANSLATE_NOOP("Calc", "Percent checked")};
    if (brief) switch (c) {  // the percent sign is in the answer
        case Calc::Average: return t(QT_TRANSLATE_NOOP("Calc", "Avg"));
        case Calc::Deviation: return t(QT_TRANSLATE_NOOP("Calc", "Std dev"));
        case Calc::PercentFilled: return t(full[int(Calc::Filled)]);
        case Calc::PercentBlank: return t(full[int(Calc::Blank)]);
        case Calc::PercentChecked: return t(full[int(Calc::Checked)]);
        default: break;
    }
    return t(full[int(c)]);
}
QString kindIcon(Kind k) {
    static const char* const n[kKindCount] = {"kany", "ktext", "kselect", "kmulti", "klong", "kdate", "kcheck", "kphone", "kmail", "klink", "kmoney", "kpercent", "kwhole", "kdecimal", "krows", "klock", "kcreated", "kcreatedby", "kmodified", "kmodifiedby", "klookup"};
    return n[int(k)];
}

int tagWidth(const QFontMetrics& fm, const QString& name, double zoom) { return fm.horizontalAdvance(name) + int(16 * zoom); }
void drawTag(QPainter& p, const QRect& box, const QString& name, int color, double zoom) {
    const Theme& th = Theme::current();
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF q = QRectF(box).adjusted(0.5, 0.5, -0.5, -0.5);
    const double round = std::min(q.height() / 2, 9 * zoom);
    if (color >= 0) {
        const QColor c{QRgb(color)};
        const double a = th.dark ? 0.42 : 0.24;
        auto mix = [a](int x, int y) { return int(x * a + y * (1 - a) + 0.5); };
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(mix(c.red(), th.bg.red()), mix(c.green(), th.bg.green()), mix(c.blue(), th.bg.blue())));
    } else {
        p.setPen(QPen(th.mute, 1, Qt::DashLine));
        p.setBrush(Qt::NoBrush);
    }
    p.drawRoundedRect(q, round, round);
    p.setPen(color >= 0 ? th.ink : th.mute);
    const int m = int(8 * zoom);
    p.drawText(box.adjusted(m, 0, -m + 2, 0), Qt::AlignVCenter | Qt::AlignLeft, p.fontMetrics().elidedText(name, Qt::ElideRight, box.width() - 2 * m + 1));
    p.restore();
}

// ---- what they share ----

CellPopup::CellPopup(QWidget* parent) : QFrame(parent) {
    setObjectName("cellPopup");
    setAttribute(Qt::WA_StyledBackground);
    v_ = new QVBoxLayout(this);
    v_->setContentsMargins(8, 8, 8, 8);
    v_->setSpacing(6);
    hide();
}
void CellPopup::place() {
    if (!where || over_) return;
    const QRect cell = where();
    QWidget* p = parentWidget();
    const QSize s = want(cell).boundedTo(p->size() - QSize(16, 16));
    int y = cell.bottom() + 2;
    if (y + s.height() > p->height() - 8) y = cell.top() - s.height() - 2 >= 8 ? cell.top() - s.height() - 2 : std::max(8, p->height() - 8 - s.height());
    setGeometry(std::clamp(cell.left() - 1, 8, std::max(8, p->width() - s.width() - 8)), y, s.width(), s.height());
}
void CellPopup::openAt(const QRect& cell) {
    if (!where) where = [cell] { return cell; };
    place();
    show();
    raise();
    qApp->installEventFilter(this);
    first()->setFocus();
}
void CellPopup::finish(bool keep) {
    if (over_) return;
    over_ = true;
    qApp->removeEventFilter(this);
    if (keep) give();
    hide();
    emit closed();
    deleteLater();
}
bool CellPopup::eventFilter(QObject* o, QEvent* e) {
    if (over_) return false;
    if (e->type() == QEvent::MouseButtonPress) {
        auto* w = qobject_cast<QWidget*>(o);
        if (w && w->window() == window() && w != this && !isAncestorOf(w)) finish();
    }
    if (o == parentWidget() && e->type() == QEvent::Resize) place();
    return false;
}
void CellPopup::keyPressEvent(QKeyEvent* e) {
    if (e->key() == Qt::Key_Escape) { finish(false); return; }
    QFrame::keyPressEvent(e);
    e->accept();  // keys pressed here never reach the cells
}

// ---- options ----

namespace {
enum Role { Name = Qt::UserRole, Color, On, New, More };
struct TagDelegate : QStyledItemDelegate {
    using QStyledItemDelegate::QStyledItemDelegate;
    QSize sizeHint(const QStyleOptionViewItem& o, const QModelIndex&) const override { return {80, o.fontMetrics.height() + 14}; }
    void paint(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const override {
        const Theme& th = Theme::current();
        if (o.state & (QStyle::State_Selected | QStyle::State_MouseOver)) {
            p->save();
            p->setRenderHint(QPainter::Antialiasing);
            p->setPen(Qt::NoPen);
            p->setBrush(o.state & QStyle::State_Selected ? th.tint : th.hover);
            p->drawRoundedRect(o.rect, 5, 5);
            p->restore();
        }
        QRect in = o.rect.adjusted(6, 4, -6, -4);
        p->setFont(o.font);
        if (const QString more = i.data(More).toString(); !more.isEmpty()) { p->setPen(th.mute); p->drawText(in, Qt::AlignVCenter | Qt::AlignLeft, more); return; }
        if (i.data(New).toBool()) {
            p->setPen(th.mute);
            const QString add = QCoreApplication::translate("SelectPopup", "Add");
            p->drawText(in, Qt::AlignVCenter | Qt::AlignLeft, add);
            in.setLeft(in.left() + o.fontMetrics.horizontalAdvance(add) + 8);
        }
        if (i.data(On).toBool()) {
            const int s = 16;
            p->drawPixmap(in.right() - s, in.center().y() - s / 2, icon("check").pixmap(QSize(s, s), p->device()->devicePixelRatioF(), QIcon::Normal, QIcon::On));
            in.setRight(in.right() - s - 6);
        }
        const QString n = i.data(Name).toString();
        in.setWidth(std::min(in.width(), tagWidth(o.fontMetrics, n)));
        drawTag(*p, in, n, i.data(Color).toInt());
    }
};
bool holds(const std::vector<std::string>& l, const std::string& n) { return std::any_of(l.begin(), l.end(), [&](auto& x) { return cells::lower(x) == cells::lower(n); }); }
}  // namespace

ColumnType linkOptions(const Workbook& wb, const ColumnType& t, const std::string& now, int sheet, int row) {
    ColumnType o;
    o.kind = t.many ? Kind::MultiSelect : Kind::Select;
    for (auto& n : linkChoices(wb, t, now, sheet, row)) o.options.push_back({n, kLinkColor});
    return o;
}

SelectPopup::SelectPopup(QWidget* parent, const ColumnType& type, const std::string& now, const QString& typed, const QString& sheet, bool fixed) : CellPopup(parent), sheet_(sheet), fixed_(fixed), type_(type), had_(type.parts(now)), now_(had_) {
    find_ = new QLineEdit(typed);
    find_->setObjectName("findOption");
    find_->setPlaceholderText(fixed ? tr("Find") : !sheet.isEmpty() ? tr("Find or add a row in %1").arg(sheet) : type.options.empty() ? tr("Type to add an option") : tr("Find or add an option"));
    find_->setAccessibleName(find_->placeholderText());
    find_->installEventFilter(this);
    list_ = new QListWidget;
    list_->setObjectName("options");
    list_->setAccessibleName(tr("Options"));
    list_->setItemDelegate(new TagDelegate(list_));
    list_->setMouseTracking(true);
    list_->setFocusPolicy(Qt::NoFocus);
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    v_->addWidget(find_);
    v_->addWidget(list_, 1);
    auto* foot = new QHBoxLayout;
    foot->setSpacing(6);
    auto small = [&](const QString& t, const char* name, std::function<void()> fn) {
        auto* b = new QToolButton;
        b->setText(t);
        b->setObjectName(name);
        b->setFocusPolicy(Qt::NoFocus);
        connect(b, &QToolButton::clicked, this, [fn] { fn(); });
        foot->addWidget(b);
    };
    if (!fixed) small(sheet.isEmpty() ? tr("Edit options...") : tr("Open %1").arg(fontMetrics().elidedText(sheet, Qt::ElideRight, 160)), "editOptions", [this] { auto go = editOptions; finish(); if (go) go(); });
    foot->addStretch();
    if (!now_.empty()) small(tr("Clear"), "clearOptions", [this] { now_.clear(); finish(); });
    v_->addLayout(foot);
    connect(find_, &QLineEdit::textChanged, this, [this] { fill(); });
    connect(list_, &QListWidget::itemClicked, this, [this](QListWidgetItem* i) { take(list_->row(i)); });
    fill();
}
void SelectPopup::fill() {
    const std::string typed = trim(ss(find_->text()));
    const std::string want = cells::lower(typed);
    list_->clear();
    int row = -1;
    auto add = [&](const std::string& n, int color, bool fresh) {
        auto* i = new QListWidgetItem(list_);
        i->setData(Name, qs(n));
        i->setData(Color, color);
        i->setData(On, holds(now_, n));
        i->setData(New, fresh);
        i->setData(Qt::AccessibleTextRole, qs(n));
        i->setToolTip(qs(n).toHtmlEscaped());
        if (row < 0 && !fresh && ((want.empty() && holds(now_, n) && type_.kind == Kind::Select) || (!want.empty() && cells::lower(n) == want))) row = list_->count() - 1;
    };
    int more = 0;  // a sheet can have very many rows
    for (int pass = 0; pass < (want.empty() ? 1 : 2); ++pass) for (auto& o : type_.options) {  // names that start with the text come first
        const size_t at = cells::lower(o.name).find(want);
        if (at == std::string::npos || (!want.empty() && !sheet_.isEmpty() && (at == 0) != (pass == 0)) || (sheet_.isEmpty() && pass)) continue;
        if (!sheet_.isEmpty() && list_->count() >= 200) ++more; else add(o.name, o.color, false);
    }
    for (auto& n : had_) if (type_.option(n) < 0 && cells::lower(n).find(want) != std::string::npos) add(n, -1, false);  // no longer on the list
    auto line = [&](const QString& t) {
        auto* i = new QListWidgetItem(list_);
        i->setFlags(Qt::NoItemFlags);
        i->setData(More, t);
        i->setData(Qt::AccessibleTextRole, t);
    };
    const bool fresh = !want.empty() && type_.option(typed) < 0 && !holds(had_, typed);
    if (fresh && hidden_ && hidden_(typed)) line(tr("Hidden by the filter in %1").arg(fontMetrics().elidedText(sheet_, Qt::ElideRight, 120)));  // adding it would make a second one
    else if (fresh && !fixed_) add(typed.substr(0, 200), sheet_.isEmpty() ? type_.nextColor() : kLinkColor, true);
    if (more) line(tr("%1 more. Type to find them.").arg(more));
    if (row < 0 && !want.empty()) for (int i = 0; i < list_->count() && row < 0; ++i) if (list_->item(i)->data(Name).toString().startsWith(qs(typed), Qt::CaseInsensitive)) row = i;
    // With several to choose, nothing is lit until the person types or moves, so that Enter can end it
    list_->setCurrentRow(row >= 0 ? row : list_->count() && !(want.empty() && type_.kind == Kind::MultiSelect) ? 0 : -1);
}
void SelectPopup::take(int row) {
    if (row < 0 || row >= list_->count() || !list_->item(row)->data(More).isNull()) return;
    if (list_->item(row)->data(New).toBool()) added.push_back(ss(list_->item(row)->data(Name).toString()));
    const std::string n = ss(list_->item(row)->data(Name).toString());
    if (type_.kind == Kind::Select) { now_ = {n}; finish(); return; }
    if (holds(now_, n)) std::erase_if(now_, [&](auto& x) { return cells::lower(x) == cells::lower(n); }); else now_.push_back(n);
    if (list_->item(row)->data(New).toBool()) type_.options.push_back({n, list_->item(row)->data(Color).toInt()});
    if (find_->text().isEmpty()) fill(); else find_->clear();
    find_->setFocus();
}
void SelectPopup::give() {
    std::erase_if(added, [&](auto& n) { return !holds(now_, n); });
    if (now_ != had_ && chosen) chosen(ColumnType::join(now_));
}
QWidget* SelectPopup::first() { return find_; }
QSize SelectPopup::want(const QRect& cell) {
    const int row = fontMetrics().height() + 14;
    return {std::clamp(cell.width() + 2, 240, 380), std::clamp(int(type_.options.size()) + 1, 3, 9) * row + 100};
}
bool SelectPopup::eventFilter(QObject* o, QEvent* e) {
    if (o == find_ && e->type() == QEvent::KeyPress) {
        const int k = static_cast<QKeyEvent*>(e)->key(), n = list_->count();
        if (k == Qt::Key_Down || k == Qt::Key_Up) { const int at = list_->currentRow(); if (n) list_->setCurrentRow(k == Qt::Key_Down ? (at + 1) % n : at <= 0 ? n - 1 : at - 1); return true; }
        if (k == Qt::Key_Return || k == Qt::Key_Enter) {
            if (list_->currentRow() >= 0) take(list_->currentRow()); else finish();
            return true;
        }
        if (k == Qt::Key_Tab || k == Qt::Key_Backtab) {
            if (type_.kind == Kind::Select && !find_->text().trimmed().isEmpty() && list_->currentItem() && list_->currentItem()->data(More).isNull()) { if (list_->currentItem()->data(New).toBool()) added.push_back(ss(list_->currentItem()->data(Name).toString())); now_ = {ss(list_->currentItem()->data(Name).toString())}; }
            emit moveOn(0, k == Qt::Key_Tab ? 1 : -1);
            return true;
        }
        if (k == Qt::Key_Backspace && find_->text().isEmpty() && type_.kind == Kind::MultiSelect && !now_.empty()) { now_.pop_back(); fill(); return true; }
        if (k == Qt::Key_Escape && type_.kind == Kind::MultiSelect) { finish(); return true; }  // what was ticked stays
    }
    return CellPopup::eventFilter(o, e);
}

// ---- dates ----

static QDate dayOf(double serial) { const Ymd d = dateFromSerial(std::floor(serial)); return QDate(d.y, d.m, d.d); }
DatePopup::DatePopup(QWidget* parent, const ColumnType& type, const Value& now, const std::string& shown) : CellPopup(parent), type_(type), had_(now), text_(shown) {
    edit_ = new QLineEdit(qs(shown));
    edit_->setObjectName("dateText");
    edit_->setPlaceholderText(tr("Type a date, or choose one"));
    edit_->setAccessibleName(tr("Date"));
    edit_->selectAll();
    days_ = new QCalendarWidget;
    days_->setObjectName("calendar");
    days_->setGridVisible(false);
    days_->setVerticalHeaderFormat(QCalendarWidget::NoVerticalHeader);
    days_->setHorizontalHeaderFormat(QCalendarWidget::ShortDayNames);
    days_->setMinimumDate(QDate(1900, 3, 1));
    days_->setMaximumDate(QDate(9999, 12, 31));
    const Theme& th = Theme::current();
    QTextCharFormat head, day, today;
    head.setForeground(th.mute);
    head.setBackground(th.bar);
    days_->setHeaderTextFormat(head);
    day.setForeground(th.ink);
    for (int d = 1; d <= 7; ++d) days_->setWeekdayTextFormat(Qt::DayOfWeek(d), day);
    today.setFontWeight(QFont::Bold);
    today.setForeground(th.acc);
    days_->setDateTextFormat(QDate::currentDate(), today);
    v_->addWidget(edit_);
    v_->addWidget(days_, 1);
    auto* foot = new QHBoxLayout;
    foot->setSpacing(6);
    auto small = [&](const QString& t, const char* name, std::function<void()> fn) {
        auto* b = new QToolButton;
        b->setText(t);
        b->setObjectName(name);
        connect(b, &QToolButton::clicked, this, [fn] { fn(); });
        foot->addWidget(b);
    };
    const bool timed = type.format.find('h') != type.format.npos;
    small(timed ? tr("Now") : tr("Today"), "today", [this, timed] { show(timed ? std::floor(nowSerial() * 1440) / 1440 : std::floor(nowSerial())); finish(); });
    if (timed) {
        time_ = new QTimeEdit;
        time_->setObjectName("time");
        time_->setAccessibleName(tr("Time"));
        time_->setDisplayFormat(type.format.find("AM") != type.format.npos ? "h:mm AP" : "HH:mm");
        foot->addWidget(time_);
    }
    foot->addStretch();
    if (!now.isBlank()) small(tr("Clear"), "clearDate", [this] { edit_->clear(); finish(); });
    v_->addLayout(foot);
    if (now.isNumber() && type.fits(now) && now.num() >= 61) {
        days_->setSelectedDate(dayOf(now.num()));
        if (time_) time_->setTime(QTime(0, 0).addSecs(int((now.num() - std::floor(now.num())) * 86400 + 0.5)));
    }
    auto picked = [this](const QDate& d) {
        double n = serialFromDate(d.year(), d.month(), d.day());
        if (time_) n += QTime(0, 0).secsTo(time_->time()) / 86400.0;
        show(n);
    };
    connect(days_, &QCalendarWidget::clicked, this, [=, this](const QDate& d) { picked(d); if (!time_) finish(); });
    connect(days_, &QCalendarWidget::activated, this, [=, this](const QDate& d) { if (isVisible()) { picked(d); finish(); } });
    if (time_) connect(time_, &QTimeEdit::timeChanged, this, [=, this] { picked(days_->selectedDate()); });
    connect(edit_, &QLineEdit::textEdited, this, [this](const QString& t) { if (const Value v = type_.read(ss(t)); type_.fits(v) && v.isNumber() && v.num() >= 61) { const QSignalBlocker b(days_); days_->setSelectedDate(dayOf(v.num())); } });
    connect(edit_, &QLineEdit::returnPressed, this, [this] { emit moveOn(1, 0); });
}
void DatePopup::show(double n) { edit_->setText(qs(editText(Value::number(n), type_.format))); }
void DatePopup::give() {
    if (ss(edit_->text()) == text_ || !chosen) return;
    const Value v = type_.read(ss(edit_->text()));
    if (!(v == had_)) chosen(v);
}
QWidget* DatePopup::first() { return edit_; }
QSize DatePopup::want(const QRect&) { return {296, 318}; }

// ---- long text ----

TextPopup::TextPopup(QWidget* parent, const std::string& plain, const std::string* rich, const QString& typed, const QFont& font) : CellPopup(parent) {
    v_->setContentsMargins(0, 0, 0, 0);
    v_->setSpacing(0);
    edit_ = new RichEdit;
    edit_->setAccessibleName(tr("Long text"));
    edit_->document()->setDefaultFont(font);
    edit_->document()->setDocumentMargin(10);
    edit_->setFont(font);
    if (rich) fromRich(edit_->document(), *rich); else edit_->setPlainText(qs(plain));
    edit_->document()->clearUndoRedoStacks();
    edit_->moveCursor(QTextCursor::End);
    if (!typed.isEmpty()) edit_->insertPlainText(typed);
    edit_->document()->setModified(!typed.isEmpty());
    auto* top = new QWidget;
    top->setObjectName("textTools");
    top->setAttribute(Qt::WA_StyledBackground);
    auto* row = new QHBoxLayout(top);
    row->setContentsMargins(6, 4, 6, 4);
    row->setSpacing(2);
    struct Tool { const char* icon; QString tip; int what; };
    const Tool all[] = {{"bold", tr("Bold (Ctrl+B)"), RichEdit::Bold}, {"italic", tr("Italic (Ctrl+I)"), RichEdit::Italic}, {"under", tr("Underline (Ctrl+U)"), RichEdit::Underline}, {"strike", tr("Strikethrough (Ctrl+Shift+X)"), RichEdit::Strike},
        {"heading", tr("Heading"), RichEdit::Heading}, {"bullets", tr("Bulleted list"), RichEdit::Bullets}, {"numbers", tr("Numbered list"), RichEdit::Numbers}, {"klink", tr("Link (Ctrl+K)"), -1}};
    for (auto& t : all) {
        auto* b = new QToolButton;
        b->setIcon(icon(t.icon));
        b->setIconSize({18, 18});
        b->setObjectName(QString("rich") + t.icon);
        b->setToolTip(t.tip);
        b->setAccessibleName(t.tip);
        b->setFocusPolicy(Qt::NoFocus);
        b->setCheckable(true);
        connect(b, &QToolButton::clicked, this, [this, w = t.what] { if (w < 0) linkBox(); else { edit_->toggle(RichEdit::What(w)); edit_->setFocus(); } showState(); });
        row->addWidget(b);
        tools_.push_back(b);
    }
    row->addStretch();
    auto* ok = new QPushButton(tr("Done"));
    ok->setObjectName("textDone");
    ok->setProperty("primary", true);
    ok->setToolTip(tr("Ctrl+Enter"));
    ok->setAutoDefault(false);
    ok->setFocusPolicy(Qt::NoFocus);
    connect(ok, &QPushButton::clicked, this, [this] { finish(); });
    row->addWidget(ok);
    linkRow_ = new QWidget;
    linkRow_->setObjectName("textTools");
    linkRow_->setAttribute(Qt::WA_StyledBackground);
    auto* lr = new QHBoxLayout(linkRow_);
    lr->setContentsMargins(8, 6, 8, 6);
    link_ = new QLineEdit;
    link_->setObjectName("linkAddress");
    link_->setPlaceholderText(tr("Web or email address"));
    link_->setAccessibleName(link_->placeholderText());
    link_->installEventFilter(this);
    lr->addWidget(link_);
    linkRow_->hide();
    v_->addWidget(top);
    v_->addWidget(linkRow_);
    v_->addWidget(edit_, 1);
    connect(edit_, &RichEdit::done, this, [this] { finish(); });
    connect(edit_, &RichEdit::linkWanted, this, &TextPopup::linkBox);
    connect(edit_, &QTextEdit::cursorPositionChanged, this, &TextPopup::showState);
    connect(edit_, &QTextEdit::currentCharFormatChanged, this, &TextPopup::showState);
    showState();
}
void TextPopup::showState() {
    for (int i = 0; i < 7; ++i) tools_[i]->setChecked(edit_->has(RichEdit::What(i)));
    tools_[7]->setChecked(!edit_->link().isEmpty() || linkRow_->isVisibleTo(this));
}
void TextPopup::linkBox() {
    link_->setText(edit_->link());
    linkRow_->show();
    link_->setFocus();
    link_->selectAll();
}
bool TextPopup::eventFilter(QObject* o, QEvent* e) {
    if (o == link_ && e->type() == QEvent::KeyPress) {
        const int k = static_cast<QKeyEvent*>(e)->key();
        if (k == Qt::Key_Return || k == Qt::Key_Enter || k == Qt::Key_Escape) {
            const std::string t = ss(link_->text().trimmed());
            if (k != Qt::Key_Escape) {
                if (!t.empty() && linkOf(Kind::Url, t).empty() && linkOf(Kind::Email, t).empty()) { link_->selectAll(); link_->setToolTip(tr("That isn't a web or email address")); link_->setStyleSheet(QString("border-color: %1;").arg(Theme::current().neg.name())); return true; }
                edit_->setLink(qs(t));
            }
            link_->setStyleSheet({});
            linkRow_->hide();
            edit_->setFocus();
            showState();
            return true;
        }
    }
    return CellPopup::eventFilter(o, e);
}
void TextPopup::give() { if (edit_->document()->isModified() && chosen) chosen(plainOf(edit_->document()), toRich(edit_->document())); }
QWidget* TextPopup::first() { return edit_; }
QSize TextPopup::want(const QRect& cell) { return {std::clamp(cell.width() + 2, 440, 640), 290}; }
