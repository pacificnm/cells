#include "functionspanel.h"

#include <QComboBox>
#include <QDir>
#include <QFontDatabase>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSaveFile>
#include <QScrollBar>
#include <QStandardPaths>
#include <QSyntaxHighlighter>
#include <QTextBlock>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include "format.h"
#include "formula.h"
#include "theme.h"

using cells::Script;
using cells::Value;

// ---- the person's own functions, as files ----

QString Library::dir() { return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/library"; }
std::vector<Script> Library::load() {
    std::vector<Script> out;
    for (auto& i : QDir(dir()).entryInfoList({"*.js"}, QDir::Files, QDir::Name)) {
        QFile f(i.filePath());
        if (i.size() < 1 << 20 && f.open(QIODevice::ReadOnly)) out.push_back({int(out.size()) + 1, ss(i.completeBaseName()), f.readAll().toStdString()});
    }
    return out;
}
static QString fileFor(const std::string& name) {
    QString n = qs(name);
    for (auto& c : n) if (!c.isLetterOrNumber() && c != '_' && c != '.' && c != '-') c = '_';
    return Library::dir() + "/" + n + ".js";
}
bool Library::save(const std::string& name, const std::string& source, QString* error) {
    QDir().mkpath(dir());
    QSaveFile f(fileFor(name));
    if (f.open(QIODevice::WriteOnly) && f.write(source.data(), qint64(source.size())) == qint64(source.size()) && f.commit()) return true;
    if (error) *error = f.errorString();
    return false;
}
bool Library::remove(const std::string& name) { return QFile::remove(fileFor(name)); }

// ---- the code box ----

namespace {
class JsColors : public QSyntaxHighlighter {
public:
    using QSyntaxHighlighter::QSyntaxHighlighter;
    void highlightBlock(const QString& t) override {
        static const QSet<QString> words = {"const", "let", "var", "function", "return", "if", "else", "for", "while", "do", "of", "in", "new", "true", "false", "null", "undefined",
            "switch", "case", "default", "break", "continue", "throw", "try", "catch", "finally", "typeof", "class", "this"};
        const Theme& th = Theme::current();
        // Block state: 1 inside /* */, 2 inside a `template`
        int st = std::max(0, previousBlockState()), i = 0;
        const int n = int(t.size());
        while (i < n) {
            const int a = i;
            if (st == 1) {
                const int e = int(t.indexOf("*/", i));
                i = e < 0 ? n : e + 2;
                if (e >= 0) st = 0;
                setFormat(a, i - a, th.mute);
            } else if (st == 2 || t[i] == '\'' || t[i] == '"' || t[i] == '`') {
                const QChar q = st == 2 ? QChar('`') : t[i];
                if (st != 2) ++i;
                while (i < n && t[i] != q) i += t[i] == '\\' ? 2 : 1;
                st = i >= n && q == '`' ? 2 : 0;
                i = std::min(n, i + 1);
                setFormat(a, i - a, th.str);
            } else if (t[i] == '/' && i + 1 < n && t[i + 1] == '/') { setFormat(i, n - i, th.mute); break; }
            else if (t[i] == '/' && i + 1 < n && t[i + 1] == '*') st = 1;
            else if (t[i].isLetter() || t[i] == '_' || t[i] == '$') {
                while (i < n && (t[i].isLetterOrNumber() || t[i] == '_' || t[i] == '$')) ++i;
                if (words.contains(t.mid(a, i - a))) setFormat(a, i - a, th.key);
            } else ++i;
        }
        setCurrentBlockState(st);
    }
};

class CodeEdit : public QPlainTextEdit {
public:
    explicit CodeEdit(QWidget* p) : QPlainTextEdit(p) {
        setObjectName("code");
        QFont f = QFontDatabase::systemFont(QFontDatabase::FixedFont);
        f.setPixelSize(13);
        setFont(f);
        setLineWrapMode(NoWrap);
        setTabStopDistance(fontMetrics().horizontalAdvance("  "));
        new JsColors(document());
        margin_ = new Margin(this);
        connect(this, &QPlainTextEdit::blockCountChanged, this, [this] { place(); });
        connect(this, &QPlainTextEdit::updateRequest, this, [this](const QRect&, int) { margin_->update(); });
        place();
    }
    void resizeEvent(QResizeEvent* e) override { QPlainTextEdit::resizeEvent(e); place(); }
    void keyPressEvent(QKeyEvent* e) override {
        if (e->key() == Qt::Key_Tab) { insertPlainText("  "); return; }
        if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) {  // keep the indentation
            const QString line = textCursor().block().text().left(textCursor().positionInBlock());
            int k = 0;
            while (k < line.size() && line[k] == ' ') ++k;
            insertPlainText("\n" + QString(k + (line.trimmed().endsWith('{') ? 2 : 0), ' '));
            ensureCursorVisible();
            return;
        }
        QPlainTextEdit::keyPressEvent(e);
    }

private:
    struct Margin : QWidget {
        CodeEdit* e;
        explicit Margin(CodeEdit* x) : QWidget(x), e(x) {}
        void paintEvent(QPaintEvent*) override {
            QPainter p(this);
            p.setFont(e->font());
            p.setPen(Theme::current().mute);
            for (QTextBlock b = e->firstVisibleBlock(); b.isValid(); b = b.next()) {
                const QRectF q = e->blockBoundingGeometry(b).translated(e->contentOffset());
                if (q.top() > height()) break;
                p.drawText(QRectF(0, q.top(), width() - 10, q.height()), Qt::AlignRight | Qt::AlignVCenter, QString::number(b.blockNumber() + 1));
            }
        }
    };
    void place() {
        const int w = fontMetrics().horizontalAdvance(QString::number(std::max(10, blockCount()))) + 18;
        setViewportMargins(w, 4, 4, 4);
        margin_->setGeometry(1, 5, w, height() - 10);
    }
    Margin* margin_;
};

const char* const kStarter = R"(cells.defineFunction({
  name: "DOUBLE",
  description: "Twice a number",
  params: [
    { name: "value", type: "number" }
  ],
  run(value) {
    return value * 2;
  }
});
)";
}  // namespace

// ---- the panel ----

FunctionsPanel::FunctionsPanel(QWidget* parent) : QWidget(parent) {
    setObjectName("panel");
    setAttribute(Qt::WA_StyledBackground);
    setMinimumWidth(320);
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(16, 12, 16, 14);
    v->setSpacing(10);
    auto* top = new QHBoxLayout;
    auto* title = new QLabel(tr("Functions"));
    QFont f = title->font();
    f.setBold(true);
    f.setPointSizeF(f.pointSizeF() * 1.15);
    title->setFont(f);
    top->addWidget(title, 1);
    auto* add = new QToolButton;
    add->setObjectName("newFunction");
    add->setText(tr("New function"));
    add->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    auto* close = new QToolButton;
    close->setObjectName("closePanel");
    close->setToolTip(tr("Close panel"));
    close->setAccessibleName(tr("Close panel"));
    top->addWidget(add);
    top->addWidget(close);
    v->addLayout(top);
    blocked_ = new QLabel(tr("This workbook's functions are turned off. You can read them here before turning them on."));
    blocked_->setObjectName("muted");
    blocked_->setWordWrap(true);
    blocked_->hide();
    v->addWidget(blocked_);
    list_ = new QListWidget;
    list_->setAccessibleName(tr("Your functions"));
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    v->addWidget(list_);
    auto* row = new QHBoxLayout;
    auto* wl = new QLabel(tr("Keep in"));
    wl->setObjectName("muted");
    where_ = new QComboBox;
    where_->addItems({tr("This workbook"), tr("My library (all workbooks)")});
    where_->setAccessibleName(tr("Where to keep this function"));
    row->addWidget(wl);
    row->addWidget(where_, 1);
    v->addLayout(row);
    code_ = new CodeEdit(this);
    code_->setAccessibleName(tr("Function code"));
    v->addWidget(code_, 1);
    auto* tl = new QLabel(tr("Try it"));
    f.setPointSizeF(title->font().pointSizeF() / 1.15);
    tl->setFont(f);
    auto* tr1 = new QHBoxLayout;
    tr1->addWidget(tl);
    which_ = new QComboBox;
    which_->setAccessibleName(tr("Function to try"));
    tr1->addWidget(which_, 1);
    v->addLayout(tr1);
    tests_ = new QWidget;
    form_ = new QFormLayout(tests_);
    form_->setContentsMargins(0, 0, 0, 0);
    form_->setLabelAlignment(Qt::AlignVCenter);
    form_->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);
    v->addWidget(tests_);
    result_ = new QLabel;
    result_->setObjectName("good");
    result_->setWordWrap(true);
    result_->setTextFormat(Qt::PlainText);
    result_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    result_->hide();
    v->addWidget(result_);
    auto* end = new QHBoxLayout;
    run_ = new QPushButton(tr("Run test"));
    delete_ = new QPushButton(tr("Delete"));
    save_ = new QPushButton(tr("Save"));
    save_->setObjectName("saveFunction");
    save_->setProperty("primary", true);
    end->addWidget(run_);
    end->addStretch();
    end->addWidget(delete_);
    end->addWidget(save_);
    v->addLayout(end);
    auto* note = new QLabel(tr("Functions can't read your files or use the internet."));
    note->setObjectName("muted");
    note->setWordWrap(true);
    v->addWidget(note);

    wait_ = new QTimer(this);
    wait_->setSingleShot(true);
    wait_->setInterval(500);
    connect(wait_, &QTimer::timeout, this, &FunctionsPanel::updateTests);
    connect(code_, &QPlainTextEdit::textChanged, this, [this] { if (!quiet_) { save_->setEnabled(true); wait_->start(); } });
    connect(where_, &QComboBox::activated, this, [this] { save_->setEnabled(true); });
    connect(which_, &QComboBox::activated, this, &FunctionsPanel::updateTests);
    connect(add, &QToolButton::clicked, this, &FunctionsPanel::newFunction);
    connect(close, &QToolButton::clicked, this, &FunctionsPanel::closed);
    connect(run_, &QPushButton::clicked, this, &FunctionsPanel::runTest);
    connect(save_, &QPushButton::clicked, this, &FunctionsPanel::saveDraft);
    connect(delete_, &QPushButton::clicked, this, &FunctionsPanel::removeCurrent);
    connect(list_, &QListWidget::currentRowChanged, this, [this](int i) {
        if (quiet_ || i < 0) return;
        if (leaveDraft()) show(i);
        else rebuildList();
    });
}

void FunctionsPanel::setWorkbook(cells::Workbook* wb) {
    wb_ = wb;
    now_ = {false, 0, {}};
    saved_ = code_->toPlainText();
    if (!wb) return;
    refresh();
    if (items_.empty()) {
        quiet_ = true;
        code_->setPlainText(kStarter);
        saved_ = kStarter;
        quiet_ = false;
        delete_->setEnabled(false);
        updateTests();
    } else show(0);
}
void FunctionsPanel::refresh() {
    library_ = Library::load();
    findChild<QToolButton*>("newFunction")->setIcon(icon("plus"));
    findChild<QToolButton*>("closePanel")->setIcon(icon("x"));
    run_->setIcon(icon("play"));
    if (!wb_) return;
    blocked_->setVisible(!wb_->scriptsAllowed() && !wb_->scripts().empty());
    // Undo may have changed or removed the function that is open
    const bool clean = code_->toPlainText() == saved_;
    rebuildList();
    if (clean && !now_.id)  // redo may have brought back the function that is showing
        for (size_t i = 0; i < items_.size(); ++i) if (qs(source(items_[i])) == saved_) { show(int(i)); return; }
    if (clean && !now_.id && !asked_ && !items_.empty()) { show(0); return; }
    if (clean && now_.id) {
        for (size_t i = 0; i < items_.size(); ++i)
            if (items_[i].library == now_.library && items_[i].id == now_.id) { if (qs(source(items_[i])) != saved_) show(int(i)); return; }
        now_.id = 0;
        if (!items_.empty()) show(0);
    }
}
std::string FunctionsPanel::source(const Item& i) const {
    for (auto& s : i.library ? library_ : wb_->scripts()) if (s.id == i.id) return s.source;
    return {};
}
void FunctionsPanel::rebuildList() {
    quiet_ = true;
    items_.clear();
    list_->clear();
    auto add = [&](const std::vector<Script>& from, bool lib) {
        for (auto& s : from) {
            QStringList names;
            QString about;
            for (auto& fn : wb_->engine().functions())
                if (fn.script == s.name && fn.inLibrary == lib) { names << qs(fn.name); if (about.isEmpty()) about = qs(fn.description); }
            if (names.isEmpty()) { names << qs(s.name); about = !lib && !wb_->scriptsAllowed() ? tr("Turned off") : tr("Has a mistake"); }
            auto* it = new QListWidgetItem(names.join(", ") + (about.isEmpty() ? "" : "   " + about) + (lib ? tr("   (library)") : QString()), list_);
            it->setToolTip(lib ? tr("In my library") : tr("In this workbook"));
            items_.push_back({lib, s.id, s.name});
            if (lib == now_.library && s.id == now_.id) list_->setCurrentItem(it);
        }
    };
    if (wb_) { add(wb_->scripts(), false); add(library_, true); }
    list_->setVisible(!items_.empty());
    if (!items_.empty()) list_->setFixedHeight(std::min<int>(5, int(items_.size())) * list_->sizeHintForRow(0) + 4);
    quiet_ = false;
}
void FunctionsPanel::show(int i) {
    if (!wb_ || i < 0 || i >= int(items_.size())) return;
    now_ = items_[i];
    asked_ = false;
    quiet_ = true;
    saved_ = qs(source(now_));
    code_->setPlainText(saved_);
    where_->setCurrentIndex(now_.library);
    list_->setCurrentRow(i);
    quiet_ = false;
    save_->setEnabled(false);
    delete_->setEnabled(true);
    result_->hide();
    updateTests();
}
void FunctionsPanel::newFunction() {
    if (!leaveDraft()) return;
    asked_ = true;
    now_ = {false, 0, {}};
    quiet_ = true;
    list_->setCurrentRow(-1);
    list_->clearSelection();
    code_->setPlainText(kStarter);
    saved_ = kStarter;
    quiet_ = false;
    save_->setEnabled(true);
    delete_->setEnabled(false);
    result_->hide();
    updateTests();
    code_->setFocus();
}
bool FunctionsPanel::leaveDraft() {
    if (code_->toPlainText() == saved_) return true;
    const auto a = QMessageBox::question(this, tr("Unsaved function"), tr("Save the changes to this function?"), QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
    if (a == QMessageBox::Cancel) return false;
    if (a == QMessageBox::Save) return saveDraft();
    quiet_ = true;
    code_->setPlainText(saved_);
    quiet_ = false;
    save_->setEnabled(false);
    return true;
}

std::string FunctionsPanel::loadDraft() {
    trial_.reset();
    for (auto& s : library_) if (!(now_.library && s.id == now_.id)) trial_.load(s.name, s.source, true);
    // A stranger's functions stay off here too, until they are allowed
    if (wb_ && wb_->scriptsAllowed()) for (auto& s : wb_->scripts()) if (now_.library || s.id != now_.id) trial_.load(s.name, s.source, false);
    return trial_.load("draft", ss(code_->toPlainText()), where_->currentIndex() == 1);
}
void FunctionsPanel::updateTests() {
    wait_->stop();
    const bool off = wb_ && !wb_->scriptsAllowed() && !now_.library && now_.id && code_->toPlainText() == saved_;
    QHash<QString, QString> old;
    for (auto& [n, e] : inputs_) old[qs(n)] = e->text();
    const QString before = which_->currentText();
    inputs_.clear();
    while (form_->rowCount()) form_->removeRow(0);
    which_->clear();
    run_->setEnabled(!off);
    if (off) { tests_->hide(); which_->hide(); return; }
    const std::string err = loadDraft();
    const cells::ScriptFunction* fn = nullptr;
    for (auto& f : trial_.functions()) if (f.script == "draft") {
        which_->addItem(qs(f.name));
        if (!fn || qs(f.name) == before) { fn = &f; which_->setCurrentIndex(which_->count() - 1); }
    }
    which_->setVisible(which_->count() > 1);
    tests_->setVisible(fn && !fn->params.empty());
    if (!err.empty()) {
        result_->setObjectName("bad");
        result_->setText(qs(err));
        result_->show();
        result_->setStyleSheet(" ");  // apply the new name's look
        result_->setStyleSheet({});
        return;
    }
    if (result_->objectName() == "bad") result_->hide();
    if (!fn) return;
    for (auto& p : fn->params) {
        auto* e = new QLineEdit(old.value(qs(p.name)));
        e->setAccessibleName(qs(p.name));
        e->setPlaceholderText(p.type == "range" ? tr("1; 2; 3") : p.hasDefault ? qs(cells::valueToText(p.def)) : qs(p.type));
        connect(e, &QLineEdit::returnPressed, this, &FunctionsPanel::runTest);
        form_->addRow(qs(p.name), e);
        inputs_.push_back({p.name, e});
    }
}
static Value typed(const QString& t) {
    const auto in = cells::parseInput(ss(t));
    return in.value;
}
void FunctionsPanel::runTest() {
    updateTests();
    if (result_->isVisible() && result_->objectName() == "bad") return;
    if (!trial_.find(ss(which_->currentText()))) return;
    std::vector<cells::Matrix> args;
    std::vector<bool> given;
    const auto* fn = trial_.find(ss(which_->currentText()));
    for (size_t i = 0; i < inputs_.size(); ++i) {
        const QString t = inputs_[i].second->text();
        const QStringList parts = fn->params[i].type == "range" ? t.split(';') : QStringList{t};
        cells::Matrix m(int(parts.size()), 1);
        for (int k = 0; k < parts.size(); ++k) m.at(k, 0) = typed(parts[k].trimmed());
        args.push_back(m);
        given.push_back(!t.isEmpty());
    }
    while (!given.empty() && !given.back()) { given.pop_back(); args.pop_back(); }
    trial_.newRound();
    const Value v = trial_.call(ss(which_->currentText()), args, given);
    const bool bad = v.isError();
    result_->setObjectName(bad ? "bad" : "good");
    result_->setText(bad ? qs(cells::valueToText(v)) + (v.str().empty() ? "" : "  " + qs(v.str())) : tr("Result: %1").arg(qs(cells::valueToText(v))));
    result_->setStyleSheet(" ");
    result_->setStyleSheet({});
    result_->show();
}

bool FunctionsPanel::saveDraft() {
    if (!wb_) return false;
    updateTests();
    const QString text = code_->toPlainText();
    std::string name;
    for (auto& f : trial_.functions()) if (f.script == "draft") { name = f.name; break; }
    if (result_->objectName() == "bad" && result_->isVisible() && name.empty()) return false;
    if (name.empty()) name = now_.id ? now_.name : "function";
    const bool lib = where_->currentIndex() == 1;
    // Another function with this name in the same place would be replaced without a word
    for (auto& i : items_)
        if (i.library == lib && i.name == name && !(i.library == now_.library && i.id == now_.id)) {
            QMessageBox::information(this, tr("Name already used"), tr("There is already a function called %1 here. Change the name in the code and save again.").arg(qs(name)));
            return false;
        }
    const Item was = now_;
    if (lib) {
        QString why;
        if (!Library::save(name, ss(text), &why)) {
            QMessageBox::warning(this, tr("Not saved"), tr("The function could not be saved: %1").arg(why));
            return false;
        }
        if (was.id && was.library && was.name != name) Library::remove(was.name);
    }
    saved_ = text;
    std::vector<Script> all = wb_->scripts();
    if (!lib) {
        int id = was.library ? 0 : was.id;
        if (!id) {
            for (auto& s : all) id = std::max(id, s.id);
            all.push_back({++id, name, ss(text)});
        } else for (auto& s : all) if (s.id == id) { s.name = name; s.source = ss(text); }
        now_ = {false, id, name};
        if (was.id && was.library) Library::remove(was.name);
    } else if (was.id && !was.library) std::erase_if(all, [&](auto& s) { return s.id == was.id; });
    if (lib) {
        library_ = Library::load();
        for (auto& s : library_) if (s.name == name) now_ = {true, s.id, name};
    }
    if (all != wb_->scripts()) emit workbookScripts(all);
    if (lib || was.library) emit libraryChanged();
    save_->setEnabled(false);
    delete_->setEnabled(true);
    refresh();
    return true;
}
void FunctionsPanel::removeCurrent() {
    if (!now_.id) return;
    const Item was = now_;
    if (was.library && QMessageBox::question(this, tr("Delete function"), tr("Delete %1 from your library? Formulas that use it, in any workbook, will stop working.").arg(qs(was.name)),
                                             QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes) return;
    saved_ = code_->toPlainText();
    now_.id = 0;
    if (was.library) { Library::remove(was.name); emit libraryChanged(); }
    else {
        auto all = wb_->scripts();
        std::erase_if(all, [&](auto& s) { return s.id == was.id; });
        emit workbookScripts(all);
    }
    refresh();
    if (items_.empty()) newFunction(); else show(0);
}
