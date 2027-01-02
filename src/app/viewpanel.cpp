#include "viewpanel.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QCompleter>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPushButton>
#include <QScrollArea>
#include <QTimer>
#include <QToolButton>
#include <QWidgetAction>
#include <algorithm>

#include "theme.h"

using namespace cells;

namespace {
struct OpName { Match op; const char* text; };
const std::vector<OpName>& opsFor(ColumnKind k) {
    static const std::vector<OpName> text = {{Match::Contains, QT_TRANSLATE_NOOP("ViewPanel", "contains")}, {Match::NotContains, QT_TRANSLATE_NOOP("ViewPanel", "does not contain")}, {Match::Is, QT_TRANSLATE_NOOP("ViewPanel", "is")},
        {Match::IsNot, QT_TRANSLATE_NOOP("ViewPanel", "is not")}, {Match::AnyOf, QT_TRANSLATE_NOOP("ViewPanel", "is any of")}, {Match::NoneOf, QT_TRANSLATE_NOOP("ViewPanel", "is none of")},
        {Match::Empty, QT_TRANSLATE_NOOP("ViewPanel", "is empty")}, {Match::NotEmpty, QT_TRANSLATE_NOOP("ViewPanel", "is not empty")}};
    static const std::vector<OpName> number = {{Match::Is, "="}, {Match::IsNot, "≠"}, {Match::Greater, ">"}, {Match::Less, "<"}, {Match::AtLeast, "≥"}, {Match::AtMost, "≤"}, {Match::AnyOf, "is any of"}, {Match::NoneOf, "is none of"},
        {Match::Empty, "is empty"}, {Match::NotEmpty, "is not empty"}};
    static const std::vector<OpName> date = {{Match::Is, "is"}, {Match::Within, QT_TRANSLATE_NOOP("ViewPanel", "is within")}, {Match::Less, QT_TRANSLATE_NOOP("ViewPanel", "is before")}, {Match::Greater, QT_TRANSLATE_NOOP("ViewPanel", "is after")},
        {Match::AtMost, QT_TRANSLATE_NOOP("ViewPanel", "is on or before")}, {Match::AtLeast, QT_TRANSLATE_NOOP("ViewPanel", "is on or after")}, {Match::IsNot, "is not"}, {Match::Empty, "is empty"}, {Match::NotEmpty, "is not empty"}};
    static const std::vector<OpName> yes = {{Match::Is, "is"}, {Match::Empty, "is empty"}, {Match::NotEmpty, "is not empty"}};
    return k == ColumnKind::Number ? number : k == ColumnKind::Date ? date : k == ColumnKind::Bool ? yes : text;
}
// Nothing in an encrypted column can be compared, and a value to compare with would be readable in the file
static const std::vector<OpName>& opsAt(const Workbook& wb, int sheet, int col) {
    static const std::vector<OpName> sealed = {{Match::NotEmpty, QT_TRANSLATE_NOOP("ViewPanel", "is not empty")}, {Match::Empty, QT_TRANSLATE_NOOP("ViewPanel", "is empty")}};
    const auto* t = wb.lookType(sheet, col);
    return t && t->kind == Kind::Encrypted ? sealed : opsFor(columnKind(wb, sheet, col));
}
QString opText(Match m, ColumnKind k) {
    for (auto kind : {k, ColumnKind::Date, ColumnKind::Number, ColumnKind::Text}) for (auto& o : opsFor(kind)) if (o.op == m) return QCoreApplication::translate("ViewPanel", o.text);
    return {};
}
void clearLayout(QLayout* l) {
    while (auto* i = l->takeAt(0)) { if (auto* w = i->widget()) { w->hide(); w->deleteLater(); } if (i->layout()) clearLayout(i->layout()); delete i; }
}
}  // namespace

ViewPanel::ViewPanel(QWidget* parent) : QFrame(parent) {
    setObjectName("viewPanel");
    setAttribute(Qt::WA_StyledBackground);
    setFocusPolicy(Qt::ClickFocus);
    outer_ = new QVBoxLayout(this);
    outer_->setContentsMargins(14, 12, 14, 12);
    outer_->setSpacing(8);
    typing_ = new QTimer(this);
    typing_->setSingleShot(true);
    typing_->setInterval(350);
    connect(typing_, &QTimer::timeout, this, [this] { apply(false); });
    hide();
}
void ViewPanel::open(Workbook* wb, int sheet, Mode mode, QWidget* button, int col) {
    if (isVisible()) flush();
    wb_ = wb;
    sheet_ = sheet;
    mode_ = mode;
    button_ = button;
    col_ = col;
    const Sheet* s = wb->sheet(sheet);
    if (!s) return;
    view_ = now();
    setAccessibleName(mode == Filter ? tr("Filter") : mode == Group ? tr("Group") : tr("Sort"));
    rebuild();
    show();
    raise();
    place();
    qApp->installEventFilter(this);
    setFocus();
}
View ViewPanel::now() const { return source ? source() : wb_->sheet(sheet_)->view; }
void ViewPanel::shut() {
    if (isHidden()) return;
    flush();
    qApp->removeEventFilter(this);
    hide();
    emit closed();
}
void ViewPanel::flush() { if (typing_->isActive()) { typing_->stop(); apply(false); } }
void ViewPanel::sync() {
    if (isHidden() || !wb_) return;
    const Sheet* s = wb_->sheet(sheet_);
    if (!s) { qApp->removeEventFilter(this); typing_->stop(); hide(); return; }
    if (typing_->isActive()) return;
    if (now() == view_ && columns_ == columnsInUse(*wb_, sheet_)) return;
    view_ = now();
    later([this] { rebuild(); });
}
void ViewPanel::later(const std::function<void()>& fn) { QTimer::singleShot(0, this, [this, fn] { if (!isHidden()) fn(); }); }
void ViewPanel::apply(bool remake) {
    typing_->stop();
    const View v = view_;  // the window calls sync(), which reads it back
    emit viewChanged(v);
    if (wb_ && wb_->sheet(sheet_)) view_ = now();
    if (remake) later([this] { rebuild(); });  // not while one of the controls is still busy
}
bool ViewPanel::eventFilter(QObject* o, QEvent* e) {
    if (e->type() == QEvent::MouseButtonPress && isVisible()) {
        auto* w = qobject_cast<QWidget*>(o);
        // Lists that belong to a control here are windows of their own
        if (w && w->window() == window() && w != this && !isAncestorOf(w) && w != button_) shut();
    }
    if (o == parentWidget() && e->type() == QEvent::Resize) place();
    return QFrame::eventFilter(o, e);
}
void ViewPanel::keyPressEvent(QKeyEvent* e) {
    if (e->key() == Qt::Key_Escape) { shut(); return; }
    // Keys pressed here never reach the cells
    QFrame::keyPressEvent(e);
    e->accept();
}
void ViewPanel::place() {
    if (!button_) return;
    QWidget* p = parentWidget();
    const QPoint at = button_->mapTo(p, QPoint(button_->width(), button_->height() + 3));
    const int w = std::min(mode_ == Filter ? 700 : 480, p->width() - 16);
    setFixedWidth(w);
    layout()->activate();
    const int h = std::min(sizeHint().height(), p->height() - at.y() - 8);
    setGeometry(std::clamp(at.x() - w, 8, std::max(8, p->width() - w - 8)), at.y(), w, h);
}

// ---- columns ----

QString ViewPanel::columnName(int c) const {
    const QString letter = qs(colName(c));
    const std::string t = columnTitle(*wb_, sheet_, c);
    if (t.empty()) return tr("Column %1").arg(letter);
    for (int k = 0; k < columns_; ++k) if (k != c && cells::lower(columnTitle(*wb_, sheet_, k)) == cells::lower(t)) return QString("%1  (%2)").arg(qs(t), letter);
    return qs(t);
}
int ViewPanel::firstColumn() const { return !only.empty() ? only.back() : col_ < columns_ ? col_ : 0; }
QWidget* ViewPanel::columnBox(int col, const QString& name, const std::function<void(int)>& fn) {
    auto* b = new QComboBox;
    b->setObjectName(name);
    b->setAccessibleName(tr("Column"));
    b->setMaxVisibleItems(16);
    b->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    b->setMinimumContentsLength(12);
    for (int c = 0; c < std::max(columns_, col + 1); ++c) if (only.empty() || c == col || std::find(only.begin(), only.end(), c) != only.end()) b->addItem(columnName(c), c);
    b->setCurrentIndex(b->findData(col));
    connect(b, &QComboBox::activated, this, [this, b, name, fn](int i) { focus_ = name; fn(b->itemData(i).toInt()); });
    return b;
}
void ViewPanel::addCondition(int set) {
    flush();
    auto& l = list(set);
    const int c = l.empty() ? firstColumn() : l.back().col;
    l.push_back({c, opsAt(*wb_, sheet_, c).front().op, {}});
    focus_ = QString("value%1.%2").arg(set).arg(l.size() - 1);
    apply(true);
}
void ViewPanel::addGroup(int c) {
    if (view_.groupBy.size() >= kMaxGroupBy) return;
    view_.groupBy.push_back({c, false});
    focus_ = QString("group%1").arg(view_.groupBy.size() - 1);
    apply(true);
}

void ViewPanel::addSort(int c) {
    const auto& l = view_.sortBy;
    if (l.size() >= kMaxSortBy || std::any_of(l.begin(), l.end(), [c](auto& s) { return s.col == c; })) return;
    view_.sortBy.push_back({c, false});
    focus_ = QString("sort%1").arg(l.size() - 1);
    apply(true);
}
QWidget* ViewPanel::orderBox(int col, bool descending, const QString& name, const std::function<void(bool)>& fn) {
    auto* o = new QComboBox;
    o->setObjectName(name);
    o->setAccessibleName(tr("Order"));
    const ColumnKind k = columnKind(*wb_, sheet_, col);
    if (k == ColumnKind::Number) o->addItems({tr("Smallest first"), tr("Largest first")});
    else if (k == ColumnKind::Date) o->addItems({tr("Oldest first"), tr("Newest first")});
    else if (const auto* t = wb_->lookType(sheet_, col); t && t->picks()) o->addItems({tr("First option first"), tr("Last option first")});
    else if (k == ColumnKind::Bool) o->addItems({tr("Unchecked first"), tr("Checked first")});
    else o->addItems({tr("A to Z"), tr("Z to A")});
    o->setCurrentIndex(descending);
    o->setFixedWidth(134);
    connect(o, &QComboBox::activated, this, [fn](int d) { fn(d == 1); });
    return o;
}
QWidget* ViewPanel::columnList(const QString& name, const QString& what, const std::function<void(int)>& fn) {
    auto* l = new QListWidget;
    l->setObjectName(name);
    l->setAccessibleName(what);
    for (int c = 0; c < columns_; ++c) l->addItem(columnName(c));
    l->setFixedHeight(std::clamp(columns_ * 29 + 4, 40, 320));
    connect(l, &QListWidget::itemClicked, this, [l, fn](QListWidgetItem* i) { fn(l->row(i)); });
    connect(l, &QListWidget::itemActivated, this, [l, fn](QListWidgetItem* i) { fn(l->row(i)); });
    return l;
}

// ---- the rows of controls ----

void ViewPanel::addRow(QVBoxLayout* to, int set, int i) {
    const Condition c = list(set)[i];
    const QString id = QString("%1.%2").arg(set).arg(i);
    auto* row = new QHBoxLayout;
    row->setSpacing(6);
    // "Where", then "and" or "or", which is the same choice for all of them
    bool& all = set < 0 ? view_.all : view_.sets[set].all;
    if (i == 1) {
        auto* b = new QComboBox;
        b->setObjectName("join" + QString::number(set));
        b->setAccessibleName(tr("Match all or any"));
        b->addItems({tr("and"), tr("or")});
        b->setCurrentIndex(all ? 0 : 1);
        b->setFixedWidth(68);
        connect(b, &QComboBox::activated, this, [this, set](int k) { flush(); focus_ = "join" + QString::number(set); (set < 0 ? view_.all : view_.sets[set].all) = k == 0; apply(true); });
        row->addWidget(b);
    } else {
        auto* l = new QLabel(i ? (all ? tr("and") : tr("or")) : set < 0 ? tr("Where") : QString());
        l->setFixedWidth(68);
        l->setContentsMargins(9, 0, 0, 0);
        l->setObjectName("muted");
        row->addWidget(l);
    }
    const ColumnKind kind = columnKind(*wb_, sheet_, c.col);
    row->addWidget(columnBox(c.col, "column" + id, [=, this](int col) {
        flush();
        Condition& x = list(set)[i];
        if (x.col == col) return;
        const auto& ops = opsAt(*wb_, sheet_, col);
        x.col = col;
        x.value.clear();
        if (std::none_of(ops.begin(), ops.end(), [&](auto& o) { return o.op == x.op; })) x.op = ops.front().op;
        apply(true);
    }), 5);
    auto* op = new QComboBox;
    op->setObjectName("op" + id);
    op->setAccessibleName(tr("How to compare"));
    for (auto& o : opsAt(*wb_, sheet_, c.col)) op->addItem(QCoreApplication::translate("ViewPanel", o.text), int(o.op));
    if (op->findData(int(c.op)) < 0) op->addItem(opText(c.op, kind), int(c.op));
    op->setCurrentIndex(op->findData(int(c.op)));
    op->setMaxVisibleItems(12);
    op->setFixedWidth(136);
    connect(op, &QComboBox::activated, this, [=, this](int k) {
        flush();
        Condition& x = list(set)[i];
        const Match was = x.op, now = Match(op->itemData(k).toInt());
        if (was == now) return;
        auto many = [](Match m) { return m == Match::AnyOf || m == Match::NoneOf; };
        if ((many(was) && !many(now) && x.value.find('\n') != std::string::npos) || (was == Match::Within) != (now == Match::Within)) x.value.clear();
        x.op = now;
        focus_ = "value" + id;
        apply(true);
    });
    row->addWidget(op);
    addValue(row, set, i, kind);
    auto* bin = new QToolButton;
    bin->setObjectName("remove" + id);
    bin->setIcon(icon("bin"));
    bin->setToolTip(tr("Remove this condition"));
    bin->setAccessibleName(bin->toolTip());
    connect(bin, &QToolButton::clicked, this, [=, this] {
        flush();
        auto& l = list(set);
        l.erase(l.begin() + i);
        if (set >= 0 && l.empty()) view_.sets.erase(view_.sets.begin() + set);
        apply(true);
    });
    row->addWidget(bin);
    to->addLayout(row);
}
void ViewPanel::addValue(QBoxLayout* to, int set, int i, ColumnKind kind) {
    const Condition c = list(set)[i];
    const QString id = QString("value%1.%2").arg(set).arg(i);
    auto put = [=, this](const QString& t) { list(set)[i].value = ss(t); };
    auto combo = [&](const QStringList& items, bool edit) {
        auto* b = new QComboBox;
        b->setObjectName(id);
        b->setAccessibleName(tr("Value"));
        b->setEditable(edit);
        b->setInsertPolicy(QComboBox::NoInsert);
        b->setMinimumContentsLength(8);
        b->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        b->setMaxVisibleItems(14);
        b->addItems(items);
        b->setCurrentIndex(b->findText(qs(c.value), Qt::MatchFixedString));
        if (edit) {
            b->setEditText(qs(c.value));
            b->lineEdit()->setPlaceholderText(kind == ColumnKind::Date ? tr("Date, or choose") : tr("Value"));
            connect(b, &QComboBox::editTextChanged, this, [=, this](const QString& t) { put(t); typing_->start(); });
            connect(b->lineEdit(), &QLineEdit::editingFinished, this, &ViewPanel::flush);
        } else b->setPlaceholderText(tr("Choose"));
        connect(b, &QComboBox::activated, this, [=, this](int k) { put(b->itemText(k)); apply(false); });
        to->addWidget(b, 4);
    };
    if (!needsValue(c.op)) { to->addStretch(4); return; }
    if (c.op == Match::Within) return combo({"the past week", "the past month", "the past year", "the next week", "the next month", "the next year", "this week", "this month", "this year"}, false);
    if (c.op == Match::AnyOf || c.op == Match::NoneOf) {
        auto* b = new QPushButton;
        b->setObjectName(id);
        b->setAccessibleName(tr("Values"));
        b->setMinimumWidth(60);
        auto label = [this, b, set, i] {
            const QStringList l = qs(list(set)[i].value).split('\n', Qt::SkipEmptyParts);
            const QString t = l.isEmpty() ? tr("Choose...") : l.size() == 1 ? l[0] : tr("%1 chosen").arg(l.size());
            b->setText(b->fontMetrics().elidedText(t, Qt::ElideRight, 110).replace('&', "&&"));
            b->setToolTip(l.join(", ").toHtmlEscaped());
        };
        label();
        auto* m = new QMenu(b);
        auto* values = new QListWidget;
        values->setObjectName("choices");
        QStringList have = qs(c.value).split('\n', Qt::SkipEmptyParts), shown;
        for (auto& v : columnChoices(*wb_, sheet_, c.col)) shown << qs(v);
        for (auto& h : have) if (!shown.contains(h, Qt::CaseInsensitive)) shown << h;
        for (auto& v : shown) {
            auto* it = new QListWidgetItem(v, values);
            it->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable | Qt::ItemIsSelectable);
            it->setCheckState(have.contains(v, Qt::CaseInsensitive) ? Qt::Checked : Qt::Unchecked);
        }
        values->setFixedSize(230, std::clamp(int(shown.size()) * 29 + 8, 60, 300));
        connect(values, &QListWidget::itemChanged, this, [=, this] {
            QStringList l;
            for (int k = 0; k < values->count(); ++k) if (values->item(k)->checkState() == Qt::Checked) l << values->item(k)->text();
            put(l.join('\n'));
            label();
            apply(false);
        });
        auto* a = new QWidgetAction(m);
        a->setDefaultWidget(values);
        m->addAction(a);
        b->setMenu(m);
        to->addWidget(b, 4);
        return;
    }
    if (kind == ColumnKind::Bool) return combo({"TRUE", "FALSE"}, false);
    if (const auto* t = wb_->lookType(sheet_, c.col); t && t->kind == Kind::Select && (c.op == Match::Is || c.op == Match::IsNot)) {
        QStringList l;
        for (auto& v : columnChoices(*wb_, sheet_, c.col)) l << qs(v);
        if (c.value.empty() || l.contains(qs(c.value), Qt::CaseInsensitive)) return combo(l, false);
    }
    if (kind == ColumnKind::Date) return combo({"today", "yesterday", "tomorrow", "one week ago", "one week from now", "one month ago", "one month from now"}, true);
    auto* e = new QLineEdit(qs(c.value));
    e->setObjectName(id);
    e->setAccessibleName(tr("Value"));
    e->setPlaceholderText(tr("Value"));
    e->setMinimumWidth(60);
    if (kind == ColumnKind::Text && (c.op == Match::Is || c.op == Match::IsNot)) {
        QStringList l;
        for (auto& v : columnChoices(*wb_, sheet_, c.col)) l << qs(v);
        auto* k = new QCompleter(l, e);
        k->setCaseSensitivity(Qt::CaseInsensitive);
        k->setFilterMode(Qt::MatchContains);
        e->setCompleter(k);
    }
    connect(e, &QLineEdit::textChanged, this, [=, this](const QString& t) { put(t); typing_->start(); });
    connect(e, &QLineEdit::editingFinished, this, &ViewPanel::flush);
    to->addWidget(e, 4);
}
void ViewPanel::rebuild() {
    if (!wb_ || !wb_->sheet(sheet_)) return;
    typing_->stop();
    columns_ = std::min(columnsInUse(*wb_, sheet_), 1000);
    clearLayout(outer_);
    auto* all = new QWidget;  // put together out of sight, so that its size is known when it shows
    auto* in = new QVBoxLayout(all);
    in->setContentsMargins(0, 0, 0, 0);
    in->setSpacing(8);
    body_ = new QWidget;
    auto* v = new QVBoxLayout(body_);
    v->setContentsMargins(0, 0, 1, 1);
    v->setSpacing(7);
    auto note = [&](const QString& t) { auto* l = new QLabel(t); l->setObjectName("muted"); l->setWordWrap(true); return l; };
    auto press = [&](const QString& t, const QString& name, std::function<void()> fn) {
        auto* b = new QPushButton(t);
        b->setObjectName(name);
        b->setAutoDefault(false);
        connect(b, &QPushButton::clicked, this, [fn] { fn(); });
        return b;
    };
    auto* foot = new QHBoxLayout;
    foot->setSpacing(6);
    if (!columns_) v->addWidget(note(tr("This sheet is empty. Type something in it first.")));
    else if (mode_ == Filter) {
        if (view_.conditions.empty() && view_.sets.empty()) v->addWidget(note(!about.isEmpty() ? about : tr("Show only the rows that match your conditions. The other rows are hidden, not deleted.")));
        for (int i = 0; i < int(view_.conditions.size()); ++i) addRow(v, -1, i);
        for (int k = 0; k < int(view_.sets.size()); ++k) {
            auto* line = new QHBoxLayout;
            line->setSpacing(6);
            const int before = int(view_.conditions.size()) + k;
            if (before == 1) {  // the first place where "and" or "or" can be chosen
                auto* b = new QComboBox;
                b->setObjectName("join-1");
                b->setAccessibleName(tr("Match all or any"));
                b->addItems({tr("and"), tr("or")});
                b->setCurrentIndex(view_.all ? 0 : 1);
                b->setFixedWidth(68);
                connect(b, &QComboBox::activated, this, [this](int j) { flush(); focus_ = "join-1"; view_.all = j == 0; apply(true); });
                line->addWidget(b, 0, Qt::AlignTop);
            } else {
                auto* l = new QLabel(before ? (view_.all ? tr("and") : tr("or")) : tr("Where"));
                l->setObjectName("muted");
                l->setFixedWidth(68);
                l->setContentsMargins(9, 9, 0, 0);
                line->addWidget(l, 0, Qt::AlignTop);
            }
            auto* box = new QFrame;
            box->setObjectName("conditionSet");
            auto* bv = new QVBoxLayout(box);
            bv->setContentsMargins(4, 8, 8, 8);
            bv->setSpacing(7);
            auto* what = note(view_.sets[k].all ? tr("All of these are true") : tr("Any of these are true"));
            what->setContentsMargins(9, 0, 0, 0);
            bv->addWidget(what);
            for (int i = 0; i < int(view_.sets[k].conditions.size()); ++i) addRow(bv, k, i);
            auto* br = new QHBoxLayout;
            br->setContentsMargins(5, 0, 0, 0);
            br->addWidget(press(tr("Add condition"), QString("addTo%1").arg(k), [this, k] { addCondition(k); }));
            br->addStretch();
            auto* bin = new QToolButton;
            bin->setObjectName(QString("removeSet%1").arg(k));
            bin->setIcon(icon("bin"));
            bin->setToolTip(tr("Remove this group of conditions"));
            bin->setAccessibleName(bin->toolTip());
            connect(bin, &QToolButton::clicked, this, [this, k] { flush(); view_.sets.erase(view_.sets.begin() + k); apply(true); });
            br->addWidget(bin);
            bv->addLayout(br);
            line->addWidget(box, 1);
            v->addLayout(line);
        }
        foot->addWidget(press(tr("Add condition"), "addCondition", [this] { addCondition(); }));
        foot->addWidget(press(tr("Add condition group"), "addSet", [this] { flush(); view_.sets.push_back({}); addCondition(int(view_.sets.size()) - 1); }));
        foot->addStretch();
        if (!view_.conditions.empty() || !view_.sets.empty()) foot->addWidget(press(tr("Clear"), "clear", [this] { typing_->stop(); view_.conditions.clear(); view_.sets.clear(); apply(true); }));
    } else if (mode_ == Sort && view_.sortBy.empty()) {
        v->addWidget(note(tr("Choose a column to sort by. The rows show in its order and keep to it when they change. Nothing in the sheet moves.")));
        v->addWidget(columnList("sortColumns", tr("Column to sort by"), [this](int c) { if (view_.sortBy.empty()) addSort(c); }));
    } else if (mode_ == Sort) {
        for (int i = 0; i < int(view_.sortBy.size()); ++i) {
            const SortBy s = view_.sortBy[i];
            auto* row = new QHBoxLayout;
            row->setSpacing(6);
            auto* t = new QLabel(i ? tr("then by") : tr("Sort by"));
            t->setObjectName("muted");
            t->setFixedWidth(64);
            row->addWidget(t);
            row->addWidget(columnBox(s.col, QString("sort%1").arg(i), [this, i](int c) { view_.sortBy[i].col = c; apply(true); }), 1);
            row->addWidget(orderBox(s.col, s.descending, QString("sortOrder%1").arg(i), [this, i](bool down) { view_.sortBy[i].descending = down; apply(false); }));
            auto tool = [&](const char* name, const QString& ic, const QString& tip, const std::function<void()>& fn) {
                auto* b = new QToolButton;
                b->setObjectName(QString(name) + QString::number(i));
                b->setIcon(icon(ic));
                b->setToolTip(tip);
                b->setAccessibleName(tip);
                connect(b, &QToolButton::clicked, this, fn);
                row->addWidget(b);
                return b;
            };
            if (view_.sortBy.size() > 1) tool("sortUp", "up", tr("Sort by this column earlier"), [this, i] { std::swap(view_.sortBy[i], view_.sortBy[i - 1]); focus_ = QString("sortUp%1").arg(i - 1); apply(true); })->setEnabled(i > 0);
            tool("removeSort", "bin", tr("Stop sorting by this column"), [this, i] { view_.sortBy.erase(view_.sortBy.begin() + i); apply(true); });
            v->addLayout(row);
        }
        if (!view_.groupBy.empty()) v->addWidget(note(tr("The rows are sorted inside each group. Group decides the order of the groups.")));
        if (view_.sortBy.size() < kMaxSortBy && int(view_.sortBy.size()) < columns_) foot->addWidget(press(tr("Add column"), "addSort", [this] {
            for (int k = 0; k < columns_; ++k) {  // the next column that isn't used yet
                const int c = (view_.sortBy.back().col + 1 + k) % columns_;
                if (std::none_of(view_.sortBy.begin(), view_.sortBy.end(), [c](auto& s) { return s.col == c; })) { addSort(c); return; }
            }
        }));
        foot->addStretch();
        foot->addWidget(press(tr("Clear"), "clear", [this] { view_.sortBy.clear(); apply(true); }));
    } else if (view_.groupBy.empty()) {
        v->addWidget(note(tr("Choose a column to group by. Rows with the same value go together, and nothing in the sheet moves.")));
        v->addWidget(columnList("groupColumns", tr("Column to group by"), [this](int c) { if (view_.groupBy.empty()) addGroup(c); }));
    } else {
        for (int i = 0; i < int(view_.groupBy.size()); ++i) {
            const GroupBy g = view_.groupBy[i];
            auto* row = new QHBoxLayout;
            row->setSpacing(6);
            auto* t = new QLabel(i ? tr("then by") : tr("Group by"));
            t->setObjectName("muted");
            t->setFixedWidth(64);
            row->addWidget(t);
            row->addWidget(columnBox(g.col, QString("group%1").arg(i), [this, i](int c) { view_.groupBy[i].col = c; apply(true); }), 1);
            row->addWidget(orderBox(g.col, g.descending, QString("order%1").arg(i), [this, i](bool down) { view_.groupBy[i].descending = down; apply(false); }));
            auto* bin = new QToolButton;
            bin->setObjectName(QString("removeGroup%1").arg(i));
            bin->setIcon(icon("bin"));
            bin->setToolTip(tr("Stop grouping by this column"));
            bin->setAccessibleName(bin->toolTip());
            connect(bin, &QToolButton::clicked, this, [this, i] { view_.groupBy.erase(view_.groupBy.begin() + i); apply(true); });
            row->addWidget(bin);
            v->addLayout(row);
        }
        auto* sums = new QCheckBox(tr("Summary row in each group"));
        sums->setObjectName("summaryRow");
        sums->setChecked(view_.summaryRow);
        connect(sums, &QCheckBox::toggled, this, [this](bool on) { view_.summaryRow = on; focus_ = "summaryRow"; apply(true); });
        v->addWidget(sums);
        if (view_.summaryRow) v->addWidget(note(tr("Click a column in a summary row to choose its sum, average, smallest, largest and more.")));
        if (view_.groupBy.size() < kMaxGroupBy && int(view_.groupBy.size()) < columns_) foot->addWidget(press(tr("Add column"), "addGroup", [this] {
            for (int k = 0; k < columns_; ++k) {  // the next column that isn't used yet
                const int c = (view_.groupBy.back().col + 1 + k) % columns_;
                if (std::none_of(view_.groupBy.begin(), view_.groupBy.end(), [c](auto& g) { return g.col == c; })) { addGroup(c); return; }
            }
        }));
        foot->addStretch();
        foot->addWidget(press(tr("Open all"), "openAll", [this] { emit groupsOpened(true); }));
        foot->addWidget(press(tr("Close all"), "closeAll", [this] { emit groupsOpened(false); }));
        foot->addWidget(press(tr("Clear"), "clear", [this] { view_.groupBy.clear(); apply(true); }));
    }
    auto* scroll = new QScrollArea;
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setWidget(body_);
    scroll->setSizeAdjustPolicy(QAbstractScrollArea::AdjustToContents);
    body_->setObjectName("viewBody");
    // Word wrap makes the height depend on the width
    const int inner = std::min(mode_ == Filter ? 700 : 480, parentWidget()->width() - 16) - 30;
    v->activate();
    const int need = std::max(v->hasHeightForWidth() ? v->totalHeightForWidth(inner) : 0, body_->sizeHint().height());
    scroll->setMinimumHeight(std::min(need, 120));
    scroll->setMaximumHeight(need);
    scroll->setFixedHeight(std::min(need, std::max(120, parentWidget()->height() - 260)));
    in->addWidget(scroll);
    in->addLayout(foot);
    outer_->addWidget(all);
    all->show();
    if (isVisible()) place();
    if (!focus_.isEmpty()) if (auto* w = findChild<QWidget*>(focus_)) { w->setFocus(); }
    focus_.clear();
}
