#include "viewpanel.h"

#include <QApplication>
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
    view_ = s->view;
    setAccessibleName(mode == Filter ? tr("Filter") : tr("Group"));
    rebuild();
    show();
    raise();
    place();
    qApp->installEventFilter(this);
    setFocus();
}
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
    if (s->view == view_ && columns_ == columnsInUse(*wb_, sheet_)) return;
    view_ = s->view;
    later([this] { rebuild(); });
}
void ViewPanel::later(const std::function<void()>& fn) { QTimer::singleShot(0, this, [this, fn] { if (!isHidden()) fn(); }); }
void ViewPanel::apply(bool remake) {
    typing_->stop();
    const View v = view_;  // the window calls sync(), which reads it back
    emit viewChanged(v);
    if (wb_) if (const Sheet* s = wb_->sheet(sheet_)) view_ = s->view;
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
    // Before the first rule, the row that will count as names already gives them
    const int header = view_.empty() ? guessHeader(*wb_, sheet_) : view_.header;
    const std::string t = columnTitle(*wb_, sheet_, c, header);
    return t.empty() ? tr("Column %1").arg(letter) : QString("%1  (%2)").arg(qs(t), letter);
}
int ViewPanel::firstColumn() const { return col_ < columns_ ? col_ : 0; }
QWidget* ViewPanel::columnBox(int col, const QString& name, const std::function<void(int)>& fn) {
    auto* b = new QComboBox;
    b->setObjectName(name);
    b->setAccessibleName(tr("Column"));
    b->setMaxVisibleItems(16);
    b->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    b->setMinimumContentsLength(12);
    for (int c = 0; c < std::max(columns_, col + 1); ++c) b->addItem(columnName(c), c);
    b->setCurrentIndex(col);
    connect(b, &QComboBox::activated, this, [this, name, fn](int i) { focus_ = name; fn(i); });
    return b;
}
void ViewPanel::start() { if (view_.empty()) view_.header = guessHeader(*wb_, sheet_); }
void ViewPanel::addCondition(int set) {
    flush();
    start();
    auto& l = list(set);
    const int c = l.empty() ? firstColumn() : l.back().col;
    l.push_back({c, opsFor(columnKind(*wb_, sheet_, c, view_.header)).front().op, {}});
    focus_ = QString("value%1.%2").arg(set).arg(l.size() - 1);
    apply(true);
}
void ViewPanel::addGroup(int c) {
    start();
    if (view_.groupBy.size() >= kMaxGroupBy) return;
    view_.groupBy.push_back({c, false});
    focus_ = QString("group%1").arg(view_.groupBy.size() - 1);
    apply(true);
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
    const ColumnKind kind = columnKind(*wb_, sheet_, c.col, view_.header);
    row->addWidget(columnBox(c.col, "column" + id, [=, this](int col) {
        flush();
        Condition& x = list(set)[i];
        if (x.col == col) return;
        const auto& ops = opsFor(columnKind(*wb_, sheet_, col, view_.header));
        x.col = col;
        x.value.clear();
        if (std::none_of(ops.begin(), ops.end(), [&](auto& o) { return o.op == x.op; })) x.op = ops.front().op;
        apply(true);
    }), 5);
    auto* op = new QComboBox;
    op->setObjectName("op" + id);
    op->setAccessibleName(tr("How to compare"));
    for (auto& o : opsFor(kind)) op->addItem(QCoreApplication::translate("ViewPanel", o.text), int(o.op));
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
        for (auto& v : columnChoices(*wb_, sheet_, c.col, view_.header)) shown << qs(v);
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
    if (const auto t = wb_->sheet(sheet_)->colType.find(c.col); t != wb_->sheet(sheet_)->colType.end() && t->second.kind == Kind::Select && (c.op == Match::Is || c.op == Match::IsNot)) {
        QStringList l;
        for (auto& v : columnChoices(*wb_, sheet_, c.col, view_.header)) l << qs(v);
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
        for (auto& v : columnChoices(*wb_, sheet_, c.col, view_.header)) l << qs(v);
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
        if (view_.conditions.empty() && view_.sets.empty()) v->addWidget(note(tr("Show only the rows that match your conditions. The other rows are hidden, not deleted.")));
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
        foot->addWidget(press(tr("Add condition group"), "addSet", [this] { flush(); start(); view_.sets.push_back({}); addCondition(int(view_.sets.size()) - 1); }));
        foot->addStretch();
        if (!view_.conditions.empty() || !view_.sets.empty()) foot->addWidget(press(tr("Clear"), "clear", [this] { typing_->stop(); view_.conditions.clear(); view_.sets.clear(); apply(true); }));
    } else if (view_.groupBy.empty()) {
        v->addWidget(note(tr("Choose a column to group by. Rows with the same value go together, and nothing in the sheet moves.")));
        auto* l = new QListWidget;
        l->setObjectName("groupColumns");
        l->setAccessibleName(tr("Column to group by"));
        for (int c = 0; c < columns_; ++c) l->addItem(columnName(c));
        l->setFixedHeight(std::clamp(columns_ * 29 + 4, 40, 320));
        connect(l, &QListWidget::itemClicked, this, [this, l](QListWidgetItem* i) { addGroup(l->row(i)); });
        connect(l, &QListWidget::itemActivated, this, [this, l](QListWidgetItem* i) { if (view_.groupBy.empty()) addGroup(l->row(i)); });
        v->addWidget(l);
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
            auto* o = new QComboBox;
            o->setObjectName(QString("order%1").arg(i));
            o->setAccessibleName(tr("Order"));
            const ColumnKind k = columnKind(*wb_, sheet_, g.col, view_.header);
            if (k == ColumnKind::Number) o->addItems({tr("Smallest first"), tr("Largest first")});
            else if (k == ColumnKind::Date) o->addItems({tr("Oldest first"), tr("Newest first")});
            else if (const auto t = wb_->sheet(sheet_)->colType.find(g.col); t != wb_->sheet(sheet_)->colType.end() && t->second.picks()) o->addItems({tr("First option first"), tr("Last option first")});
            else if (k == ColumnKind::Bool) o->addItems({tr("Unchecked first"), tr("Checked first")});
            else o->addItems({tr("A to Z"), tr("Z to A")});
            o->setCurrentIndex(g.descending);
            o->setFixedWidth(134);
            connect(o, &QComboBox::activated, this, [this, i](int d) { view_.groupBy[i].descending = d == 1; apply(false); });
            row->addWidget(o);
            auto* bin = new QToolButton;
            bin->setObjectName(QString("removeGroup%1").arg(i));
            bin->setIcon(icon("bin"));
            bin->setToolTip(tr("Stop grouping by this column"));
            bin->setAccessibleName(bin->toolTip());
            connect(bin, &QToolButton::clicked, this, [this, i] { view_.groupBy.erase(view_.groupBy.begin() + i); apply(true); });
            row->addWidget(bin);
            v->addLayout(row);
        }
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
    if (!view_.empty()) {
        auto* top = new QHBoxLayout;
        auto* l = new QLabel(tr("Rows at the top that always show, such as names"));
        l->setObjectName("muted");
        auto* n = new QComboBox;
        n->setObjectName("headerRows");
        n->setAccessibleName(l->text());
        const int frozen = wb_->sheet(sheet_)->freezeRows;  // these stay in view whatever happens
        const int have = std::max(view_.header, frozen);
        for (int k = frozen; k <= std::max(have, frozen + 10); ++k) n->addItem(QString::number(k), k);
        n->setCurrentIndex(n->findData(have));
        n->setFixedWidth(64);
        connect(n, &QComboBox::activated, this, [this, n](int k) { flush(); view_.header = n->itemData(k).toInt(); focus_ = "headerRows"; apply(true); });
        top->addWidget(l, 1);
        top->addWidget(n);
        in->addLayout(top);
    }
    outer_->addWidget(all);
    all->show();
    if (isVisible()) place();
    if (!focus_.isEmpty()) if (auto* w = findChild<QWidget*>(focus_)) { w->setFocus(); }
    focus_.clear();
}
