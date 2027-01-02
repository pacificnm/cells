#include "boardfilter.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QTimer>
#include <algorithm>

#include "parts.h"
#include "report.h"
#include "reportview.h"

using namespace cells;

static QString fieldText(const Workbook& wb, const BoardFilter::Use& u) { return qs(pillName(wb, u.sheet, u.pill())).replace('\n', ' '); }

BoardFilterDialog::BoardFilterDialog(QWidget* parent, const Workbook& wb, const Page& page, const BoardFilter& f) : QDialog(parent), wb_(wb), reports_(boardReports(page)), f_(f) {
    setObjectName("boardFilterDialog");
    setWindowTitle(tr("Filter for the whole dashboard"));
    for (int id : reports_) if (const Report* r = wb.reports().find(id); r && wb.sheet(r->sheet) && std::find(sheets_.begin(), sheets_.end(), r->sheet) == sheets_.end()) sheets_.push_back(r->sheet);
    // The fields of all sheets. The same name in two sheets is there once, if both hold the same kind of thing
    const BoardFilter::Use first = firstUse(wb, f);
    if (first.sheet) fields_.push_back(first);
    for (int s : sheets_) for (auto& u : filterFields(wb, s)) {
        const QString n = fieldText(wb, u);
        if (std::none_of(fields_.begin(), fields_.end(), [&](auto& o) { return !fieldText(wb, o).compare(n, Qt::CaseInsensitive) && filterKind(wb, o) == filterKind(wb, u); })) fields_.push_back(u);
    }

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(18, 16, 18, 16);
    v->setSpacing(6);
    Maker m{v, [] {}};
    QStringList names;
    for (auto& u : fields_) {
        const QString n = fieldText(wb, u);
        const bool twice = std::count_if(fields_.begin(), fields_.end(), [&](auto& o) { return !fieldText(wb, o).compare(n, Qt::CaseInsensitive); }) > 1;
        names << (twice ? tr("%1, in %2").arg(n, qs(wb.sheetName(u.sheet))) : n);
    }
    by_ = m.pick(tr("Filter by"), "globalBy", names, first.sheet ? 0 : -1, [this](int i) { by(i); });
    by_->setPlaceholderText(tr("Choose a column, such as a date"));
    name_ = m.text(tr("Name on the button"), "globalName", f.name, [this](const std::string& s) { f_.name = trim(s); check(); });
    m.head(tr("What it filters"));
    v->addWidget(words(tr("Choose the column to use in each sheet. Untick the report sheets that it should leave alone."), "muted"));
    uses_ = new QScrollArea;
    uses_->setObjectName("globalUses");
    uses_->setWidgetResizable(true);
    uses_->setFrameShape(QFrame::NoFrame);
    uses_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    v->addWidget(uses_, 1);
    if (std::any_of(page.items.begin(), page.items.end(), [](auto& x) { return x.type == PageItem::Plot; }))
        v->addWidget(words(tr("Charts from older versions don't follow it. Make them report sheets first."), "muted"));
    m.head(tr("What it starts with"));
    start_ = m.press({}, "globalStart", [this] {
        auto* d = new FilterDialog(this, wb_, f_);
        d->setAttribute(Qt::WA_DeleteOnClose);
        connect(d, &QDialog::accepted, this, [this, d] { f_.set(d->filter()); check(); });
        d->open();
    });
    bad_ = words({}, "formError");
    bad_->setObjectName("formError");
    v->addWidget(bad_);
    auto* box = new QDialogButtonBox;
    ok_ = box->addButton(f.id ? tr("Save") : tr("Add filter"), QDialogButtonBox::AcceptRole);
    ok_->setObjectName("globalSave");
    ok_->setProperty("primary", true);
    box->addButton(QDialogButtonBox::Cancel);
    if (f.id) {
        auto* gone = box->addButton(tr("Remove filter"), QDialogButtonBox::ResetRole);
        gone->setObjectName("globalRemove");
        gone->setAutoDefault(false);
        connect(gone, &QPushButton::clicked, this, [this] { removed_ = true; accept(); });
    }
    connect(box, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    v->addWidget(box);
    fill();
    const int h = fontMetrics().height();
    resize(std::max(480, h * 30), std::clamp(h * (22 + 2 * int(sheets_.size()) + 2 * int(reports_.size())), h * 26, h * 42));
}
BoardFilter BoardFilterDialog::filter() const {
    BoardFilter f = f_;
    // A column of a sheet that no report sheet here uses would be a surprise later
    std::erase_if(f.uses, [&](auto& u) { return std::find(sheets_.begin(), sheets_.end(), u.sheet) == sheets_.end(); });
    std::erase_if(f.skips, [&](int id) { return std::find(reports_.begin(), reports_.end(), id) == reports_.end(); });
    return f;
}
void BoardFilterDialog::by(int i) {
    const BoardFilter::Use was = firstUse(wb_, f_);
    if (i < 0 || i >= int(fields_.size()) || was == fields_[i]) return;
    f_.uses = matchingFields(wb_, reports_, fields_[i]);
    f_.skips.clear();
    f_.set({});  // the values mean something else there
    fill();
}
void BoardFilterDialog::fill() {
    const int y = uses_->verticalScrollBar()->value();
    auto* w = new QWidget;
    w->setObjectName("globalUsesBox");
    auto* v = new QVBoxLayout(w);
    v->setContentsMargins(0, 4, 8, 4);
    v->setSpacing(5);
    const BoardFilter::Use first = firstUse(wb_, f_);
    if (!first.sheet) v->addWidget(words(tr("Choose what to filter by first."), "muted"));
    else for (int s : sheets_) {
        const ColumnKind kind = filterKind(wb_, first);
        auto fits = std::make_shared<std::vector<BoardFilter::Use>>();
        const BoardFilter::Use* now = f_.use(s);
        for (auto& u : filterFields(wb_, s)) if (filterKind(wb_, u) == kind) fits->push_back(u);
        if (now && usable(wb_, *now) && std::find(fits->begin(), fits->end(), *now) == fits->end()) fits->push_back(*now);
        const auto at = now ? std::find(fits->begin(), fits->end(), *now) : fits->end();
        const bool on = at != fits->end();
        auto* row = new QHBoxLayout;
        auto* n = words(qs(wb_.sheetName(s)), "formHead");
        row->addWidget(n, 1);
        auto* b = new Choice;
        b->setObjectName(QString("globalUse%1").arg(s));
        b->setAccessibleName(tr("Column to use in %1").arg(qs(wb_.sheetName(s))));
        b->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        b->setMinimumContentsLength(16);
        b->addItem(fits->empty() ? tr("Has no such column") : tr("Not filtered"));
        for (auto& u : *fits) b->addItem(fieldText(wb_, u));
        b->setCurrentIndex(on ? int(at - fits->begin()) + 1 : 0);
        b->setEnabled(!fits->empty());
        connect(b, &QComboBox::activated, this, [this, fits, s](int i) {
            std::erase_if(f_.uses, [&](auto& u) { return u.sheet == s; });
            if (i > 0) f_.uses.push_back((*fits)[i - 1]);
            if (!firstUse(wb_, f_).sheet) by_->setCurrentIndex(-1);
            QTimer::singleShot(0, this, [this] { fill(); });
        });
        row->addWidget(b, 1);
        v->addLayout(row);
        for (int id : reports_) if (const Report* r = wb_.reports().find(id); r && r->sheet == s) {
            auto* t = new QCheckBox(fontMetrics().elidedText(qs(reportTitle(wb_, *r)).replace('\n', ' '), Qt::ElideRight, fontMetrics().height() * 22).replace('&', "&&"));
            t->setObjectName(QString("globalReport%1").arg(id));
            t->setChecked(on && f_.reaches(*r));
            t->setEnabled(on);
            connect(t, &QCheckBox::toggled, this, [this, id](bool y) { std::erase(f_.skips, id); if (!y) f_.skips.push_back(id); check(); });
            auto* in = new QHBoxLayout;
            in->setContentsMargins(12, 0, 0, 0);
            in->addWidget(t);
            v->addLayout(in);
        }
        v->addSpacing(6);
    }
    v->addStretch();
    uses_->setWidget(w);
    w->show();
    w->layout()->activate();
    uses_->verticalScrollBar()->setValue(y);
    check();
}
void BoardFilterDialog::check() {
    const BoardFilter::Use first = firstUse(wb_, f_);
    BoardFilter plain = f_;
    plain.name.clear();
    name_->setPlaceholderText(first.sheet ? qs(boardFilterName(wb_, plain)) : QString());
    const QString text = first.sheet ? qs(filterText(boardFilterName(wb_, f_), f_.filter(first))) : tr("Everything");
    start_->setText(fontMetrics().elidedText(text, Qt::ElideRight, fontMetrics().height() * 22).replace('&', "&&"));
    start_->setEnabled(first.sheet);
    const bool any = std::any_of(reports_.begin(), reports_.end(), [&](int id) { const Report* r = wb_.reports().find(id); return r && f_.reaches(*r) && usable(wb_, *f_.use(r->sheet)); });
    bad_->setText(first.sheet && !any ? tr("It has to filter at least one report sheet.") : QString());
    bad_->setVisible(!bad_->text().isEmpty());
    ok_->setEnabled(any);
}
