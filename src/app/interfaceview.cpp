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
#include <QTabBar>
#include <QTextEdit>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <algorithm>

#include "arrange.h"
#include "arranger.h"
#include "boardfilter.h"
#include "celleditors.h"
#include "columndialog.h"
#include "format.h"
#include "parts.h"
#include "reportview.h"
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
        {PageKind::Dashboard, tr("Report sheets side by side: charts, tables and totals.")}};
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
    sheetLabel_->setText(kind() == PageKind::Dashboard ? tr("Starts with report sheets of") : tr("Rows from"));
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
    left_ = lv;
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
    sideBox_ = new QWidget;
    sideBox_->setObjectName("faceSideBox");
    sideBox_->setAttribute(Qt::WA_StyledBackground);
    auto* sv = new QVBoxLayout(sideBox_);
    sv->setContentsMargins(1, 0, 0, 0);
    sv->setSpacing(0);
    tabBar_ = new QTabBar;
    tabBar_->setObjectName("faceTabs");
    tabBar_->setAccessibleName(tr("Settings"));
    tabBar_->setDrawBase(false);
    tabBar_->setExpanding(true);
    tabBar_->setUsesScrollButtons(false);
    tabBar_->setElideMode(Qt::ElideNone);
    connect(tabBar_, &QTabBar::currentChanged, this, [this](int i) { if (!busy_ && i >= 0) { const Tab t = Tab(tabBar_->tabData(i).toInt()); QTimer::singleShot(0, this, [this, t] { showTab(t); }); } });
    sv->addWidget(tabBar_);
    side_ = new QScrollArea;
    side_->setObjectName("faceSide");
    side_->setFrameShape(QFrame::NoFrame);
    side_->setWidgetResizable(true);
    side_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    sv->addWidget(side_, 1);
    sideBox_->setFixedWidth(310);
    sideBox_->hide();
    all->addWidget(sideBox_);
    arranger_ = new Arranger(this);
    arranger_->cards = [this] { return record_ ? record_->cards() : std::vector<Arranger::Card>(); };
    arranger_->pick = [this](int i) { pickItem(i); };
    arranger_->remove = [this](int i) { removeItem(i); };
    arranger_->move = [this](int i, int before, bool beside) { arrange(i, before, beside); };
    arranger_->add = [this](int col, int before, bool beside) { addField(col, before, beside); };
    rules_ = new ViewPanel(this);
    rules_->source = [this] {
        const Page* p = now();
        if (!p) return View();
        if (ruled_ == PageRules) return p->filter;
        if (sel_ < 0 || sel_ >= int(p->items.size())) return View();
        return ruled_ == ChartRules ? p->items[sel_].chart.filter : p->items[sel_].when;
    };
    connect(rules_, &ViewPanel::viewChanged, this, [this](const View& v) {
        set([v, i = sel_, of = ruled_](Page& p) {
            if (of != PageRules && (i < 0 || i >= int(p.items.size()))) return;
            View& f = of == PageRules ? p.filter : of == ChartRules ? p.items[i].chart.filter : p.items[i].when;
            f.all = v.all; f.conditions = v.conditions; f.sets = v.sets;
        }, "filter");
        showWhen();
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
    tab_ = PageTab;
    sideBox_->hide();
    buildTray();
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
    sideWidth_ = 0;
    fillPages();
    buildPage();
    buildTray();
    remakeSide();
}

// ---- changes ----

void InterfaceView::change_(const std::function<void(Interfaces&)>& fn, const QString& key, const std::optional<Reports>& reports) {
    if (!wb_) return;
    Interfaces all = wb_->interfaces();
    fn(all);
    const uint64_t was = wb_->lastChange();
    busy_ = true;
    change([&] { if (reports) wb_->setReports(*reports); wb_->setInterfaces(std::move(all)); });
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
        tab_ = PageTab;
        remakeSide();
    }
    fillPages();
    const Page* p = now();
    std::vector<std::string> names;
    for (int id : wb_->order()) names.push_back(std::to_string(id) + wb_->sheetName(id));
    const Sheet* s = p ? wb_->sheet(p->sheet) : nullptr;
    const bool moved = names != sheets_ || (s ? s->colType != types_ || s->colTitle != titles_ : !types_.empty() || !titles_.empty());
    size_t reported = wb_->reports().sheets.size();
    std::swap(reported, reported_);
    // Only the fields of a details page changed: the rest of it stays as it is
    Page fields = drawn_;
    if (p) fields.items = p->items;
    if (p && record_ && !moved && p->kind == PageKind::Details && fields == *p && !(drawn_ == *p)) {
        drawn_ = *p;
        fillRows();
        auto* bar = head_->findChild<QScrollArea*>("recordScroll")->verticalScrollBar();
        const int y = bar->value();
        showRecord();
        record_->parentWidget()->layout()->activate();
        record_->parentWidget()->adjustSize();
        bar->setValue(y);
        QTimer::singleShot(0, bar, [bar, y] { bar->setValue(y); });
    }
    // An overview shows the names of other pages, so any of them can matter
    else if (!p || !(drawn_ == *p) || moved || reported != wb_->reports().sheets.size() || p->kind == PageKind::Overview || !head_) {
        sheets_ = names;
        types_ = s ? s->colType : std::map<int, ColumnType>();
        titles_ = s ? s->colTitle : std::map<int, std::string>();
        buildPage();
    } else { fillRows(); showRecord(); }
    if (editing_ && (moved || (p && !(sided_ == *p)))) remakeSide();
    if (editing_ && (moved || p->kind == PageKind::Overview || p->kind == PageKind::Dashboard || !(trayed_ == *p))) QTimer::singleShot(0, this, [this] { buildTray(); });  // one of its controls may be busy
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
    sideWidth_ = 0;
    row_ = sel_ = -1;
    find_.clear();
    choices_.clear();
    boardChoices_.clear();
    drawn_ = {};
    if (const Page* p = now()) tab_ = p->kind == PageKind::Cards || p->kind == PageKind::Calendar ? ItemTab : PageTab;
    if (head_) { head_->hide(); head_->deleteLater(); head_ = nullptr; record_ = nullptr; }
    refresh();
    if (editing_) { buildTray(); remakeSide(); }
}
void InterfaceView::edit(bool on) {
    flush();
    editing_ = on && wb_ && !wb_->interfaces().empty();
    sel_ = -1;
    rules_->shut();
    if (!editing_) { sideBox_->hide(); sideWidth_ = 0; }
    if (const Page* p = now(); p && p->hidden && !editing_) page_ = 0;
    drawn_ = {};
    refresh();
    buildTray();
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
    std::optional<Reports> reports;
    if (k == PageKind::Dashboard) { reports = wb_->reports(); startBoard(*wb_, p, *reports); }
    change_([&](Interfaces& all) {
        if (place < 0 || place >= int(all.size())) { all.push_back({freeInterfaceId(all), ss(title.isEmpty() ? tr("Interface") : title), {}}); place = int(all.size()) - 1; }
        auto& pages = all[place].pages;
        if (k == PageKind::Overview) startOverview(p, pages, ss(tr("Pages")));
        else if (linked) linkPage(all[place], p.id);
        pages.push_back(p);
    }, {}, reports);
    if (!isVisible()) { page_ = p.id; return p.id; }
    editing_ = true;
    drawn_ = {};  // it may be open already, to look at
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
    for (auto& [c, i] : reports_) if (c) c->disconnect(this);
    reports_.clear();
    filters_ = nullptr;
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
    const bool designs = editing_ && list;
    record_->design(designs ? arranger_ : nullptr, sel_);
    arranger_->on = designs;
    if (designs) { arranger_->scroll = scroll; arranger_->place(in); scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded); }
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
// Makes do with less room: no list of names, and fewer fields beside each other. Words that are clicked while editing are picked
bool InterfaceView::eventFilter(QObject* o, QEvent* e) {
    if (e->type() == QEvent::MouseButtonPress && editing_ && o->property("item").isValid()) { pickItem(o->property("item").toInt()); return true; }
    if (e->type() == QEvent::Resize) {
        const int w = static_cast<QResizeEvent*>(e)->size().width();
        if (o == head_) { if (auto* n = head_->findChild<QWidget*>("nameSide")) n->setVisible(w >= (editing_ ? 900 : 560)); }
        else if (record_) record_->fit(w - 40);
    }
    return QWidget::eventFilter(o, e);
}
void InterfaceView::fillRows() {
    finding_->stop();
    const Page* at = now();
    if (at) for (auto& [c, i] : charts_) if (c && i < int(at->items.size())) c->setChart(*wb_, at->items[i], chartData(*wb_, at->items[i].chart));
    if (at && at->kind == PageKind::Dashboard) std::erase_if(boardChoices_, [&](auto& c) { return std::none_of(at->filters.begin(), at->filters.end(), [&](auto& f) { return f.id == c.first; }); });
    const auto global = at ? boardFilters(*at) : std::vector<BoardFilter>();
    if (at) for (auto& [c, i] : reports_) if (c && i < int(at->items.size())) {
        const PageItem& x = at->items[i];
        if (const Report* r = wb_->reports().find(x.report)) c->setReport(*wb_, *r, reportData(*wb_, onBoard(*wb_, *r, global), chosen(*r)), x.title, x.text);
    }
    if (at && at->kind == PageKind::Dashboard) showFilters();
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
std::vector<PageItem> InterfaceView::layoutOf(const Page& p) const {
    const Page* d = p.kind == PageKind::Details ? &p : p.details ? findPage(wb_->interfaces(), p.details) : nullptr;
    if (d) return d->items;
    std::vector<PageItem> all;
    for (int c : pageColumns(*wb_, p.sheet)) { PageItem i; i.col = c; all.push_back(i); }
    return all;
}
void InterfaceView::showRecord() {
    const Page* p = now();
    if (!record_ || !p) return;
    const int next = nextRow(*wb_->sheet(p->sheet));
    const bool on = row_ >= 0 && row_ < next && (p->opens || p->kind == PageKind::Details), designs = editing_ && p->kind == PageKind::Details;
    if (!on) row_ = -1;
    recordBox_->setVisible(on || designs);
    // While designing, the fields are there even if no row is
    if (on || designs) { const auto l = layoutOf(*p); const Page q = *p; record_->open(wb_, q.sheet, on ? row_ : std::min(next, kMaxRows - 1), l, q.edits); }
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
void InterfaceView::follow(const std::function<int(int, bool, int)>& now) {
    const Page* p = this->now();
    if (!p || row_ < 0) return;
    const int r = now(p->sheet, true, row_);
    if (r == row_) return;
    row_ = r;
    if (record_) { if (r < 0) record_->clear(); else record_->moved(r); }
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
QWidget* InterfaceView::pickable(int i, QVBoxLayout** in) {  // around words that can be clicked while editing
    auto* c = new QFrame;
    c->setObjectName("formCard");
    c->setProperty("picked", i == sel_);
    c->setProperty("item", i);
    c->setProperty("editable", true);
    c->setCursor(Qt::PointingHandCursor);
    c->installEventFilter(this);
    *in = new QVBoxLayout(c);
    (*in)->setContentsMargins(8, 6, 8, 6);
    (*in)->setSpacing(4);
    return c;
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
            QVBoxLayout* in = to;
            if (editing_) to->addWidget(pickable(i, &in));
            if (!x.title.empty() || (blank && editing_)) in->addWidget(words(x.title.empty() ? tr("No title") : qs(x.title), x.title.empty() ? "muted" : side ? "formHead" : "formSectionTitle"));
            if (!x.text.empty()) in->addWidget(words(qs(x.text), x.type == PageItem::Words ? nullptr : "muted"));
            continue;
        }
        const Page* target = x.type == PageItem::PageLink ? findPage(wb_->interfaces(), x.page) : nullptr;
        if (x.type == PageItem::PageLink && (!target || (target->hidden && !editing_))) continue;
        const QString title = !x.title.empty() ? qs(x.title) : target ? qs(target->name) : x.url.empty() ? tr("Link") : qs(x.url);
        auto* b = new LinkTile(target ? pageKindIcon(target->kind) : QString("open"), title, qs(x.text), side);
        b->setObjectName(QString("tile%1").arg(i));
        b->chosen = editing_ && sel_ == i;
        connect(b, &QAbstractButton::clicked, this, [this, x, i] { if (editing_) pickItem(i); else follow(x); });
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

std::vector<std::pair<InterfaceView::Tab, QString>> InterfaceView::tabs(const Page& p) const {
    const PageItem* x = sel_ >= 0 && sel_ < int(p.items.size()) ? &p.items[sel_] : nullptr;
    const auto t = x ? x->type : PageItem::Field;
    switch (p.kind) {
        case PageKind::Cards: return {{ItemTab, tr("Cards")}, {RowsTab, tr("Rows")}, {PageTab, tr("Page")}};
        case PageKind::Calendar: return {{ItemTab, tr("Calendar")}, {RowsTab, tr("Rows")}, {PageTab, tr("Page")}};
        case PageKind::Details: return {{ItemTab, x && x->isSection() ? tr("Section") : tr("Field")}, {RowsTab, tr("Rows")}, {PageTab, tr("Page")}};
        case PageKind::Dashboard:
            if (t == PageItem::Plot) return {{ItemTab, x->chart.kind == ChartKind::Number ? tr("Number") : tr("Chart")}, {DataTab, tr("Data")}, {PageTab, tr("Page")}};
            return {{ItemTab, t == PageItem::Words ? tr("Text") : tr("Report sheet")}, {PageTab, tr("Page")}};
        case PageKind::Overview: break;
    }
    return {{ItemTab, !x ? tr("Item") : t == PageItem::Group ? tr("Group") : t == PageItem::Words ? tr("Text") : tr("Link")}, {PageTab, tr("Page")}};
}
void InterfaceView::showTab(Tab t) {
    if (t == tab_) return;
    rules_->shut();
    flush();
    tab_ = t;
    buildSide();
}
void InterfaceView::remakeSide() { QTimer::singleShot(0, this, [this] { buildSide(); }); }
void InterfaceView::buildSide() {
    const Page* at = editing_ && wb_ ? now() : nullptr;
    if (!at) { sideBox_->hide(); return; }
    const int y = side_->property("tab").toInt() == tab_ ? side_->verticalScrollBar()->value() : 0;
    side_->setProperty("tab", tab_);
    // The keyboard goes back to the control it was in
    const QWidget* f = QApplication::focusWidget();
    const QString focus = f && side_->isAncestorOf(f) ? f->objectName() : QString();
    if (auto* old = side_->takeWidget()) { old->hide(); old->disconnect(this); old->deleteLater(); }
    filter_ = nullptr;
    const Page p = sided_ = *at;
    if (sel_ >= int(p.items.size())) sel_ = -1;
    {
        const bool was = std::exchange(busy_, true);
        const auto all = tabs(p);
        if (std::none_of(all.begin(), all.end(), [&](auto& t) { return t.first == tab_; })) tab_ = PageTab;
        while (tabBar_->count() > int(all.size())) tabBar_->removeTab(tabBar_->count() - 1);
        for (int i = 0; i < int(all.size()); ++i) {
            if (i >= tabBar_->count()) tabBar_->addTab(all[i].second);
            if (tabBar_->tabText(i) != all[i].second) tabBar_->setTabText(i, all[i].second);
            tabBar_->setTabData(i, int(all[i].first));
            if (all[i].first == tab_) tabBar_->setCurrentIndex(i);
        }
        busy_ = was;
    }
    auto* w = new QWidget;
    w->setObjectName("formSettings");
    w->setAttribute(Qt::WA_StyledBackground);
    auto* v = new QVBoxLayout(w);
    v->setContentsMargins(14, 12, 14, 16);
    v->setSpacing(6);
    const PageItem* x = sel_ >= 0 ? &p.items[sel_] : nullptr;
    if (tab_ == PageTab) sideForPage(v, p);
    else if (tab_ == RowsTab) sideForRows(v, p);
    else if (p.kind == PageKind::Cards || p.kind == PageKind::Calendar) sideForLook(v, p);
    else if (!x || (tab_ == DataTab && x->type != PageItem::Plot)) {
        auto* n = words(p.kind == PageKind::Details ? tr("Click a field or a section on the page to change it.\n\nDrag it to move it. Drop it at the right of another one to put them on one line.")
                        : p.kind == PageKind::Overview ? tr("Click a link, a group or a text on the page to change it. Add more at the left.")
                        : tab_ == DataTab && x ? tr("There is no data to choose here. Report sheets have their own page for that.")
                        : tr("Click a report sheet or a text on the page to change it. Drag a report sheet to move it. Add more at the left."), "muted");
        n->setProperty("about", "hint");
        v->addWidget(n);
    } else {
        itemHead(v, p);
        if (x->type == PageItem::Plot) sideForChart(v, p, tab_ == DataTab); else if (x->type == PageItem::Show) sideForReport(v, p); else if (x->type == PageItem::Field) sideForField(v, p); else sideForItem(v, p);
    }
    v->addStretch();
    side_->setWidget(w);
    sideBox_->show();
    w->show();
    // It only gets wider, so that the page doesn't jump from one tab to the next
    const int need = std::max(w->minimumSizeHint().width() + side_->verticalScrollBar()->sizeHint().width(), tabBar_->sizeHint().width()) + 3;
    sideWidth_ = std::clamp(std::max(sideWidth_, need), 310, 470);
    sideBox_->setFixedWidth(sideWidth_);
    w->layout()->activate();
    side_->verticalScrollBar()->setValue(y);
    if (!focus.isEmpty() && !side_->isAncestorOf(QApplication::focusWidget())) if (auto* to = w->findChild<QWidget*>(focus)) to->setFocus();
}
void InterfaceView::sideForPage(QVBoxLayout* v, const Page& p) {
    Maker m{v, [] {}};
    m.text(tr("Name"), "faceName", p.name, [this](const std::string& s) { if (!trim(s).empty()) later([s](Page& p) { p.name = s; }, "name"); });
    v->addWidget(words(tr("Description"), "muted"));
    auto* about = richBox({}, p.about, font(), 90);
    about->setObjectName("faceAboutEdit");
    about->setAccessibleName(tr("Description"));
    v->addWidget(richTools(about));
    v->addWidget(about);
    connect(about, &QTextEdit::textChanged, this, [this, about] {
        const std::string rich = toRich(about->document()), plain = plainOf(about->document());
        later([t = !rich.empty() ? rich : plain.empty() ? std::string() : "<p>" + richEscape(plain) + "</p>"](Page& p) { p.about = t; }, "about");
    });
    if (p.kind == PageKind::Overview) {
        m.head(tr("Pictures"));
        for (bool cover : {true, false}) {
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
        }
    }
    m.head(tr("This page"));
    m.tick(tr("Hide it from the list"), "faceHidden", p.hidden, [this](bool y) { set([y](Page& p) { p.hidden = y; }); });
    m.press(tr("Duplicate page"), "faceCopy", [this] { QTimer::singleShot(0, this, [this] { duplicate(page_); }); });
    m.press(tr("Delete page"), "faceDelete", [this] { QTimer::singleShot(0, this, [this] { int k = 0; if (findPage(wb_->interfaces(), page_, &k)) remove(k, page_); }); });
}
// A column, or none
void InterfaceView::columnPick(QVBoxLayout* v, const Page& p, const QString& label, const char* name, int now, const QString& none, const std::function<bool(int)>& fits, const std::function<void(Page&, int)>& put) {
    Maker m{v, [] {}};
    auto ids = std::make_shared<std::vector<int>>();
    QStringList l;
    int here = 0;
    if (!none.isEmpty()) { ids->push_back(-1); l << none; }
    for (int c = 0; c < std::max(columnsInUse(*wb_, p.sheet), now + 1); ++c) if (c == now || fits(c)) { if (c == now) here = int(ids->size()); ids->push_back(c); l << columnText(*wb_, p.sheet, c); }
    auto* b = m.pick(label, name, l, now < 0 && none.isEmpty() ? -1 : here, [this, ids, put](int i) { set([c = (*ids)[i], put](Page& p) { put(p, c); }); remakeSide(); });
    if (l.isEmpty()) { b->setEnabled(false); b->setPlaceholderText(tr("There is none in this sheet")); }
    else if (now < 0) b->setPlaceholderText(tr("Choose a column"));
}
void InterfaceView::openRules(Rules r, int sheet, QWidget* button, const QString& about, int col) {
    if (rules_->isVisible()) { rules_->shut(); return; }
    ruled_ = r;
    rules_->about = about;
    rules_->open(wb_, sheet, ViewPanel::Filter, button, col);
}
void InterfaceView::sideForRows(QVBoxLayout* v, const Page& p) {
    Maker m{v, [] {}};
    const auto& order = wb_->order();
    QStringList names;
    for (int id : order) names << qs(wb_->sheetName(id));
    const int at = int(std::find(order.begin(), order.end(), p.sheet) - order.begin());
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
    const auto any = [](int) { return true; };
    filter_ = tool("faceFilter", "filter", {}, true);
    const auto f = p.filter.filterCols();
    filter_->setText(f.empty() ? tr("Filter") : f.size() == 1 ? tr("Filtered by %1").arg(fontMetrics().elidedText(columnText(*wb_, p.sheet, f[0]), Qt::ElideRight, 140)) : tr("Filtered by %1 columns").arg(f.size()));
    filter_->setAccessibleName(filter_->text());
    connect(filter_, &QToolButton::clicked, this, [this] { if (const Page* q = now()) openRules(PageRules, q->sheet, filter_, tr("Only rows that match are on this page")); });
    v->addSpacing(4);
    v->addWidget(filter_, 0, Qt::AlignLeft);
    if (p.kind != PageKind::Calendar) {
        columnPick(v, p, tr("Sorted by"), "faceSort", p.sortCol, tr("The order in the sheet"), any, [](Page& p, int c) { p.sortCol = c; });
        if (p.sortCol >= 0) m.pick(tr("Order"), "faceOrder", {tr("Smallest or A first"), tr("Largest or Z first")}, p.descending, [this](int i) { set([i](Page& p) { p.descending = i == 1; }); });
    }
    if (p.kind == PageKind::Details) columnPick(v, p, tr("Under the name in the list"), "faceUnder", p.underCol, tr("Nothing"), any, [](Page& p, int c) { p.underCol = c; });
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
void InterfaceView::sideForLook(QVBoxLayout* v, const Page& p) {  // of cards, and of calendars
    Maker m{v, [] {}};
    if (!wb_->sheet(p.sheet)) { v->addWidget(words(tr("Choose a sheet under Rows first."), "muted")); return; }
    const auto dates = [&](int c) { return formType(*wb_, p.sheet, c).dated(); };
    const auto picks = [&](int c) { const auto* t = wb_->lookType(p.sheet, c); return t && t->kind == Kind::Select; };
    if (p.kind == PageKind::Calendar) {
        columnPick(v, p, tr("Date"), "faceDate", p.dateCol, {}, dates, [](Page& p, int c) { p.dateCol = c; });
        columnPick(v, p, tr("Last day, for rows that take longer"), "faceEnd", p.endCol, tr("None"), dates, [](Page& p, int c) { p.endCol = c; });
        m.pick(tr("Shows at first"), "faceSpan", spanNames(), int(p.span), [this](int i) { set([i](Page& p) { p.span = Span(i); }); });
    } else m.pick(tr("Size of the cards"), "faceSize", {tr("Small"), tr("Medium"), tr("Large")}, p.size, [this](int i) { set([i](Page& p) { p.size = i; }); });
    columnPick(v, p, tr("Color from"), "faceColor", p.colorCol, tr("None"), picks, [](Page& p, int c) { p.colorCol = c; });
    v->addSpacing(6);
    v->addWidget(words(p.kind == PageKind::Cards ? tr("Choose the fields on the cards at the left.") : tr("Choose what is shown next to the name at the left."), "muted"));
}
void InterfaceView::itemHead(QVBoxLayout* v, const Page& p) {
    const PageItem& x = p.items[sel_];
    const int i = sel_, n = int(p.items.size());
    const QString name = x.type == PageItem::Field ? (x.title.empty() ? columnText(*wb_, p.sheet, x.col) : qs(x.title)) : x.type == PageItem::Section ? tr("Section") : x.type == PageItem::Group ? tr("Group") : x.type == PageItem::Words ? tr("Text")
        : x.type == PageItem::Plot ? (x.chart.kind == ChartKind::Number ? tr("Number") : tr("Chart")) : x.type == PageItem::Show ? tr("Report sheet") : x.type == PageItem::WebLink ? tr("Web link") : tr("Link to a page");
    auto* top = new QHBoxLayout;
    top->setSpacing(0);
    top->addWidget(words(name, "formHead"), 1);
    auto add = [&](const char* name, const char* ic, const QString& tip, bool on, std::function<void()> fn) {
        auto* b = tool(name, ic, tip, false);
        b->setEnabled(on);
        connect(b, &QToolButton::clicked, this, [this, fn] { QTimer::singleShot(0, this, fn); });
        top->addWidget(b, 0, Qt::AlignTop);
    };
    add("itemUp", "up", tr("Move up"), i > 0, [this, i, to = nextPlace(p.items, i, false)] { arrange(i, to, false); });
    add("itemDown", "down", tr("Move down"), i + 1 < n, [this, i, to = nextPlace(p.items, i, true)] { arrange(i, to, false); });
    if (x.type == PageItem::Plot) add("itemCopy", "copy", tr("Make a copy"), true, [this, x] { insertItem(x); });
    add("itemRemove", "bin", x.type == PageItem::Field ? tr("Take this field off the page. The column stays") : x.type == PageItem::Section || x.type == PageItem::Group ? tr("Remove it. What is in it stays") : tr("Remove"), true, [this, i] { removeItem(i); });
    v->addLayout(top);
}
void InterfaceView::sideForField(QVBoxLayout* v, const Page& p) {
    Maker m{v, [] {}};
    const PageItem x = p.items[sel_];
    const int i = sel_;
    auto put = [this, i](const char* key, std::function<void(PageItem&)> fn) { later([=](Page& p) { if (i < int(p.items.size())) fn(p.items[i]); }, key); };
    auto now_ = [this, i](std::function<void(PageItem&)> fn) { set([=](Page& p) { if (i < int(p.items.size())) fn(p.items[i]); }); };
    m.text(tr("Label"), "itemTitle", x.title, [put](const std::string& s) { put("title", [s](PageItem& x) { x.title = s; }); }, columnText(*wb_, p.sheet, x.col));
    m.text(tr("Help text"), "itemText", x.text, [put](const std::string& s) { put("text", [s](PageItem& x) { x.text = s; }); }, qs(columnAbout(*wb_, p.sheet, x.col)).replace('\n', ' '));
    auto* row = new QHBoxLayout;
    row->addWidget(words(tr("Column: %1 (%2)").arg(columnText(*wb_, p.sheet, x.col), kindTitle(formType(*wb_, p.sheet, x.col).kind)), "muted"), 1);
    auto* b = tool("itemColumn", "", tr("Change..."), true, tr("Change the column's title, type and rules, in the sheet too"));
    connect(b, &QToolButton::clicked, this, [this, c = x.col, sheet = p.sheet] { flush(); openColumn(this, wb_, sheet, c, false, change, [this](int) { refresh(); }); });
    row->addWidget(b);
    v->addLayout(row);
    m.head(tr("Place"));
    auto* beside = m.tick(tr("On the same line as the field before"), "itemBeside", x.beside, [now_](bool y) { now_([y](PageItem& x) { x.beside = y; }); });
    beside->setEnabled(i > 0 && !p.items[i - 1].isSection());
    m.pick(tr("Width, next to others"), "itemSize", {tr("Small"), tr("Medium"), tr("Large")}, x.size, [now_](int k) { now_([k](PageItem& x) { x.size = k; }); });
    m.head(tr("What people can do"));
    const bool formula = worksItOut(*wb_, p.sheet, x.col) || wb_->sheet(p.sheet)->filledCol(x.col);
    auto* lock = m.tick(tr("People can't change it"), "itemLocked", x.locked || formula || !p.edits, [now_](bool y) { now_([y](PageItem& x) { x.locked = y; }); });
    lock->setEnabled(!formula && p.edits);
    if (formula) v->addWidget(words(tr("Cells fills in this column."), "muted"));
    else if (!p.edits) v->addWidget(words(tr("Nobody can change rows on this page. That is set under Rows."), "muted"));
    whenPart(v, p);
}
void InterfaceView::whenPart(QVBoxLayout* v, const Page& p) {
    Maker m{v, [] {}};
    m.head(tr("When it shows"));
    whenText_ = words({}, "muted");
    whenText_->setProperty("about", "when");
    v->addWidget(whenText_);
    auto* b = m.press(tr("Conditions..."), "itemWhen", [] {});
    connect(b, &QPushButton::clicked, this, [this, b, sheet = p.sheet, section = p.items[sel_].isSection()] {
        flush();
        const auto l = pageColumns(*wb_, sheet);
        openRules(ItemRules, sheet, b, section ? tr("Show this section only for rows that match your conditions.") : tr("Show this field only for rows that match your conditions."), l.empty() ? 0 : l[0]);
    });
    showWhen();
}
void InterfaceView::showWhen() {
    const Page* p = now();
    if (!whenText_ || !p || sel_ < 0 || sel_ >= int(p->items.size())) return;
    QStringList l;
    for (int c : p->items[sel_].when.filterCols()) l << columnText(*wb_, p->sheet, c);
    whenText_->setText(l.isEmpty() ? tr("Always") : tr("Only for some rows. Depends on: %1").arg(l.join(", ")));
}
void InterfaceView::sideForItem(QVBoxLayout* v, const Page& p) {
    Maker m{v, [] {}};
    const PageItem x = p.items[sel_];
    const int i = sel_;
    auto put = [this, i](const char* key, std::function<void(PageItem&)> fn) { later([=](Page& p) { if (i < int(p.items.size())) fn(p.items[i]); }, key); };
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
        if (x.type == PageItem::Words) v->addWidget(words(p.kind == PageKind::Dashboard ? tr("Also behind the report sheets after this text, up to the next text.") : tr("Also behind the links after this text."), "muted"));
    }
    if (x.isSection()) {
        m.pick(tr("Names of the fields"), "itemNames", {tr("Above the values"), tr("To the left of the values")}, x.side, [this, i](int k) { set([=](Page& p) { p.items[i].side = k == 1; }); });
        whenPart(v, p);
    }
    if (x.title.empty() && x.type != PageItem::PageLink) QTimer::singleShot(0, t, [t] { t->setFocus(); });
}

// ---- what is on the page ----

void InterfaceView::buildTray() {
    const QListWidget* had = tray_ ? tray_->findChild<QListWidget*>() : nullptr;
    const int y = had ? had->verticalScrollBar()->value() : 0;
    const bool focus = had && had->hasFocus();
    if (tray_) { tray_->hide(); tray_->disconnect(this); for (auto* c : tray_->findChildren<QObject*>()) c->disconnect(this); tray_->deleteLater(); tray_ = nullptr; }
    items_ = nullptr;
    const Page* at = editing_ && wb_ ? now() : nullptr;
    pages_->setMaximumHeight(at ? std::max(110, height() * 3 / 10) : QWIDGETSIZE_MAX);
    if (!at) return;
    const Page p = trayed_ = *at;
    if (sel_ >= int(p.items.size())) sel_ = -1;
    tray_ = new QWidget;
    tray_->setObjectName("faceTray");
    tray_->setAttribute(Qt::WA_StyledBackground);
    auto* v = new QVBoxLayout(tray_);
    v->setContentsMargins(2, 10, 2, 4);
    v->setSpacing(6);
    if (p.kind == PageKind::Overview || p.kind == PageKind::Dashboard) trayForItems(v, p);
    else if (wb_->sheet(p.sheet)) { if (p.kind == PageKind::Details) trayForColumns(v, p); else trayForFields(v, p); }
    left_->insertWidget(3, tray_, 3);
    tray_->show();
    if (auto* l = tray_->findChild<QListWidget*>()) QTimer::singleShot(0, l, [l, y] { l->doItemsLayout(); l->verticalScrollBar()->setValue(y); });  // the rows were measured before the list had its style
    if (auto* l = tray_->findChild<QListWidget*>(); l && focus) l->setFocus();
}
// Columns that aren't on a details page yet, to click or to drag to their place
void InterfaceView::trayForColumns(QVBoxLayout* v, const Page& p) {
    std::set<int> used;
    for (auto& x : p.items) if (x.type == PageItem::Field) used.insert(x.col);
    auto* l = new QListWidget;
    l->setObjectName("faceColumns");
    l->setAccessibleName(tr("Fields that are not on the page"));
    l->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    l->setIconSize({15, 15});
    for (int c : pageColumns(*wb_, p.sheet)) if (!used.count(c)) {
        auto* i = new QListWidgetItem(icon(kindIcon(formType(*wb_, p.sheet, c).kind)), columnText(*wb_, p.sheet, c), l);
        i->setData(Qt::UserRole, c);
        i->setToolTip(i->text().toHtmlEscaped());
    }
    v->addWidget(words(tr("Not on the page"), "formHead"));
    v->addWidget(words(l->count() ? tr("Click a field to add it, or drag it to its place.") : tr("Every field is on the page."), "muted"));
    v->addWidget(l, 1);
    arranger_->list(l);
    auto press = [&](const QString& t, const char* name, std::function<void()> fn) { auto* b = new QPushButton(t); b->setObjectName(name); connect(b, &QPushButton::clicked, this, [this, fn] { QTimer::singleShot(0, this, fn); }); v->addWidget(b); };
    press(tr("Add a section"), "faceAddSection", [this] { addSection(); });
    press(tr("New column..."), "faceNewColumn", [this, sheet = p.sheet] {
        flush();
        openColumn(this, wb_, sheet, columnsInUse(*wb_, sheet), true, change, [this, sheet](int c) { refresh(); if (const Page* q = now(); q && q->sheet == sheet && !wb_->sheet(sheet)->filledCol(c)) addField(c, -1, false); });
    });
}
// Every field, with a tick for those on the cards or next to the name in a calendar
void InterfaceView::trayForFields(QVBoxLayout* v, const Page& p) {
    v->addWidget(words(p.kind == PageKind::Calendar ? tr("Also shown with the name") : tr("Fields on the cards"), "formHead"));
    auto* l = itemList(v, "faceItems");
    auto add = [&](int item, int col) {
        auto* i = new QListWidgetItem(icon(kindIcon(formType(*wb_, p.sheet, col).kind)), columnText(*wb_, p.sheet, col), l);
        i->setData(Qt::UserRole, item);
        i->setData(Qt::UserRole + 1, col);
        i->setCheckState(item >= 0 ? Qt::Checked : Qt::Unchecked);
        i->setFlags(item < 0 ? i->flags() & ~(Qt::ItemIsDropEnabled | Qt::ItemIsDragEnabled) : i->flags() & ~Qt::ItemIsDropEnabled);
        if (item >= 0 && item == sel_) l->setCurrentItem(i);
    };
    const QSignalBlocker quiet(l);
    std::set<int> on;
    for (int i = 0; i < int(p.items.size()); ++i) if (p.items[i].type == PageItem::Field) { on.insert(p.items[i].col); add(i, p.items[i].col); }
    for (int c : pageColumns(*wb_, p.sheet)) if (!on.count(c)) add(-1, c);
    if (sel_ < 0) l->setCurrentItem(nullptr);
    connect(l, &QListWidget::itemChanged, this, [this](QListWidgetItem* i) {
        const int col = i->data(Qt::UserRole + 1).toInt();
        const bool y = i->checkState() == Qt::Checked;
        sel_ = -1;
        set([=](Page& p) {
            std::erase_if(p.items, [&](auto& x) { return x.type == PageItem::Field && x.col == col; });
            if (y) { PageItem n; n.col = col; p.items.push_back(n); }
        });
    });
    auto* row = new QHBoxLayout;
    auto* up = tool("itemUp", "up", tr("Move up"), false);
    auto* down = tool("itemDown", "down", tr("Move down"), false);
    connect(up, &QToolButton::clicked, this, [this] { if (sel_ > 0) arrange(sel_, sel_ - 1, false); });
    connect(down, &QToolButton::clicked, this, [this] { if (const Page* p = now(); p && sel_ >= 0 && sel_ + 1 < int(p->items.size())) arrange(sel_, sel_ + 2, false); });
    row->addWidget(up);
    row->addWidget(down);
    row->addWidget(words(tr("Or drag to reorder"), "muted"), 1);
    v->addLayout(row);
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
    v->addWidget(l, 1);
    connect(l, &QListWidget::currentItemChanged, this, [this](QListWidgetItem* i) {
        const Page* p = now();
        const int k = i ? i->data(Qt::UserRole).toInt() : -1;
        if (!p || k == sel_ || k >= int(p->items.size())) return;
        if (p->kind == PageKind::Overview || p->kind == PageKind::Dashboard) pickItem(k); else sel_ = k;
    });
    connect(l->model(), &QAbstractItemModel::rowsMoved, this, [this, l] {
        std::vector<int> order;
        for (int i = 0; i < l->count(); ++i) if (const int k = l->item(i)->data(Qt::UserRole).toInt(); k >= 0) order.push_back(k);
        QTimer::singleShot(0, this, [this, order] {
            const Page* p = now();
            if (!p || order.size() != p->items.size()) return;
            flush();
            const auto at = std::find(order.begin(), order.end(), sel_);
            if (sel_ >= 0 && at != order.end()) sel_ = int(at - order.begin());
            set([order](Page& p) { std::vector<PageItem> n; for (int k : order) n.push_back(p.items[k]); p.items = n; });
            showPicked(false);
        });
    });
    return l;
}
// Everything on an overview or a dashboard, in order
void InterfaceView::trayForItems(QVBoxLayout* v, const Page& p) {
    const bool board = p.kind == PageKind::Dashboard;
    v->addWidget(words(tr("On the page"), "formHead"));
    auto* l = itemList(v, "faceItems");
    {
        const QSignalBlocker quiet(l);
        for (int i = 0; i < int(p.items.size()); ++i) {
            const PageItem& x = p.items[i];
            const bool chart = x.type == PageItem::Plot;
            const Report* report = x.type == PageItem::Show ? wb_->reports().find(x.report) : nullptr;
            const Page* to = x.type == PageItem::PageLink ? findPage(wb_->interfaces(), x.page) : nullptr;
            const QString t = !x.title.empty() ? qs(x.title) : chart ? qs(chartTitle(*wb_, x.chart)) : report ? (report->empty() && report->name.empty() ? tr("New report sheet") : qs(reportTitle(*wb_, *report))) : to ? qs(to->name) : x.type == PageItem::Group ? tr("Group") : x.type == PageItem::Words ? (x.text.empty() ? tr("Text") : qs(x.text)) : x.url.empty() ? tr("Link") : qs(x.url);
            auto* n = new QListWidgetItem(icon(chart ? chartKindIcon(x.chart.kind) : report ? markIcon(report->mark) : to ? pageKindIcon(to->kind) : x.type == PageItem::Group ? QString("group") : x.type == PageItem::Words ? QString("klong") : QString("open")), t, l);
            n->setData(Qt::UserRole, i);
            n->setToolTip(t.toHtmlEscaped());
            n->setFlags(n->flags() & ~Qt::ItemIsDropEnabled);
            if (x.heads()) { QFont b = l->font(); b.setWeight(QFont::DemiBold); n->setFont(b); }
            if (i == sel_) l->setCurrentItem(n);
        }
        if (sel_ < 0) l->setCurrentItem(nullptr);
    }
    auto* grid = new QGridLayout;
    grid->setSpacing(6);
    int k = 0;
    auto press = [&](const QString& t, const char* name, std::function<void()> fn) { auto* b = new QPushButton(t); b->setObjectName(name); connect(b, &QPushButton::clicked, this, [this, fn] { QTimer::singleShot(0, this, fn); }); if (board) grid->addWidget(b, k, 0, 1, 2); else grid->addWidget(b, k / 2, k % 2); ++k; return b; };
    auto insert = [this](PageItem::Type t, int page = 0) { PageItem n; n.type = t; n.page = page; insertItem(n); };
    v->addWidget(words(tr("Add"), "formHead"));
    if (board) {
        auto* add = press(tr("Report sheet"), "addReport", [] {});
        add->disconnect(this);
        connect(add, &QPushButton::clicked, this, [this, add] {
            auto* m = new QMenu(this);
            m->setObjectName("addReportMenu");
            m->setAttribute(Qt::WA_DeleteOnClose);
            for (auto& r : wb_->reports().sheets) m->addAction(icon(markIcon(r.mark)), fontMetrics().elidedText(qs(reportTitle(*wb_, r)).replace('\n', ' '), Qt::ElideRight, 320).replace('&', "&&"), this, [this, id = r.id] { QTimer::singleShot(0, this, [this, id] { addReport(id); }); });
            if (!m->isEmpty()) m->addSeparator();
            m->addAction(icon("plus"), tr("A new report sheet"), this, [this] { QTimer::singleShot(0, this, [this] { addReport(0); }); })->setObjectName("addNewReport");
            m->popup(add->mapToGlobal(QPoint(0, add->height() + 2)));
        });
        press(tr("Text"), "addWords", [insert] { insert(PageItem::Words); });
        auto* f = press(tr("Filter"), "addBoardFilter", [this] { addBoardFilter(); });
        f->setEnabled(!boardReports(p).empty());
        f->setToolTip(tr("One filter for several report sheets, also of different data"));
    } else {
        int first = 0;
        for (auto& f : wb_->interfaces()) for (auto& o : f.pages) if (o.id != p.id && std::none_of(p.items.begin(), p.items.end(), [&](auto& x) { return x.type == PageItem::PageLink && x.page == o.id; }) && !first) first = o.id;
        for (auto& f : wb_->interfaces()) for (auto& o : f.pages) if (o.id != p.id && !first) first = o.id;
        press(tr("Group"), "addGroup", [insert] { insert(PageItem::Group); });
        press(tr("Text"), "addWords", [insert] { insert(PageItem::Words); });
        auto* to = press(tr("Page"), "addPageLink", [insert, first] { insert(PageItem::PageLink, first); });
        to->setEnabled(first);
        to->setToolTip(tr("A link to another page"));
        press(tr("Link"), "addWebLink", [insert] { insert(PageItem::WebLink); })->setToolTip(tr("A link to a web address"));
    }
    v->addLayout(grid);
}
void InterfaceView::showPicked(bool scroll) {
    const Page* p = now();
    if (!p) return;
    if (p->kind == PageKind::Overview || p->kind == PageKind::Dashboard) { buildPage(); buildTray(); }
    else if (p->kind == PageKind::Details && record_) {
        record_->pick(sel_);
        auto* a = head_->findChild<QScrollArea*>("recordScroll");
        if (auto* c = scroll ? record_->cardOf(sel_) : nullptr; c && a) QTimer::singleShot(0, c, [a, c] { a->ensureWidgetVisible(c, 0, 20); });
    } else buildTray();
    buildSide();
}
void InterfaceView::pickItem(int i) {
    QTimer::singleShot(0, this, [this, i] {
        rules_->shut();
        flush();
        const Page* p = now();
        if (!p || i >= int(p->items.size())) return;
        const Tab to = i < 0 ? (tab_ == ItemTab ? PageTab : tab_) : tab_ == DataTab && p->items[i].type == PageItem::Plot ? DataTab : ItemTab;
        if (i == sel_ && to == tab_) return;
        sel_ = i;
        tab_ = to;
        showPicked(false);
    });
}
void InterfaceView::insertItem(PageItem n) {
    flush();
    const int at = sel_ >= 0 ? sel_ + 1 : int(now()->items.size());
    const size_t was = now()->items.size();
    set([=](Page& p) { p.items.insert(p.items.begin() + std::min<size_t>(at, p.items.size()), n); });
    if (now()->items.size() == was) { emit message(tr("This page is full")); return; }
    sel_ = at;
    tab_ = ItemTab;
    showPicked(true);
}
void InterfaceView::addField(int col, int before, bool beside) {
    const Page* p = now();
    if (!p || p->kind != PageKind::Details || std::any_of(p->items.begin(), p->items.end(), [&](auto& x) { return x.type == PageItem::Field && x.col == col; })) return;
    rules_->shut();
    flush();
    const size_t was = now()->items.size();
    int at = -1;
    set([&](Page& p) {
        PageItem n;
        n.col = col;
        p.items.push_back(n);
        const int last = int(p.items.size()) - 1;
        at = moveItem(p.items, last, before < 0 ? (sel_ >= 0 ? sel_ + 1 : last) : before, beside);
    });
    if (now()->items.size() == was) { emit message(tr("This page is full")); return; }
    sel_ = at;
    tab_ = ItemTab;
    showPicked(true);
}
void InterfaceView::addSection() {
    PageItem n;
    n.type = PageItem::Section;
    n.title = ss(tr("New section"));
    insertItem(n);
}
void InterfaceView::removeItem(int i) {
    rules_->shut();
    pending_ = nullptr;
    typing_->stop();
    sel_ = -1;
    set([i](Page& p) { if (i < int(p.items.size())) takeItem(p.items, i); });
    showPicked(false);
}
void InterfaceView::arrange(int i, int before, bool beside) {
    rules_->shut();
    flush();
    const Page* p = now();
    if (!p || i < 0 || i >= int(p->items.size())) return;
    int at = i;
    set([&](Page& p) { at = moveItem(p.items, i, before, beside); });
    sel_ = at;
    if (p->kind == PageKind::Details) tab_ = ItemTab;
    showPicked(true);
}

// ---- dashboards ----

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
    filters_ = new FlowBox;
    filters_->setObjectName("boardFilters");
    filters_->hide();
    auto* fr = new QHBoxLayout;
    fr->setContentsMargins(8, 2, 8, 0);
    fr->addWidget(filters_);
    in->addLayout(fr);
    auto* grid = new ChartGrid;
    grid->setObjectName("chartGrid");
    for (int i = 0; i < int(p.items.size()); ++i) {
        const PageItem& x = p.items[i];
        if (x.type == PageItem::Show) {
            const Report* r = wb_->reports().find(x.report);
            if (!r) continue;
            auto* c = new ReportChart;
            c->setObjectName(QString("report%1").arg(i));
            c->setCard(editing_, editing_ && i == sel_);
            connect(c, &ReportChart::clicked, this, [this, i] { pickItem(i); });
            connect(c, &ReportChart::opened, this, [this, id = x.report] { emit reportWanted(id); });
            connect(c, &ReportChart::dragged, grid, [grid, c](const QPoint& at, bool done) { grid->dragging(c, at, done); });
            connect(c, &ReportChart::rowsWanted, this, [this, sheet = r->sheet](const QString& about, const std::vector<int>& rows, const QPoint& at) { showRows(about, sheet, rows, at); });
            reports_.push_back({c, i});
            grid->add(c, x.wide, x.tall, i);
            continue;
        }
        if (x.type != PageItem::Plot) {
            grid->section(x.color);
            QVBoxLayout* bv;
            auto* b = new QWidget;
            b->setObjectName(QString("boardText%1").arg(i));
            bv = new QVBoxLayout(b);
            bv->setContentsMargins(0, editing_ ? 0 : 6, 0, 0);
            if (editing_) bv->addWidget(pickable(i, &bv));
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
        auto* n = words(editing_ ? tr("Nothing here yet. Add a report sheet at the left.") : tr("Nothing here yet. Choose Edit to add report sheets."), "muted");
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
void InterfaceView::showRows(const QString& about, int sheet, const std::vector<int>& rows, const QPoint& at) { showRowsMenu(this, *wb_, sheet, about, rows, at, [this](int s, int r) { emit rowWanted(s, r); }); }
static const int kWides[] = {3, 4, 6, 8, 9, 12};
static QStringList wideNames() { return {InterfaceView::tr("A quarter of the page"), InterfaceView::tr("A third"), InterfaceView::tr("Half"), InterfaceView::tr("Two thirds"), InterfaceView::tr("Three quarters"), InterfaceView::tr("All of it")}; }
static int widePlace(int wide) { int at = 2; for (int k = 0; k < 6; ++k) if (kWides[k] <= wide) at = k; return at; }

// ---- report sheets on a dashboard ----

std::vector<BoardFilter> InterfaceView::boardFilters(const Page& p) const {
    std::vector<BoardFilter> l = p.filters;
    for (auto& f : l) if (const auto c = boardChoices_.find(f.id); c != boardChoices_.end()) f.set(c->second);
    return l;
}
// Whether a filter of the whole dashboard takes the place of a report sheet's own one on this field
static bool taken(const Workbook& wb, const Page* p, const Report& r, const Pill& field) {
    return p && !field.total && std::any_of(p->filters.begin(), p->filters.end(), [&](auto& f) { const auto* u = f.use(r.sheet); return u && f.reaches(r) && u->col == field.col && u->field == field.field && usable(wb, *u); });
}
void InterfaceView::addBoardFilter() {
    const Page* p = now();
    if (!p || p->kind != PageKind::Dashboard) return;
    flush();
    if (now()->filters.size() >= size_t(kMaxBoardFilters)) { emit message(tr("There can be no more filters")); return; }
    editBoardFilter(0);
}
void InterfaceView::editBoardFilter(int id) {
    const Page* p = now();
    if (!p) return;
    BoardFilter f;
    for (auto& x : p->filters) if (x.id == id) f = x;
    auto* d = new BoardFilterDialog(this, *wb_, *p, f);
    d->setAttribute(Qt::WA_DeleteOnClose);
    connect(d, &QDialog::accepted, this, [this, d, page = p->id] {
        const BoardFilter f = d->filter();
        const bool gone = d->removed();
        QTimer::singleShot(0, this, [this, f, gone, page] {
            if (page_ != page || !now()) return;
            boardChoices_.erase(f.id);
            set([=](Page& p) {
                if (gone) { std::erase_if(p.filters, [&](auto& x) { return x.id == f.id; }); return; }
                for (auto& x : p.filters) if (x.id == f.id) { x = f; return; }
                int most = 0;
                for (auto& x : p.filters) most = std::max(most, x.id);
                p.filters.push_back(f);
                p.filters.back().id = newId(most);
            });
        });
    });
    d->open();
}

std::vector<InterfaceView::Shown> InterfaceView::shownFilters(const Page& p) const {
    std::vector<Shown> l;
    for (auto& x : p.items) if (const Report* r = x.type == PageItem::Show ? wb_->reports().find(x.report) : nullptr)
        for (auto& f : r->filters) if (f.shown && !taken(*wb_, &p, *r, f.field) && std::none_of(l.begin(), l.end(), [&](auto& o) { return o.sheet == r->sheet && o.filter.field.same(f.field); })) {
            Shown s{r->sheet, f, false};
            for (auto& [sheet, c] : choices_) if (sheet == r->sheet && c.field.same(f.field)) { s.filter = c; s.changed = true; }
            l.push_back(s);
        }
    return l;
}
std::vector<ReportFilter> InterfaceView::chosen(const Report& r) const {
    std::vector<ReportFilter> l;
    for (auto& [sheet, f] : choices_) {
        if (sheet == r.sheet && taken(*wb_, now(), r, f.field)) continue;
        const bool own = std::any_of(r.filters.begin(), r.filters.end(), [&, &f = f](auto& x) { return x.field.same(f.field); });
        if (sheet == r.sheet && (!f.field.total || own)) l.push_back(f);  // a total means something else in another one
    }
    return l;
}
void InterfaceView::showFilters() {
    auto* box = static_cast<FlowBox*>(filters_.data());
    const Page* p = now();
    if (!box || !p) return;
    std::erase_if(choices_, [&](auto& c) { return std::none_of(p->items.begin(), p->items.end(), [&](auto& x) { const Report* r = x.type == PageItem::Show ? wb_->reports().find(x.report) : nullptr; return r && r->sheet == c.first && std::any_of(r->filters.begin(), r->filters.end(), [&](auto& f) { return f.shown && f.field.same(c.second.field) && !taken(*wb_, p, *r, f.field); }); }); });
    const auto l = shownFilters(*p);
    box->clear();
    // First those of the whole dashboard. While editing, a click changes what they are
    const auto ids = boardReports(*p);
    for (auto& f : boardFilters(*p)) {
        int reached = 0;
        for (int id : ids) if (const Report* r = wb_->reports().find(id)) reached += f.reaches(*r) && usable(*wb_, *f.use(r->sheet));
        if (!editing_ && !reached) continue;
        const QString full = qs(filterText(boardFilterName(*wb_, f), f.filter(firstUse(*wb_, f))));
        const QString about = tr("Filters %1 of the %2 report sheets here").arg(reached).arg(ids.size());
        auto* b = tool(qPrintable(QString("globalFilter%1").arg(f.id)), editing_ ? "pencil" : "filter", fontMetrics().elidedText(full, Qt::ElideRight, fontMetrics().height() * 18).replace('&', "&&"), true, (full + "\n" + about).toHtmlEscaped().replace('\n', "<br>"));
        b->setProperty("boardFilter", true);
        b->setProperty("on", boardChoices_.count(f.id) > 0);
        connect(b, &QToolButton::clicked, this, [this, f] {
            if (editing_) { flush(); editBoardFilter(f.id); return; }
            auto* d = new FilterDialog(this, *wb_, f);
            d->setAttribute(Qt::WA_DeleteOnClose);
            connect(d, &QDialog::accepted, this, [this, d, id = f.id] {
                boardChoices_[id] = d->filter();
                QTimer::singleShot(0, this, [this] { fillRows(); });
            });
            d->open();
        });
        box->add(b);
    }
    for (size_t i = 0; i < l.size(); ++i) {
        auto* b = tool(qPrintable(QString("boardFilter%1").arg(i)), "filter", fontMetrics().elidedText(qs(filterText(*wb_, l[i].sheet, l[i].filter)), Qt::ElideRight, fontMetrics().height() * 18).replace('&', "&&"), true, tr("Choose what this dashboard shows"));
        b->setProperty("boardFilter", true);
        b->setProperty("on", l[i].changed);
        connect(b, &QToolButton::clicked, this, [this, x = l[i]] {
            auto* d = new FilterDialog(this, *wb_, x.sheet, x.filter, true);
            d->setAttribute(Qt::WA_DeleteOnClose);
            connect(d, &QDialog::accepted, this, [this, d, sheet = x.sheet] {
                const ReportFilter f = d->filter();
                std::erase_if(choices_, [&](auto& c) { return c.first == sheet && c.second.field.same(f.field); });
                choices_.push_back({sheet, f});
                QTimer::singleShot(0, this, [this] { fillRows(); });
            });
            d->open();
        });
        box->add(b);
    }
    if (editing_ && !ids.empty()) {
        auto* b = tool("addGlobalFilter", "plus", tr("Filter for the whole dashboard"), true, tr("One filter for several report sheets, also of different data"));
        connect(b, &QToolButton::clicked, this, [this] { addBoardFilter(); });
        box->add(b);
    }
    if (!choices_.empty() || !boardChoices_.empty()) {
        auto* b = tool("boardReset", "undo", tr("Start over"), true, tr("Back to the filters this dashboard opens with"));
        connect(b, &QToolButton::clicked, this, [this] { QTimer::singleShot(0, this, [this] { choices_.clear(); boardChoices_.clear(); fillRows(); }); });
        box->add(b);
    }
    box->setVisible(!box->items().empty());
}
void InterfaceView::addReport(int id) {
    const Page* p = now();
    if (!p || p->kind != PageKind::Dashboard) return;
    flush();
    int sheet = p->sheet;
    if (const Report* r = sel_ >= 0 && p->items[sel_].type == PageItem::Show ? wb_->reports().find(p->items[sel_].report) : nullptr) sheet = r->sheet;  // as the one that is picked
    if (!wb_->sheet(sheet)) sheet = wb_->order().front();
    PageItem n;
    n.type = PageItem::Show;
    n.report = id;
    if (const Report* r = wb_->reports().find(id)) { if (reportData(*wb_, *r).number()) { n.wide = 3; n.tall = 0; } insertItem(n); return; }
    if (p->items.size() >= size_t(kMaxPageItems) || wb_->reports().sheets.size() >= size_t(kMaxReports)) { emit message(tr("This page is full")); return; }
    Reports all = wb_->reports();
    Report r;
    r.id = n.report = all.freeId();
    r.sheet = sheet;
    all.sheets.push_back(r);
    const int at = sel_ >= 0 ? sel_ + 1 : int(p->items.size());
    change_([&](Interfaces& f) { if (const Page* p = findPage(f, page_)) { auto& l = const_cast<Page*>(p)->items; l.insert(l.begin() + at, n); } }, {}, all);
    emit reportWanted(r.id);
}
void InterfaceView::toReport(int i) {
    const Page* p = now();
    if (!p || i >= int(p->items.size()) || p->items[i].type != PageItem::Plot) return;
    flush();
    PageItem x = now()->items[i];
    auto r = reportFrom(*wb_, x.chart, x.title, x.text);
    if (!r) { emit message(tr("This chart has conditions that a report sheet can't have, so it stays a chart")); return; }
    Reports all = wb_->reports();
    if (all.sheets.size() >= size_t(kMaxReports)) { emit message(tr("There can be no more report sheets")); return; }
    r->id = all.freeId();
    all.sheets.push_back(*r);
    PageItem n;
    n.type = PageItem::Show;
    n.report = r->id;
    n.wide = x.chart.wide;
    n.tall = x.chart.tall;
    tab_ = ItemTab;
    change_([&](Interfaces& f) { if (const Page* p = findPage(f, page_)) const_cast<Page*>(p)->items[i] = n; }, {}, all);
    remakeSide();
    emit message(tr("It is a report sheet now. Undo brings the chart back."));
}
void InterfaceView::sideForReport(QVBoxLayout* v, const Page& p) {
    Maker m{v, [] {}};
    const PageItem x = p.items[sel_];
    const Report* r = wb_->reports().find(x.report);
    if (!r) return;
    const int i = sel_;
    auto put = [this, i](std::function<void(PageItem&)> fn) { set([=](Page& p) { if (i < int(p.items.size())) fn(p.items[i]); }); remakeSide(); };
    auto typed = [this, i](const char* key, std::function<void(PageItem&)> fn) { later([=](Page& p) { if (i < int(p.items.size())) fn(p.items[i]); }, key); };
    auto* open = m.press(tr("Open the report sheet"), "openReport", [this, id = x.report] { QTimer::singleShot(0, this, [this, id] { flush(); emit reportWanted(id); }); });
    open->setProperty("primary", true);
    open->setToolTip(tr("Its fields, marks and filters are changed there"));
    v->addSpacing(4);
    auto ids = std::make_shared<std::vector<int>>();
    QStringList names;
    for (auto& o : wb_->reports().sheets) { ids->push_back(o.id); names << qs(reportTitle(*wb_, o)).replace('\n', ' '); }
    auto* which = m.pick(tr("Shows"), "itemReport", names, int(std::find(ids->begin(), ids->end(), x.report) - ids->begin()), [put, ids](int k) { put([id = (*ids)[k]](PageItem& x) { x.report = id; }); });
    which->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    for (int k = 0; k < which->count(); ++k) which->setItemIcon(k, icon(markIcon(wb_->reports().sheets[k].mark)));
    m.text(tr("Title on this dashboard"), "itemTitle", x.title, [typed](const std::string& s) { typed("title", [s](PageItem& x) { x.title = s; }); }, qs(reportTitle(*wb_, *r)));
    m.text(tr("Text under the title"), "itemText", x.text, [typed](const std::string& s) { typed("text", [s](PageItem& x) { x.text = s; }); }, qs(r->about));
    m.pick(tr("Width"), "itemWide", wideNames(), widePlace(x.wide), [put](int k) { put([n = kWides[k]](PageItem& x) { x.wide = n; }); });
    m.pick(tr("Height"), "itemTall", {tr("Small"), tr("Medium"), tr("Large")}, x.tall, [put](int k) { put([k](PageItem& x) { x.tall = k; }); });
}
void InterfaceView::sideForChart(QVBoxLayout* v, const Page& p, bool data) {
    Maker m{v, [] {}};
    const PageItem x = p.items[sel_];
    const Chart c = x.chart;
    const int i = sel_;
    const bool number = c.kind == ChartKind::Number, dots = c.kind == ChartKind::Scatter;
    auto put = [this, i](std::function<void(Chart&)> fn) { set([=](Page& p) { if (i < int(p.items.size())) fn(p.items[i].chart); }); remakeSide(); };
    auto typed = [this, i](const char* key, std::function<void(PageItem&)> fn) { later([=](Page& p) { if (i < int(p.items.size())) fn(p.items[i]); }, key); };
    if (!data) {
    auto* make = m.press(tr("Make it a report sheet"), "chartToReport", [this, i] { QTimer::singleShot(0, this, [this, i] { toReport(i); }); });
    make->setToolTip(tr("Report sheets can show more, and be used on several dashboards"));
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

    m.head(tr("Size and color"));
    m.pick(tr("Width"), "chartWide", wideNames(), widePlace(c.wide), [put](int k) { put([n = kWides[k]](Chart& c) { c.wide = n; }); });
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
    return;
    }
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
            openRules(ChartRules, id, filter_, tr("Only rows that match count in this chart"));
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
}
