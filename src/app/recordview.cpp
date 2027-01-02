#include "recordview.h"

#include <QFocusEvent>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QPointer>
#include <QStyle>
#include <QToolButton>
#include <QToolTip>

#include "arrange.h"
#include "celleditors.h"
#include "format.h"
#include "formview.h"
#include "parts.h"
#include "passworddialog.h"
#include "richtext.h"

using namespace cells;

namespace {
// Shows a value as the sheet does, and as it is typed while it has the keyboard
struct FieldLine : QLineEdit {
    std::function<QString()> typed, shown;
    std::function<void()> give;
    void load() { if (hasFocus() && isModified()) return; setText(hasFocus() ? typed() : shown()); setCursorPosition(0); }
    void focusInEvent(QFocusEvent* e) override {
        if (!isModified() && e->reason() != Qt::PopupFocusReason) setText(typed());
        QLineEdit::focusInEvent(e);
    }
    void focusOutEvent(QFocusEvent* e) override {
        QLineEdit::focusOutEvent(e);
        if (e->reason() == Qt::PopupFocusReason) return;
        give();
        if (!isModified() && !hasFocus()) { setText(shown()); setCursorPosition(0); }
    }
    void keyPressEvent(QKeyEvent* e) override {
        if (e->key() == Qt::Key_Escape && isModified()) { setText(typed()); selectAll(); return; }
        QLineEdit::keyPressEvent(e);
    }
};
QToolButton* small(const char* ic, const QString& tip) {
    auto* b = new QToolButton;
    b->setIcon(icon(ic));
    b->setToolTip(tip);
    b->setAccessibleName(tip);
    return b;
}
// What there is to choose from: options, or the rows of another sheet
ColumnType choicesOf(const Workbook& wb, const ColumnType& t, const std::string& now, int sheet, int row) { return t.picks() ? t : linkOptions(wb, t, now, sheet, row); }
}  // namespace

RecordView::RecordView(Change change, QWidget* parent) : QWidget(parent), change_(std::move(change)) {
    setObjectName("recordView");
    v_ = new QVBoxLayout(this);
    v_->setContentsMargins(0, 0, 0, 0);
}
void RecordView::open(Workbook* wb, int sheet, int row, const std::vector<PageItem>& items, bool edits) {
    if (wb == wb_ && sheet == sheet_ && row == row_ && items == items_ && edits == edits_ && body_) { sync(); return; }
    if (wb == wb_) flush();
    wb_ = wb; sheet_ = sheet; row_ = row; items_ = items; edits_ = edits;
    build();
}
void RecordView::design(Arranger* a, int picked) {
    arranger_ = a;
    picked_ = picked;
}
void RecordView::pick(int item) {
    picked_ = item;
    for (auto& b : blocks_) { b.card->setProperty("picked", b.item == item); b.card->style()->unpolish(b.card); b.card->style()->polish(b.card); }
}
QWidget* RecordView::cardOf(int item) const {
    for (auto& b : blocks_) if (b.item == item) return b.card;
    return nullptr;
}
std::vector<Arranger::Card> RecordView::cards() const {
    std::vector<Arranger::Card> l;
    for (auto& b : blocks_) l.push_back({b.item, b.card, items_[b.item].isSection(), items_[b.item].beside});
    return l;
}
void RecordView::clear() {
    fields_.clear();
    blocks_.clear();
    if (body_) { body_->hide(); body_->deleteLater(); body_ = nullptr; }
    wb_ = nullptr;
    row_ = -1;
}
void RecordView::flush() {
    if (!wb_ || busy_) return;
    busy_ = true;  // sync() waits, so that no field goes away here
    for (size_t i = 0; i < fields_.size(); ++i) if (fields_[i].give) fields_[i].give();
    busy_ = false;
    sync();
}
void RecordView::put(int col, const Answer& a) {
    if (!wb_ || !wb_->sheet(sheet_)) return;
    change_([&] { setField(*wb_, sheet_, row_, col, a); });
}
void RecordView::showError(const Field& f) {
    const auto why = arranger_ ? std::nullopt : wb_->wrongAt(sheet_, row_, f.col);
    f.error->setText(why ? qs(*why) : QString());
    f.error->setVisible(bool(why));
}
void RecordView::sync() {
    if (!wb_ || busy_ || row_ < 0) return;
    const Sheet* s = wb_->sheet(sheet_);
    if (!s) { clear(); return; }
    bool same = primary_ == s->primary;
    for (auto& f : fields_) same = same && f.type == formType(*wb_, sheet_, f.col) && f.edits == changes(f) && f.title == titleOf(f) && f.about == columnAbout(*wb_, sheet_, f.col);
    if (!same) { build(); return; }
    for (auto& f : fields_) {
        f.load();
        showError(f);
    }
    showShown();
}
std::string RecordView::titleOf(const Field& f) const {
    if (f.item >= 0 && !items_[f.item].title.empty()) return items_[f.item].title;
    return columnTitle(*wb_, sheet_, f.col);
}
void RecordView::showShown() {
    if (arranger_) return;  // all of it, to work on
    const auto shown = shownFields(*wb_, sheet_, row_, items_);
    std::map<QWidget*, bool> lines;
    for (auto& b : blocks_) { b.card->setVisible(shown[b.item]); bool& any = lines[b.line]; any = any || shown[b.item]; }
    for (auto& [w, any] : lines) w->setVisible(any);
}
void RecordView::fit(int width) {
    room_ = width;
    if (!wb_ || row_ < 0 || acrossNow() == across_) return;
    flush();
    if (wb_) build();
}
int RecordView::acrossNow() const { return arranger_ ? kMaxBeside : std::clamp(room_ / (fontMetrics().averageCharWidth() * 18), 1, kMaxBeside); }
// One field with its name, or the name of the row as a heading
QWidget* RecordView::field(int col, int item, bool heading, bool side) {
    Field f;
    f.col = col;
    f.item = item;
    f.type = formType(*wb_, sheet_, col);
    f.edits = changes(f);
    f.title = titleOf(f);
    f.about = columnAbout(*wb_, sheet_, col);
    f.error = words({}, "formError");
    const bool plain = f.type.kind == Kind::Any || f.type.kind == Kind::Text, designing = arranger_ && item >= 0;
    auto* all = new QFrame;
    if (designing) { all->setObjectName("formCard"); all->setProperty("picked", item == picked_); }
    auto* c = new QVBoxLayout(all);
    c->setContentsMargins(designing ? 10 : 0, designing ? 8 : 0, designing ? 10 : 0, designing ? 8 : 0);
    c->setSpacing(4);
    QWidget* w;
    if (heading) {
        if (f.edits && plain) w = editor(f, true);
        else {
            auto* l = words({}, "recordTitle");
            f.load = [this, l, col] { const std::string n = trim(wb_->reveal(sheet_, row_, col)); l->setText(n.empty() ? tr("No name") : qs(n)); };
            w = l;
        }
        c->addWidget(w);
        c->addWidget(f.error);
    } else {
        auto* name = new QVBoxLayout;
        name->setSpacing(2);
        auto* l = words(f.title.empty() ? tr("Column %1").arg(qs(colName(col))) : qs(f.title), "recordLabel");
        if (f.about.empty()) name->addWidget(l);
        else {
            auto* b = small("info", aboutTip(f.about));
            b->setObjectName(QString("about%1").arg(col));
            b->setAccessibleName(tr("Description"));
            b->setAccessibleDescription(qs(f.about));
            b->setFocusPolicy(Qt::NoFocus);
            b->setIconSize({14, 14});
            b->setStyleSheet("padding: 0; margin: 0;");
            b->setFixedSize(18, l->sizeHint().height());
            if (designing) b->setAttribute(Qt::WA_TransparentForMouseEvents);
            connect(b, &QToolButton::clicked, b, [b] { QToolTip::showText(QCursor::pos(), b->toolTip(), b); });
            auto* h = new QHBoxLayout;
            h->setContentsMargins(0, 0, 0, 0);
            h->setSpacing(2);
            h->addWidget(l);
            h->addWidget(b);
            h->addStretch();
            name->addLayout(h);
        }
        if (item >= 0 && !items_[item].text.empty()) name->addWidget(words(qs(items_[item].text), "muted"));
        w = f.edits ? editor(f, false) : reader(f);
        if (!canEdit(*wb_, sheet_, row_, col)) w->setToolTip(tr("A formula works this out"));
        if (side) {
            auto* row = new QHBoxLayout;
            row->setSpacing(12);
            auto* b = new QVBoxLayout;
            b->setSpacing(4);
            name->setContentsMargins(0, f.edits ? 7 : 0, 0, 0);
            name->addStretch();
            b->addWidget(w);
            b->addWidget(f.error);
            b->addStretch();
            row->addLayout(name, 2);
            row->addLayout(b, 5);
            c->addLayout(row);
        } else {
            c->addLayout(name);
            c->addWidget(w);
            c->addWidget(f.error);
        }
    }
    if (arranger_) inert(w);
    if (designing) {
        if (items_[item].when.filters()) c->addWidget(words(tr("Shows only for some rows"), "formBadge"));
        arranger_->card(all, item);
        all->setAccessibleName(f.title.empty() ? tr("Column %1").arg(qs(colName(col))) : qs(f.title));
    }
    c->addStretch();
    f.load();
    showError(f);
    fields_.push_back(std::move(f));
    return all;
}
void RecordView::build() {
    across_ = acrossNow();
    fields_.clear();
    blocks_.clear();
    if (body_) { body_->hide(); body_->deleteLater(); }  // one of its controls may be busy
    body_ = new QWidget;
    auto* v = new QVBoxLayout(body_);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(arranger_ ? 6 : 12);
    v_->addWidget(body_);
    const Sheet* s = wb_->sheet(sheet_);
    if (!s) return;
    primary_ = s->primary;
    fields_.reserve(items_.size() + 2);
    v->addWidget(field(primary_, -1, true, false));
    // A name that isn't plain text is changed below the heading, as any other field
    const Kind k = fields_[0].type.kind;
    if (canChange(primary_) && k != Kind::Any && k != Kind::Text && std::none_of(items_.begin(), items_.end(), [&](auto& x) { return x.type == PageItem::Field && x.col == primary_; })) v->addWidget(field(primary_, -1, false, false));
    QVBoxLayout* to = v;  // the page, or the box of a section
    QWidget* line = nullptr;
    int on = 0;
    bool side = false;
    for (int i = 0; i < int(items_.size()); ++i) {
        const PageItem& x = items_[i];
        if (x.isSection()) {
            QWidget* box;
            if (x.color >= 0) box = sectionBox(x.color, &to);
            else { box = new QWidget; to = new QVBoxLayout(box); to->setContentsMargins(0, 8, 0, 0); }
            to->setSpacing(arranger_ ? 6 : 12);
            v->addWidget(box);
            auto* c = new QFrame;
            auto* cv = new QVBoxLayout(c);
            cv->setContentsMargins(0, 0, 0, 0);
            cv->setSpacing(4);
            const QString title = x.title.empty() ? arranger_ ? tr("Section without a title") : QString() : qs(x.title);
            if (!title.isEmpty()) cv->addWidget(words(title, x.title.empty() ? "muted" : "formSectionTitle"));
            if (!x.text.empty()) cv->addWidget(words(qs(x.text), "muted"));
            if (arranger_) {
                c->setObjectName("formCard");
                c->setProperty("picked", i == picked_);
                cv->setContentsMargins(10, 8, 10, 8);
                if (x.when.filters()) cv->addWidget(words(tr("Shows only for some rows"), "formBadge"));
                arranger_->card(c, i);
                c->setAccessibleName(title);
            }
            to->addWidget(c);
            blocks_.push_back({i, c, box});
            line = nullptr;
            side = x.side;
            continue;
        }
        if (x.type != PageItem::Field) continue;
        if (!line || !x.beside || on >= across_) {
            line = new QWidget;
            auto* row = new QHBoxLayout(line);
            row->setContentsMargins(0, 0, 0, 0);
            row->setSpacing(arranger_ ? 6 : 18);
            to->addWidget(line);
            on = 0;
        }
        ++on;
        auto* c = field(x.col, i, false, side);
        static_cast<QHBoxLayout*>(line->layout())->addWidget(c, kBesideStretch[std::clamp(x.size, 0, 2)]);
        blocks_.push_back({i, c, line});
    }
    v->addStretch(1);
    showShown();
}

QWidget* RecordView::reader(Field& f) {
    const int col = f.col;
    const ColumnType t = f.type;
    if (t.picks() || t.kind == Kind::Link) {
        ColumnType o = choicesOf(*wb_, t, trim(wb_->display(sheet_, row_, col)), sheet_, row_);
        auto* b = new PickBox(o, {}, tr("Empty"));
        b->setObjectName(QString("read%1").arg(col));
        b->plain = true;
        b->setFocusPolicy(Qt::NoFocus);
        b->setAttribute(Qt::WA_TransparentForMouseEvents);
        f.load = [this, b, col] { b->setValue(trim(wb_->display(sheet_, row_, col))); };
        return b;
    }
    auto* l = new QLabel;
    l->setObjectName(QString("read%1").arg(col));
    l->setWordWrap(true);
    l->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::LinksAccessibleByMouse | Qt::LinksAccessibleByKeyboard);
    connect(l, &QLabel::linkActivated, l, openAddress);
    f.load = [this, l, col, t] {
        const Cell& x = wb_->sheet(sheet_)->at(row_, col);
        bool red = false;
        const std::string s = wb_->reveal(sheet_, row_, col, &red);
        const std::string link = linkOf(t.kind, s);
        const bool empty = trim(s).empty() && t.kind != Kind::Checkbox;
        if (x.rich) {
            QTextDocument d;
            d.setDefaultFont(font());
            fromRich(&d, *x.rich);
            l->setTextFormat(Qt::RichText);
            l->setText(d.toHtml());
        } else if (!link.empty() && t.kind != Kind::Phone) {
            l->setTextFormat(Qt::RichText);
            l->setText("<a href=\"" + qs(link).toHtmlEscaped() + "\">" + qs(s).toHtmlEscaped() + "</a>");
        } else {
            l->setTextFormat(Qt::PlainText);
            l->setText(empty ? tr("Empty") : t.kind == Kind::Checkbox && (x.value.isBool() || x.value.isBlank()) ? (x.value.isBool() && x.value.boolean() ? tr("Yes") : tr("No")) : qs(s));
        }
        l->setStyleSheet(empty ? "color: " + Theme::current().mute.name() : red ? "color: " + Theme::current().neg.name() : QString());
    };
    return l;
}
QWidget* RecordView::editor(Field& f, bool heading) {
    const int col = f.col;
    const ColumnType t = f.type;
    const QString title = f.title.empty() ? tr("Column %1").arg(qs(colName(col))) : qs(f.title);
    auto named = [&](QWidget* w) { w->setObjectName(QString("field%1").arg(col)); w->setAccessibleName(title); w->setAccessibleDescription(qs(f.about)); return w; };
    if (t.kind == Kind::Checkbox) {
        auto* b = new QCheckBox(tr("Yes"));
        f.load = [this, b, col] { const Value& v = wb_->valueAt(sheet_, row_, col); const QSignalBlocker q(b); b->setChecked(v.isBool() && v.boolean()); };
        connect(b, &QCheckBox::toggled, this, [this, col](bool y) { put(col, {y ? "TRUE" : "FALSE", {}}); });
        return named(b);
    }
    if (t.picks() || t.kind == Kind::Link) {
        auto* b = new PickBox(choicesOf(*wb_, t, {}, sheet_, row_), {}, t.kind == Kind::MultiSelect || t.many ? tr("Choose any") : tr("Choose one"));
        f.load = [this, b, col, t] { const std::string now = trim(wb_->display(sheet_, row_, col)); b->type = choicesOf(*wb_, t, now, sheet_, row_); b->setValue(now); };
        connect(b, &QAbstractButton::clicked, this, [this, b, col] { openList(b, col); });
        return named(b);
    }
    if (t.kind == Kind::LongText) {
        auto* all = new QWidget;
        auto* v = new QVBoxLayout(all);
        v->setContentsMargins(0, 0, 0, 0);
        v->setSpacing(3);
        auto* e = richBox({}, {}, font(), 130);
        v->addWidget(richTools(e));
        v->addWidget(named(e));
        e->installEventFilter(this);
        f.load = [this, e, col] {
            if (e->document()->isModified()) return;
            const Cell& x = wb_->sheet(sheet_)->at(row_, col);
            const std::string plain = x.value.isBlank() ? std::string() : wb_->display(sheet_, row_, col);
            if (plainOf(e->document()) == plain && toRich(e->document()) == (x.rich ? *x.rich : std::string())) return;  // the cursor stays
            if (x.rich) fromRich(e->document(), *x.rich); else e->setPlainText(qs(plain));
            e->document()->clearUndoRedoStacks();
            e->document()->setModified(false);
        };
        const QPointer<RichEdit> at = e;
        f.give = [this, at, col] {
            if (!at || !at->document()->isModified()) return;
            at->document()->setModified(false);
            put(col, {plainOf(at->document()), toRich(at->document())});
        };
        connect(e, &RichEdit::done, this, [e] { e->clearFocus(); });
        return all;
    }
    auto* e = new FieldLine;
    named(e);
    if (heading) { e->setObjectName("recordTitle"); e->setPlaceholderText(tr("No name")); }
    const QPointer<FieldLine> at = e;
    e->typed = [this, col] { return wb_ ? qs(wb_->editable(sheet_, row_, col)) : QString(); };
    e->shown = [this, col] { return wb_ ? qs(wb_->reveal(sheet_, row_, col)) : QString(); };
    f.give = e->give = [this, at, col] {
        if (!wb_ || !at || !at->isModified()) return;
        at->setModified(false);
        if (at->text() != at->typed()) put(col, {ss(at->text()), {}});
    };
    connect(e, &QLineEdit::returnPressed, this, [at] { at->give(); if (at) { at->setText(at->typed()); at->selectAll(); } });
    f.load = [this, at] { if (at) at->load(); };
    if (t.kind == Kind::Encrypted) {
        auto* all = new QWidget;
        auto* row = new QHBoxLayout(all);
        row->setContentsMargins(0, 0, 0, 0);
        row->setSpacing(4);
        row->addWidget(e, 1);
        auto* b = small("klock", tr("Enter the password to read and change this"));
        b->setObjectName(QString("unlock%1").arg(col));
        connect(b, &QToolButton::clicked, this, [this] { askPassword(window(), wb_); }, Qt::QueuedConnection);
        f.load = [this, at, b, col] { if (!at || !wb_) return; const bool open = wb_->canOpen(sheet_, col); if (!open) at->setModified(false); at->setReadOnly(!open); b->setVisible(!open); at->load(); };
        row->addWidget(b);
        return all;
    }
    const bool opens = t.kind == Kind::Email || t.kind == Kind::Url;
    if (heading || (t.kind != Kind::Date && !opens)) return e;
    auto* all = new QWidget;
    auto* row = new QHBoxLayout(all);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(4);
    row->addWidget(e, 1);
    if (opens) {
        auto* b = small("open", t.kind == Kind::Email ? tr("Write an email") : tr("Open this address"));
        b->setObjectName(QString("open%1").arg(col));
        connect(b, &QToolButton::clicked, this, [e] { openAddress(e->text()); });
        f.load = [at, b, k = t.kind] { if (!at) return; at->load(); b->setEnabled(!linkOf(k, ss(at->text())).empty()); };
        row->addWidget(b);
        return all;
    }
    auto* b = small("kdate", tr("Choose a date"));
    b->setObjectName(QString("days%1").arg(col));
    connect(b, &QToolButton::clicked, this, [this, at, t, col] {
        const Value v = wb_->valueAt(sheet_, row_, col);
        auto* p = new DatePopup(window(), t, v, wb_->inputText(sheet_, row_, col));
        p->chosen = [this, t, col](const Value& v) { put(col, {v.isNumber() ? editText(v, t.format) : valueToText(v), {}}); };
        p->where = [at] { return at ? QRect(at->mapTo(at->window(), QPoint()), at->size()) : QRect(); };
        connect(p, &CellPopup::moveOn, this, [p](int, int) { p->finish(); });
        p->openAt(p->where());
    });
    row->addWidget(b);
    return all;
}
void RecordView::openList(PickBox* box, int col) {
    const ColumnType t = formType(*wb_, sheet_, col);
    const Sheet* to = t.kind == Kind::Link ? wb_->sheet(t.target) : nullptr;
    if (t.kind == Kind::Link && !to) return;
    const std::string now = trim(wb_->display(sheet_, row_, col));
    auto* p = new SelectPopup(window(), choicesOf(*wb_, t, now, sheet_, row_), now, {}, to ? qs(to->name) : QString(), !to);
    if (to) p->hides([all = wb_->names(t.target), own = t.target == sheet_ ? row_ : -1](const std::string& n) { const auto i = all->at.find(cells::lower(n)); return i != all->at.end() && i->second != own; });
    const QPointer<PickBox> at = box;
    p->chosen = [this, p, col, target = t.target](const std::string& s) {
        const auto added = p->added;
        change_([&] {
            for (auto& n : added) wb_->addRow(target, n);
            setField(*wb_, sheet_, row_, col, {s, {}});
        });
        if (!added.empty()) emit message(added.size() == 1 ? tr("Added %1 to %2").arg(qs(added[0]), qs(wb_->sheetName(target))) : tr("Added %1 rows to %2").arg(added.size()).arg(qs(wb_->sheetName(target))));
    };
    int row = -1;
    if (to) for (auto& l : wb_->linkParts(t, now)) if (row < 0) row = l.row;
    p->editOptions = [this, target = t.target, row] { emit rowWanted(target, row); };
    p->where = [at] { return at ? QRect(at->mapTo(at->window(), QPoint()), at->size()) : QRect(); };
    connect(p, &CellPopup::closed, this, [at] { if (at && at->isVisible()) at->setFocus(); });
    connect(p, &CellPopup::moveOn, this, [this, p](int, int right) { p->finish(); if (right < 0) focusPreviousChild(); else focusNextChild(); });
    p->openAt(p->where());
}
bool RecordView::eventFilter(QObject* o, QEvent* e) {
    if (e->type() == QEvent::FocusOut && static_cast<QFocusEvent*>(e)->reason() != Qt::PopupFocusReason)
        for (auto& f : fields_) if (f.type.kind == Kind::LongText && f.give && o->objectName() == QString("field%1").arg(f.col)) { const auto give = f.give; give(); break; }
    return QWidget::eventFilter(o, e);
}
