#include "interfaceview.h"

#include <QAbstractItemModel>
#include <QApplication>
#include <QButtonGroup>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QInputDialog>
#include <QKeyEvent>
#include <QListWidget>
#include <QResizeEvent>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QScrollArea>
#include <QScrollBar>
#include <QTextEdit>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <algorithm>

#include "arrange.h"
#include "celleditors.h"
#include "format.h"
#include "parts.h"
#include "richtext.h"
#include "striplabel.h"
#include "viewpanel.h"

using namespace cells;

namespace {
QToolButton* tool(const char* name, const char* ic, const QString& text, bool worded, const QString& tip = {}) {
    auto* b = new QToolButton;
    b->setObjectName(name);
    if (*ic) b->setIcon(icon(ic));
    b->setText(text);
    b->setAccessibleName(text);
    b->setToolTip(tip.isEmpty() && !worded ? text : tip);
    b->setToolButtonStyle(!worded ? Qt::ToolButtonIconOnly : *ic ? Qt::ToolButtonTextBesideIcon : Qt::ToolButtonTextOnly);
    return b;
}
QStringList spanNames() { return {InterfaceView::tr("Month"), InterfaceView::tr("2 weeks"), InterfaceView::tr("Week"), InterfaceView::tr("3 days"), InterfaceView::tr("Day")}; }
QString columnText(const Workbook& wb, int sheet, int c) { const std::string t = columnTitle(wb, sheet, c); return t.empty() ? InterfaceView::tr("Column %1").arg(qs(colName(c))) : qs(t); }
}  // namespace

// ---- a new page ----

NewPageDialog::NewPageDialog(QWidget* parent, const Workbook& wb, int sheet, int place) : QDialog(parent), wb_(wb) {
    setObjectName("newPage");
    setWindowTitle(place < 0 ? tr("New interface") : tr("New page"));
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(20, 16, 20, 16);
    v->setSpacing(8);
    place_ = new QComboBox;
    place_->setObjectName("pagePlace");
    place_->setAccessibleName(tr("Interface"));
    for (auto& f : wb.interfaces()) place_->addItem(qs(f.name));
    place_->addItem(tr("A new interface"));
    place_->setCurrentIndex(place < 0 ? place_->count() - 1 : place);
    title_ = new QLineEdit(place_->count() == 1 ? tr("Interface") : tr("Interface %1").arg(place_->count()));
    title_->setObjectName("interfaceName");
    title_->setAccessibleName(tr("Name of the interface"));
    if (place_->count() > 1) { v->addWidget(words(tr("Goes in"), "muted")); v->addWidget(place_); }
    nameLabel_ = words(tr("Name of the interface"), "muted");
    v->addWidget(nameLabel_);
    v->addWidget(title_);
    v->addSpacing(6);
    v->addWidget(words(tr("Kind of page"), "formHead"));
    kinds_ = new QButtonGroup(this);
    const std::pair<PageKind, QString> all[] = {{PageKind::Overview, tr("A front page with words, a picture and links to other pages.")}, {PageKind::Calendar, tr("Rows on the days in their date column. Drag them to another day.")},
        {PageKind::Cards, tr("Every row is a card with the columns you choose.")}, {PageKind::Details, tr("A list of rows, and everything about the one you pick.")},
        {PageKind::Dashboard, tr("Charts and totals, from one sheet or several.")}};
    auto* grid = new QGridLayout;
    grid->setSpacing(10);
    for (int i = 0; i < kPageKinds; ++i) {
        auto* t = new LinkTile(pageKindIcon(all[i].first), pageKindTitle(all[i].first), all[i].second);
        t->setObjectName(QString("kind") + pageKindName(all[i].first));
        t->setCheckable(true);
        t->setMinimumWidth(270);
        kinds_->addButton(t, i);
        grid->addWidget(t, i / 2, i % 2);
        connect(t, &QAbstractButton::toggled, t, [t](bool on) { t->chosen = on; t->update(); });
    }
    v->addLayout(grid);
    v->addSpacing(6);
    sheetLabel_ = words(tr("Rows from"), "muted");
    sheet_ = new QComboBox;
    sheet_->setObjectName("pageSheet");
    sheet_->setAccessibleName(tr("Rows from"));
    for (int id : wb.order()) sheet_->addItem(icon("sheet"), qs(wb.sheetName(id)), id);
    sheet_->setCurrentIndex(std::max(0, sheet_->findData(sheet)));
    v->addWidget(sheetLabel_);
    v->addWidget(sheet_);
    note_ = words({}, "muted");
    v->addWidget(note_);
    v->addWidget(words(tr("Name of the page"), "muted"));
    name_ = new QLineEdit;
    name_->setObjectName("pageName");
    name_->setAccessibleName(tr("Name of the page"));
    v->addWidget(name_);
    link_ = new QCheckBox(tr("Add a link to it on the overview"));
    link_->setObjectName("pageLink");
    link_->setChecked(true);
    v->addWidget(link_);
    auto* box = new QDialogButtonBox;
    auto* ok = box->addButton(tr("Create"), QDialogButtonBox::AcceptRole);
    ok->setObjectName("createPage");
    ok->setProperty("primary", true);
    ok->setDefault(true);
    box->addButton(QDialogButtonBox::Cancel);
    connect(box, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    v->addSpacing(6);
    v->addWidget(box);
    connect(name_, &QLineEdit::textEdited, this, [this] { named_ = true; });
    connect(kinds_, &QButtonGroup::idClicked, this, [this] { show_(); });
    connect(place_, &QComboBox::activated, this, [this] { show_(); });
    connect(sheet_, &QComboBox::activated, this, [this] { show_(); });
    // The first page of an interface is often its front page
    kinds_->button(place < 0 || wb.interfaces()[place].pages.empty() ? 0 : 2)->setChecked(true);
    show_();
    if (place < 0) { title_->setFocus(); title_->selectAll(); } else kinds_->checkedButton()->setFocus();
}
void NewPageDialog::show_() {
    const bool over = kind() == PageKind::Overview;
    sheetLabel_->setVisible(!over);
    sheetLabel_->setText(kind() == PageKind::Dashboard ? tr("Starts with charts of") : tr("Rows from"));
    sheet_->setVisible(!over);
    for (QWidget* w : {static_cast<QWidget*>(nameLabel_), static_cast<QWidget*>(title_)}) w->setVisible(place() < 0);
    bool has = false;
    if (place() >= 0) for (auto& p : wb_.interfaces()[place()].pages) has = has || p.kind == PageKind::Overview;
    link_->setVisible(has && !over);
    if (!named_) name_->setText(over ? tr("Overview") : kind() == PageKind::Calendar ? tr("%1 calendar").arg(sheet_->currentText()) : kind() == PageKind::Dashboard ? tr("%1 dashboard").arg(sheet_->currentText()) : sheet_->currentText());
    QString why;
    if (!over && !anyColumns(wb_, sheet())) why = tr("This sheet is empty so far.");
    else if (kind() == PageKind::Calendar && cells::newPage(wb_, PageKind::Calendar, sheet()).dateCol < 0) why = tr("This sheet has no date column yet. You can choose one later.");
    note_->setText(why);
    note_->setVisible(!why.isEmpty());
    adjustSize();
}
PageKind NewPageDialog::kind() const { return PageKind(kinds_->checkedId()); }
int NewPageDialog::sheet() const { return sheet_->currentData().toInt(); }
int NewPageDialog::place() const { return place_->currentIndex() == place_->count() - 1 ? -1 : place_->currentIndex(); }
QString NewPageDialog::interfaceName() const { return title_->text().trimmed(); }
QString NewPageDialog::pageName() const { return name_->text().trimmed(); }
bool NewPageDialog::linked() const { return link_->isVisibleTo(this) && link_->isChecked(); }

// ---- the window's part for interfaces ----

InterfaceView::InterfaceView(QWidget* parent) : QWidget(parent) {
    setObjectName("interfaceView");
    auto* all = new QHBoxLayout(this);
    all->setContentsMargins(0, 0, 0, 0);
    all->setSpacing(0);
    auto* left = new QWidget;
    left->setObjectName("facesLeft");
    left->setAttribute(Qt::WA_StyledBackground);
    left->setFixedWidth(224);
    auto* lv = new QVBoxLayout(left);
    lv->setContentsMargins(8, 8, 8, 8);
    lv->setSpacing(6);
    auto* back = tool("backToSheets", "prev", tr("Back to the sheets"), true);
    connect(back, &QToolButton::clicked, this, &InterfaceView::backWanted);
    lv->addWidget(back, 0, Qt::AlignLeft);
    pages_ = new QTreeWidget;
    pages_->setObjectName("facePages");
    pages_->setAccessibleName(tr("Pages"));
    pages_->setHeaderHidden(true);
    pages_->setRootIsDecorated(false);
    pages_->setIndentation(6);
    pages_->setIconSize({16, 16});
    pages_->setExpandsOnDoubleClick(false);
    pages_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    pages_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(pages_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* i) { if (!busy_ && i && i->data(0, Qt::UserRole).toInt()) { const int id = i->data(0, Qt::UserRole).toInt(); QTimer::singleShot(0, this, [this, id] { openPage(id); }); } });
    connect(pages_, &QWidget::customContextMenuRequested, this, &InterfaceView::pageMenu);
    lv->addWidget(pages_, 1);
    addPage_ = tool("addPage", "plus", tr("New page"), true);
    connect(addPage_, &QToolButton::clicked, this, [this] { int k = -1; if (wb_) findPage(wb_->interfaces(), page_, &k); newPage(k); });
    lv->addWidget(addPage_, 0, Qt::AlignLeft);
    edit_ = tool("editPages", "pencil", tr("Edit"), true);
    connect(edit_, &QToolButton::clicked, this, [this] { edit(!editing_); });
    lv->addWidget(edit_, 0, Qt::AlignLeft);
    all->addWidget(left);
    middle_ = new QWidget;
    middle_->setObjectName("facePage");
    middle_->setAttribute(Qt::WA_StyledBackground);
    mid_ = new QVBoxLayout(middle_);
    mid_->setContentsMargins(0, 0, 0, 0);
    mid_->setSpacing(0);
    all->addWidget(middle_, 1);
    side_ = new QScrollArea;
    side_->setObjectName("faceSide");
    side_->setFrameShape(QFrame::NoFrame);
    side_->setWidgetResizable(true);
    side_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    side_->setFixedWidth(300);
    side_->hide();
    all->addWidget(side_);
    rules_ = new ViewPanel(this);
    rules_->about = tr("Only rows that match are on this page");
    rules_->source = [this] {  // of the page, or of the chart that is picked
        const Page* p = now();
        if (!p) return View();
        if (p->kind != PageKind::Dashboard) return p->filter;
        return sel_ >= 0 && sel_ < int(p->items.size()) ? p->items[sel_].chart.filter : View();
    };
    connect(rules_, &ViewPanel::viewChanged, this, [this](const View& v) {
        set([v, i = sel_](Page& p) {
            if (p.kind == PageKind::Dashboard && (i < 0 || i >= int(p.items.size()))) return;
            View& f = p.kind == PageKind::Dashboard ? p.items[i].chart.filter : p.filter;
            f.all = v.all; f.conditions = v.conditions; f.sets = v.sets;
        }, "filter");
    });
    connect(rules_, &ViewPanel::closed, this, [this] { remakeSide(); });
    typing_ = new QTimer(this);
    typing_->setSingleShot(true);
    typing_->setInterval(400);
    connect(typing_, &QTimer::timeout, this, [this] { if (pending_) { const Edit fn = std::exchange(pending_, nullptr); set(fn, pendingKey_); } });
    finding_ = new QTimer(this);
    finding_->setSingleShot(true);
    finding_->setInterval(180);
    connect(finding_, &QTimer::timeout, this, [this] { fillRows(); });
}
void InterfaceView::setWorkbook(Workbook* wb) {
    typing_->stop();
    pending_ = nullptr;
    finding_->stop();
    rules_->shut();
    if (record_) record_->clear();
    wb_ = wb;
    page_ = 0;
    row_ = sel_ = -1;
    find_.clear();
    editing_ = false;
    listed_.clear();
    drawn_ = {};
    side_->hide();
}
const Page* InterfaceView::now() const { return wb_ ? findPage(wb_->interfaces(), page_) : nullptr; }
void InterfaceView::flush() {
    if (typing_->isActive()) { typing_->stop(); if (pending_) { const Edit fn = std::exchange(pending_, nullptr); set(fn, pendingKey_); } }
    if (rules_->isVisible()) rules_->flush();
    if (record_) record_->flush();
}
void InterfaceView::leave() { flush(); rules_->shut(); }
void InterfaceView::relook() {
    findChild<QToolButton*>("backToSheets")->setIcon(icon("prev"));
    addPage_->setIcon(icon("plus"));
    edit_->setIcon(icon(editing_ ? "check" : "pencil"));
    listed_.clear();
    drawn_ = {};
    if (!wb_ || !isVisible()) return;
    flush();
    fillPages();
    buildPage();
    remakeSide();
}

// ---- changes ----

void InterfaceView::change_(const std::function<void(Interfaces&)>& fn, const QString& key) {
    if (!wb_) return;
    Interfaces all = wb_->interfaces();
    fn(all);
    const uint64_t was = wb_->lastChange();
    busy_ = true;
    change([&] { wb_->setInterfaces(std::move(all)); });
    busy_ = false;
    if (const uint64_t is = wb_->lastChange(); is != was) {
        if (!key.isEmpty() && key == key_ && step_ == was && was) wb_->joinLast();
        step_ = wb_->lastChange();
        key_ = key;
    }
    if (const Page* p = now()) sided_ = *p;
    refresh();
}
void InterfaceView::set(const Edit& fn, const QString& key) {
    change_([&](Interfaces& all) { if (const Page* p = findPage(all, page_)) fn(const_cast<Page&>(*p)); }, key.isEmpty() ? key : key + QString("/%1/%2").arg(page_).arg(sel_));
}
void InterfaceView::later(const Edit& fn, const QString& key) {
    if (pending_ && pendingKey_ != key) { const Edit had = std::exchange(pending_, nullptr); set(had, pendingKey_); }
    pending_ = fn;
    pendingKey_ = key;
    typing_->start();
}
void InterfaceView::refresh() {
    if (!wb_ || busy_ || !isVisible()) return;
    if (!now()) {  // it was deleted, or the change that made it was taken back
        int first = 0;
        for (auto& f : wb_->interfaces()) for (auto& p : f.pages) if (!first && (!p.hidden || editing_)) first = p.id;
        page_ = first;
        row_ = sel_ = -1;
        drawn_ = {};
        remakeSide();
    }
    fillPages();
    const Page* p = now();
    std::vector<std::string> names;
    for (int id : wb_->order()) names.push_back(std::to_string(id) + wb_->sheetName(id));
    const Sheet* s = p ? wb_->sheet(p->sheet) : nullptr;
    const bool moved = names != sheets_ || (s ? s->colType != types_ || s->colTitle != titles_ : !types_.empty() || !titles_.empty());
    // An overview shows the names of other pages, so any of them can matter
    if (!p || !(drawn_ == *p) || moved || p->kind == PageKind::Overview || !head_) {
        sheets_ = names;
        types_ = s ? s->colType : std::map<int, ColumnType>();
        titles_ = s ? s->colTitle : std::map<int, std::string>();
        buildPage();
    } else { fillRows(); showRecord(); }
    if (editing_ && (moved || (p && !(sided_ == *p)))) remakeSide();
    rules_->sync();
}

// ---- the list of pages ----

void InterfaceView::fillPages() {
    const auto& all = wb_->interfaces();
    edit_->setText(editing_ ? tr("Done editing") : tr("Edit"));
    edit_->setAccessibleName(edit_->text());
    edit_->setIcon(icon(editing_ ? "check" : "pencil"));
    edit_->setEnabled(!all.empty());
    addPage_->setVisible(editing_ || all.empty());
    const bool was = std::exchange(busy_, true);
    if (!(listed_ == all) || pages_->property("editing").toBool() != editing_ || !pages_->topLevelItemCount()) {
        listed_ = all;
        pages_->setProperty("editing", editing_);
        pages_->clear();
        for (int k = 0; k < int(all.size()); ++k) {
            auto* top = new QTreeWidgetItem(pages_, {qs(all[k].name)});
            top->setData(0, Qt::UserRole + 1, k);
            top->setFlags(Qt::ItemIsEnabled);
            QFont f = font();
            f.setWeight(QFont::DemiBold);
            top->setFont(0, f);
            for (auto& p : all[k].pages) {
                if (p.hidden && !editing_) continue;
                auto* i = new QTreeWidgetItem(top, {qs(p.name)});
                i->setData(0, Qt::UserRole, p.id);
                i->setData(0, Qt::UserRole + 1, k);
                i->setIcon(0, icon(p.hidden ? QString("hidden") : pageKindIcon(p.kind)));
                i->setToolTip(0, p.hidden ? tr("%1 (hidden)").arg(qs(p.name)).toHtmlEscaped() : qs(p.name).toHtmlEscaped());
                if (p.hidden) i->setForeground(0, Theme::current().mute);
            }
        }
        pages_->expandAll();
    }
    for (int k = 0; k < pages_->topLevelItemCount(); ++k) for (int n = 0; n < pages_->topLevelItem(k)->childCount(); ++n)
        if (auto* i = pages_->topLevelItem(k)->child(n); i->data(0, Qt::UserRole).toInt() == page_ && pages_->currentItem() != i) pages_->setCurrentItem(i);
    if (!page_) pages_->setCurrentItem(nullptr);
    busy_ = was;
}
void InterfaceView::openPage(int id) {
    if (!wb_) return;
    flush();
    if (id && id == page_ && head_ && now() && drawn_ == *now()) return;
    rules_->shut();
    if (findPage(wb_->interfaces(), id)) page_ = id;
    row_ = sel_ = -1;
    find_.clear();
    drawn_ = {};
    if (head_) { head_->hide(); head_->deleteLater(); head_ = nullptr; record_ = nullptr; }
    refresh();
    if (editing_) remakeSide();
}
void InterfaceView::edit(bool on) {
    flush();
    editing_ = on && wb_ && !wb_->interfaces().empty();
    sel_ = -1;
    rules_->shut();
    side_->setVisible(editing_);
    if (const Page* p = now(); p && p->hidden && !editing_) page_ = 0;
    drawn_ = {};
    refresh();
    if (editing_) remakeSide();
}
void InterfaceView::newPage(int place) {
    if (!wb_) return;
    flush();
    const Page* p = now();
    if (place >= 0 ? wb_->interfaces()[place].pages.size() >= size_t(kMaxPages) : wb_->interfaces().size() >= size_t(kMaxInterfaces)) { emit message(tr("There are too many already")); return; }
    auto* d = new NewPageDialog(window(), *wb_, p && p->sheet ? p->sheet : property("sheet").toInt(), place);
    d->setAttribute(Qt::WA_DeleteOnClose);
    connect(d, &QDialog::accepted, this, [this, d] { addPage(d->place(), d->interfaceName(), d->kind(), d->sheet(), d->pageName(), d->linked()); });
    d->open();
}
int InterfaceView::addPage(int place, const QString& title, PageKind k, int sheet, const QString& name, bool linked) {
    if (!wb_) return 0;
    Page p = cells::newPage(*wb_, k, sheet);
    p.id = freePageId(wb_->interfaces());
    p.name = ss(name.isEmpty() ? pageKindTitle(k) : name);
    change_([&](Interfaces& all) {
        if (place < 0 || place >= int(all.size())) { all.push_back({freeInterfaceId(all), ss(title.isEmpty() ? tr("Interface") : title), {}}); place = int(all.size()) - 1; }
        auto& pages = all[place].pages;
        if (k == PageKind::Overview) {  // starts with links to the pages there are
            PageItem g;
            g.type = PageItem::Group;
            g.title = ss(tr("Pages"));
            p.items.push_back(g);
            for (auto& o : pages) if (o.kind != PageKind::Overview) { PageItem l; l.type = PageItem::PageLink; l.page = o.id; p.items.push_back(l); }
        } else if (linked) for (auto& o : pages) if (o.kind == PageKind::Overview) {
            // After the last link that isn't in the column at the right
            size_t at = 0;
            bool side = false;
            for (size_t i = 0; i < o.items.size(); ++i) { if (o.items[i].type == PageItem::Group) side = o.items[i].side; if (!side) at = i + 1; }
            PageItem l;
            l.type = PageItem::PageLink;
            l.page = p.id;
            o.items.insert(o.items.begin() + at, l);
            break;
        }
        pages.push_back(p);
    });
    if (!isVisible()) { page_ = p.id; return p.id; }
    editing_ = true;
    side_->show();
    openPage(p.id);
    return p.id;
}
void InterfaceView::pageMenu(const QPoint& at) {
    auto* i = pages_->itemAt(at);
    if (!i || !wb_) return;
    const int id = i->data(0, Qt::UserRole).toInt(), k = i->data(0, Qt::UserRole + 1).toInt();
    if (k >= int(wb_->interfaces().size())) return;
    const Page* p = findPage(wb_->interfaces(), id);
    const auto& f = wb_->interfaces()[k];
    int n = 0;
    while (p && f.pages[n].id != id) ++n;
    QMenu m;
    if (p) {
        m.addAction(tr("Edit page"), this, [=, this] { openPage(id); edit(true); });
        m.addAction(p->hidden ? tr("Show again") : tr("Hide"), this, [=, this] { change_([&](Interfaces& all) { auto& x = const_cast<Page&>(*findPage(all, id)); x.hidden = !x.hidden; }); });
        m.addAction(tr("Duplicate"), this, [=, this] { duplicate(id); });
    } else m.addAction(tr("New page..."), this, [=, this] { newPage(k); });
    m.addAction(tr("Rename..."), this, [=, this] { rename(k, id); });
    m.addSeparator();
    m.addAction(tr("Move up"), this, [=, this] { move(k, id, -1); })->setEnabled(p ? n > 0 : k > 0);
    m.addAction(tr("Move down"), this, [=, this] { move(k, id, 1); })->setEnabled(p ? n + 1 < int(f.pages.size()) : k + 1 < int(wb_->interfaces().size()));
    m.addSeparator();
    m.addAction(p ? tr("Delete page") : tr("Delete interface"), this, [=, this] { remove(k, id); });
    m.exec(pages_->viewport()->mapToGlobal(at));
}
void InterfaceView::rename(int k, int id) {
    const Page* p = findPage(wb_->interfaces(), id);
    bool ok = false;
    const QString name = QInputDialog::getText(this, p ? tr("Rename page") : tr("Rename interface"), tr("Name:"), QLineEdit::Normal, qs(p ? p->name : wb_->interfaces()[k].name), &ok).trimmed();
    if (!ok || name.isEmpty()) return;
    change_([&](Interfaces& all) { if (const Page* x = findPage(all, id)) const_cast<Page*>(x)->name = ss(name); else if (k < int(all.size())) all[k].name = ss(name); });
}
void InterfaceView::remove(int k, int id) {
    flush();
    const bool page = findPage(wb_->interfaces(), id);
    change_([&](Interfaces& all) { if (page) std::erase_if(all[k].pages, [id](auto& p) { return p.id == id; }); else all.erase(all.begin() + k); });
    emit message(page ? tr("Page deleted. Undo brings it back.") : tr("Interface deleted. Undo brings it back."));
    if (wb_->interfaces().empty()) edit(false);
}
void InterfaceView::move(int k, int id, int by) {
    change_([&](Interfaces& all) {
        if (!findPage(all, id)) { if (k + by >= 0 && k + by < int(all.size())) std::swap(all[k], all[k + by]); return; }
        auto& l = all[k].pages;
        const int n = int(std::find_if(l.begin(), l.end(), [id](auto& p) { return p.id == id; }) - l.begin());
        if (n + by >= 0 && n + by < int(l.size())) std::swap(l[n], l[n + by]);
    });
}
void InterfaceView::duplicate(int id) {
    flush();
    int made = 0;
    change_([&](Interfaces& all) {
        made = freePageId(all);
        for (auto& f : all) for (size_t i = 0; i < f.pages.size(); ++i) if (f.pages[i].id == id) {
            Page p = f.pages[i];
            p.id = made;
            p.name = ss(tr("%1 copy").arg(qs(p.name)));
            f.pages.insert(f.pages.begin() + i + 1, p);
            return;
        }
    });
    if (made) openPage(made);
}

// ---- the page ----

bool InterfaceView::adds(const Page& p) const { return p.adds && wb_->sheet(p.sheet) && anyColumns(*wb_, p.sheet); }
void InterfaceView::buildPage() {
    const QPoint kept = head_ && head_->findChild<QScrollArea*>("overviewScroll") ? QPoint(0, head_->findChild<QScrollArea*>("overviewScroll")->verticalScrollBar()->value()) : QPoint();
    const bool turned = calendar_ && drawn_.id == page_ && now() && drawn_.span == now()->span;
    const Span span = calendar_ ? calendar_->span() : Span::Month;
    const QDate day = calendar_ ? calendar_->day() : QDate();
    if (record_) record_->flush();
    if (head_) { head_->hide(); head_->deleteLater(); }  // one of its controls may be busy
    record_ = nullptr;
    for (QPointer<QWidget> w : {QPointer<QWidget>(cards_), QPointer<QWidget>(calendar_), QPointer<QWidget>(names_)}) if (w) w->disconnect(this);
    for (auto& [c, i] : charts_) if (c) c->disconnect(this);
    charts_.clear();
    cards_ = nullptr; calendar_ = nullptr; names_ = nullptr; search_ = nullptr; period_ = nullptr; empty_ = nullptr; undated_ = nullptr; recordBox_ = nullptr; position_ = nullptr;
    head_ = new QWidget;
    mid_->addWidget(head_);
    auto* v = new QVBoxLayout(head_);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    const Page* at = now();
    if (!at) {
        drawn_ = {};
        auto* t = words(wb_->interfaces().empty() ? tr("No interfaces yet") : tr("No pages yet"), "formTitle");
        auto* n = words(tr("An interface shows the rows of your sheets as a calendar, as cards, one at a time, or as charts, with a front page that leads to them."), "muted");
        for (auto* l : {t, n}) l->setAlignment(Qt::AlignCenter);
        auto* b = new QPushButton(wb_->interfaces().empty() ? tr("New interface") : tr("New page"));
        b->setObjectName("firstPage");
        b->setProperty("primary", true);
        connect(b, &QPushButton::clicked, this, [this] { newPage(int(wb_->interfaces().size()) - 1); });
        v->addStretch(2);
        v->addWidget(t);
        v->addSpacing(6);
        n->setMaximumWidth(460);
        auto* c = new QHBoxLayout;
        c->addStretch(); c->addWidget(n, 10); c->addStretch();
        v->addLayout(c);
        v->addSpacing(16);
        v->addWidget(b, 0, Qt::AlignHCenter);
        v->addStretch(3);
        return;
    }
    const Page p = drawn_ = *at;
    if (p.kind == PageKind::Overview || p.kind == PageKind::Dashboard) {
        if (p.kind == PageKind::Overview) buildOverview(v, p); else buildBoard(v, p);
        if (auto* s = head_->findChild<QScrollArea*>("overviewScroll"); s && kept.y()) { s->widget()->adjustSize(); QTimer::singleShot(0, s, [s, y = kept.y()] { s->verticalScrollBar()->setValue(y); }); }
        return;
    }
    // The name, what people can do, then the rows
    auto* bar = new QWidget;
    bar->setObjectName("facePageBar");
    auto* row = new QHBoxLayout(bar);
    row->setContentsMargins(18, 12, 14, 8);
    row->setSpacing(6);
    auto* title = new StripLabel("facePageTitle");
    title->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    title->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    title->setMinimumWidth(80);
    row->addWidget(title, 1);
    title->setText(qs(p.name));  // it shows itself, so it needs its place first
    v->addWidget(bar);
    if (!p.about.empty()) { auto* a = formatted(p.about, font()); a->setObjectName("faceAbout"); a->setContentsMargins(18, 0, 18, 8); v->addWidget(a); }
    if (!wb_->sheet(p.sheet)) {
        auto* n = words(tr("The sheet this page showed was deleted. Undo brings it back, or choose another one under Edit."), "muted");
        n->setObjectName("noSheet");
        n->setAlignment(Qt::AlignCenter);
        v->addStretch(); v->addWidget(n); v->addStretch(2);
        return;
    }
    if (p.kind == PageKind::Calendar) {
        calendar_ = new CalendarView;
        auto* back = tool("calendarBack", "prev", tr("Back"), false);
        auto* today = tool("calendarToday", "", tr("Today"), true);
        auto* on = tool("calendarNext", "next", tr("Forward"), false);
        period_ = new QLabel;
        period_->setObjectName("calendarTitle");
        auto* which = new QComboBox;
        which->setObjectName("calendarSpan");
        which->setAccessibleName(tr("Time to show"));
        which->addItems(spanNames());
        undated_ = tool("noDate", "", {}, true, tr("Rows without a date"));
        undated_->hide();
        auto* v2 = calendar_.data();
        connect(back, &QToolButton::clicked, v2, [v2] { v2->step(-1); });
        connect(on, &QToolButton::clicked, v2, [v2] { v2->step(1); });
        connect(today, &QToolButton::clicked, v2, [v2] { v2->go(v2->span(), QDate::currentDate()); });
        connect(which, &QComboBox::activated, v2, [v2](int i) { v2->go(Span(i), v2->day()); });
        connect(v2, &CalendarView::turned, this, [this, v2, which] { if (period_) period_->setText(v2->title()); which->setCurrentIndex(int(v2->span())); });
        connect(v2, &CalendarView::picked, this, &InterfaceView::openRow);
        connect(v2, &CalendarView::moved, this, [this](int r, int days) { if (const Page* q = now()) { const Page page = *q; change([&] { moveDays(*wb_, page, r, days); }); } });
        connect(v2, &CalendarView::addWanted, this, [this](const QDate& d) {
            const Page* q = now();
            if (!q || !adds(*q)) return;
            Answers a;
            const ColumnType t = formType(*wb_, q->sheet, q->dateCol);
            a[q->dateCol] = {editText(Value::number(serialOfDay(d)), t.format), {}};
            emit addWanted(q->sheet, a);
        });
        connect(undated_, &QToolButton::clicked, this, [this] {
            auto* m = new QMenu(this);
            m->setObjectName("undatedMenu");
            m->setAttribute(Qt::WA_DeleteOnClose);
            const Page* q = now();
            std::set<int> dated;
            for (auto& e : dayEntries(*wb_, *q, rows_)) dated.insert(e.row);
            int k = 0;
            for (int r : rows_) if (!dated.count(r)) {
                if (++k > 40) { m->addAction(tr("And more. Search to find them."))->setEnabled(false); break; }
                const std::string n = rowName(*wb_, q->sheet, r);
                connect(m->addAction(n.empty() ? tr("Row %1").arg(r + 1) : fontMetrics().elidedText(qs(n), Qt::ElideRight, 300).replace('&', "&&")), &QAction::triggered, this, [this, r] { openRow(r); });
            }
            m->popup(undated_->mapToGlobal(QPoint(0, undated_->height())));
        });
        for (QWidget* w : {static_cast<QWidget*>(period_), static_cast<QWidget*>(back), static_cast<QWidget*>(today), static_cast<QWidget*>(on), static_cast<QWidget*>(which), static_cast<QWidget*>(undated_)}) row->addWidget(w);
        v2->go(turned ? span : p.span, turned ? day : QDate::currentDate());
    }
    if (p.searches) {
        search_ = new QLineEdit(find_);
        search_->setObjectName("faceSearch");
        search_->setPlaceholderText(tr("Search"));
        search_->setAccessibleName(tr("Search"));
        search_->setClearButtonEnabled(true);
        search_->setFixedWidth(170);
        connect(search_, &QLineEdit::textChanged, this, [this](const QString& t) { find_ = t; finding_->start(); });
        row->addWidget(search_);
    } else find_.clear();
    if (adds(p)) {
        auto* b = tool("faceAdd", "plus", tr("Add"), true, tr("Add a row with the sheet's form"));
        connect(b, &QToolButton::clicked, this, [this] { if (const Page* q = now()) emit addWanted(q->sheet, {}); });
        row->addWidget(b);
    }
    auto* body = new QHBoxLayout;
    body->setSpacing(0);
    v->addLayout(body, 1);
    auto* rows = new QWidget;
    auto* rv = new QVBoxLayout(rows);
    rv->setContentsMargins(0, 0, 0, 0);
    empty_ = words({}, "muted");
    empty_->setObjectName("faceEmpty");
    empty_->setAlignment(Qt::AlignCenter);
    empty_->setContentsMargins(16, 30, 16, 30);
    empty_->hide();
    rv->addWidget(empty_);
    if (p.kind == PageKind::Cards) {
        cards_ = new CardsView;
        connect(cards_, &CardsView::picked, this, &InterfaceView::openRow);
        rv->addWidget(cards_, 1);
    } else if (calendar_) rv->addWidget(calendar_, 1);
    else {
        names_ = new NameList;
        connect(names_, &NameList::picked, this, &InterfaceView::openRow);
        rv->addWidget(names_, 1);
        rows->setFixedWidth(270);
        rows->setObjectName("nameSide");
        rows->setAttribute(Qt::WA_StyledBackground);
    }
    rv->addStretch(0);
    const bool list = p.kind == PageKind::Details;
    body->addWidget(rows, list ? 0 : 1);
    recordBox_ = new QWidget;
    recordBox_->setObjectName(list ? "recordPage" : "recordSide");
    recordBox_->setAttribute(Qt::WA_StyledBackground);
    if (!list) recordBox_->setFixedWidth(400);
    auto* rb = new QVBoxLayout(recordBox_);
    rb->setContentsMargins(0, 0, 0, 0);
    rb->setSpacing(0);
    auto* tools = new QHBoxLayout;
    tools->setContentsMargins(12, 6, 10, 2);
    tools->setSpacing(2);
    auto* prev = tool("recordPrev", "up", tr("Row before"), false);
    auto* next = tool("recordNext", "down", tr("Next row"), false);
    position_ = words({}, "muted");
    position_->setWordWrap(false);
    auto* go = tool("recordInSheet", "sheet", tr("Show in the sheet"), false);
    auto step = [this](int by) { const auto i = std::find(rows_.begin(), rows_.end(), row_); if (i == rows_.end()) { if (!rows_.empty()) openRow(rows_[0]); return; } const int n = int(i - rows_.begin()) + by; if (n >= 0 && n < int(rows_.size())) openRow(rows_[n]); };
    connect(prev, &QToolButton::clicked, this, [step] { step(-1); });
    connect(next, &QToolButton::clicked, this, [step] { step(1); });
    connect(go, &QToolButton::clicked, this, [this] { if (const Page* q = now()) emit rowWanted(q->sheet, row_); });
    tools->addWidget(prev); tools->addWidget(next); tools->addWidget(position_); tools->addStretch(); tools->addWidget(go);
    if (!list) { auto* x = tool("recordClose", "x", tr("Close (Esc)"), false); connect(x, &QToolButton::clicked, this, [this] { openRow(-1); }); tools->addWidget(x); }
    rb->addLayout(tools);
    auto* scroll = new QScrollArea;
    scroll->setObjectName("recordScroll");
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* in = new QWidget;
    in->setObjectName("recordIn");
    auto* ih = new QHBoxLayout(in);
    ih->setContentsMargins(20, 6, 20, 24);
    record_ = new RecordView(change);
    record_->setMaximumWidth(1000);
    connect(record_, &RecordView::rowWanted, this, &InterfaceView::rowWanted);
    connect(record_, &RecordView::message, this, &InterfaceView::message);
    ih->addWidget(record_, 1);
    scroll->setWidget(in);
    rb->addWidget(scroll, 1);
    body->addWidget(recordBox_, list ? 1 : 0);
    recordBox_->hide();
    scroll->viewport()->installEventFilter(this);
    head_->installEventFilter(this);
    fillRows();
    showRecord();
}
// Makes do with less room: no list of names, and fewer fields beside each other
bool InterfaceView::eventFilter(QObject* o, QEvent* e) {
    if (e->type() == QEvent::Resize) {
        const int w = static_cast<QResizeEvent*>(e)->size().width();
        if (o == head_) { if (auto* n = head_->findChild<QWidget*>("nameSide")) n->setVisible(w >= 560); }
        else if (record_) record_->fit(w - 40);
    }
    return QWidget::eventFilter(o, e);
}
void InterfaceView::fillRows() {
    finding_->stop();
    const Page* at = now();
    if (at) for (auto& [c, i] : charts_) if (c && i < int(at->items.size())) c->setChart(*wb_, at->items[i], chartData(*wb_, at->items[i].chart));
    if (!at || at->kind == PageKind::Overview || at->kind == PageKind::Dashboard || !wb_->sheet(at->sheet)) { rows_.clear(); return; }
    const Page p = *at;
    rows_ = pageRows(*wb_, p, ss(find_));
    if (cards_) { cards_->setRows(wb_, p, rows_); cards_->setVisible(!rows_.empty()); }
    int undated = 0;
    if (calendar_) {
        const bool can = p.dateCol >= 0;
        calendar_->setVisible(can);
        calendar_->setRows(wb_, p, rows_, adds(p) && can && !worksItOut(*wb_, p.sheet, p.dateCol));
        if (can) undated = int(rows_.size() - dayEntries(*wb_, p, rows_).size());
        undated_->setText(tr("No date (%1)").arg(undated));
        undated_->setVisible(undated > 0 && p.opens);
        period_->setText(calendar_->title());
    }
    if (names_) {
        names_->setRows(wb_, p, rows_);
        names_->setVisible(!rows_.empty());
        // Something is always open here
        if (std::find(rows_.begin(), rows_.end(), row_) == rows_.end() && (row_ < 0 || !find_.trimmed().isEmpty())) { row_ = rows_.empty() ? -1 : rows_[0]; showRecord(); }
        names_->setOpen(row_);
    }
    const bool none = calendar_ ? p.dateCol < 0 : rows_.empty();
    empty_->setText(calendar_ ? tr("This page needs a column with dates. Choose Edit, then the column to use.") : !find_.trimmed().isEmpty() ? tr("Nothing matches your search.") : p.filter.filters() ? tr("No rows match this page's filter.") : tr("There are no rows yet."));
    empty_->setVisible(none);
    showPlace();
}
void InterfaceView::showPlace() {  // which row of how many is open
    if (!position_) return;
    const int n = int(rows_.size()), i = int(std::find(rows_.begin(), rows_.end(), row_) - rows_.begin());
    position_->setText(i == n ? QString() : tr("%1 of %2").arg(i + 1).arg(n));
    if (auto* b = head_->findChild<QToolButton*>("recordPrev")) b->setEnabled(i == n ? n : i > 0);
    if (auto* b = head_->findChild<QToolButton*>("recordNext")) b->setEnabled(i == n ? n : i + 1 < n);
}
std::vector<PageItem> InterfaceView::layoutOf(const Page& p, int* columns) const {
    const Page* d = p.kind == PageKind::Details ? &p : p.details ? findPage(wb_->interfaces(), p.details) : nullptr;
    *columns = p.kind == PageKind::Details ? p.columns : 1;  // the side is narrow
    if (d) return d->items;
    std::vector<PageItem> all;
    for (int c : pageColumns(*wb_, p.sheet)) { PageItem i; i.col = c; all.push_back(i); }
    return all;
}
void InterfaceView::showRecord() {
    const Page* p = now();
    if (!record_ || !p) return;
    const bool on = row_ >= 0 && row_ < nextRow(*wb_->sheet(p->sheet)) && (p->opens || p->kind == PageKind::Details);
    if (!on) row_ = -1;
    recordBox_->setVisible(on);
    if (on) { int n = 1; const auto l = layoutOf(*p, &n); const Page q = *p; record_->open(wb_, q.sheet, row_, l, n, q.edits); }
    if (cards_) cards_->setOpen(row_);
    if (calendar_) calendar_->setOpen(row_);
    showPlace();
}
void InterfaceView::openRow(int row) {
    if (!now() || !record_) return;
    record_->flush();
    if (!now() || !record_) return;
    const bool other = row != row_;
    row_ = row;
    showRecord();
    if (names_) names_->setOpen(row_);
    if (other && recordBox_) if (auto* s = recordBox_->findChild<QScrollArea*>("recordScroll")) s->verticalScrollBar()->setValue(0);
    if (row < 0) { if (cards_) cards_->setFocus(); if (calendar_) calendar_->setFocus(); }
}
void InterfaceView::findText() { if (search_) { search_->setFocus(); search_->selectAll(); } }
void InterfaceView::keyPressEvent(QKeyEvent* e) {
    if (e->key() == Qt::Key_Escape && row_ >= 0 && !names_) { openRow(-1); return; }
    QWidget::keyPressEvent(e);
}
void InterfaceView::follow(const PageItem& i) {
    if (i.type == PageItem::PageLink) { const int id = i.page; QTimer::singleShot(0, this, [this, id] { openPage(id); }); }
    else openAddress(qs(i.url));
}
void InterfaceView::buildOverview(QVBoxLayout* v, const Page& p) {
    auto* scroll = new QScrollArea;
    scroll->setObjectName("overviewScroll");
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    auto* all = new QWidget;
    all->setObjectName("formPage");
    all->setAttribute(Qt::WA_StyledBackground);
    auto* outer = new QVBoxLayout(all);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);
    if (const QImage i = picture(p.cover); !i.isNull()) { auto* c = new Cover(i); c->setFixedHeight(200); outer->addWidget(c); }
    auto* wide = new QHBoxLayout;
    wide->setContentsMargins(32, 26, 32, 32);
    wide->setSpacing(32);
    auto* main = new QWidget;
    main->setMaximumWidth(900);
    auto* mv = new QVBoxLayout(main);
    mv->setContentsMargins(0, 0, 0, 0);
    mv->setSpacing(10);
    if (const QImage i = picture(p.logo); !i.isNull()) {
        auto* l = new QLabel;
        QPixmap px = QPixmap::fromImage(i).scaled(i.size().scaled(QSize(200, 64).boundedTo(i.size()), Qt::KeepAspectRatio) * devicePixelRatioF(), Qt::KeepAspectRatio, Qt::SmoothTransformation);
        px.setDevicePixelRatio(devicePixelRatioF());
        l->setPixmap(px);
        l->setObjectName("overviewLogo");
        mv->addWidget(l);
    }
    auto* t = words(qs(p.name), "overviewTitle");
    mv->addWidget(t);
    if (!p.about.empty()) { auto* a = formatted(p.about, font()); a->setObjectName("faceAbout"); mv->addWidget(a); }
    auto* right = new QWidget;
    right->setFixedWidth(250);
    auto* sv = new QVBoxLayout(right);
    sv->setContentsMargins(0, 0, 0, 0);
    sv->setSpacing(8);
    bool any = false, side = false;
    TileGrid* grid = nullptr;
    QVBoxLayout* to = mv;  // the page, its right side, or the colored box of a section
    for (int i = 0; i < int(p.items.size()); ++i) {
        const PageItem x = p.items[i];
        if (x.type == PageItem::Group) side = x.side;
        if (x.type == PageItem::Words) side = false;
        any = any || side;
        if (x.type == PageItem::Group || x.type == PageItem::Words) {
            grid = nullptr;
            const bool blank = x.title.empty() && x.text.empty();
            to = side ? sv : mv;
            if (!side) to->addSpacing(14);
            if (x.color >= 0) { auto* on = to; on->addWidget(sectionBox(x.color, &to)); to->setSpacing(side ? 8 : 10); if (side) to->setContentsMargins(10, 10, 10, 10); }
            if (!x.title.empty() || (blank && editing_)) to->addWidget(words(x.title.empty() ? tr("No title") : qs(x.title), x.title.empty() ? "muted" : side ? "formHead" : "formSectionTitle"));
            if (!x.text.empty()) to->addWidget(words(qs(x.text), x.type == PageItem::Words ? nullptr : "muted"));
            continue;
        }
        const Page* target = x.type == PageItem::PageLink ? findPage(wb_->interfaces(), x.page) : nullptr;
        if (x.type == PageItem::PageLink && (!target || (target->hidden && !editing_))) continue;
        const QString title = !x.title.empty() ? qs(x.title) : target ? qs(target->name) : x.url.empty() ? tr("Link") : qs(x.url);
        auto* b = new LinkTile(target ? pageKindIcon(target->kind) : QString("open"), title, qs(x.text), side);
        b->setObjectName(QString("tile%1").arg(i));
        b->chosen = editing_ && sel_ == i;
        connect(b, &QAbstractButton::clicked, this, [this, x, i] { if (editing_) QTimer::singleShot(0, this, [this, i] { sel_ = i; buildPage(); remakeSide(); }); else follow(x); });
        if (side) { to->addWidget(b); continue; }
        if (!grid) { grid = new TileGrid; to->addWidget(grid); }
        grid->add(b);
    }
    mv->addStretch();
    sv->addStretch();
    wide->addStretch(1);
    wide->addWidget(main, 100);
    if (any) wide->addWidget(right, 0, Qt::AlignTop); else delete right;
    wide->addStretch(1);
    outer->addLayout(wide, 1);
    scroll->setWidget(all);
    v->addWidget(scroll);
}

// ---- settings ----

void InterfaceView::remakeSide() { QTimer::singleShot(0, this, [this] { buildSide(); }); }
void InterfaceView::buildSide() {
    if (!editing_ || !wb_) { side_->hide(); return; }
    const int y = side_->verticalScrollBar()->value();
    if (auto* old = side_->takeWidget()) { old->hide(); old->disconnect(this); old->deleteLater(); }
    items_ = nullptr;
    filter_ = nullptr;
    auto* w = new QWidget;
    w->setObjectName("formSettings");
    w->setAttribute(Qt::WA_StyledBackground);
    auto* v = new QVBoxLayout(w);
    v->setContentsMargins(14, 12, 14, 16);
    v->setSpacing(6);
    if (const Page* at = now()) {
        const Page p = sided_ = *at;
        if (sel_ >= int(p.items.size())) sel_ = -1;
        Maker m{v, [] {}};
        v->addWidget(words(tr("%1 page").arg(pageKindTitle(p.kind)), "formHead"));
        m.text(tr("Name"), "faceName", p.name, [this](const std::string& s) { if (!trim(s).empty()) later([s](Page& p) { p.name = s; }, "name"); });
        v->addWidget(words(tr("Description"), "muted"));
        auto* about = richBox({}, p.about, font(), 74);
        about->setObjectName("faceAboutEdit");
        about->setAccessibleName(tr("Description"));
        v->addWidget(richTools(about));
        v->addWidget(about);
        connect(about, &QTextEdit::textChanged, this, [this, about] {
            const std::string rich = toRich(about->document()), plain = plainOf(about->document());
            later([t = !rich.empty() ? rich : plain.empty() ? std::string() : "<p>" + richEscape(plain) + "</p>"](Page& p) { p.about = t; }, "about");
        });
        if (p.kind == PageKind::Overview) sideForOverview(v, p); else if (p.kind == PageKind::Dashboard) sideForBoard(v, p); else sideForRows(v, p);
        m.head(tr("This page"));
        m.tick(tr("Hide it from the list"), "faceHidden", p.hidden, [this](bool y) { set([y](Page& p) { p.hidden = y; }); });
        m.press(tr("Duplicate page"), "faceCopy", [this] { QTimer::singleShot(0, this, [this] { duplicate(page_); }); });
        m.press(tr("Delete page"), "faceDelete", [this] { QTimer::singleShot(0, this, [this] { int k = 0; if (findPage(wb_->interfaces(), page_, &k)) remove(k, page_); }); });
    }
    v->addStretch();
    side_->setWidget(w);
    side_->show();
    w->show();
    side_->setFixedWidth(std::clamp(w->minimumSizeHint().width() + side_->verticalScrollBar()->sizeHint().width() + 2, 300, 460));
    w->layout()->activate();
    side_->verticalScrollBar()->setValue(y);
}
void InterfaceView::sideForRows(QVBoxLayout* v, const Page& p) {
    Maker m{v, [] {}};
    const auto& order = wb_->order();
    QStringList names;
    for (int id : order) names << qs(wb_->sheetName(id));
    const int at = int(std::find(order.begin(), order.end(), p.sheet) - order.begin());
    m.head(tr("Rows"));
    m.pick(tr("From the sheet"), "faceSheet", names, at < int(order.size()) ? at : -1, [this](int i) {
        const int id = wb_->order()[i];
        row_ = sel_ = -1;
        set([this, id](Page& p) {  // columns mean something else there, so it starts over
            if (p.sheet == id) return;
            Page n = cells::newPage(*wb_, p.kind, id);
            n.id = p.id; n.name = p.name; n.about = p.about; n.hidden = p.hidden; n.span = p.span; n.size = p.size; n.opens = p.opens; n.edits = p.edits; n.adds = p.adds; n.searches = p.searches;
            p = n;
        });
        remakeSide();
    });
    const Sheet* s = wb_->sheet(p.sheet);
    if (!s) return;
    const int cols = columnsInUse(*wb_, p.sheet);
    // A column, or none
    auto column = [&](const QString& label, const char* name, int now, const QString& none, std::function<bool(int)> fits, std::function<void(Page&, int)> put) {
        auto ids = std::make_shared<std::vector<int>>();
        QStringList l;
        int here = 0;
        if (!none.isEmpty()) { ids->push_back(-1); l << none; }
        for (int c = 0; c < std::max(cols, now + 1); ++c) if (c == now || fits(c)) { if (c == now) here = int(ids->size()); ids->push_back(c); l << columnText(*wb_, p.sheet, c); }
        auto* b = m.pick(label, name, l, now < 0 && none.isEmpty() ? -1 : here, [this, ids, put](int i) { set([c = (*ids)[i], put](Page& p) { put(p, c); }); remakeSide(); });
        if (l.isEmpty()) { b->setEnabled(false); b->setPlaceholderText(tr("There is none in this sheet")); }
        else if (now < 0) b->setPlaceholderText(tr("Choose a column"));
        return b;
    };
    const auto any = [](int) { return true; };
    const auto dates = [&](int c) { return formType(*wb_, p.sheet, c).dated(); };
    const auto picks = [&](int c) { const auto* t = wb_->lookType(p.sheet, c); return t && t->kind == Kind::Select; };
    if (p.kind == PageKind::Calendar) {
        column(tr("Date"), "faceDate", p.dateCol, {}, dates, [](Page& p, int c) { p.dateCol = c; });
        column(tr("Last day, for rows that take longer"), "faceEnd", p.endCol, tr("None"), dates, [](Page& p, int c) { p.endCol = c; });
    }
    filter_ = tool("faceFilter", "filter", {}, true);
    const auto f = p.filter.filterCols();
    filter_->setText(f.empty() ? tr("Filter") : f.size() == 1 ? tr("Filtered by %1").arg(fontMetrics().elidedText(columnText(*wb_, p.sheet, f[0]), Qt::ElideRight, 140)) : tr("Filtered by %1 columns").arg(f.size()));
    filter_->setAccessibleName(filter_->text());
    connect(filter_, &QToolButton::clicked, this, [this] { if (const Page* q = now()) { if (rules_->isVisible()) rules_->shut(); else { rules_->about = tr("Only rows that match are on this page"); rules_->open(wb_, q->sheet, ViewPanel::Filter, filter_, 0); } } });
    v->addSpacing(4);
    v->addWidget(filter_, 0, Qt::AlignLeft);
    if (p.kind != PageKind::Calendar) {
        column(tr("Sorted by"), "faceSort", p.sortCol, tr("The order in the sheet"), any, [](Page& p, int c) { p.sortCol = c; });
        if (p.sortCol >= 0) m.pick(tr("Order"), "faceOrder", {tr("Smallest or A first"), tr("Largest or Z first")}, p.descending, [this](int i) { set([i](Page& p) { p.descending = i == 1; }); });
    }
    m.head(tr("Look"));
    if (p.kind == PageKind::Calendar) m.pick(tr("Shows at first"), "faceSpan", spanNames(), int(p.span), [this](int i) { set([i](Page& p) { p.span = Span(i); }); });
    if (p.kind != PageKind::Details) column(tr("Color from"), "faceColor", p.colorCol, tr("None"), picks, [](Page& p, int c) { p.colorCol = c; });
    if (p.kind == PageKind::Cards) m.pick(tr("Size of the cards"), "faceSize", {tr("Small"), tr("Medium"), tr("Large")}, p.size, [this](int i) { set([i](Page& p) { p.size = i; }); });
    if (p.kind == PageKind::Details) {
        m.pick(tr("Fields beside each other"), "faceColumns", {"1", "2", "3"}, p.columns - 1, [this](int i) { set([i](Page& p) { p.columns = i + 1; }); });
        column(tr("Under the name in the list"), "faceUnder", p.underCol, tr("Nothing"), any, [](Page& p, int c) { p.underCol = c; });
    }
    m.head(p.kind == PageKind::Calendar ? tr("Also shown with the name") : tr("Fields"));
    auto* l = itemList(v, "faceItems");
    auto add = [&](const QString& t, const QString& ic, int item, int col, bool on, bool box) {
        auto* i = new QListWidgetItem(icon(ic), t, l);
        i->setData(Qt::UserRole, item);
        i->setData(Qt::UserRole + 1, col);
        if (box) i->setCheckState(on ? Qt::Checked : Qt::Unchecked);
        i->setFlags((i->flags() | Qt::ItemIsDragEnabled) & ~Qt::ItemIsDropEnabled);
        if (item < 0) i->setFlags(i->flags() & ~Qt::ItemIsDragEnabled);
        if (item >= 0 && item == sel_) l->setCurrentItem(i);
        return i;
    };
    const QSignalBlocker quiet(l);
    std::set<int> on;
    for (int i = 0; i < int(p.items.size()); ++i) {
        const PageItem& x = p.items[i];
        if (x.type == PageItem::Section) { auto* n = add(x.title.empty() ? tr("Section") : qs(x.title), "heading", i, -1, true, false); QFont b = l->font(); b.setWeight(QFont::DemiBold); n->setFont(b); continue; }
        on.insert(x.col);
        add(columnText(*wb_, p.sheet, x.col), kindIcon(formType(*wb_, p.sheet, x.col).kind), i, x.col, true, true);
    }
    for (int c : pageColumns(*wb_, p.sheet)) if (!on.count(c)) add(columnText(*wb_, p.sheet, c), kindIcon(formType(*wb_, p.sheet, c).kind), -1, c, false, true);
    connect(l, &QListWidget::itemChanged, this, [this](QListWidgetItem* i) {
        const int col = i->data(Qt::UserRole + 1).toInt();
        const bool y = i->checkState() == Qt::Checked;
        if (col < 0) return;
        sel_ = -1;
        set([=](Page& p) {
            std::erase_if(p.items, [&](auto& x) { return x.type == PageItem::Field && x.col == col; });
            if (y) { PageItem n; n.col = col; p.items.push_back(n); }
        });
        remakeSide();
    });
    if (p.kind == PageKind::Details) m.press(tr("Add a section"), "faceAddSection", [this] {
        const int at = sel_ >= 0 ? sel_ + 1 : 0;
        set([at](Page& p) { PageItem n; n.type = PageItem::Section; p.items.insert(p.items.begin() + std::min<size_t>(at, p.items.size()), n); });
        sel_ = at;
        remakeSide();
    });
    if (sel_ >= 0 && p.items[sel_].type == PageItem::Section) sideForItem(v, p);
    m.head(tr("What people can do"));
    if (p.kind != PageKind::Details) {
        m.tick(tr("Open a row's details"), "faceOpens", p.opens, [this](bool y) { set([y](Page& p) { p.opens = y; }); remakeSide(); });
        std::vector<int> ids = {0};
        QStringList l2 = {tr("Every column")};
        int here = 0;
        for (auto& f : wb_->interfaces()) for (auto& o : f.pages) if (o.kind == PageKind::Details && o.sheet == p.sheet) { if (o.id == p.details) here = int(ids.size()); ids.push_back(o.id); l2 << tr("As on %1").arg(qs(o.name)); }
        if (p.opens && ids.size() > 1) m.pick(tr("The details show"), "faceDetails", l2, here, [this, ids](int i) { set([id = ids[i]](Page& p) { p.details = id; }); });
    }
    m.tick(p.kind == PageKind::Calendar ? tr("Change rows, and drag them to other days") : tr("Change rows"), "faceEdits", p.edits, [this](bool y) { set([y](Page& p) { p.edits = y; }); });
    m.tick(tr("Add rows with the sheet's form"), "faceAdds", p.adds, [this](bool y) { set([y](Page& p) { p.adds = y; }); });
    m.tick(tr("Search"), "faceSearches", p.searches, [this](bool y) { set([y](Page& p) { p.searches = y; }); });
}
QListWidget* InterfaceView::itemList(QVBoxLayout* v, const char* name) {
    auto* l = new QListWidget;
    items_ = l;
    l->setObjectName(name);
    l->setAccessibleName(tr("On the page"));
    l->setIconSize({15, 15});
    l->setDragDropMode(QAbstractItemView::InternalMove);
    l->setDefaultDropAction(Qt::MoveAction);
    l->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    l->setFixedHeight(230);
    v->addWidget(l);
    QTimer::singleShot(0, l, [l] { l->doItemsLayout(); });  // the rows were measured before the list had its style
    auto* row = new QHBoxLayout;
    auto* up = tool("itemUp", "up", tr("Move up"), false);
    auto* down = tool("itemDown", "down", tr("Move down"), false);
    connect(up, &QToolButton::clicked, this, [this] { moveItem(-1); });
    connect(down, &QToolButton::clicked, this, [this] { moveItem(1); });
    row->addWidget(up);
    row->addWidget(down);
    row->addWidget(words(tr("Or drag to reorder"), "muted"), 1);
    v->addLayout(row);
    connect(l, &QListWidget::currentItemChanged, this, [this](QListWidgetItem* i) {
        const Page* p = now();
        const int k = i ? i->data(Qt::UserRole).toInt() : -1;
        if (!p || k == sel_ || k >= int(p->items.size())) return;
        const bool had = sel_ >= 0 && sel_ < int(p->items.size()) && p->items[sel_].type != PageItem::Field, has = k >= 0 && p->items[k].type != PageItem::Field;
        const bool redraws = p->kind == PageKind::Overview || p->kind == PageKind::Dashboard;
        rules_->shut();
        if (pending_) flush();
        sel_ = k;
        if (redraws) QTimer::singleShot(0, this, [this] { buildPage(); });
        if (had || has) remakeSide();
    });
    connect(l->model(), &QAbstractItemModel::rowsMoved, this, [this, l] {
        std::vector<int> order;
        for (int i = 0; i < l->count(); ++i) if (const int k = l->item(i)->data(Qt::UserRole).toInt(); k >= 0) order.push_back(k);
        QTimer::singleShot(0, this, [this, order] {
            const Page* p = now();
            if (!p || order.size() != p->items.size()) return;
            const auto at = std::find(order.begin(), order.end(), sel_);
            set([order](Page& p) { std::vector<PageItem> n; for (int k : order) n.push_back(p.items[k]); p.items = n; });
            if (sel_ >= 0 && at != order.end()) sel_ = int(at - order.begin());
            buildSide();
        });
    });
    return l;
}
void InterfaceView::moveItem(int by) {
    const Page* p = now();
    if (!p || sel_ < 0 || sel_ + by < 0 || sel_ + by >= int(p->items.size())) return;
    if (pending_) flush();
    set([a = sel_, b = sel_ + by](Page& p) { std::swap(p.items[a], p.items[b]); });
    sel_ += by;
    if (now()->kind == PageKind::Overview || now()->kind == PageKind::Dashboard) buildPage();
    remakeSide();
}
void InterfaceView::sideForOverview(QVBoxLayout* v, const Page& p) {
    Maker m{v, [] {}};
    auto pictures = [&](bool cover) {
        const bool have = bool(cover ? p.cover : p.logo);
        auto* row = new QHBoxLayout;
        auto* b = new QPushButton(cover ? (have ? tr("Change cover...") : tr("Add a cover picture...")) : have ? tr("Change logo...") : tr("Add a logo..."));
        b->setObjectName(cover ? "faceCover" : "faceLogo");
        connect(b, &QPushButton::clicked, this, [this, cover] {
            const QString file = QFileDialog::getOpenFileName(this, cover ? tr("Cover picture") : tr("Logo"), {}, tr("Pictures (*.png *.jpg *.jpeg)"));
            if (file.isEmpty()) return;
            const Picture x = loadPicture(file, cover);
            if (!x) { QMessageBox::warning(this, tr("Picture"), tr("Cells couldn't use that picture. It has to be a PNG or JPEG file.")); return; }
            set([=](Page& p) { (cover ? p.cover : p.logo) = x; });
            remakeSide();
        });
        row->addWidget(b, 1);
        if (have) {
            auto* bin = tool(cover ? "faceNoCover" : "faceNoLogo", "bin", cover ? tr("Remove the cover picture") : tr("Remove the logo"), false);
            connect(bin, &QToolButton::clicked, this, [this, cover] { set([=](Page& p) { (cover ? p.cover : p.logo) = nullptr; }); remakeSide(); });
            row->addWidget(bin);
        }
        v->addLayout(row);
    };
    v->addSpacing(4);
    pictures(true);
    pictures(false);
    m.head(tr("On the page"));
    auto* l = itemList(v, "faceItems");
    {
        const QSignalBlocker quiet(l);
        for (int i = 0; i < int(p.items.size()); ++i) {
            const PageItem& x = p.items[i];
            const Page* to = x.type == PageItem::PageLink ? findPage(wb_->interfaces(), x.page) : nullptr;
            const bool top = x.type == PageItem::Group || x.type == PageItem::Words;
            const QString t = !x.title.empty() ? qs(x.title) : to ? qs(to->name) : x.type == PageItem::Group ? tr("Group") : x.type == PageItem::Words ? (x.text.empty() ? tr("Text") : qs(x.text)) : x.url.empty() ? tr("Link") : qs(x.url);
            auto* n = new QListWidgetItem(icon(to ? pageKindIcon(to->kind) : x.type == PageItem::Group ? QString("group") : x.type == PageItem::Words ? QString("klong") : QString("open")), t, l);
            n->setData(Qt::UserRole, i);
            n->setFlags(n->flags() & ~Qt::ItemIsDropEnabled);
            if (top) { QFont b = l->font(); b.setWeight(QFont::DemiBold); n->setFont(b); }
            if (i == sel_) l->setCurrentItem(n);
        }
        if (sel_ < 0) l->setCurrentItem(nullptr);
    }
    auto insert = [this](PageItem n) { insertItem(n); };
    auto* grid = new QGridLayout;
    grid->setSpacing(6);
    auto press = [&](const QString& t, const char* name, int r, int c, std::function<void()> fn) { auto* b = new QPushButton(t); b->setObjectName(name); connect(b, &QPushButton::clicked, this, [this, fn] { QTimer::singleShot(0, this, fn); }); grid->addWidget(b, r, c); return b; };
    press(tr("Add a group"), "addGroup", 0, 0, [insert] { PageItem n; n.type = PageItem::Group; insert(n); });
    press(tr("Add text"), "addWords", 0, 1, [insert] { PageItem n; n.type = PageItem::Words; insert(n); });
    int first = 0;
    for (auto& f : wb_->interfaces()) for (auto& o : f.pages) if (o.id != p.id && std::none_of(p.items.begin(), p.items.end(), [&](auto& x) { return x.type == PageItem::PageLink && x.page == o.id; }) && !first) first = o.id;
    for (auto& f : wb_->interfaces()) for (auto& o : f.pages) if (o.id != p.id && !first) first = o.id;
    press(tr("Add a page"), "addPageLink", 1, 0, [insert, first] { PageItem n; n.type = PageItem::PageLink; n.page = first; insert(n); })->setEnabled(first);
    press(tr("Add a web link"), "addWebLink", 1, 1, [insert] { PageItem n; n.type = PageItem::WebLink; insert(n); });
    v->addLayout(grid);
    if (sel_ >= 0) sideForItem(v, p);
}
void InterfaceView::sideForItem(QVBoxLayout* v, const Page& p) {
    Maker m{v, [] {}};
    const PageItem x = p.items[sel_];
    const int i = sel_;
    auto put = [this, i](const char* key, std::function<void(PageItem&)> fn) { later([=](Page& p) { if (i < int(p.items.size())) fn(p.items[i]); }, key); };
    m.head(x.type == PageItem::Group ? tr("This group") : x.type == PageItem::Words ? tr("This text") : x.type == PageItem::Section ? tr("This section") : tr("This link"));
    if (x.type == PageItem::PageLink) {
        std::vector<int> ids;
        QStringList names;
        int here = -1;
        for (auto& f : wb_->interfaces()) for (auto& o : f.pages) if (o.id != p.id) { if (o.id == x.page) here = int(ids.size()); ids.push_back(o.id); names << (wb_->interfaces().size() > 1 ? tr("%1: %2").arg(qs(f.name), qs(o.name)) : qs(o.name)); }
        m.pick(tr("Opens"), "itemPage", names, here, [this, ids, i](int k) { set([=, id = ids[k]](Page& p) { p.items[i].page = id; }); remakeSide(); });
    }
    const Page* to = x.type == PageItem::PageLink ? findPage(wb_->interfaces(), x.page) : nullptr;
    auto* t = m.text(tr("Title"), "itemTitle", x.title, [put](const std::string& s) { put("title", [s](PageItem& x) { x.title = s; }); }, to ? qs(to->name) : QString());
    if (x.type == PageItem::Words) {
        v->addWidget(words(tr("Text"), "muted"));
        auto* e = new QPlainTextEdit(qs(x.text));
        e->setObjectName("itemWords");
        e->setAccessibleName(tr("Text"));
        e->setTabChangesFocus(true);
        e->setFixedHeight(110);
        connect(e, &QPlainTextEdit::textChanged, this, [e, put] { put("text", [s = ss(e->toPlainText())](PageItem& x) { x.text = s; }); });
        v->addWidget(e);
    } else m.text(tr("Description"), "itemText", x.text, [put](const std::string& s) { put("text", [s](PageItem& x) { x.text = s; }); });
    if (x.type == PageItem::WebLink) {
        auto* bad = words(tr("This isn't a web address."), "formError");
        m.text(tr("Web address"), "itemUrl", x.url, [put, bad](const std::string& s) { bad->setVisible(!trim(s).empty() && linkOf(Kind::Url, s).empty()); put("url", [s](PageItem& x) { x.url = s; }); }, "https://");
        v->addWidget(bad);
        bad->setVisible(!trim(x.url).empty() && linkOf(Kind::Url, x.url).empty());
    }
    if (x.type == PageItem::Group) m.tick(tr("Show it at the right"), "itemSide", x.side, [this, i](bool y) { set([=](Page& p) { p.items[i].side = y; }); });
    if (x.heads()) {
        m.back("itemColor", x.color, [this, i](int c) { set([=](Page& p) { p.items[i].color = c; }); });
        if (x.type == PageItem::Words) v->addWidget(words(p.kind == PageKind::Dashboard ? tr("Also behind the charts after this text, up to the next text.") : tr("Also behind the links after this text."), "muted"));
    }
    m.press(x.type == PageItem::Section || x.type == PageItem::Group ? tr("Remove, keep what is in it") : tr("Remove"), "itemRemove", [this, i] {
        QTimer::singleShot(0, this, [this, i] {
            pending_ = nullptr;
            typing_->stop();
            sel_ = -1;
            set([i](Page& p) { if (i < int(p.items.size())) p.items.erase(p.items.begin() + i); });
            buildSide();
        });
    });
    if (x.title.empty() && x.type != PageItem::PageLink) QTimer::singleShot(0, t, [t] { t->setFocus(); });
}

// ---- dashboards ----

void InterfaceView::insertItem(PageItem n) {
    const int at = sel_ >= 0 ? sel_ + 1 : int(now()->items.size());
    flush();
    const size_t was = now()->items.size();
    set([=](Page& p) { p.items.insert(p.items.begin() + std::min<size_t>(at, p.items.size()), n); });
    if (now()->items.size() == was) { emit message(tr("This page is full")); return; }
    sel_ = at;
    buildPage();
    remakeSide();
}
void InterfaceView::pickItem(int i) {
    QTimer::singleShot(0, this, [this, i] {
        rules_->shut();
        flush();
        if (const Page* p = now(); !p || i >= int(p->items.size()) || i == sel_) return;
        sel_ = i;
        buildPage();
        remakeSide();
    });
}
void InterfaceView::buildBoard(QVBoxLayout* v, const Page& p) {
    auto* scroll = new QScrollArea;
    scroll->setObjectName("overviewScroll");
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* all = new QWidget;
    all->setObjectName("formPage");
    all->setAttribute(Qt::WA_StyledBackground);
    auto* in = new QVBoxLayout(all);
    in->setContentsMargins(12, 14, 12, 18);
    in->setSpacing(4);
    auto* t = words(qs(p.name), "facePageTitle");
    t->setContentsMargins(8, 0, 8, 0);
    in->addWidget(t);
    if (!p.about.empty()) { auto* a = formatted(p.about, font()); a->setObjectName("faceAbout"); a->setContentsMargins(8, 0, 8, 2); in->addWidget(a); }
    auto* grid = new ChartGrid;
    grid->setObjectName("chartGrid");
    for (int i = 0; i < int(p.items.size()); ++i) {
        const PageItem& x = p.items[i];
        if (x.type != PageItem::Plot) {
            grid->section(x.color);
            auto* b = new QWidget;
            b->setObjectName(QString("boardText%1").arg(i));
            auto* bv = new QVBoxLayout(b);
            bv->setContentsMargins(0, 6, 0, 0);
            bv->setSpacing(3);
            const bool blank = x.title.empty() && x.text.empty();
            if (!x.title.empty() || (blank && editing_)) bv->addWidget(words(x.title.empty() ? tr("No title") : qs(x.title), x.title.empty() ? "muted" : "formSectionTitle"));
            if (!x.text.empty()) bv->addWidget(words(qs(x.text)));
            if (blank && !editing_) { delete b; b = nullptr; }
            if (b) grid->add(b, 12, -1, i);
            continue;
        }
        auto* c = new ChartView;
        c->setObjectName(QString("chart%1").arg(i));
        c->editing = editing_;
        c->chosen = editing_ && i == sel_;
        connect(c, &ChartView::clicked, this, [this, i] { pickItem(i); });
        connect(c, &ChartView::dragged, grid, [grid, c](const QPoint& at, bool done) { grid->dragging(c, at, done); });
        connect(c, &ChartView::rowsWanted, this, [this, sheet = x.chart.sheet](const QString& about, const std::vector<int>& rows, const QPoint& at) { showRows(about, sheet, rows, at); });
        charts_.push_back({c, i});
        grid->add(c, x.chart.wide, x.chart.tall, i);
    }
    connect(grid, &ChartGrid::moved, this, [this](int from, int to) {
        QTimer::singleShot(0, this, [this, from, to] {
            const Page* p = now();
            if (!p || std::max(from, to) >= int(p->items.size())) return;
            set([=](Page& p) { PageItem x = p.items[from]; p.items.erase(p.items.begin() + from); p.items.insert(p.items.begin() + to, x); });
            sel_ = to;
            buildPage();
            remakeSide();
        });
    });
    if (p.items.empty()) {
        auto* n = words(editing_ ? tr("Nothing here yet. Add a chart or a number at the right.") : tr("Nothing here yet. Choose Edit to add charts."), "muted");
        n->setObjectName("faceEmpty");
        n->setAlignment(Qt::AlignCenter);
        n->setContentsMargins(16, 60, 16, 30);
        in->addWidget(n);
        delete grid;
    } else in->addWidget(grid);
    in->addStretch(1);
    scroll->setWidget(all);
    v->addWidget(scroll);
    fillRows();
}
void InterfaceView::showRows(const QString& about, int sheet, const std::vector<int>& rows, const QPoint& at) {
    auto* m = new QMenu(this);
    m->setObjectName("chartRows");
    m->setAttribute(Qt::WA_DeleteOnClose);
    auto cut = [this](const QString& t) { return fontMetrics().elidedText(QString(t).replace('\n', ' '), Qt::ElideRight, 340).replace('&', "&&"); };
    m->addAction(cut(about))->setEnabled(false);
    m->addAction(rows.size() == 1 ? tr("1 row. Choose it to see it in the sheet") : tr("%1 rows. Choose one to see it in the sheet").arg(QLocale(QLocale::English).toString(int(rows.size()))))->setEnabled(false);
    m->addSeparator();
    for (size_t i = 0; i < rows.size() && i < 20; ++i) {
        const std::string n = rowName(*wb_, sheet, rows[i]);
        connect(m->addAction(n.empty() ? tr("Row %1").arg(rows[i] + 1) : cut(qs(n))), &QAction::triggered, this, [this, sheet, r = rows[i]] { emit rowWanted(sheet, r); });
    }
    if (rows.size() > 20) m->addAction(tr("And %1 more").arg(QLocale(QLocale::English).toString(int(rows.size()) - 20)))->setEnabled(false);
    m->popup(at);
}
void InterfaceView::sideForBoard(QVBoxLayout* v, const Page& p) {
    Maker m{v, [] {}};
    m.head(tr("On the page"));
    auto* l = itemList(v, "faceItems");
    {
        const QSignalBlocker quiet(l);
        for (int i = 0; i < int(p.items.size()); ++i) {
            const PageItem& x = p.items[i];
            const bool chart = x.type == PageItem::Plot;
            auto* n = new QListWidgetItem(icon(chart ? chartKindIcon(x.chart.kind) : QString("klong")), !x.title.empty() ? qs(x.title) : chart ? qs(chartTitle(*wb_, x.chart)) : x.text.empty() ? tr("Text") : qs(x.text), l);
            n->setData(Qt::UserRole, i);
            n->setFlags(n->flags() & ~Qt::ItemIsDropEnabled);
            if (i == sel_) l->setCurrentItem(n);
        }
        if (sel_ < 0) l->setCurrentItem(nullptr);
    }
    auto* row = new QHBoxLayout;
    row->setSpacing(6);
    auto press = [&](const QString& t, const char* name, std::function<void()> fn) { auto* b = new QPushButton(t); b->setObjectName(name); connect(b, &QPushButton::clicked, this, [this, fn] { QTimer::singleShot(0, this, fn); }); row->addWidget(b); };
    auto chart = [this](ChartKind k) {  // of the same sheet as the one that is picked
        const Page* p = now();
        if (!p) return;
        PageItem n;
        n.type = PageItem::Plot;
        int sheet = sel_ >= 0 && p->items[sel_].type == PageItem::Plot ? p->items[sel_].chart.sheet : p->sheet;
        if (!wb_->sheet(sheet)) sheet = wb_->order().front();
        n.chart = newChart(*wb_, sheet, k);
        insertItem(n);
    };
    press(tr("Chart"), "addChart", [chart] { chart(ChartKind::Column); });
    press(tr("Number"), "addNumber", [chart] { chart(ChartKind::Number); });
    press(tr("Text"), "addWords", [this] { PageItem n; n.type = PageItem::Words; insertItem(n); });
    v->addWidget(words(tr("Add"), "muted"));
    v->addLayout(row);
    if (sel_ < 0) v->addWidget(words(tr("Click a chart to change it, or drag it to another place."), "muted"));
    else if (p.items[sel_].type == PageItem::Plot) sideForChart(v, p); else sideForItem(v, p);
}
void InterfaceView::sideForChart(QVBoxLayout* v, const Page& p) {
    Maker m{v, [] {}};
    const PageItem x = p.items[sel_];
    const Chart c = x.chart;
    const int i = sel_;
    const bool number = c.kind == ChartKind::Number, dots = c.kind == ChartKind::Scatter;
    auto put = [this, i](std::function<void(Chart&)> fn) { set([=](Page& p) { if (i < int(p.items.size())) fn(p.items[i].chart); }); remakeSide(); };
    auto typed = [this, i](const char* key, std::function<void(PageItem&)> fn) { later([=](Page& p) { if (i < int(p.items.size())) fn(p.items[i]); }, key); };
    m.head(number ? tr("This number") : tr("This chart"));
    QStringList kinds;
    for (int k = 0; k < kChartKinds; ++k) kinds << chartKindTitle(ChartKind(k));
    auto* kind = m.pick(tr("Kind"), "chartKind", kinds, int(c.kind), [this, put](int k) {
        put([this, k](Chart& c) {
            const ChartKind to = ChartKind(k), was = c.kind;
            if (to == was) return;
            const Chart fresh = newChart(*wb_, c.sheet, to);
            c.kind = to;
            // Columns are kept where they mean the same
            if (to == ChartKind::Scatter || was == ChartKind::Scatter) { c.by = fresh.by; c.measures = fresh.measures; }
            if (c.by < 0) c.by = fresh.by;
            if (to != ChartKind::Number && wb_->sheet(c.sheet)) for (auto& m : c.measures) if (m.calc != Calc::None) if (const auto l = chartCalcs(*wb_, c.sheet, m.col, to); std::find(l.begin(), l.end(), m.calc) == l.end()) m.calc = l.front();
            if (to == ChartKind::Number && c.wide > 4) c.wide = 3;
            if (was == ChartKind::Number && c.wide < 6) c.wide = 6;
            if (to == ChartKind::Number) c.tall = 0; else if (was == ChartKind::Number) c.tall = 1;
        });
    });
    for (int k = 0; k < kChartKinds; ++k) kind->setItemIcon(k, icon(chartKindIcon(ChartKind(k))));
    m.text(tr("Title"), "itemTitle", x.title, [typed](const std::string& s) { typed("title", [s](PageItem& x) { x.title = s; }); }, qs(chartTitle(*wb_, c)));
    m.text(number ? tr("Under the number") : tr("Under the title"), "itemText", x.text, [typed](const std::string& s) { typed("text", [s](PageItem& x) { x.text = s; }); });

    m.head(tr("Numbers"));
    const auto& order = wb_->order();
    QStringList names;
    for (int id : order) names << qs(wb_->sheetName(id));
    const int here = int(std::find(order.begin(), order.end(), c.sheet) - order.begin());
    m.pick(tr("From the sheet"), "chartSheet", names, here < int(order.size()) ? here : -1, [this, put](int k) {
        put([this, id = wb_->order()[k]](Chart& c) {  // columns mean something else there, so it starts over
            if (c.sheet == id) return;
            Chart n = newChart(*wb_, id, c.kind);
            n.wide = c.wide; n.tall = c.tall; n.color = c.color; n.most = c.most; n.stack = c.stack; n.order = c.order; n.numbers = c.numbers; n.step = c.step;
            c = n;
        });
    });
    if (wb_->sheet(c.sheet)) {
        const int cols = columnsInUse(*wb_, c.sheet);
        filter_ = tool("faceFilter", "filter", {}, true);
        const auto f = c.filter.filterCols();
        filter_->setText(f.empty() ? tr("Filter") : f.size() == 1 ? tr("Filtered by %1").arg(fontMetrics().elidedText(columnText(*wb_, c.sheet, f[0]), Qt::ElideRight, 140)) : tr("Filtered by %1 columns").arg(f.size()));
        filter_->setAccessibleName(filter_->text());
        connect(filter_, &QToolButton::clicked, this, [this, id = c.sheet] {
            if (rules_->isVisible()) { rules_->shut(); return; }
            rules_->about = tr("Only rows that match count in this chart");
            rules_->open(wb_, id, ViewPanel::Filter, filter_, 0);
        });
        v->addSpacing(4);
        v->addWidget(filter_, 0, Qt::AlignLeft);
        auto column = [&](const QString& label, const char* name, int now, const QString& none, std::function<bool(int)> fits, std::function<void(Chart&, int)> fn) {
            auto ids = std::make_shared<std::vector<int>>();
            QStringList l;
            if (!none.isEmpty()) { ids->push_back(-1); l << none; }
            for (int k = 0; k < std::max(cols, now + 1); ++k) if (k == now || fits(k)) { ids->push_back(k); l << columnText(*wb_, c.sheet, k); }
            const auto at = std::find(ids->begin(), ids->end(), now);
            auto* b = m.pick(label, name, l, at == ids->end() ? -1 : int(at - ids->begin()), [ids, put, fn](int k) { put([id = (*ids)[k], fn](Chart& c) { fn(c, id); }); });
            b->setPlaceholderText(l.isEmpty() ? tr("There is none in this sheet") : tr("Choose a column"));
            b->setEnabled(!l.isEmpty());
        };
        const auto any = [](int) { return true; };
        const auto numeric = [&](int k) { const ColumnKind w = columnKind(*wb_, c.sheet, k); return w == ColumnKind::Number || w == ColumnKind::Date; };
        if (dots) {
            column(tr("Across"), "chartBy", c.by, {}, numeric, [](Chart& c, int k) { c.by = k; });
            column(tr("Up"), "chartUp", c.measures[0].col, {}, numeric, [](Chart& c, int k) { c.measures = {{Calc::None, k}}; });
        } else for (int n = 0; n < int(c.measures.size()); ++n) {
            if (n && (number || c.pie() || c.split >= 0)) break;
            const Measure q = c.measures[n];
            const QByteArray a = QString("chartValue%1").arg(n).toLatin1(), b = QString("chartCalc%1").arg(n).toLatin1();
            column(n ? tr("And") : tr("Shows"), a, q.calc == Calc::None ? -1 : q.col, tr("How many rows"), any, [this, n](Chart& c, int k) {
                if (k < 0) { c.measures[n] = {}; return; }
                const auto l = chartCalcs(*wb_, c.sheet, k, c.kind);
                const Calc had = c.measures[n].calc;
                c.measures[n] = {std::find(l.begin(), l.end(), had) == l.end() ? l.front() : had, k};
            });
            if (q.calc != Calc::None) {
                const auto l = chartCalcs(*wb_, c.sheet, q.col, c.kind);
                QStringList t;
                for (Calc k : l) t << calcTitle(k, columnKind(*wb_, c.sheet, q.col));
                const auto at = std::find(l.begin(), l.end(), q.calc);
                m.pick(tr("Worked out as"), b, t, at == l.end() ? -1 : int(at - l.begin()), [put, l, n](int k) { put([=](Chart& c) { c.measures[n].calc = l[k]; }); });
            }
            if (n) m.press(tr("Take this away"), QString("chartLess%1").arg(n).toLatin1(), [this, put, n] { QTimer::singleShot(0, this, [put, n] { put([n](Chart& c) { c.measures.erase(c.measures.begin() + n); }); }); });
        }
        if (!number && !dots) {
            if (!c.pie() && c.split < 0 && c.measures.size() < size_t(kMaxMeasures)) m.press(tr("Compare with another number"), "chartMore", [this, put] { QTimer::singleShot(0, this, [put] { put([](Chart& c) { c.measures.push_back({}); }); }); });
            const bool dated = c.by >= 0 && columnKind(*wb_, c.sheet, c.by) == ColumnKind::Date;
            column(c.pie() ? tr("A slice for each") : c.lines() ? tr("Along the bottom") : tr("A bar for each"), "chartBy", c.by, {}, any, [](Chart& c, int k) { c.by = k; });
            if (dated) m.pick(tr("Dates go together by"), "chartStep", {tr("Automatic"), tr("Day"), tr("Week"), tr("Month"), tr("Quarter"), tr("Year")}, int(c.step), [put](int k) { put([k](Chart& c) { c.step = DateStep(k); }); });
            if (!dated || !c.lines()) m.pick(tr("Order"), "chartOrder", {dated ? tr("By date") : tr("As in the column: A first, or the order of its options"), dated ? tr("Latest first") : tr("The other way around"), tr("Smallest first"), tr("Largest first")}, int(c.order), [put](int k) { put([k](Chart& c) { c.order = ChartOrder(k); }); });
            if (!dated) {
                const int most[] = {3, 5, 8, 12, 20, 50, 0};
                QStringList l;
                int at = 3;
                for (int k = 0; k < (c.pie() ? 3 : 7); ++k) { l << (most[k] ? tr("%1, the rest as Other").arg(most[k]) : tr("All of them")); if (most[k] == c.most) at = k; }
                m.pick(tr("At most"), "chartMost", l, c.pie() ? std::min(at, 2) : at, [put, most = std::vector<int>(std::begin(most), std::end(most))](int k) { put([n = most[k]](Chart& c) { c.most = n; }); });
            }
        }
        if (!number && !c.pie()) {
            column(tr("A color for each"), "chartSplit", c.split, tr("Nothing"), [&](int k) { return k != c.by || dots; }, [](Chart& c, int k) { c.split = k; });
            if (c.split >= 0 && (c.bars() || c.kind == ChartKind::Area)) m.pick(tr("The colors are"), "chartStack", {c.bars() ? tr("Beside each other") : tr("In front of each other"), tr("On top of each other"), tr("Shares of 100%")}, int(c.stack), [put](int k) { put([k](Chart& c) { c.stack = Stack(k); }); });
        }
        if (!c.pie() && !dots) {
            auto* bad = words(tr("This isn't a number."), "formError");
            auto wrong = [](const std::string& s) { return !trim(s).empty() && !textToNumber(trim(s)); };
            m.text(tr("Target"), "chartTarget", c.target, [typed, bad, wrong](const std::string& s) { bad->setVisible(wrong(s)); typed("target", [s](PageItem& x) { x.chart.target = s; }); }, tr("A number to compare with"));
            v->addWidget(bad);
            bad->setVisible(wrong(c.target));
        }
    }
    m.head(tr("Look"));
    const int wides[] = {3, 4, 6, 8, 9, 12};
    int wide = 2;
    for (int k = 0; k < 6; ++k) if (wides[k] <= c.wide) wide = k;
    m.pick(tr("Width"), "chartWide", {tr("A quarter of the page"), tr("A third"), tr("Half"), tr("Two thirds"), tr("Three quarters"), tr("All of it")}, wide, [put, w = std::vector<int>(std::begin(wides), std::end(wides))](int k) { put([n = w[k]](Chart& c) { c.wide = n; }); });
    if (!number) m.pick(tr("Height"), "chartTall", {tr("Small"), tr("Medium"), tr("Large")}, c.tall, [put](int k) { put([k](Chart& c) { c.tall = k; }); });
    const Sheet* s = wb_->sheet(c.sheet);
    const ColumnType* t = wb_->lookType(c.sheet, c.by);
    const bool options = s && c.bars() && c.split < 0 && c.measures.size() == 1 && t && t->picks();
    if (options) m.tick(tr("Use the colors of the options"), "chartTint", c.tint, [put](bool y) { put([y](Chart& c) { c.tint = y; }); });
    if (c.split < 0 && !c.pie() && !(options && c.tint) && !(number && c.target.empty())) {
        auto* b = m.pick(tr("Color"), "chartColor", {tr("Blue"), tr("Orange"), tr("Aqua"), tr("Yellow"), tr("Pink"), tr("Green"), tr("Violet"), tr("Red")}, c.color, [put](int k) { put([k](Chart& c) { c.color = k; }); });
        for (int k = 0; k < kSeriesColors; ++k) b->setItemIcon(k, dot(int(seriesColor(k).rgb() & 0xFFFFFF), devicePixelRatioF()));
    }
    if (!number && !dots && c.kind != ChartKind::Pie) m.tick(c.kind == ChartKind::Donut ? tr("Write the total") : tr("Write the numbers"), "chartNumbersOn", c.numbers, [put](bool y) { put([y](Chart& c) { c.numbers = y; }); });
    m.press(tr("Make a copy"), "itemCopy", [this, x] { QTimer::singleShot(0, this, [this, x] { insertItem(x); }); });
    m.press(tr("Remove"), "itemRemove", [this, i] {
        QTimer::singleShot(0, this, [this, i] {
            pending_ = nullptr;
            typing_->stop();
            sel_ = -1;
            set([i](Page& p) { if (i < int(p.items.size())) p.items.erase(p.items.begin() + i); });
            buildSide();
        });
    });
}
