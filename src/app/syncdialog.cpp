#include "syncdialog.h"

#include <QApplication>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QHeaderView>
#include <QMessageBox>
#include <QRegularExpression>
#include <QSettings>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QStandardPaths>
#include <QTableWidget>

#include "arrange.h"
#include "format.h"
#include "parts.h"

using namespace cells;

enum { kName, kExample, kGoes, kKey };

SyncDialog::SyncDialog(QWidget* parent, const Workbook& wb, int sheet) : FitDialog(parent), wb_(wb), sheet_(sheet), was_(wb.sheet(sheet)->sync) {
    had_ = was_.on();
    setObjectName("syncDialog");
    setWindowTitle(tr("Sync with an Excel file"));
    setMinimumWidth(680);
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(18, 16, 18, 14);
    v->setSpacing(8);
    v->addWidget(words(tr("Cells copies the rows of the file into a sheet, and does it again when the file changes. The file itself is never changed."), "muted"));
    auto* g = new QGridLayout;
    g->setColumnStretch(1, 1);
    g->setHorizontalSpacing(10);
    g->setVerticalSpacing(8);
    int line = 0;
    auto row = [&](const QString& label, QWidget* w, QWidget* more = nullptr) {
        auto* l = new QLabel(label);
        l->setBuddy(w);
        w->setAccessibleName(label);
        g->addWidget(l, line, 0);
        g->addWidget(w, line, 1, 1, more ? 1 : 2);
        if (more) g->addWidget(more, line, 2);
        ++line;
    };
    path_ = new QLineEdit;
    path_->setObjectName("syncPath");
    path_->setReadOnly(true);
    auto* other = new QPushButton(tr("&Browse..."));
    other->setObjectName("syncBrowse");
    other->setAutoDefault(false);
    connect(other, &QPushButton::clicked, this, &SyncDialog::browse);
    row(tr("File"), path_, other);
    which_ = new Choice;
    which_->setObjectName("syncWhich");
    which_->addItems({tr("This file, which is replaced each time"), tr("The newest file in this folder with a name like this:")});
    row(tr("Use"), which_);
    auto* p = new QWidget;
    auto* pl = new QHBoxLayout(p);
    pl->setContentsMargins(0, 0, 0, 0);
    pattern_ = new QLineEdit;
    pattern_->setObjectName("syncPattern");
    pattern_->setAccessibleName(tr("Name of the file, with * for what changes"));
    pattern_->setToolTip(tr("* stands for the part that is different each time"));
    newest_ = new QLabel;
    newest_->setObjectName("muted");
    pl->addWidget(pattern_, 1);
    pl->addWidget(newest_, 1);
    g->addWidget(p, line++, 1, 1, 2);
    tab_ = new Choice;
    tab_->setObjectName("syncTab");
    head_ = new QSpinBox;
    head_->setObjectName("syncHead");
    head_->setRange(1, 1000);
    head_->setPrefix(tr("Names in row "));
    head_->setAccessibleName(tr("Row with the names of the columns"));
    row(tr("Sheet in the file"), tab_, head_);
    into_ = new Choice;
    into_->setObjectName("syncInto");
    const QString here = qs(wb_.sheetName(sheet_)), cut = fontMetrics().elidedText(here, Qt::ElideRight, 300);
    if (had_) into_->addItem(cut, 1); else { into_->addItem(tr("A new sheet"), 0); into_->addItem(tr("The open sheet, %1").arg(cut), 1); }
    if (!had_ && !anyColumns(wb_, sheet_)) into_->setCurrentIndex(1);
    into_->setEnabled(!had_);
    row(tr("Copy into"), into_);
    v->addLayout(g);

    cols_ = new QTableWidget(0, 4);
    cols_->setObjectName("syncColumns");
    cols_->setHorizontalHeaderLabels({tr("Column in the file"), tr("Example"), tr("Goes to"), tr("Tells rows apart")});
    cols_->verticalHeader()->hide();
    cols_->setSelectionMode(QAbstractItemView::NoSelection);
    cols_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    cols_->setShowGrid(false);
    cols_->setMinimumHeight(210);
    cols_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    cols_->horizontalHeader()->setSectionResizeMode(kKey, QHeaderView::ResizeToContents);
    cols_->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    cols_->horizontalHeader()->setHighlightSections(false);
    v->addWidget(cols_, 1);
    note_ = words({});
    note_->setObjectName("syncNote");
    v->addWidget(note_);
    auto* q = new QHBoxLayout;
    auto* gl = new QLabel(tr("When a row is no longer in the file"));
    gone_ = new Choice;
    gone_->setObjectName("syncGone");
    gone_->addItems({tr("Keep it in the sheet"), tr("Delete it from the sheet")});
    gone_->setAccessibleName(gl->text());
    gl->setBuddy(gone_);
    gone_->setCurrentIndex(was_.removes);
    q->addWidget(gl);
    q->addWidget(gone_);
    q->addStretch();
    v->addLayout(q);
    auto_ = new QCheckBox(tr("Sync by itself when the file changes, while this workbook is open"));
    auto_->setObjectName("syncAuto");
    auto_->setChecked(was_.automatic);
    grows_ = new QCheckBox(tr("Add columns that are new in the file later"));
    grows_->setObjectName("syncGrows");
    grows_->setChecked(was_.grows);
    v->addWidget(auto_);
    v->addWidget(grows_);
    own_ = words(tr("You can add columns of your own to the sheet: notes, formulas, links. Changes in the columns that come from the file are replaced by the next sync."), "muted");
    v->addWidget(own_);
    auto* box = new QDialogButtonBox;
    ok_ = box->addButton(had_ ? tr("Save and sync") : tr("Sync"), QDialogButtonBox::AcceptRole);
    ok_->setObjectName("syncOk");
    ok_->setProperty("primary", true);
    ok_->setDefault(true);
    box->addButton(QDialogButtonBox::Cancel);
    if (had_) {
        auto* stop = box->addButton(tr("Stop syncing"), QDialogButtonBox::ResetRole);
        stop->setObjectName("syncStop");
        stop->setAutoDefault(false);
        stop->setToolTip(tr("The sheet keeps its rows, and doesn't follow the file any more"));
        connect(stop, &QPushButton::clicked, this, [this] { stopped_ = true; QDialog::accept(); });
    }
    connect(box, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    v->addWidget(box);

    auto reread = [this] {
        if (quiet_ || picked_.isEmpty()) return;
        show();
        QString why;
        if (!read(&why)) { note_->setText(why); ok_->setEnabled(false); }
    };
    connect(which_, &QComboBox::currentIndexChanged, this, reread);
    connect(pattern_, &QLineEdit::editingFinished, this, [this, reread] { if (pattern_->isModified()) { pattern_->setModified(false); reread(); } });
    connect(tab_, &QComboBox::currentIndexChanged, this, [this] { if (!quiet_ && book_) { quiet_ = true; head_->setValue(guessHead(*book_, tab_->currentData().toInt()) + 1); quiet_ = false; fillTable(); } });
    connect(head_, &QSpinBox::valueChanged, this, [this] { if (!quiet_) fillTable(); });
    connect(into_, &QComboBox::currentIndexChanged, this, [this] { fillTable(true); });
    connect(cols_, &QTableWidget::itemChanged, this, [this] { if (!quiet_) judge(); });
    if (had_) {
        quiet_ = true;
        which_->setCurrentIndex(was_.pattern.empty() ? 0 : 1);
        pattern_->setText(qs(was_.pattern));
        quiet_ = false;
    }
    show();
    judge();
}
bool SyncDialog::fresh() const { return into_->currentData().toInt() == 0; }
QString SyncDialog::sheetName() const {
    const QString tab = tab_->currentText();
    static const QRegularExpression plain("^(sheet|tabelle|feuil|hoja|blad)\\s?\\d*$", QRegularExpression::CaseInsensitiveOption);
    QString n = plain.match(tab).hasMatch() ? QFileInfo(picked_).completeBaseName() : tab;
    if (which_->currentIndex() && plain.match(tab).hasMatch()) n = QString(pattern_->text()).section('.', 0, -2).remove('*').remove('?');
    n.remove(QRegularExpression("[\\[\\]:*?/\\\\']"));
    n = n.trimmed();
    while (n.endsWith('-') || n.endsWith('_') || n.endsWith(' ')) n.chop(1);
    return n.left(31).trimmed();
}
void SyncDialog::show() {
    pattern_->parentWidget()->setVisible(which_->currentIndex() == 1);
}
void SyncDialog::browse() {
    QSettings q;
    const QString from = picked_.isEmpty() ? q.value("syncFolder", QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)).toString() : QFileInfo(picked_).path();
    const QString f = QFileDialog::getOpenFileName(this, tr("Choose the Excel file"), from, tr("Excel workbook (*.xlsx *.xlsm *.xltx *.xltm)"));
    if (f.isEmpty()) return;
    q.setValue("syncFolder", QFileInfo(f).path());
    QString why;
    if (!setFile(f, &why)) QMessageBox::warning(this, tr("Can't read this file"), tr("%1\n\n%2").arg(QFileInfo(f).fileName(), why));
}
bool SyncDialog::setFile(const QString& file, QString* why) {
    const QString before = picked_;
    picked_ = QDir::cleanPath(QFileInfo(file).absoluteFilePath());
    if (!had_ || !before.isEmpty()) {
        const std::string p = patternOf(ss(QFileInfo(picked_).fileName()));
        quiet_ = true;
        pattern_->setText(p.empty() ? QFileInfo(picked_).completeBaseName() + "*." + QFileInfo(picked_).suffix() : qs(p));
        which_->setCurrentIndex(!p.empty());  // a date in the name: tomorrow's file has another one
        quiet_ = false;
    }
    show();
    if (read(why)) return true;
    ok_->setEnabled(false);
    return false;
}
bool SyncDialog::read(QString* why) {
    Sync s;
    s.path = ss(which_->currentIndex() ? QFileInfo(picked_).path() : picked_);
    if (which_->currentIndex()) s.pattern = ss(pattern_->text().trimmed());
    path_->setText(QDir::toNativeSeparators(which_->currentIndex() ? QFileInfo(picked_).path() : picked_));
    path_->setToolTip(path_->text());
    file_ = SourceFile::find(s);
    newest_->setText(file_.problem.isEmpty() ? tr("Now: %1").arg(file_.name()) : QString());
    auto fail = [&](const QString& m) { if (why) *why = m; note_->setText(m); book_.reset(); table_ = {}; cols_->setRowCount(0); return false; };
    if (!file_.problem.isEmpty()) return fail(file_.problem);
    auto book = std::make_unique<Workbook>();
    std::string e;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const bool ok = readSource(ss(file_.path), *book, &e);
    QApplication::restoreOverrideCursor();
    if (!ok) return fail(qs(e));
    book_ = std::move(book);
    fillTabs();
    fillTable();
    return true;
}
void SyncDialog::fillTabs() {
    quiet_ = true;
    const QString had = tab_->count() ? tab_->currentText() : qs(was_.tab);
    tab_->clear();
    for (int id : book_->order()) tab_->addItem(qs(book_->sheetName(id)), id);
    int at = tab_->findText(had);
    if (at < 0) { at = 0; for (int i = 0; i < tab_->count(); ++i) if (book_->sheet(tab_->itemData(i).toInt())->used().r1 >= 0) { at = i; break; } }
    tab_->setCurrentIndex(at);
    const bool same = had_ && qs(was_.tab) == tab_->currentText();
    head_->setValue((same ? was_.head : guessHead(*book_, tab_->itemData(at).toInt())) + 1);
    quiet_ = false;
}
void SyncDialog::fillTable(bool again) {
    if (!book_) return;
    // What was chosen so far, by name
    struct Chosen { bool use, key; };
    std::map<QString, Chosen> had;
    for (int i = 0; i < cols_->rowCount(); ++i) had[cols_->item(i, kName)->text()] = {cols_->item(i, kName)->checkState() == Qt::Checked, cols_->item(i, kKey)->checkState() == Qt::Checked};
    table_ = sourceTable(*book_, tab_->currentData().toInt(), head_->value() - 1);
    const Sheet* s = fresh() ? nullptr : wb_.sheet(sheet_);
    const std::string key = had_ ? std::string() : guessKey(table_);
    quiet_ = true;
    cols_->setRowCount(0);
    cols_->setRowCount(int(table_.names.size()));
    std::vector<std::pair<int, QString>> places;
    std::set<int> filled;  // those that Cells fills in: in the list, so that nobody looks for them in vain, but not to be chosen
    if (s) for (int c = 0, n = columnsInUse(wb_, sheet_); c < n; ++c) { const std::string t = columnTitle(wb_, sheet_, c); places.emplace_back(c, t.empty() ? tr("Column %1").arg(qs(colName(c))) : qs(t)); if (s->filledCol(c)) filled.insert(c); }
    for (int i = 0; i < int(table_.names.size()); ++i) {
        const std::string& name = table_.names[i];
        int goes = -1;
        for (auto& [c, n] : was_.cols) if (cells::lower(n) == cells::lower(name)) goes = c;
        bool use = had_ ? goes >= 0 : true, tells = had_ ? std::any_of(was_.keys.begin(), was_.keys.end(), [&](auto& k) { return cells::lower(k) == cells::lower(name); }) : name == key;
        if (had_ && goes < 0 && !std::any_of(was_.skipped.begin(), was_.skipped.end(), [&](auto& k) { return cells::lower(k) == cells::lower(name); })) use = was_.grows;  // new in the file
        if (filled.count(goes)) { goes = -1; use = false; }  // became a lookup since
        if (goes < 0 && !had_) for (auto& [c, n] : places) if (!filled.count(c) && !n.compare(qs(name), Qt::CaseInsensitive)) { goes = c; break; }
        if (const auto x = had.find(qs(name)); again && x != had.end()) { use = x->second.use; tells = x->second.key; }
        auto* a = new QTableWidgetItem(qs(name));
        a->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
        a->setCheckState(use ? Qt::Checked : Qt::Unchecked);
        cols_->setItem(i, kName, a);
        QString x;
        for (auto& r : table_.rows) if (!r[i].value.isBlank()) { x = qs(formatValue(r[i].value, r[i].format)).simplified(); break; }
        auto* b = new QTableWidgetItem(x.left(200));
        b->setFlags(Qt::ItemIsEnabled);
        b->setToolTip(x.left(200).toHtmlEscaped());
        cols_->setItem(i, kExample, b);
        auto* to = new Choice;
        to->setAccessibleName(tr("Where %1 goes").arg(qs(name)));
        to->addItem(tr("A new column"), -1);
        for (auto& [c, n] : places) {
            if (!filled.count(c)) { to->addItem(n, c); continue; }
            to->addItem(s->lookupCol(c) ? tr("%1 (lookup, filled in by Cells)").arg(n) : tr("%1 (filled in by Cells)").arg(n), c);
            if (auto* m = qobject_cast<QStandardItemModel*>(to->model())) m->item(to->count() - 1)->setEnabled(false);
            if (const std::string from = wb_.lookupText(sheet_, c); !from.empty()) to->setItemData(to->count() - 1, tr("Shows %1").arg(qs(from)).toHtmlEscaped(), Qt::ToolTipRole);
        }
        to->setCurrentIndex(std::max(0, to->findData(goes)));
        connect(to, &QComboBox::currentIndexChanged, this, [this] { if (!quiet_) judge(); });
        cols_->setCellWidget(i, kGoes, to);
        auto* k = new QTableWidgetItem;
        k->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
        k->setCheckState(tells ? Qt::Checked : Qt::Unchecked);
        cols_->setItem(i, kKey, k);
    }
    cols_->setColumnHidden(kGoes, places.size() == filled.size());
    cols_->resizeRowsToContents();
    quiet_ = false;
    judge();
}
Sync SyncDialog::sync() const {
    Sync s = had_ ? was_ : Sync();
    s.path = ss(which_->currentIndex() ? QFileInfo(picked_).path() : picked_);
    s.pattern = which_->currentIndex() ? ss(pattern_->text().trimmed()) : std::string();
    s.tab = tab_->count() > 1 || (had_ && !was_.tab.empty()) ? ss(tab_->currentText()) : std::string();  // the only one may have a date for a name
    s.head = head_->value() - 1;
    // Columns that aren't in the file now keep what was chosen for them
    auto here = [&](const std::string& n) { return std::any_of(table_.names.begin(), table_.names.end(), [&](auto& x) { return cells::lower(x) == cells::lower(n); }); };
    std::erase_if(s.cols, [&](auto& x) { return here(x.second); });
    s.keys.clear();
    std::erase_if(s.skipped, here);
    for (int i = 0; i < cols_->rowCount(); ++i) {
        const std::string& n = table_.names[i];
        const bool use = cols_->item(i, kName)->checkState() == Qt::Checked;
        if (!use) { s.skipped.insert(n); continue; }
        const int to = static_cast<QComboBox*>(cols_->cellWidget(i, kGoes))->currentData().toInt();
        if (to >= 0) s.cols[to] = n;
        if (cols_->item(i, kKey)->checkState() == Qt::Checked) s.keys.insert(n);
    }
    s.removes = gone_->currentIndex() == 1;
    s.grows = grows_->isChecked();
    s.automatic = auto_->isChecked();
    return s;
}
std::vector<std::string> SyncDialog::added() const {
    std::vector<std::string> o;
    for (int i = 0; i < cols_->rowCount(); ++i) if (cols_->item(i, kName)->checkState() == Qt::Checked && static_cast<QComboBox*>(cols_->cellWidget(i, kGoes))->currentData().toInt() < 0) o.push_back(table_.names[i]);
    return o;
}
void SyncDialog::judge() {
    if (!book_) { ok_->setEnabled(false); return; }
    std::set<std::string> keys;
    std::set<int> places;
    QStringList names;
    int used = 0;
    bool more = false;  // a column of the file gets a new one
    QString bad;
    for (int i = 0; i < cols_->rowCount(); ++i) {
        const bool use = cols_->item(i, kName)->checkState() == Qt::Checked, key = cols_->item(i, kKey)->checkState() == Qt::Checked;
        cols_->cellWidget(i, kGoes)->setEnabled(use);
        if (key && !use) bad = tr("%1 tells the rows apart, so it has to be copied too.").arg(qs(table_.names[i]));
        if (!use) continue;
        ++used;
        const int to = static_cast<QComboBox*>(cols_->cellWidget(i, kGoes))->currentData().toInt();
        more = more || to < 0;
        if (to >= 0 && !places.insert(to).second) bad = tr("Two columns of the file go to the same column of the sheet.");
        if (key) { keys.insert(table_.names[i]); names << qs(table_.names[i]); }
    }
    if (table_.rows.empty()) bad = tr("There are no rows below the names.");
    else if (!used) bad = tr("Choose at least one column.");
    const QLocale l(QLocale::English);
    const int n = int(table_.rows.size());
    QString t = bad;
    gone_->setEnabled(!keys.empty());
    if (t.isEmpty() && keys.empty()) t = tr("%1 rows. No column tells them apart, so each sync replaces all rows from top to bottom, and your own columns won't move along with them. Tick a column that is different in every row, such as a number or a code.").arg(l.toString(n));
    else if (t.isEmpty()) {
        const KeyCheck k = checkKeys(table_, keys);
        const QString which = names.join(tr(" with "));
        t = k.repeated ? tr("%1 of %2 rows have the same %3 as another row. Cells can mix those up. Tick one more column that tells them apart.").arg(l.toString(k.repeated), l.toString(n), which)
                       : tr("%1 rows. Cells finds each one again by its %2, so what you add beside it stays with it.").arg(l.toString(n), which);
        if (k.blank) t += " " + (k.blank == 1 ? tr("1 row has no %1 and is left out.").arg(which) : tr("%1 rows have no %2 and are left out.").arg(l.toString(k.blank), which));
        if (k.blank == n) bad = t;
    }
    // Somebody who wants the file in a lookup column finds it gray in the list. Say why, and what to do
    if (const Sheet* s = fresh() ? nullptr : wb_.sheet(sheet_); s && more && bad.isEmpty() && !cols_->isColumnHidden(kGoes)) {
        QStringList look;
        for (auto& [c, x] : s->colType) if (x.kind == Kind::Lookup) look << qs(columnLabel(wb_, sheet_, c));
        if (look.size() == 1) t += "\n" + tr("%1 is a lookup: Cells fills it in through a link, so the file can't go there. Untick the file's column if you don't need it twice, or change the type of %1 to a link to copy the file's.").arg(look[0]);
        else if (look.size() > 1) t += "\n" + tr("%1 are lookups: Cells fills them in through a link, so the file can't go there. Untick the file's columns if you don't need them twice, or change the type of a lookup to a link to copy the file's.").arg(look.join(", "));
    }
    note_->setText(t);
    ok_->setEnabled(bad.isEmpty());
}
