#include "reportview.h"

#include <QApplication>
#include <QButtonGroup>
#include <QDialogButtonBox>
#include <QDrag>
#include <QHeaderView>
#include <QInputDialog>
#include <QKeyEvent>
#include <QListWidget>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPointer>
#include <QRadioButton>
#include <QScrollArea>
#include <QStyle>
#include <QTimer>
#include <QToolButton>
#include <algorithm>
#include <cmath>

#include "arrange.h"
#include "celleditors.h"
#include "chartview.h"
#include "eval.h"
#include "format.h"
#include "interface.h"
#include "parts.h"

using namespace cells;

static const char* const kMime = "application/x-cells-field";

QString visualTitle(Visual v) {
    static const char* const t[kVisuals] = {QT_TRANSLATE_NOOP("QObject", "Table"), QT_TRANSLATE_NOOP("QObject", "Highlighted table"), QT_TRANSLATE_NOOP("QObject", "Heat map"), QT_TRANSLATE_NOOP("QObject", "Bars"), QT_TRANSLATE_NOOP("QObject", "Stacked bars"), QT_TRANSLATE_NOOP("QObject", "Bars beside each other"), QT_TRANSLATE_NOOP("QObject", "Lines"),
        QT_TRANSLATE_NOOP("QObject", "Areas"), QT_TRANSLATE_NOOP("QObject", "Pie"), QT_TRANSLATE_NOOP("QObject", "Scatter"), QT_TRANSLATE_NOOP("QObject", "Tree map"), QT_TRANSLATE_NOOP("QObject", "Bubbles"), QT_TRANSLATE_NOOP("QObject", "Histogram")};
    return QObject::tr(t[int(v)]);
}
QString visualIcon(Visual v) {
    static const char* const n[kVisuals] = {"vistable", "vishigh", "visheat", "chartbar", "visstack", "chartcolumn", "chartline", "chartarea", "chartpie", "chartscatter", "vistree", "visbubbles", "vishist"};
    return n[int(v)];
}
static QString visualNeeds(Visual v) {
    switch (v) {
        case Visual::Table: return QObject::tr("Needs any field");
        case Visual::Stacked: case Visual::Beside: return QObject::tr("Needs two fields to group by");
        case Visual::Lines: case Visual::Area: return QObject::tr("Needs dates, or a number in ranges");
        case Visual::Scatter: return QObject::tr("Needs two numbers");
        case Visual::Histogram: return QObject::tr("Needs a number");
        default: return QObject::tr("Needs a field to group by");
    }
}
QString shelfTitle(Shelf s, bool pie) {
    switch (s) {
        case Shelf::Across: return QObject::tr("Columns");
        case Shelf::Down: return QObject::tr("Rows");
        case Shelf::Color: return QObject::tr("Color");
        case Shelf::Size: return pie ? QObject::tr("Angle") : QObject::tr("Size");
        case Shelf::Label: return QObject::tr("Label");
        case Shelf::Detail: return QObject::tr("Detail");
        case Shelf::Tip: return QObject::tr("Tooltip");
        default: return QObject::tr("Filters");
    }
}
static QString shelfIcon(Shelf s) {
    switch (s) {
        case Shelf::Color: return "shelfcolor";
        case Shelf::Size: return "shelfsize";
        case Shelf::Label: return "ktext";
        case Shelf::Detail: return "shelfdetail";
        case Shelf::Tip: return "chat";
        case Shelf::Filters: return "filter";
        default: return {};
    }
}
static QString cut(const QString& t, const QFontMetrics& f, int w = 300) { return f.elidedText(QString(t).replace('\n', ' '), Qt::ElideRight, w).replace('&', "&&"); }

// ---- small parts ----

void FlowBox::add(QWidget* w) { w->setParent(this); items_.push_back(w); w->show(); updateGeometry(); lay(width(), true); }
void FlowBox::clear() { for (auto* w : items_) { w->hide(); w->deleteLater(); } items_.clear(); updateGeometry(); }
bool FlowBox::event(QEvent* e) {
    if (e->type() == QEvent::LayoutRequest || e->type() == QEvent::FontChange) { lay(width(), true); updateGeometry(); }
    return QWidget::event(e);
}
int FlowBox::lay(int width, bool put) const {
    const int gap = 5, least = fontMetrics().height() + 10;
    struct Line { size_t to; int tall; };
    std::vector<Line> lines;
    auto wide = [&](QWidget* w) { return column ? width : std::min(w->sizeHint().width(), width); };
    int x = 0, all = 0;
    for (size_t i = 0; i < items_.size(); ++i) {
        const int want = wide(items_[i]), tall = items_[i]->sizeHint().height();
        if (lines.empty() || (x && x + want > width)) { all += (lines.empty() ? 0 : gap + lines.back().tall); lines.push_back({i, 0}); x = 0; }
        x += want + gap;
        lines.back() = {i + 1, std::max(lines.back().tall, tall)};
    }
    if (!lines.empty()) all += lines.back().tall;
    all = std::max(all, least);
    if (!put) return all;
    int y = lines.size() == 1 && !column ? (std::max(height(), all) - lines[0].tall) / 2 : 0;
    size_t i = 0;
    for (auto& l : lines) {
        for (x = 0; i < l.to; ++i) { const QSize s(wide(items_[i]), items_[i]->sizeHint().height()); items_[i]->setGeometry(x, y + (l.tall - s.height()) / 2, s.width(), s.height()); x += s.width() + gap; }
        y += l.tall + gap;
    }
    return all;
}
PillChip::PillChip(const QString& text, const QString& i, bool m) : measure(m), icon_(i) {
    setText(text);
    setAccessibleName(text);
    setFocusPolicy(Qt::TabFocus);
    setCursor(Qt::PointingHandCursor);
    setMouseTracking(true);
}
QSize PillChip::sizeHint() const { const auto f = fontMetrics(); return {std::min(f.horizontalAdvance(text()), f.height() * 15) + (icon_.isEmpty() ? 0 : 20) + 30, f.height() + 10}; }
void PillChip::paintEvent(QPaintEvent*) {
    const Theme& th = Theme::current();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QColor ink = broken ? th.neg : measure ? th.green : th.acc;
    p.setPen(hasFocus() || underMouse() || broken ? QPen(ink, hasFocus() ? 2 : 1) : QPen(Qt::NoPen));
    p.setBrush(measure ? th.greenTint : th.tint);
    p.drawRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), 5, 5);
    int x = 9;
    if (!icon_.isEmpty()) { ::icon(icon_).paint(&p, QRect(x - 2, (height() - 15) / 2, 15, 15)); x += 18; }
    p.setPen(ink);
    p.drawText(QRect(x, 0, width() - x - 18, height()), Qt::AlignVCenter | Qt::AlignLeft | Qt::TextSingleLine, fontMetrics().elidedText(text(), Qt::ElideRight, width() - x - 18));
    p.setPen(QPen(ink, 1.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    const QPointF c(width() - 11, height() / 2.0);
    p.drawPolyline(QPolygonF({c + QPointF(-3, -1.5), c + QPointF(0, 1.5), c + QPointF(3, -1.5)}));
}
void PillChip::mouseMoveEvent(QMouseEvent* e) {
    if ((e->buttons() & Qt::LeftButton) && isDown() && (e->pos() - from_).manhattanLength() >= QApplication::startDragDistance()) { setDown(false); emit dragWanted(); return; }
    if (!(e->buttons() & Qt::LeftButton)) QAbstractButton::mouseMoveEvent(e);
}
void PillChip::keyPressEvent(QKeyEvent* e) {
    if (e->key() == Qt::Key_Delete || e->key() == Qt::Key_Backspace) { emit removeWanted(); return; }
    if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) { click(); return; }
    QAbstractButton::keyPressEvent(e);
}

// ---- a calculated field ----

CalcDialog::CalcDialog(QWidget* parent, const Workbook& wb, const CalcField& f) : QDialog(parent), wb_(wb), field_(f) {
    setObjectName("calcDialog");
    setWindowTitle(f.id ? tr("Calculated field") : tr("New calculated field"));
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(18, 16, 18, 16);
    v->setSpacing(7);
    v->addWidget(words(tr("Name"), "muted"));
    name_ = new QLineEdit(qs(f.name));
    name_->setObjectName("calcName");
    name_->setAccessibleName(tr("Name"));
    name_->setMaxLength(200);
    name_->setPlaceholderText(tr("Such as Margin"));
    v->addWidget(name_);
    v->addWidget(words(tr("Formula. It works as in a cell, with fields in [brackets] in place of cells"), "muted"));
    formula_ = new QPlainTextEdit(qs(showFormula(wb, f.sheet, f.formula)));
    formula_->setObjectName("calcFormula");
    formula_->setAccessibleName(tr("Formula"));
    formula_->setPlaceholderText(tr("([Price] - [Cost]) * [Quantity]"));
    formula_->setTabChangesFocus(true);
    formula_->setMinimumHeight(fontMetrics().height() * 5);
    v->addWidget(formula_, 1);
    answer_ = words({}, "muted");
    answer_->setObjectName("calcAnswer");
    answer_->setMinimumHeight(fontMetrics().height() * 2 + 4);
    answer_->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    v->addWidget(answer_);
    auto* two = new QHBoxLayout;
    two->setSpacing(12);
    auto* a = new QVBoxLayout;
    a->addWidget(words(tr("Fields"), "formHead"));
    fields_ = new QListWidget;
    fields_->setObjectName("calcFields");
    fields_->setAccessibleName(tr("Fields"));
    fields_->setIconSize({15, 15});
    for (int c : reportColumns(wb, f.sheet)) { auto* i = new QListWidgetItem(icon(kindIcon(formType(wb, f.sheet, c).kind)), qs(fieldName(wb, f.sheet, c)), fields_); i->setToolTip(i->text().toHtmlEscaped()); }
    for (auto& o : wb.reports().fields) if (o.sheet == f.sheet && o.id != f.id) new QListWidgetItem(icon("fx"), qs(o.name), fields_);
    a->addWidget(fields_, 1);
    a->addWidget(words(tr("Double-click to put one in the formula"), "muted"));
    two->addLayout(a, 1);
    auto* b = new QVBoxLayout;
    b->addWidget(words(tr("Functions"), "formHead"));
    find_ = new QLineEdit;
    find_->setObjectName("calcFind");
    find_->setAccessibleName(tr("Find a function"));
    find_->setPlaceholderText(tr("Find a function"));
    find_->setClearButtonEnabled(true);
    b->addWidget(find_);
    functions_ = new QListWidget;
    functions_->setObjectName("calcFunctions");
    functions_->setAccessibleName(tr("Functions"));
    b->addWidget(functions_, 1);
    help_ = words({}, "muted");
    help_->setMinimumHeight(fontMetrics().height() * 3 + 6);
    help_->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    b->addWidget(help_);
    two->addLayout(b, 1);
    v->addLayout(two, 2);
    v->addWidget(words(tr("Show numbers as"), "muted"));
    format_ = new QComboBox;
    format_->setObjectName("calcFormat");
    format_->setAccessibleName(tr("Show numbers as"));
    const std::pair<QString, const char*> looks[] = {{tr("Automatic"), ""}, {"1,235", "#,##0"}, {"1,234.57", "#,##0.00"}, {"$1,235", "$#,##0"}, {"$1,234.57", "$#,##0.00"}, {"12%", "0%"}, {"12.3%", "0.0%"}, {"1/31/2027", "m/d/yyyy"}};
    for (auto& [t, n] : looks) format_->addItem(t, QString(n));
    if (format_->findData(qs(f.format)) < 0) format_->addItem(qs(f.format), qs(f.format));
    format_->setCurrentIndex(format_->findData(qs(f.format)));
    v->addWidget(format_);
    auto* box = new QDialogButtonBox;
    save_ = box->addButton(f.id ? tr("Save") : tr("Create"), QDialogButtonBox::AcceptRole);
    save_->setObjectName("calcSave");
    save_->setProperty("primary", true);
    box->addButton(QDialogButtonBox::Cancel);
    connect(box, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    v->addWidget(box);
    connect(name_, &QLineEdit::textChanged, this, &CalcDialog::check);
    connect(formula_, &QPlainTextEdit::textChanged, this, &CalcDialog::check);
    connect(format_, &QComboBox::activated, this, &CalcDialog::check);
    connect(find_, &QLineEdit::textChanged, this, &CalcDialog::listFunctions);
    connect(fields_, &QListWidget::itemActivated, this, [this](QListWidgetItem* i) { put("[" + i->text().replace("]", "]]") + "]", 0); });
    connect(functions_, &QListWidget::itemActivated, this, [this](QListWidgetItem* i) { const auto* f = findBuiltin(ss(i->text())); put(i->text() + "()", f && f->max == 0 ? 0 : 1); });
    connect(functions_, &QListWidget::currentItemChanged, this, [this](QListWidgetItem* i) {
        const auto* f = i ? findBuiltin(ss(i->text())) : nullptr;
        help_->setText(f ? QString("%1(%2)\n%3").arg(f->name, f->args, f->help) : QString());
    });
    listFunctions();
    check();
    for (auto* l : {fields_, functions_}) QTimer::singleShot(0, l, [l] { l->doItemsLayout(); });  // the rows were measured before they had their style
    resize(std::max(600, fontMetrics().height() * 36), std::max(560, fontMetrics().height() * 36));
    (f.id ? static_cast<QWidget*>(formula_) : name_)->setFocus();
}
void CalcDialog::put(const QString& t, int back) {
    QTextCursor c = formula_->textCursor();
    c.insertText(t);
    c.movePosition(QTextCursor::Left, QTextCursor::MoveAnchor, back);
    formula_->setTextCursor(c);
    formula_->setFocus();
}
void CalcDialog::listFunctions() {
    const QString want = find_->text().trimmed();
    functions_->clear();
    QStringList first, rest;
    for (auto& f : builtinFunctions()) {
        const QString n = f.name;
        if (want.isEmpty() || n.contains(want, Qt::CaseInsensitive)) (n.startsWith(want, Qt::CaseInsensitive) ? first : rest) << n;
        else if (QString(f.help).contains(want, Qt::CaseInsensitive)) rest << n;
    }
    first.sort();
    functions_->addItems(first + rest);
    functions_->setCurrentRow(0);
}
void CalcDialog::check() {
    field_.name = oneLine(ss(name_->text().trimmed()));
    field_.format = ss(format_->currentData().toString());
    std::string why;
    const std::string typed = ss(formula_->toPlainText().trimmed());
    bool ok = false, wrong = true;
    QString t;
    if (typed.empty()) { t = tr("Write a formula, such as SUM([%1]).").arg([&] { for (int c : reportColumns(wb_, field_.sheet)) if (isMeasure(wb_, field_.sheet, c)) return qs(fieldName(wb_, field_.sheet, c)); return tr("Price"); }()); wrong = false; }
    else {
        field_.formula = storeFormula(wb_, field_.sheet, typed, &why);
        const FieldInfo i = why.empty() ? fieldInfo(wb_, field_) : FieldInfo{why};
        if (!i.error.empty()) t = qs(i.error);
        else if (field_.name.empty()) { t = tr("Give it a name."); wrong = false; }
        else {
            bool taken = false;
            for (int k = 0; k < fields_->count(); ++k) taken = taken || !fields_->item(k)->text().compare(qs(field_.name), Qt::CaseInsensitive);
            if (taken) t = tr("There is a field with that name already.");
            else {
                ok = true;
                const QString s = qs(i.sample);
                t = i.total ? tr("A number for each mark, from all of its rows. For the whole sheet: %1").arg(s) : tr("An answer for each row. The first: %1").arg(s);
            }
        }
        if (ok) wrong = false;
    }
    answer_->setText(t);
    answer_->setStyleSheet(wrong ? QString("color: %1").arg(Theme::current().neg.name()) : QString());
    save_->setEnabled(ok);
}

// ---- a filter ----

BoardFilter::Use firstUse(const Workbook& wb, const BoardFilter& f) {
    for (auto& u : f.uses) if (usable(wb, u)) return u;
    return {};
}
FilterDialog::FilterDialog(QWidget* parent, const Workbook& wb, int sheet, const ReportFilter& f, bool people) : FilterDialog(parent, wb, sheet, f, people, nullptr) {}
FilterDialog::FilterDialog(QWidget* parent, const Workbook& wb, const BoardFilter& f) : FilterDialog(parent, wb, firstUse(wb, f).sheet, f.filter(firstUse(wb, f)), true, &f) {}
FilterDialog::FilterDialog(QWidget* parent, const Workbook& wb, int sheet, const ReportFilter& f, bool people, const BoardFilter* board) : QDialog(parent), wb_(wb), sheet_(sheet), had_(f) {
    setObjectName("filterDialog");
    setWindowTitle(tr("Filter by %1").arg(qs(board ? boardFilterName(wb, *board) : pillName(wb, sheet, f.field))));
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(18, 16, 18, 16);
    v->setSpacing(8);
    const ColumnKind k = pillKind(wb, sheet, f.field);
    const bool measured = k == ColumnKind::Number || k == ColumnKind::Date, total = f.field.total;
    const bool date = k == ColumnKind::Date && !total;
    if (!total && measured) {
        byLimits_ = new QRadioButton(date ? tr("From one day to another") : tr("From one number to another"));
        byLimits_->setObjectName("filterByLimits");
        byValues_ = new QRadioButton(tr("Choose from a list"));
        byValues_->setObjectName("filterByValues");
        v->addWidget(byLimits_);
        v->addWidget(byValues_);
        // Each sheet writes its days and numbers in its own way, so a list of them wouldn't fit all
        if (board) { byLimits_->hide(); byValues_->hide(); }
    }
    limits_ = new QWidget;
    auto* g = new QGridLayout(limits_);
    g->setContentsMargins(0, 4, 0, 4);
    least_ = new QLineEdit(qs(f.least));
    least_->setObjectName("filterLeast");
    most_ = new QLineEdit(qs(f.most));
    most_->setObjectName("filterMost");
    for (auto* e : {least_, most_}) { e->setPlaceholderText(date ? tr("Any day, or today, 30 days ago") : tr("Any number")); e->setMinimumWidth(fontMetrics().height() * 14); }
    least_->setAccessibleName(tr("From"));
    most_->setAccessibleName(tr("Up to"));
    if (total) g->addWidget(words(tr("Only marks where %1 is").arg(qs(pillName(wb, sheet, f.field)))), 0, 0, 1, 2);
    g->addWidget(words(tr("From"), "muted"), 1, 0);
    g->addWidget(words(tr("Up to"), "muted"), 1, 1);
    g->addWidget(least_, 2, 0);
    g->addWidget(most_, 2, 1);
    if (date) {
        auto* often = new Choice;
        often->setObjectName("filterOften");
        often->setAccessibleName(tr("Days that are used often"));
        often->setPlaceholderText(tr("Days that are used often"));
        struct Often { QString name; const char *from, *to; };
        for (auto& o : std::initializer_list<Often>{{tr("Today"), "today", "today"}, {tr("This week"), "this week", "this week"}, {tr("This month"), "this month", "this month"}, {tr("This quarter"), "this quarter", "this quarter"}, {tr("This year"), "this year", "this year"},
                {tr("Last week"), "last week", "last week"}, {tr("Last month"), "last month", "last month"}, {tr("Last quarter"), "last quarter", "last quarter"}, {tr("Last year"), "last year", "last year"},
                {tr("The past 30 days"), "30 days ago", "today"}, {tr("The past 90 days"), "90 days ago", "today"}, {tr("The next 30 days"), "today", "30 days from now"}, {tr("The next 90 days"), "today", "90 days from now"}, {tr("All days"), "", ""}})
            often->addItem(o.name, QStringList{o.from, o.to});
        often->setCurrentIndex(-1);
        for (int i = 0; i + 1 < often->count(); ++i) if (often->itemData(i).toStringList() == QStringList{qs(f.least), qs(f.most)}) often->setCurrentIndex(i);
        connect(often, &QComboBox::activated, this, [this, often](int i) { const QStringList l = often->itemData(i).toStringList(); least_->setText(l[0]); most_->setText(l[1]); });
        for (auto* e : {least_, most_}) connect(e, &QLineEdit::textEdited, often, [often] { often->setCurrentIndex(-1); });
        g->addWidget(often, 3, 0, 1, 2);
    }
    v->addWidget(limits_);
    values_ = new QWidget;
    auto* lv = new QVBoxLayout(values_);
    lv->setContentsMargins(0, 0, 0, 0);
    find_ = new QLineEdit;
    find_->setObjectName("filterFind");
    find_->setAccessibleName(tr("Find a value"));
    find_->setPlaceholderText(tr("Find a value"));
    find_->setClearButtonEnabled(true);
    list_ = new QListWidget;
    list_->setObjectName("filterValues");
    list_->setAccessibleName(tr("Values"));
    if (!total) {
        std::vector<std::string> all = board ? boardFilterValues(wb, *board) : pillValues(wb, sheet, f.field);
        for (auto& x : f.values) if (std::find(all.begin(), all.end(), x) == all.end()) all.push_back(x);  // no row has it now
        for (auto& x : all) {
            auto* i = new QListWidgetItem(x.empty() ? tr("(empty)") : qs(x), list_);
            i->setData(Qt::UserRole, qs(x));
            i->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable | Qt::ItemIsSelectable);
            i->setCheckState(f.values.empty() ? Qt::Checked : std::find(f.values.begin(), f.values.end(), x) != f.values.end() ? Qt::Checked : Qt::Unchecked);
        }
    }
    auto* both = new QHBoxLayout;
    auto tick = [this](bool on) { for (int i = 0; i < list_->count(); ++i) if (!list_->item(i)->isHidden()) list_->item(i)->setCheckState(on ? Qt::Checked : Qt::Unchecked); };
    auto press = [&](const QString& t, const char* n, bool on) { auto* b = new QPushButton(t); b->setObjectName(n); b->setAutoDefault(false); connect(b, &QPushButton::clicked, this, [tick, on] { tick(on); }); both->addWidget(b); };
    press(tr("Tick all"), "filterAll", true);
    press(tr("Tick none"), "filterNone", false);
    both->addStretch();
    exclude_ = new QCheckBox(tr("Leave out the ticked ones"));
    exclude_->setObjectName("filterExclude");
    exclude_->setChecked(f.exclude);
    lv->addWidget(find_);
    lv->addWidget(list_, 1);
    lv->addLayout(both);
    lv->addWidget(exclude_);
    v->addWidget(values_, 1);
    shown_ = new QCheckBox(tr("Show it on dashboards, so that people can change it"));
    shown_->setObjectName("filterShown");
    shown_->setChecked(f.shown);
    v->addWidget(shown_);
    shown_->setVisible(!people);
    bad_ = words({}, "formError");
    bad_->setObjectName("formError");
    v->addWidget(bad_);
    v->addStretch(0);
    auto* box = new QDialogButtonBox;
    ok_ = box->addButton(tr("Filter"), QDialogButtonBox::AcceptRole);
    ok_->setObjectName("filterSave");
    ok_->setProperty("primary", true);
    box->addButton(QDialogButtonBox::Cancel);
    connect(box, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    v->addWidget(box);
    connect(find_, &QLineEdit::textChanged, this, [this](const QString& t) { for (int i = 0; i < list_->count(); ++i) list_->item(i)->setHidden(!list_->item(i)->text().contains(t.trimmed(), Qt::CaseInsensitive)); });
    connect(list_, &QListWidget::itemChanged, this, &FilterDialog::check);
    connect(exclude_, &QCheckBox::toggled, this, &FilterDialog::check);
    for (auto* e : {least_, most_}) connect(e, &QLineEdit::textChanged, this, &FilterDialog::check);
    auto part = [this, total] {
        const bool l = total || (byLimits_ && byLimits_->isChecked());
        limits_->setVisible(l);
        values_->setVisible(!l);
        check();
    };
    if (byLimits_) {
        // A list of days or numbers is long, unless they go together
        const bool list = !board && (!f.values.empty() || (f.least.empty() && f.most.empty() && (f.field.ranges || (date && f.field.step != DateStep::Auto && f.field.step != DateStep::Day))));
        (list ? byValues_ : byLimits_)->setChecked(true);
        connect(byLimits_, &QRadioButton::toggled, this, part);
    }
    part();
    resize(std::max(420, fontMetrics().height() * 26), limits_->isHidden() ? std::max(440, fontMetrics().height() * 27) : sizeHint().height());
}
ReportFilter FilterDialog::filter() const {
    ReportFilter f = had_;
    f.shown = shown_->isChecked();
    f.values.clear();
    f.least.clear();
    f.most.clear();
    f.exclude = false;
    if (!limits_->isHidden()) { f.least = trim(ss(least_->text())); f.most = trim(ss(most_->text())); return f; }
    int n = 0;
    for (int i = 0; i < list_->count(); ++i) if (list_->item(i)->checkState() == Qt::Checked) { ++n; f.values.push_back(ss(list_->item(i)->data(Qt::UserRole).toString())); }
    if (exclude_->isChecked()) f.exclude = n > 0;
    else if (n == list_->count()) f.values.clear();  // all of them, also those that come later
    return f;
}
void FilterDialog::check() {
    if (!ok_) return;
    QString t;
    if (!limits_->isHidden()) t = qs(badLimit(wb_, sheet_, filter()));
    else {
        bool any = false, all = true;
        for (int i = 0; i < list_->count(); ++i) { const bool on = list_->item(i)->checkState() == Qt::Checked; any = any || on; all = all && on; }
        if (exclude_->isChecked() ? all && list_->count() : !any && list_->count()) t = tr("This leaves nothing to show.");
    }
    bad_->setText(t);
    bad_->setVisible(!t.isEmpty());
    ok_->setEnabled(t.isEmpty());
}

// ---- the page ----

static QToolButton* tool(const char* name, const char* ic, const QString& text, bool worded, const QString& tip = {}) {
    auto* b = new QToolButton;
    b->setObjectName(name);
    if (*ic) b->setIcon(icon(ic));
    b->setText(text);
    b->setAccessibleName(text);
    b->setToolTip(tip.isEmpty() && !worded ? text : tip);
    b->setToolButtonStyle(!worded ? Qt::ToolButtonIconOnly : Qt::ToolButtonTextBesideIcon);
    b->setProperty("iconName", QString(ic));
    return b;
}
ReportView::ReportView(QWidget* parent) : QWidget(parent) {
    setObjectName("reportView");
    auto* all = new QHBoxLayout(this);
    all->setContentsMargins(0, 0, 0, 0);
    all->setSpacing(0);
    // The sheets, and the fields to build them with
    auto* left = new QWidget;
    left->setObjectName("facesLeft");
    left->setAttribute(Qt::WA_StyledBackground);
    left->setFixedWidth(std::max(224, fontMetrics().height() * 13));
    auto* lv = new QVBoxLayout(left);
    lv->setContentsMargins(8, 8, 8, 8);
    lv->setSpacing(5);
    back_ = tool("backFromReports", "prev", tr("Back to the sheets"), true);
    connect(back_, &QToolButton::clicked, this, &ReportView::backWanted);
    lv->addWidget(back_, 0, Qt::AlignLeft);
    auto* row = new QHBoxLayout;
    row->setSpacing(2);
    row->addWidget(words(tr("Report sheets"), "formHead"), 1);
    new_ = tool("newReport", "plus", tr("New report sheet"), false);
    copy_ = tool("copyReport", "copy", tr("Make a copy"), false);
    remove_ = tool("removeReport", "bin", tr("Delete this report sheet"), false);
    connect(new_, &QToolButton::clicked, this, [this] { newReport(source_); });
    connect(copy_, &QToolButton::clicked, this, [this] { copy(id_); });
    connect(remove_, &QToolButton::clicked, this, [this] { remove(id_); });
    for (auto* b : {new_, copy_, remove_}) row->addWidget(b);
    lv->addLayout(row);
    list_ = new QListWidget;
    list_->setObjectName("reportList");
    list_->setAccessibleName(tr("Report sheets"));
    list_->setIconSize({16, 16});
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(list_, &QListWidget::currentItemChanged, this, [this](QListWidgetItem* i) { if (!busy_ && i) { const int id = i->data(Qt::UserRole).toInt(); QTimer::singleShot(0, this, [this, id] { open(id); }); } });
    connect(list_, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem* i) { const int id = i->data(Qt::UserRole).toInt(); QTimer::singleShot(0, this, [this, id] { rename(id); }); });
    connect(list_, &QWidget::customContextMenuRequested, this, &ReportView::listMenu);
    lv->addWidget(list_, 2);
    lv->addWidget(words(tr("Data from"), "formHead"));
    sheet_ = new Choice;
    sheet_->setObjectName("reportSheet");
    sheet_->setAccessibleName(tr("Data from"));
    sheet_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    connect(sheet_, &QComboBox::activated, this, [this](int i) {
        const int id = sheet_->itemData(i).toInt();
        source_ = id;
        const Report* r = now();
        if (!r || r->sheet == id) { rebuild(); return; }
        if (!r->empty() || !r->filters.empty()) emit message(tr("The fields of the other sheet were taken off. Undo brings them back."));
        set([id](Report& r) { Report n; n.id = r.id; n.name = r.name; n.about = r.about; n.sheet = id; n.numbers = r.numbers; n.tone = r.tone; r = n; });
    });
    lv->addWidget(sheet_);
    fields_ = new FieldTree;
    fields_->setObjectName("reportFields");
    fields_->setAccessibleName(tr("Fields"));
    fields_->setHeaderHidden(true);
    fields_->setRootIsDecorated(false);
    fields_->setIndentation(6);
    fields_->setIconSize({15, 15});
    fields_->setExpandsOnDoubleClick(false);
    fields_->setDragEnabled(true);
    fields_->setAcceptDrops(true);
    fields_->viewport()->setAcceptDrops(true);
    fields_->viewport()->setProperty("shelf", -2);  // dropping here takes a field off
    fields_->viewport()->installEventFilter(this);
    fields_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    fields_->setContextMenuPolicy(Qt::CustomContextMenu);
    auto pillOf = [](QTreeWidgetItem* i) { Pill p; p.col = i->data(0, Qt::UserRole).toInt(); p.field = i->data(0, Qt::UserRole + 1).toInt(); p.total = i->data(0, Qt::UserRole + 2).toBool(); return p; };
    connect(fields_, &FieldTree::dragWanted, this, [this, pillOf](QTreeWidgetItem* i) { if (i->parent()) drag(-1, 0, pillOf(i)); });
    connect(fields_, &QTreeWidget::itemActivated, this, [this, pillOf](QTreeWidgetItem* i) {
        if (!i->parent() || !wb_) return;
        Pill p = pillOf(i);
        if (!p.rows()) p = columnPill(*wb_, source_, p.col, p.field);
        QTimer::singleShot(0, this, [this, p] { if (!now()) newReport(source_); set([this, p](Report& r) { addPill(*wb_, r, p); }); });
    });
    connect(fields_, &QWidget::customContextMenuRequested, this, &ReportView::fieldMenu);
    lv->addWidget(fields_, 5);
    calc_ = tool("newCalc", "fx", tr("Calculated field..."), true);
    connect(calc_, &QToolButton::clicked, this, [this] { editField(0); });
    lv->addWidget(calc_, 0, Qt::AlignLeft);
    all->addWidget(left);

    // Filters and marks
    auto* scroll = new QScrollArea;
    scroll->setObjectName("reportMarks");
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    marksSide_ = scroll;
    auto* in = new QWidget;
    in->setObjectName("reportMarksIn");
    in->setAttribute(Qt::WA_StyledBackground);
    auto* mv = new QVBoxLayout(in);
    mv->setContentsMargins(10, 10, 10, 10);
    mv->setSpacing(6);
    auto shelf = [this](Shelf s, const char* name, bool column) {
        auto* b = new FlowBox;
        b->setObjectName(name);
        b->column = column;
        b->setAcceptDrops(true);
        b->setProperty("shelf", int(s));
        b->installEventFilter(this);
        return b;
    };
    auto plus = [this](Shelf s, const char* name) {
        auto* b = tool(name, "plus", tr("Add a field to %1").arg(shelfTitle(s)), false);
        connect(b, &QToolButton::clicked, this, [this, s, b] { addMenu(s, b); });
        adds_.push_back(b);
        return b;
    };
    auto* fh = new QHBoxLayout;
    fh->addWidget(words(tr("Filters"), "formHead"), 1);
    fh->addWidget(plus(Shelf::Filters, "addFilters"));
    mv->addLayout(fh);
    filters_ = shelf(Shelf::Filters, "shelfFilters", true);
    mv->addWidget(filters_);
    mv->addSpacing(8);
    mv->addWidget(words(tr("Marks"), "formHead"));
    mark_ = new Choice;
    mark_->setObjectName("markKind");
    mark_->setAccessibleName(tr("Kind of mark"));
    for (int k = 0; k < kMarkKinds; ++k) mark_->addItem(icon(markIcon(MarkKind(k))), markTitle(MarkKind(k)));
    connect(mark_, &QComboBox::activated, this, [this](int k) { set([k](Report& r) { r.mark = MarkKind(k); }); });
    mv->addWidget(mark_);
    auto* tiles = new QGridLayout;
    tiles->setSpacing(5);
    for (int k = 0; k < 5; ++k) {
        const Shelf s = Shelf(int(Shelf::Color) + k);
        auto* b = new QToolButton;
        b->setObjectName(QString("tile%1").arg(k));
        b->setProperty("tile", true);
        b->setProperty("shelf", int(s));
        b->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
        b->setIconSize({18, 18});
        b->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        b->setAcceptDrops(true);
        b->installEventFilter(this);
        connect(b, &QToolButton::clicked, this, [this, s, b] { addMenu(s, b); });
        tiles->addWidget(b, k / 3, k % 3);
        tiles_.push_back(b);
    }
    for (int k = 0; k < 3; ++k) tiles->setColumnStretch(k, 1);
    mv->addLayout(tiles);
    onMarks_ = shelf(Shelf::Detail, "shelfMarks", true);
    mv->addWidget(onMarks_);
    mv->addSpacing(6);
    numbers_ = new QCheckBox(tr("Write the numbers"));
    numbers_->setObjectName("reportNumbers");
    connect(numbers_, &QCheckBox::clicked, this, [this](bool on) { set([on](Report& r) { r.numbers = on; }); });
    mv->addWidget(numbers_);
    stackName_ = words(tr("The colors are"), "muted");
    stack_ = new Choice;
    stack_->setObjectName("reportStack");
    stack_->setAccessibleName(tr("The colors are"));
    stack_->addItems({tr("Beside each other"), tr("On top of each other"), tr("Shares of 100%")});
    connect(stack_, &QComboBox::activated, this, [this](int k) { set([k](Report& r) { r.stack = Stack(k); }); });
    mv->addWidget(stackName_);
    mv->addWidget(stack_);
    toneName_ = words(tr("Color"), "muted");
    tone_ = new Choice;
    tone_->setObjectName("reportTone");
    tone_->setAccessibleName(tr("Color"));
    tone_->addItems({tr("Blue"), tr("Orange"), tr("Aqua"), tr("Yellow"), tr("Pink"), tr("Green"), tr("Violet"), tr("Red")});
    connect(tone_, &QComboBox::activated, this, [this](int k) { set([k](Report& r) { r.tone = k; }); });
    mv->addWidget(toneName_);
    mv->addWidget(tone_);
    mv->addWidget(words(tr("Target"), "muted"));
    target_ = new QLineEdit;
    target_->setObjectName("reportTarget");
    target_->setAccessibleName(tr("Target"));
    target_->setPlaceholderText(tr("A number to compare with"));
    target_->setMaxLength(60);
    mv->addWidget(target_);
    targetBad_ = words(tr("This isn't a number."), "formError");
    mv->addWidget(targetBad_);
    mv->addStretch(1);
    scroll->setWidget(in);
    scroll->setFixedWidth(std::max(206, 3 * (fontMetrics().horizontalAdvance(shelfTitle(Shelf::Tip)) + 18) + 44));
    all->addWidget(scroll);

    // The sheet itself
    auto* mid = new QWidget;
    mid->setObjectName("facePage");
    mid->setAttribute(Qt::WA_StyledBackground);
    auto* cv = new QVBoxLayout(mid);
    cv->setContentsMargins(0, 0, 0, 0);
    work_ = new QWidget;
    auto* w = new QVBoxLayout(work_);
    w->setContentsMargins(12, 10, 12, 10);
    w->setSpacing(7);
    auto* top = new QHBoxLayout;
    title_ = new QLineEdit;
    title_->setObjectName("reportTitle");
    title_->setAccessibleName(tr("Title"));
    title_->setMaxLength(300);
    top->addWidget(title_, 1);
    dash_ = tool("toDashboard", "dashboard", tr("Add to a dashboard"), true);
    dash_->setPopupMode(QToolButton::InstantPopup);
    auto* dm = new QMenu(dash_);
    dm->setObjectName("dashboardMenu");
    connect(dm, &QMenu::aboutToShow, this, [this, dm] { dashboardMenu(dm); });
    dash_->setMenu(dm);
    top->addWidget(dash_);
    w->addLayout(top);
    about_ = new QLineEdit;
    about_->setObjectName("reportAbout");
    about_->setAccessibleName(tr("Text under the title"));
    about_->setPlaceholderText(tr("Add a line under the title"));
    about_->setMaxLength(1000);
    w->addWidget(about_);
    visuals_ = new FlowBox;
    visuals_->setObjectName("showMe");
    auto* say = words(tr("Show as"), "muted");
    say->setWordWrap(false);
    say->setAlignment(Qt::AlignVCenter);
    visuals_->add(say);
    for (int k = 0; k < kVisuals; ++k) {
        const Visual v = Visual(k);
        auto* b = tool(qPrintable(QString("visual%1").arg(k)), qPrintable(visualIcon(v)), visualTitle(v), false);
        b->setIconSize({18, 18});
        connect(b, &QToolButton::clicked, this, [this, v] {
            const Report* r = now();
            if (!r) return;
            // From what was there before the last one, so that trying them all loses nothing
            const Report from = *r == shownAs_ ? shownFrom_ : *r;
            Report to = from;
            showAs(*wb_, to, v);
            set([to](Report& r) { r = to; });
            shownFrom_ = from;
            if (const Report* n = now()) shownAs_ = *n;
        });
        visuals_->add(b);
        looks_.push_back(b);
    }
    w->addWidget(visuals_);
    auto line = [&](Shelf s, const char* name, const char* add, FlowBox*& box) {
        auto* f = new QFrame;
        f->setObjectName("shelfRow");
        auto* h = new QHBoxLayout(f);
        h->setContentsMargins(10, 4, 4, 4);
        h->setSpacing(8);
        auto* l = words(shelfTitle(s), "muted");
        l->setWordWrap(false);
        l->setMinimumWidth(std::max(l->fontMetrics().horizontalAdvance(shelfTitle(Shelf::Across)), l->fontMetrics().horizontalAdvance(shelfTitle(Shelf::Down))) + 4);
        h->addWidget(l, 0, Qt::AlignVCenter);
        box = shelf(s, name, false);
        h->addWidget(box, 1);
        h->addWidget(plus(s, add), 0, Qt::AlignVCenter);
        w->addWidget(f);
    };
    line(Shelf::Across, "shelfAcross", "addAcross", across_);
    line(Shelf::Down, "shelfDown", "addDown", down_);
    auto* frame = new QFrame;
    frame->setObjectName("reportFrame");
    auto* fv = new QVBoxLayout(frame);
    fv->setContentsMargins(1, 1, 1, 1);
    chart_ = new ReportChart;
    chart_->viewport()->setAcceptDrops(true);
    chart_->viewport()->setProperty("shelf", -3);  // where it suits, or off
    chart_->viewport()->installEventFilter(this);
    connect(chart_, &ReportChart::rowsWanted, this, [this](const QString& about, const std::vector<int>& rows, const QPoint& at) {
        const Report* r = now();
        if (!r) return;
        showRowsMenu(this, *wb_, r->sheet, about, rows, at, [this](int sheet, int row) { emit rowWanted(sheet, row); });
    });
    fv->addWidget(chart_);
    w->addWidget(frame, 1);
    notes_ = words({}, "muted");
    notes_->setObjectName("reportNotes");
    w->addWidget(notes_);
    cv->addWidget(work_);
    none_ = new QWidget;
    auto* nv = new QVBoxLayout(none_);
    nv->addStretch(2);
    auto* n1 = words(tr("Each report sheet shows one thing: a chart, a table or a number"), "formSectionTitle");
    n1->setAlignment(Qt::AlignCenter);
    auto* n2 = words(tr("Drag fields onto Columns and Rows, color them with Marks, and put the finished sheets together on a dashboard."), "muted");
    n2->setAlignment(Qt::AlignCenter);
    nv->addWidget(n1);
    nv->addWidget(n2);
    nv->addSpacing(10);
    auto* nh = new QHBoxLayout;
    nh->addStretch();
    auto* b1 = new QPushButton(tr("New report sheet"));
    b1->setObjectName("firstReport");
    b1->setProperty("primary", true);
    connect(b1, &QPushButton::clicked, this, [this] { newReport(source_); });
    auto* b2 = new QPushButton(tr("Suggest some"));
    b2->setObjectName("suggestReports");
    b2->setToolTip(tr("Makes a few report sheets from the columns of the sheet"));
    connect(b2, &QPushButton::clicked, this, [this] { suggest(source_); });
    nh->addWidget(b1);
    nh->addWidget(b2);
    nh->addStretch();
    nv->addLayout(nh);
    nv->addStretch(3);
    cv->addWidget(none_);
    all->addWidget(mid, 1);

    line_ = new QFrame(this);
    line_->setObjectName("formDrop");
    line_->setAttribute(Qt::WA_TransparentForMouseEvents);
    line_->hide();
    connect(title_, &QLineEdit::textEdited, this, [this](const QString& t) { later([n = ss(t)](Report& r) { r.name = trim(n); }, "title"); });
    connect(about_, &QLineEdit::textEdited, this, [this](const QString& t) { later([n = ss(t)](Report& r) { r.about = trim(n); }, "about"); });
    connect(target_, &QLineEdit::textEdited, this, [this](const QString& t) { targetBad_->setVisible(!t.trimmed().isEmpty() && !textToNumber(trim(ss(t)))); later([n = ss(t)](Report& r) { r.target = trim(n); }, "target"); });
    for (auto* e : {title_, about_, target_}) connect(e, &QLineEdit::editingFinished, this, &ReportView::flush);
    typing_ = new QTimer(this);
    typing_->setSingleShot(true);
    typing_->setInterval(400);
    connect(typing_, &QTimer::timeout, this, [this] { flush(); });
}
void ReportView::setWorkbook(Workbook* wb) {
    typing_->stop();
    pending_ = nullptr;
    wb_ = wb;
    id_ = source_ = 0;
    shownFrom_ = shownAs_ = {};
    drawn_.clear();
}
const Report* ReportView::now() const { return wb_ ? wb_->reports().find(id_) : nullptr; }
void ReportView::setBack(const QString& t) { back_->setText(t); back_->setAccessibleName(t); }
void ReportView::setSource(int sheet) { if (!now()) { source_ = sheet; drawn_.clear(); } }
void ReportView::flush() { typing_->stop(); if (pending_) { const Edit fn = std::exchange(pending_, nullptr); set(fn, pendingKey_); } }
void ReportView::later(const Edit& fn, const QString& key) {
    if (pending_ && pendingKey_ != key) flush();
    pending_ = fn;
    pendingKey_ = key;
    typing_->start();
}
void ReportView::change_(const std::function<void(Reports&)>& fn, const QString& key) {
    if (!wb_) return;
    Reports all = wb_->reports();
    fn(all);
    all.tidy();
    const uint64_t was = wb_->lastChange();
    busy_ = true;
    change([&] { wb_->setReports(std::move(all)); });
    busy_ = false;
    if (const uint64_t is = wb_->lastChange(); is != was) {
        if (!key.isEmpty() && key == key_ && step_ == was && was) wb_->joinLast();
        step_ = wb_->lastChange();
        key_ = key;
    }
    refresh();
}
void ReportView::set(const Edit& fn, const QString& key) {
    change_([&](Reports& all) { for (auto& r : all.sheets) if (r.id == id_) fn(r); }, key.isEmpty() ? key : key + QString("/%1").arg(id_));
}
void ReportView::open(int id) {
    if (!wb_) return;
    flush();
    if (wb_->reports().find(id)) id_ = id;
    refresh();
}
int ReportView::newReport(int sheet) {
    if (!wb_) return 0;
    flush();
    if (!wb_->sheet(sheet)) sheet = wb_->sheet(source_) ? source_ : wb_->order().front();
    if (wb_->reports().sheets.size() >= size_t(kMaxReports)) { emit message(tr("There can be no more report sheets")); return 0; }
    Report r;
    r.id = wb_->reports().freeId();
    r.sheet = sheet;
    id_ = r.id;
    change_([&](Reports& all) { all.sheets.push_back(r); });
    return r.id;
}
void ReportView::suggest(int sheet) {
    if (!wb_ || !wb_->sheet(sheet)) return;
    flush();
    const auto l = starterReports(*wb_, sheet);
    if (l.empty()) { emit message(tr("This sheet has no rows to make report sheets from yet")); return; }
    change_([&](Reports& all) {
        for (size_t i = 0; i < l.size(); ++i) { Report r = l[i].first; r.id = all.freeId(); if (!i) id_ = r.id; all.sheets.push_back(r); }
    });
}
void ReportView::copy(int id) {
    flush();
    change_([&](Reports& all) {
        for (size_t i = 0; i < all.sheets.size(); ++i) if (all.sheets[i].id == id) {
            Report r = all.sheets[i];
            r.id = all.freeId();
            r.name = ss(tr("Copy of %1").arg(qs(reportTitle(*wb_, r))));
            all.sheets.insert(all.sheets.begin() + i + 1, r);
            id_ = r.id;
            break;
        }
    });
}
void ReportView::remove(int id) {
    flush();
    const Report* r = wb_ ? wb_->reports().find(id) : nullptr;
    if (!r) return;
    const QString name = qs(reportTitle(*wb_, *r));
    int pages = 0;
    for (auto& f : wb_->interfaces()) for (auto& p : f.pages) pages += std::any_of(p.items.begin(), p.items.end(), [&](auto& x) { return x.type == PageItem::Show && x.report == id; });
    const auto& l = wb_->reports().sheets;
    const int at = int(r - l.data());
    const int next = at + 1 < int(l.size()) ? l[at + 1].id : at ? l[at - 1].id : 0;
    change_([&](Reports& all) { std::erase_if(all.sheets, [&](auto& x) { return x.id == id; }); });
    if (id == id_ || !now()) { id_ = next; refresh(); }
    emit message(pages ? tr("%1 was deleted, also from %2. Undo brings it back.").arg(name, pages == 1 ? tr("1 dashboard") : tr("%1 dashboards").arg(pages)) : tr("%1 was deleted. Undo brings it back.").arg(name));
}
void ReportView::move(int id, int by) {
    change_([&](Reports& all) { for (int i = 0; i < int(all.sheets.size()); ++i) if (all.sheets[i].id == id) { if (i + by >= 0 && i + by < int(all.sheets.size())) std::swap(all.sheets[i], all.sheets[i + by]); break; } });
}
void ReportView::rename(int id) { open(id); title_->setFocus(); title_->selectAll(); }

// ---- putting everything in place ----

void ReportView::refresh() {
    if (!wb_ || busy_ || !isVisible()) return;
    if (!now()) { id_ = wb_->reports().sheets.empty() ? 0 : wb_->reports().sheets.front().id; typing_->stop(); pending_ = nullptr; }
    if (const Report* r = now(); r && wb_->sheet(r->sheet)) source_ = r->sheet;
    if (!wb_->sheet(source_)) source_ = wb_->order().front();
    rebuild();
}
void ReportView::relook() {
    for (auto* b : findChildren<QToolButton*>()) if (const QString n = b->property("iconName").toString(); !n.isEmpty()) b->setIcon(icon(n));
    for (int k = 0; k < kMarkKinds; ++k) mark_->setItemIcon(k, icon(markIcon(MarkKind(k))));
    drawn_.clear();
    refresh();
}
void ReportView::rebuild() {
    if (!wb_) return;
    const Report* r = now();
    work_->setVisible(r);
    marksSide_->setVisible(r);
    none_->setVisible(!r);
    copy_->setEnabled(r);
    remove_->setEnabled(r);
    fillList();
    fillFields();
    if (!r) return;
    for (auto [e, t] : {std::pair(title_, &r->name), std::pair(about_, &r->about), std::pair(target_, &r->target)}) if (!pending_ && trim(ss(e->text())) != *t) e->setText(qs(*t));
    Report bare = *r;
    bare.name.clear();
    title_->setPlaceholderText(r->empty() ? tr("New report sheet") : qs(reportTitle(*wb_, bare)));
    targetBad_->setVisible(!r->target.empty() && !textToNumber(r->target));
    // The one with the focus is made again, so it goes there after
    int shelf = -1, index = -1;
    for (auto* b : {across_, down_, filters_, onMarks_}) if (auto* f = QApplication::focusWidget(); f && f->parentWidget() == b) { shelf = f->property("from").toInt(); index = f->property("index").toInt(); }
    fillShelf(Shelf::Across, across_);
    fillShelf(Shelf::Down, down_);
    fillShelf(Shelf::Filters, filters_);
    fillMarks();
    if (shelf >= 0) {
        QWidget *best = nullptr;
        for (auto* b : {across_, down_, filters_, onMarks_}) for (auto* c : b->items()) if (c->property("from").toInt() == shelf && c->property("index").isValid() && c->property("index").toInt() <= index) best = c;
        if (best) best->setFocus(); else chart_->setFocus();
    }
    draw();
}
void ReportView::fillList() {
    const auto& l = wb_->reports().sheets;
    QSignalBlocker quiet(list_);
    while (list_->count() > int(l.size())) delete list_->takeItem(list_->count() - 1);
    for (int i = 0; i < int(l.size()); ++i) {
        if (i >= list_->count()) new QListWidgetItem(list_);
        auto* x = list_->item(i);
        const QString t = l[i].name.empty() && l[i].empty() ? tr("New report sheet") : qs(reportTitle(*wb_, l[i])).replace('\n', ' ');
        x->setText(t);
        x->setToolTip(t.toHtmlEscaped());
        x->setIcon(icon(markIcon(l[i].mark)));
        x->setData(Qt::UserRole, l[i].id);
        if (l[i].id == id_) list_->setCurrentRow(i);
    }
    if (!now()) list_->setCurrentItem(nullptr);
}
std::vector<Pill> ReportView::choices() const {
    std::vector<Pill> l;
    for (int c : reportColumns(*wb_, source_)) l.push_back(columnPill(*wb_, source_, c));
    for (auto& f : wb_->reports().fields) if (f.sheet == source_) l.push_back(columnPill(*wb_, source_, -1, f.id));
    Pill rows;
    rows.total = true;
    l.push_back(rows);
    rows.total = false;
    l.push_back(rows);
    return l;
}
static QString plainName(const Workbook& wb, int sheet, const Pill& p) {  // without what is done to it
    if (p.field) { const auto* f = wb.reports().field(p.field); return f ? qs(f->name) : QString(); }
    return p.rows() ? (p.total ? QObject::tr("Number of rows") : QObject::tr("Each row")) : qs(fieldName(wb, sheet, p.col));
}
static QString pillIcon(const Workbook& wb, int sheet, const Pill& p) { return p.field ? QString("fx") : p.rows() ? QString(p.total ? "kwhole" : "krows") : p.total && formType(wb, sheet, p.col).kind == Kind::Any ? QString("kwhole") : kindIcon(formType(wb, sheet, p.col).kind); }
void ReportView::fillFields() {
    std::string sig = std::to_string(source_);
    for (int id : wb_->order()) sig += "|" + wb_->sheetName(id);
    const auto l = choices();
    for (auto& p : l) sig += "|" + ss(pillIcon(*wb_, source_, p)) + char('0' + p.total) + ss(plainName(*wb_, source_, p));
    for (auto& f : wb_->reports().fields) if (f.sheet == source_) sig += "|" + f.formula;
    if (sig == drawn_) return;
    drawn_ = sig;
    QSignalBlocker quiet(sheet_);
    sheet_->clear();
    for (int id : wb_->order()) sheet_->addItem(icon("sheet"), qs(wb_->sheetName(id)), id);
    sheet_->setCurrentIndex(sheet_->findData(source_));
    fields_->clear();
    for (bool total : {false, true}) {
        auto* head = new QTreeWidgetItem(fields_, {total ? tr("Numbers") : tr("To group by")});
        QFont b = font();
        b.setWeight(QFont::DemiBold);
        head->setFont(0, b);
        head->setForeground(0, total ? Theme::current().green : Theme::current().acc);
        head->setFlags(Qt::ItemIsEnabled);
        for (auto& p : l) if (p.total == total) {
            auto* i = new QTreeWidgetItem(head, {plainName(*wb_, source_, p)});
            i->setIcon(0, icon(pillIcon(*wb_, source_, p)));
            i->setData(0, Qt::UserRole, p.col);
            i->setData(0, Qt::UserRole + 1, p.field);
            i->setData(0, Qt::UserRole + 2, p.total);
            QString tip = i->text(0).toHtmlEscaped();
            if (const auto* f = p.field ? wb_->reports().field(p.field) : nullptr) {
                tip += "<br>" + qs(showFormula(*wb_, source_, f->formula)).toHtmlEscaped();
                if (const auto e = fieldInfo(*wb_, *f).error; !e.empty()) { i->setForeground(0, Theme::current().neg); tip += "<br><b>" + qs(e).toHtmlEscaped() + "</b>"; }
            } else if (p.col >= 0) if (const auto a = columnAbout(*wb_, source_, p.col); !a.empty()) tip = aboutTip(a);
            i->setToolTip(0, tip);
        }
        head->setExpanded(true);
    }
}
void ReportView::addChips(Shelf s, FlowBox* box) {
    const Report& r = *now();
    const bool filters = s == Shelf::Filters;
    const size_t n = filters ? r.filters.size() : r.pills(s)->size();
    for (size_t i = 0; i < n; ++i) {
        const Pill p = filters ? r.filters[i].field : (*r.pills(s))[i];
        const QString t = filters ? qs(filterText(*wb_, r.sheet, r.filters[i])) : qs(pillName(*wb_, r.sheet, p));
        auto* c = new PillChip(t, box->column ? shelfIcon(s) : QString(), p.total);
        c->setObjectName(QString("pill%1.%2").arg(int(s)).arg(i));
        c->setToolTip((box->column ? shelfTitle(s, r.mark == MarkKind::Pie) + ": " : QString()) + t.toHtmlEscaped());
        c->setProperty("from", int(s));
        c->setProperty("index", int(i));
        if (p.field) if (const auto* f = wb_->reports().field(p.field)) c->broken = !fieldInfo(*wb_, *f).error.empty();
        connect(c, &PillChip::clicked, this, [this, s, i, c] { pillMenu(s, int(i), c); });
        connect(c, &PillChip::dragWanted, this, [this, s, i, p] { drag(int(s), int(i), p); });
        connect(c, &PillChip::removeWanted, this, [this, s, i] { QTimer::singleShot(0, this, [this, s, i] { take(s, int(i)); }); });
        box->add(c);
    }
}
void ReportView::fillShelf(Shelf s, FlowBox* box) {
    box->clear();
    addChips(s, box);
    if (!box->items().empty()) return;
    auto* l = words(s == Shelf::Filters ? tr("Drag a field here to filter by it") : s == Shelf::Across ? tr("Drag fields here for what goes across") : tr("Drag fields here for what goes down"), "muted");
    l->setAttribute(Qt::WA_TransparentForMouseEvents);
    l->setAlignment(Qt::AlignVCenter | Qt::AlignLeft);
    l->setWordWrap(box->column);
    l->setFixedHeight(fontMetrics().height() * (box->column ? 2 : 1) + 10);
    box->add(l);
}
void ReportView::fillMarks() {
    const Report& r = *now();
    const bool pie = r.mark == MarkKind::Pie;
    mark_->setCurrentIndex(int(r.mark));
    for (int k = 0; k < 5; ++k) {
        const Shelf s = Shelf(int(Shelf::Color) + k);
        tiles_[k]->setText(shelfTitle(s, pie));
        tiles_[k]->setIcon(icon(shelfIcon(s)));
        tiles_[k]->setToolTip(s == Shelf::Color ? tr("Drop a field here to color the marks by it") : s == Shelf::Size ? tr("Drop a number here to size the marks by it") : s == Shelf::Label ? tr("Drop a field here to write it at the marks") : s == Shelf::Detail ? tr("Drop a field here for a mark for each of its values") : tr("Drop a field here to show it when the mouse is over a mark"));
    }
    onMarks_->clear();
    for (int k = 0; k < 5; ++k) addChips(Shelf(int(Shelf::Color) + k), onMarks_);
    onMarks_->setVisible(!onMarks_->items().empty());
}
void ReportView::draw() {
    const Report& r = *now();
    ReportData d = reportData(*wb_, r);
    const bool split = !r.color.empty() && !r.color[0].total;
    numbers_->setChecked(r.numbers);
    numbers_->setVisible(d.mark != MarkKind::Text && d.mark != MarkKind::Square && d.mark != MarkKind::Circle && !(split && (d.mark == MarkKind::Line || d.mark == MarkKind::Area)));
    const bool stacks = (split || !r.detail.empty()) && (d.mark == MarkKind::Bar || d.mark == MarkKind::Area);
    stackName_->setVisible(stacks);
    stack_->setVisible(stacks);
    stack_->setCurrentIndex(int(r.stack));
    toneName_->setVisible(!split);
    tone_->setVisible(!split);
    for (int k = 0; k < kSeriesColors; ++k) tone_->setItemIcon(k, dot(int(seriesColor(k).rgb() & 0xFFFFFF), devicePixelRatioF()));
    tone_->setCurrentIndex(r.tone);
    for (int k = 0; k < kVisuals; ++k) {
        const bool can = canShow(*wb_, r, Visual(k));
        looks_[k]->setEnabled(can);
        looks_[k]->setToolTip(can ? visualTitle(Visual(k)) : visualTitle(Visual(k)) + "<br>" + visualNeeds(Visual(k)));
    }
    QStringList n;
    for (auto& x : d.notes) n << qs(x);
    notes_->setText(n.join(" "));
    notes_->setVisible(!n.isEmpty());
    chart_->setReport(*wb_, r, std::move(d));
}

// ---- dragging ----

QByteArray ReportView::payload(int shelf, int index, const Pill& p) const { return QString("%1,%2,%3,%4,%5,%6").arg(quintptr(this)).arg(shelf).arg(index).arg(p.col).arg(p.field).arg(int(p.total)).toUtf8(); }
std::optional<ReportView::Dropped> ReportView::dropped(const QMimeData* m) const {
    const auto l = QString::fromUtf8(m->data(kMime)).split(',');
    if (l.size() != 6 || l[0] != QString::number(quintptr(this)) || !wb_) return {};  // from another window
    Dropped d{l[1].toInt(), l[2].toInt(), {}};
    if (d.shelf < 0) {
        d.pill.col = l[3].toInt();
        d.pill.field = l[4].toInt();
        d.pill.total = l[5].toInt();
        if (!d.pill.rows()) d.pill = columnPill(*wb_, source_, d.pill.col, d.pill.field);
        return d;
    }
    const Report* r = now();
    if (!r || d.shelf >= kShelves) return {};
    if (d.shelf == int(Shelf::Filters)) { if (d.index >= int(r->filters.size())) return {}; d.pill = r->filters[d.index].field; return d; }
    const auto& s = *r->pills(Shelf(d.shelf));
    if (d.index < 0 || d.index >= int(s.size())) return {};
    d.pill = s[d.index];
    return d;
}
void ReportView::drag(int shelf, int index, const Pill& p) {
    auto* m = new QMimeData;
    m->setData(kMime, payload(shelf, index, p));
    PillChip look(shelf < 0 ? plainName(*wb_, source_, p) : qs(pillName(*wb_, source_, p)), {}, p.total);
    look.setFont(font());
    look.resize(look.sizeHint());
    look.ensurePolished();
    auto* d = new QDrag(this);
    d->setMimeData(m);
    QPixmap px(look.size() * devicePixelRatioF());
    px.setDevicePixelRatio(devicePixelRatioF());
    px.fill(Qt::transparent);
    look.render(&px, {}, {}, QWidget::RenderFlags());
    d->setPixmap(px);
    d->setHotSpot({12, look.height() / 2});
    d->exec(Qt::CopyAction | Qt::MoveAction, Qt::CopyAction);
    line_->hide();
}
int ReportView::placeAt(FlowBox* box, const QPoint& p, QRect* line) const {
    int at = 0;
    QRect r;
    for (auto* w : box->items()) if (w->property("index").isValid()) {
        const QRect g = w->geometry();
        const bool before = box->column ? p.y() < g.center().y() : p.y() < g.top() - 2 || (p.y() <= g.bottom() + 2 && p.x() < g.center().x());
        if (before) { r = box->column ? QRect(g.left(), g.top() - 4, g.width(), 3) : QRect(g.left() - 4, g.top(), 3, g.height()); break; }
        r = box->column ? QRect(g.left(), g.bottom() + 2, g.width(), 3) : QRect(g.right() + 2, g.top(), 3, g.height());
        ++at;
    }
    if (line) *line = r;
    return at;
}
bool ReportView::eventFilter(QObject* o, QEvent* e) {
    const auto t = e->type();
    if (t != QEvent::DragEnter && t != QEvent::DragMove && t != QEvent::DragLeave && t != QEvent::Drop) return QWidget::eventFilter(o, e);
    auto* w = qobject_cast<QWidget*>(o);
    if (!w || !w->property("shelf").isValid()) return QWidget::eventFilter(o, e);
    const int to = w->property("shelf").toInt();
    auto* box = dynamic_cast<FlowBox*>(w);
    auto light = [&](bool on) { if (!w->property("tile").toBool() || w->property("over").toBool() == on) return; w->setProperty("over", on); w->style()->unpolish(w); w->style()->polish(w); };
    if (t == QEvent::DragLeave) { light(false); line_->hide(); return true; }
    auto* d = static_cast<QDropEvent*>(e);
    const auto x = dropped(d->mimeData());
    bool ok = x.has_value();
    if (ok && to == int(Shelf::Filters)) ok = !x->pill.rows();
    if (ok && to == -2) ok = x->shelf >= 0;
    if (!ok) { d->ignore(); return true; }
    d->setDropAction(x->shelf < 0 ? Qt::CopyAction : d->possibleActions() & Qt::MoveAction ? Qt::MoveAction : Qt::CopyAction);
    d->accept();
    QRect line;
    const int at = box ? placeAt(box, d->position().toPoint(), &line) : -1;
    if (t != QEvent::Drop) {
        light(true);
        if (box && !line.isNull() && box != onMarks_) { line_->setGeometry(QRect(box->mapTo(this, line.topLeft()), line.size())); line_->raise(); line_->show(); } else line_->hide();
        return true;
    }
    light(false);
    line_->hide();
    // Not now: the one that was dragged is still busy
    const Dropped y = *x;
    QTimer::singleShot(0, this, [this, to, at, y, marks = box == onMarks_] {
        if (to < 0 && y.shelf >= 0) take(Shelf(y.shelf), y.index);
        else if (to < 0) { if (!now()) newReport(source_); set([this, y](Report& r) { addPill(*wb_, r, y.pill); }); }
        else put(Shelf(to), marks ? -1 : at, y);
    });
    return true;
}
static Pill asTotal(const Workbook& wb, int sheet, Pill p) {
    if (p.total) return p;
    const Pill own = columnPill(wb, sheet, p.col, p.field);
    if (own.total || p.rows()) { Pill q = own; q.total = true; return q; }
    p = {};
    p.col = own.col; p.field = own.field; p.total = true;
    p.calc = pillKind(wb, sheet, p) == ColumnKind::Number ? Calc::Sum : Calc::Unique;
    return p;
}
void ReportView::put(Shelf to, int at, Dropped d) {
    const Report* r = now();
    if (!r) return;
    if (to == Shelf::Filters) { if (d.shelf == int(Shelf::Filters)) { if (d.index != at && d.index + 1 != at) set([=](Report& r) { const ReportFilter f = r.filters[d.index]; r.filters.erase(r.filters.begin() + d.index); r.filters.insert(r.filters.begin() + std::clamp(at > d.index ? at - 1 : at, 0, int(r.filters.size())), f); }); } else {
        Pill p = d.pill;
        if (d.shelf < 0 && p.total && partsOf(p)) { const Pill q = p; p = {}; p.col = q.col; p.field = q.field; }  // from the list: the numbers in the rows. From a shelf: its total
        filterBy(p);
    } return; }
    Pill p = d.pill;
    const bool one = to == Shelf::Color || to == Shelf::Size;
    if (to == Shelf::Size) p = asTotal(*wb_, r->sheet, p);
    if (d.shelf != int(to) && !one && r->pills(to)->size() >= size_t(kMaxShelf)) { emit message(tr("There is no room for more fields there")); return; }
    set([=](Report& r) {
        int place = at;
        if (d.shelf >= 0 && d.shelf != int(Shelf::Filters)) {  // it leaves its own place
            auto& from = *r.pills(Shelf(d.shelf));
            from.erase(from.begin() + d.index);
            if (d.shelf == int(to) && place > d.index) --place;
        }
        auto& l = *r.pills(to);
        if (one) { l = {p}; return; }
        l.insert(place < 0 ? l.end() : l.begin() + std::min(place, int(l.size())), p);
    });
}
void ReportView::take(Shelf s, int i) {
    set([=](Report& r) {
        if (s == Shelf::Filters) { if (i < int(r.filters.size())) r.filters.erase(r.filters.begin() + i); return; }
        auto& l = *r.pills(s);
        if (i < int(l.size())) l.erase(l.begin() + i);
    });
}

// ---- filters and calculated fields ----

void ReportView::filterBy(const Pill& p) {
    const Report* r = now();
    if (!r || p.rows()) return;
    for (int i = 0; i < int(r->filters.size()); ++i) if (r->filters[i].field.same(p)) { editFilter(i); return; }
    ReportFilter f;
    f.field = p;
    f.field.order = ChartOrder::Label;
    f.field.most = 0;
    auto* d = new FilterDialog(this, *wb_, r->sheet, f);
    d->setAttribute(Qt::WA_DeleteOnClose);
    connect(d, &QDialog::accepted, this, [this, d, id = id_] { if (id == id_) set([f = d->filter()](Report& r) { std::erase_if(r.filters, [&](auto& x) { return x.field.same(f.field); }); r.filters.push_back(f); }); });
    d->open();
}
void ReportView::editFilter(int i) {
    const Report* r = now();
    if (!r || i >= int(r->filters.size())) return;
    auto* d = new FilterDialog(this, *wb_, r->sheet, r->filters[i]);
    d->setAttribute(Qt::WA_DeleteOnClose);
    connect(d, &QDialog::accepted, this, [this, d, id = id_, i] { if (id == id_) set([f = d->filter(), i](Report& r) { if (i < int(r.filters.size())) r.filters[i] = f; }); });
    d->open();
}
void ReportView::editField(int id) {
    if (!wb_) return;
    flush();
    CalcField f;
    f.sheet = source_;
    if (const auto* x = wb_->reports().field(id)) f = *x;
    else if (wb_->reports().fields.size() >= size_t(kMaxCalcFields)) { emit message(tr("There can be no more calculated fields")); return; }
    if (!anyColumns(*wb_, f.sheet)) { emit message(tr("This sheet has no columns yet")); return; }
    auto* d = new CalcDialog(this, *wb_, f);
    d->setAttribute(Qt::WA_DeleteOnClose);
    connect(d, &QDialog::accepted, this, [this, d] {
        CalcField f = d->field();
        change_([&](Reports& all) {
            if (!f.id) { f.id = all.freeFieldId(); all.fields.push_back(f); return; }
            bool was = false;
            for (auto& x : all.fields) if (x.id == f.id) { was = fieldInfo(*wb_, x).total; x = f; }
            // What is a total now has no Sum of its own, and the other way around
            const bool is = fieldInfo(*wb_, f).total;
            if (was == is) return;
            const bool number = fieldInfo(*wb_, f).kind == ColumnKind::Number;
            for (auto& r : all.sheets) for (int s = 0; s < int(Shelf::Filters); ++s) for (auto& p : *r.pills(Shelf(s))) if (p.field == f.id) { if (is) { p = {}; p.field = f.id; p.total = true; } else if (p.total) p.calc = number ? Calc::Sum : Calc::Unique; }
        });
    });
    d->open();
}
void ReportView::removeField(int id) {
    const auto* f = wb_ ? wb_->reports().field(id) : nullptr;
    if (!f) return;
    const QString name = qs(f->name);
    change_([&](Reports& all) { std::erase_if(all.fields, [&](auto& x) { return x.id == id; }); });
    emit message(tr("%1 was deleted, also from the report sheets that used it. Undo brings it back.").arg(name));
}

// ---- menus ----

bool ReportView::partsOf(const Pill& p) const {  // whether it can be used for each of its values
    if (p.rows()) return true;
    const auto* f = p.field ? wb_->reports().field(p.field) : nullptr;
    return !p.field || (f && !fieldInfo(*wb_, *f).total);
}
void ReportView::pillMenu(Shelf s, int i, QWidget* at) {
    const Report* r = now();
    if (!r) return;
    auto* m = new QMenu(this);
    m->setObjectName("pillMenu");
    m->setAttribute(Qt::WA_DeleteOnClose);
    const QPoint where = at->mapToGlobal(QPoint(0, at->height() + 2));
    auto act = [&](QMenu* to, const QString& t, const QString& name, std::function<void()> fn, int on = -1) {
        auto* a = to->addAction(t, this, [this, fn] { QTimer::singleShot(0, this, fn); });
        a->setObjectName(name);
        if (on >= 0) { a->setCheckable(true); a->setChecked(on); }
        return a;
    };
    if (s == Shelf::Filters) {
        if (i >= int(r->filters.size())) return;
        act(m, tr("Edit the filter..."), "pillFilter", [this, i] { editFilter(i); });
        act(m, tr("Show it on dashboards"), "pillShown", [this, i] { set([i](Report& r) { r.filters[i].shown = !r.filters[i].shown; }); }, r->filters[i].shown);
        m->addSeparator();
        act(m, tr("Remove"), "pillRemove", [this, i] { take(Shelf::Filters, i); });
        m->popup(where);
        return;
    }
    if (i >= int(r->pills(s)->size())) return;
    const Pill p = (*r->pills(s))[i];
    auto put = [this, s, i](std::function<void(Pill&)> fn) { return [this, s, i, fn] { set([=](Report& r) { if (i < int(r.pills(s)->size())) fn((*r.pills(s))[i]); }); }; };
    const ColumnKind k = pillKind(*wb_, r->sheet, p);
    const bool parts = partsOf(p), number = k == ColumnKind::Number, date = k == ColumnKind::Date;
    if (p.total && !p.rows() && parts) for (Calc c : calcsFor(k)) {
        if (date && (c == Calc::Min || c == Calc::Max) && (s == Shelf::Across || s == Shelf::Down || s == Shelf::Size)) continue;  // a day has no height
        act(m, calcTitle(c, k), QString("calc") + calcName(c), put([c](Pill& p) { p.calc = c; }), p.calc == c);
    }
    if (!p.total && date) for (int d = 0; d < kDateSteps; ++d) {
        const QString t[] = {tr("Dates: automatic"), tr("By day"), tr("By week"), tr("By month"), tr("By quarter"), tr("By year")};
        act(m, t[d], QString("step%1").arg(d), put([d](Pill& p) { p.step = DateStep(d); }), int(p.step) == d);
    }
    if (!p.total && number && !p.rows()) {
        act(m, tr("Each value"), "pillEach", put([](Pill& p) { p.ranges = false; }), !p.ranges);
        act(m, tr("In ranges"), "pillRanges", put([](Pill& p) { p.ranges = true; }), p.ranges);
    }
    if (!m->isEmpty()) m->addSeparator();
    if (!p.rows() && parts) {
        if (p.total) act(m, number ? tr("Group by it instead") : tr("Group by it"), "pillPart", put([](Pill& p) { Pill n; n.col = p.col; n.field = p.field; p = n; }))->setEnabled(s != Shelf::Size);
        else act(m, number ? tr("Add it up instead") : tr("Count it instead"), "pillTotal", put([this, sheet = r->sheet](Pill& p) { p = asTotal(*wb_, sheet, p); }));
    }
    if (!p.total && !p.rows()) {
        auto* o = m->addMenu(tr("Order"));
        const bool row = date || p.ranges || number;
        const QString t[] = {date ? tr("Earliest first") : row ? tr("Smallest value first") : tr("As in the column: A first, or the order of its options"), date ? tr("Latest first") : row ? tr("Largest value first") : tr("The other way around"), tr("Shortest bar first"), tr("Longest bar first")};
        for (int d = 0; d < kChartOrders; ++d) act(o, t[d], QString("order%1").arg(d), put([d](Pill& p) { p.order = ChartOrder(d); }), int(p.order) == d);
        auto* l = m->addMenu(tr("Show"));
        for (int n : {0, 3, 5, 10, 20, 50}) act(l, n ? tr("The largest %1").arg(n) : tr("All of them"), QString("most%1").arg(n), put([n](Pill& p) { p.most = n; if (n && p.order == ChartOrder::Label) p.order = ChartOrder::ValueDown; }), p.most == n);
    }
    auto* to = m->addMenu(tr("Move to"));
    for (int x = 0; x < int(Shelf::Filters); ++x) if (x != int(s)) act(to, shelfTitle(Shelf(x), r->mark == MarkKind::Pie), QString("move%1").arg(x), [this, s, i, p, x] { this->put(Shelf(x), -1, {int(s), i, p}); });
    if (!p.rows()) act(m, tr("Filter by it..."), "pillFilter", [this, p] { filterBy(p); });
    if (p.field) act(m, tr("Edit the calculation..."), "pillEdit", [this, f = p.field] { editField(f); });
    m->addSeparator();
    act(m, tr("Remove"), "pillRemove", [this, s, i] { take(s, i); });
    m->popup(where);
}
void ReportView::addMenu(Shelf s, QWidget* at) {
    if (!now()) return;
    auto* m = new QMenu(this);
    m->setObjectName("addMenu");
    m->setAttribute(Qt::WA_DeleteOnClose);
    m->addAction(tr("Add to %1").arg(shelfTitle(s, now()->mark == MarkKind::Pie)))->setEnabled(false);
    m->addSeparator();
    for (const Pill& p : choices()) {
        if (s == Shelf::Filters && p.rows()) continue;
        m->addAction(icon(pillIcon(*wb_, source_, p)), cut(plainName(*wb_, source_, p), fontMetrics()), this, [this, s, p] { QTimer::singleShot(0, this, [this, s, p] { put(s, -1, {-1, 0, p}); }); });
    }
    m->addSeparator();
    m->addAction(tr("Calculated field..."), this, [this] { QTimer::singleShot(0, this, [this] { editField(0); }); });
    m->popup(at->mapToGlobal(QPoint(0, at->height() + 2)));
}
void ReportView::fieldMenu(const QPoint& at) {
    auto* i = fields_->itemAt(at);
    if (!i || !i->parent()) return;
    const int col = i->data(0, Qt::UserRole).toInt(), field = i->data(0, Qt::UserRole + 1).toInt();
    Pill p;
    p.col = col; p.field = field; p.total = i->data(0, Qt::UserRole + 2).toBool();
    if (!p.rows()) p = columnPill(*wb_, source_, col, field);
    auto* m = new QMenu(this);
    m->setObjectName("fieldMenu");
    m->setAttribute(Qt::WA_DeleteOnClose);
    if (now()) for (int s = 0; s < kShelves; ++s) if (s != int(Shelf::Filters) || !p.rows()) m->addAction(tr("Add to %1").arg(shelfTitle(Shelf(s), now()->mark == MarkKind::Pie)), this, [this, s, p] { QTimer::singleShot(0, this, [this, s, p] { put(Shelf(s), -1, {-1, 0, p}); }); });
    if (field) {
        m->addSeparator();
        m->addAction(tr("Edit..."), this, [this, field] { QTimer::singleShot(0, this, [this, field] { editField(field); }); })->setObjectName("fieldEdit");
        m->addAction(tr("Delete"), this, [this, field] { QTimer::singleShot(0, this, [this, field] { removeField(field); }); })->setObjectName("fieldRemove");
    }
    m->popup(fields_->viewport()->mapToGlobal(at));
}
void ReportView::listMenu(const QPoint& at) {
    auto* i = list_->itemAt(at);
    if (!i) return;
    const int id = i->data(Qt::UserRole).toInt(), n = list_->row(i);
    auto* m = new QMenu(this);
    m->setObjectName("reportMenu");
    m->setAttribute(Qt::WA_DeleteOnClose);
    auto act = [&](const QString& t, std::function<void()> fn, bool on = true) { m->addAction(t, this, [this, fn] { QTimer::singleShot(0, this, fn); })->setEnabled(on); };
    act(tr("Rename"), [this, id] { rename(id); });
    act(tr("Make a copy"), [this, id] { copy(id); });
    act(tr("Move up"), [this, id] { move(id, -1); }, n > 0);
    act(tr("Move down"), [this, id] { move(id, 1); }, n + 1 < list_->count());
    m->addSeparator();
    act(tr("Delete"), [this, id] { remove(id); });
    m->popup(list_->viewport()->mapToGlobal(at));
}
void ReportView::dashboardMenu(QMenu* m) {
    m->clear();
    if (!now()) return;
    for (auto& f : wb_->interfaces()) for (auto& p : f.pages) if (p.kind == PageKind::Dashboard) {
        const bool has = std::any_of(p.items.begin(), p.items.end(), [&](auto& x) { return x.type == PageItem::Show && x.report == id_; });
        m->addAction(icon("dashboard"), cut(has ? tr("%1 (it is there already)").arg(qs(p.name)) : qs(p.name), fontMetrics()), this, [this, id = p.id] { QTimer::singleShot(0, this, [this, id] { toDashboard(id); }); });
    }
    if (!m->isEmpty()) m->addSeparator();
    m->addAction(icon("plus"), tr("A new dashboard"), this, [this] { QTimer::singleShot(0, this, [this] { toDashboard(0); }); })->setObjectName("toNewDashboard");
}
void ReportView::toDashboard(int page) {
    flush();
    const Report* r = now();
    if (!r) return;
    PageItem x;
    x.type = PageItem::Show;
    x.report = id_;
    if (reportData(*wb_, *r).number()) { x.wide = 3; x.tall = 0; }
    Interfaces all = wb_->interfaces();
    if (!page) {
        Page p = newPage(*wb_, PageKind::Dashboard, r->sheet);
        p.id = page = freePageId(all);
        p.name = ss(tr("%1 dashboard").arg(qs(wb_->sheetName(r->sheet))));
        p.items.clear();
        if (all.empty()) all.push_back({freeInterfaceId(all), ss(tr("Interface")), {}});
        all.front().pages.push_back(p);
    }
    const Page* p = findPage(all, page);
    if (!p) return;
    const_cast<Page*>(p)->items.push_back(x);
    const QString name = qs(p->name);
    change([&] { wb_->setInterfaces(all); });
    emit pageWanted(page);
    emit message(tr("It was added to %1").arg(name));
}
void ReportView::keyPressEvent(QKeyEvent* e) { QWidget::keyPressEvent(e); e->accept(); }  // never reaches the cells
