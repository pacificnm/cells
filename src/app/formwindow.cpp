#include "formwindow.h"

#include <QApplication>
#include <QBuffer>
#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QImageReader>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPrintDialog>
#include <QPrinter>
#include <QPushButton>
#include <QRadioButton>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QTextDocument>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

#include "arrange.h"
#include "celleditors.h"
#include "columndialog.h"
#include "format.h"
#include "richtext.h"
#include "theme.h"
#include "viewpanel.h"

using namespace cells;

// ---- small parts ----

namespace {
QLabel* words(const QString& t, const char* name = nullptr) {
    auto* l = new QLabel(t);
    l->setTextFormat(Qt::PlainText);
    l->setWordWrap(true);
    if (name) l->setObjectName(name);
    return l;
}
void openAddress(const QString& to) {  // only web and email addresses are ever opened
    const std::string s = ss(to);
    std::string link = linkOf(Kind::Url, s);
    if (link.empty() || lower(s).rfind("mailto:", 0) == 0) link = linkOf(Kind::Email, s);
    if (!link.empty()) QDesktopServices::openUrl(QUrl(qs(link)));
}
QLabel* formatted(const std::string& rich, const QFont& font) {
    QTextDocument d;
    d.setDefaultFont(font);
    fromRich(&d, rich);
    auto* l = new QLabel(d.toHtml());
    l->setTextFormat(Qt::RichText);
    l->setWordWrap(true);
    l->setTextInteractionFlags(Qt::LinksAccessibleByMouse | Qt::LinksAccessibleByKeyboard);
    QObject::connect(l, &QLabel::linkActivated, l, openAddress);
    return l;
}
struct Cover : QWidget {  // fills the width, and cuts off what is too tall
    QPixmap px;
    explicit Cover(const QImage& i) : px(QPixmap::fromImage(i)) { setObjectName("formCover"); setFixedHeight(150); }
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        const QSizeF s = QSizeF(px.size()).scaled(size(), Qt::KeepAspectRatioByExpanding);
        p.drawPixmap(QRectF((width() - s.width()) / 2, (height() - s.height()) / 2, s.width(), s.height()), px, QRectF(px.rect()));
    }
};
QImage readPicture(QIODevice* d) {
    QImageReader r(d);
    r.setAutoTransform(true);
    const QSize s = r.size();
    if (!s.isValid() || s.width() > 12000 || s.height() > 12000) return {};
    if (const auto f = r.format(); f != "png" && f != "jpeg" && f != "jpg") return {};
    return r.read();
}
QImage picture(const Picture& p) {
    if (!p) return {};
    QByteArray b = QByteArray::fromRawData(p->data(), int(p->size()));
    QBuffer d(&b);
    d.open(QIODevice::ReadOnly);
    return readPicture(&d);
}
QIcon dot(int color, qreal dpr) {
    QPixmap px(QSize(14, 14) * dpr);
    px.setDevicePixelRatio(dpr);
    px.fill(Qt::transparent);
    QPainter p(&px);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(QRgb(color)));
    p.drawEllipse(QRectF(1.5, 1.5, 11, 11));
    p.end();
    return px;
}
QWidget* richTools(RichEdit* e) {
    auto* top = new QWidget;
    top->setObjectName("formTools");
    auto* row = new QHBoxLayout(top);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(1);
    struct Tool { const char* icon; QString tip; int what; };
    const Tool all[] = {{"bold", QObject::tr("Bold (Ctrl+B)"), RichEdit::Bold}, {"italic", QObject::tr("Italic (Ctrl+I)"), RichEdit::Italic}, {"under", QObject::tr("Underline (Ctrl+U)"), RichEdit::Underline}, {"strike", QObject::tr("Strikethrough (Ctrl+Shift+X)"), RichEdit::Strike},
        {"heading", QObject::tr("Heading"), RichEdit::Heading}, {"bullets", QObject::tr("Bulleted list"), RichEdit::Bullets}, {"numbers", QObject::tr("Numbered list"), RichEdit::Numbers}, {"klink", QObject::tr("Link (Ctrl+K)"), -1}};
    auto link = [e] {
        bool ok = false;
        const QString t = QInputDialog::getText(e, QObject::tr("Link"), QObject::tr("Web or email address"), QLineEdit::Normal, e->link(), &ok).trimmed();
        if (ok && (t.isEmpty() || !linkOf(Kind::Url, ss(t)).empty() || !linkOf(Kind::Email, ss(t)).empty())) e->setLink(t);
    };
    for (auto& t : all) {
        auto* b = new QToolButton;
        b->setIcon(icon(t.icon));
        b->setIconSize({16, 16});
        b->setToolTip(t.tip);
        b->setAccessibleName(t.tip);
        b->setFocusPolicy(Qt::NoFocus);
        QObject::connect(b, &QToolButton::clicked, e, [e, link, w = t.what] { if (w < 0) link(); else e->toggle(RichEdit::What(w)); e->setFocus(); });
        row->addWidget(b);
    }
    row->addStretch();
    QObject::connect(e, &RichEdit::linkWanted, e, link);
    return top;
}
RichEdit* richBox(const std::string& plain, const std::string& rich, const QFont& base, int height) {
    auto* e = new RichEdit;
    QFont f = base;
    f.setPixelSize(14);
    e->setFont(f);
    e->document()->setDefaultFont(f);
    e->document()->setDocumentMargin(8);
    if (!rich.empty()) fromRich(e->document(), rich); else e->setPlainText(qs(plain));
    e->document()->clearUndoRedoStacks();
    e->setProperty("formText", true);
    e->setTabChangesFocus(true);
    e->setMinimumHeight(height);
    e->setMaximumHeight(height);
    return e;
}
void inert(QWidget* w) {  // a picture of itself, for the designer
    w->setAttribute(Qt::WA_TransparentForMouseEvents);
    w->setFocusPolicy(Qt::NoFocus);
    for (auto* c : w->findChildren<QWidget*>()) c->setFocusPolicy(Qt::NoFocus);
}
}  // namespace

PickBox::PickBox(const ColumnType& t, const std::string& text, const QString& hint) : type(t), text_(text), hint_(hint) {
    setObjectName("pickBox");
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::StrongFocus);
    QSizePolicy p(QSizePolicy::Expanding, QSizePolicy::Fixed);
    p.setHeightForWidth(true);
    setSizePolicy(p);
}
void PickBox::setValue(const std::string& t) { text_ = t; updateGeometry(); update(); }
std::vector<PickBox::Tag> PickBox::tags(int width, int* height) const {
    std::vector<Tag> out;
    const auto fm = fontMetrics();
    const int h = fm.height() + 5, right = std::max(40, width - 30);
    int x = 6, y = 6;
    for (auto& n : type.parts(text_)) {
        const int w = std::min(tagWidth(fm, qs(n)), right - 6), i = type.option(n);
        if (x > 6 && x + w > right) { x = 6; y += h + 4; }
        out.push_back({QRect(x, y, w, h), qs(n), i < 0 ? -1 : type.options[i].color});
        x += w + 5;
    }
    if (height) *height = y + h + 6;
    return out;
}
int PickBox::heightForWidth(int w) const { int h = 0; tags(w, &h); return h; }
void PickBox::paintEvent(QPaintEvent*) {
    const Theme& th = Theme::current();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(hasFocus() ? th.acc : th.line);
    p.setBrush(isEnabled() ? th.bg : th.sect);
    p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 5, 5);
    const auto all = tags(width(), nullptr);
    for (auto& t : all) drawTag(p, t.at, t.name, t.color);
    if (all.empty()) { p.setPen(th.mute); p.drawText(rect().adjusted(9, 0, -28, 0), Qt::AlignVCenter | Qt::AlignLeft, fontMetrics().elidedText(hint_, Qt::ElideRight, width() - 40)); }
    p.drawPixmap(width() - 24, std::min(height() / 2, 17) - 8, ::icon("down").pixmap(QSize(16, 16), devicePixelRatioF()));
}
void PickBox::keyPressEvent(QKeyEvent* e) {
    if ((e->key() == Qt::Key_Return && !(e->modifiers() & Qt::ControlModifier)) || e->key() == Qt::Key_Down) { click(); return; }
    QAbstractButton::keyPressEvent(e);
}

// ---- the window ----

FormWindow::FormWindow(QWidget* parent, Workbook* wb, int sheet, Change change, std::vector<int> chain) : QDialog(parent), wb_(wb), sheet_(sheet), change_(std::move(change)), chain_(std::move(chain)) {
    setObjectName("formWindow");
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowModality(Qt::WindowModal);
    auto* all = new QVBoxLayout(this);
    all->setContentsMargins(0, 0, 0, 0);
    all->setSpacing(0);
    auto* bar = new QWidget;
    bar->setObjectName("formBar");
    bar->setAttribute(Qt::WA_StyledBackground);
    auto* row = new QHBoxLayout(bar);
    row->setContentsMargins(14, 8, 10, 8);
    row->setSpacing(6);
    name_ = new QLabel;
    name_->setObjectName("formName");
    name_->setTextFormat(Qt::PlainText);
    which_ = new QComboBox;
    which_->setObjectName("formChoice");
    which_->setAccessibleName(tr("Form"));
    connect(which_, &QComboBox::activated, this, &FormWindow::showForm);
    row->addWidget(name_);
    row->addWidget(which_);
    row->addStretch();
    auto tool = [&](const char* name, const char* ic, const QString& text, std::function<void()> fn) {
        auto* b = new QToolButton;
        b->setObjectName(name);
        if (*ic) b->setIcon(icon(ic));
        b->setText(text);
        b->setAccessibleName(text);
        b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        connect(b, &QToolButton::clicked, this, [fn] { fn(); });
        row->addWidget(b);
        return b;
    };
    print_ = tool("formPrint", "", tr("Print..."), [this] { print(); });
    edit_ = tool("formEdit", "pencil", tr("Edit form"), [this] { design(!designing_); });
    more_ = tool("formMore", "gear", tr("Form options"), [this] { menu(); });
    more_->setToolButtonStyle(Qt::ToolButtonIconOnly);
    more_->setToolTip(tr("Make, copy, rename or delete forms"));
    all->addWidget(bar);

    auto* mid = new QHBoxLayout;
    mid->setSpacing(0);
    left_ = new QWidget;
    left_->setObjectName("formLeft");
    left_->setAttribute(Qt::WA_StyledBackground);
    left_->setFixedWidth(220);
    auto* lv = new QVBoxLayout(left_);
    lv->setContentsMargins(12, 12, 12, 12);
    lv->setSpacing(6);
    lv->addWidget(words(tr("Not on the form"), "formHead"));
    columnsNote_ = words({}, "muted");
    lv->addWidget(columnsNote_);
    columns_ = new QListWidget;
    columns_->setObjectName("formColumns");
    columns_->setAccessibleName(tr("Columns that are not on the form"));
    columns_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    columns_->setIconSize({16, 16});
    columns_->viewport()->installEventFilter(this);
    connect(columns_, &QListWidget::itemActivated, this, [this](QListWidgetItem* i) { if (!QApplication::mouseButtons()) addQuestion(i->data(Qt::UserRole).toInt()); });
    lv->addWidget(columns_, 1);
    auto press = [this](const QString& t, const char* name, std::function<void()> fn) {
        auto* b = new QPushButton(t);
        b->setObjectName(name);
        b->setAutoDefault(false);
        connect(b, &QPushButton::clicked, this, [fn] { fn(); });
        return b;
    };
    lv->addWidget(press(tr("Add a section"), "formAddSection", [this] { addSection(); }));
    lv->addWidget(press(tr("New column..."), "formNewColumn", [this] { editColumn(columnsInUse(*wb_, sheet_), true); }));
    mid->addWidget(left_);
    scroll_ = new QScrollArea;
    scroll_->setObjectName("formScroll");
    scroll_->setFrameShape(QFrame::NoFrame);
    scroll_->setWidgetResizable(true);
    mid->addWidget(scroll_, 1);
    sideScroll_ = new QScrollArea;
    sideScroll_->setObjectName("formSide");
    sideScroll_->setFrameShape(QFrame::NoFrame);
    sideScroll_->setWidgetResizable(true);
    sideScroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    sideScroll_->setFixedWidth(310);
    mid->addWidget(sideScroll_);
    all->addLayout(mid, 1);

    rules_ = new ViewPanel(this);
    rules_->source = [this] { return designing_ && sel_ >= 0 ? item().when : View(); };
    connect(rules_, &ViewPanel::viewChanged, this, [this](const View& v) {
        if (sel_ < 0) return;
        View w;
        w.all = v.all; w.conditions = v.conditions; w.sets = v.sets;
        if (w.empty()) w.all = true;
        item().when = w;
        showWhen();
        touched();
    });
    auto timer = [this](int ms, std::function<void()> fn) { auto* t = new QTimer(this); t->setSingleShot(true); t->setInterval(ms); connect(t, &QTimer::timeout, this, [fn] { fn(); }); return t; };
    saveTimer_ = timer(500, [this] { save(); });
    drawTimer_ = timer(120, [this] { build(); });
    renew_ = timer(5000, [this] { if (page_ == Thanks) startOver(); });
    load();
    startOver();
    design(false);
    fitSize();
}
void FormWindow::load() {
    const Sheet* s = wb_->sheet(sheet_);
    forms_ = s->forms;
    if (forms_.empty()) forms_.push_back(defaultForm(*wb_, sheet_));
    at_ = std::clamp(at_, 0, int(forms_.size()) - 1);
    if (sel_ >= int(f().items.size())) sel_ = -1;
    remember();
}
void FormWindow::remember() { const Sheet* s = wb_->sheet(sheet_); types_ = s->colType; titles_ = s->colTitle; }
void FormWindow::sync() {
    if (busy_) return;
    const Sheet* s = wb_->sheet(sheet_);
    if (!s) { stay_ = false; dirty_ = false; answers_ = start_; reject(); return; }
    const bool stored = !s->forms.empty();
    if (types_ == s->colType && titles_ == s->colTitle && (stored ? s->forms == forms_ : !dirty_ && defaultForm(*wb_, sheet_) == forms_[0])) return;
    if (dirty_ && types_ == s->colType && titles_ == s->colTitle && !(stored && !(s->forms == forms_) && step_ != wb_->lastChange() && step_)) return;
    // Something else changed the sheet. Answers stay with their questions
    const Form was = f();
    const Answers had = answers_;
    const auto names = titles_;
    dirty_ = false;
    saveTimer_->stop();
    rules_->shut();
    load();
    answers_.clear();
    const bool same = was.items.size() == f().items.size();
    for (size_t i = 0; i < was.items.size(); ++i) {
        const auto a = had.find(was.items[i].col);
        if (was.items[i].section || a == had.end()) continue;
        const auto old = names.find(was.items[i].col);
        for (size_t k = 0; k < f().items.size(); ++k) {
            const FormItem& q = f().items[k];
            const auto now = titles_.find(q.col);
            if (!q.section && (same ? i == k : old != names.end() ? now != titles_.end() && now->second == old->second : now == titles_.end() && q.col == was.items[i].col)) { answers_[q.col] = a->second; break; }
        }
    }
    showBar();
    build();
    if (designing_) { fillColumns(); buildSide(); }
}
void FormWindow::save() {
    saveTimer_->stop();
    if (!dirty_ || !wb_->sheet(sheet_)) return;
    dirty_ = false;
    busy_ = true;
    const uint64_t was = wb_->lastChange();
    change_([&] { wb_->setForms(sheet_, forms_); });
    if (const uint64_t now = wb_->lastChange(); now != was) {  // one visit to the designer is one undo step
        if (step_ && step_ == was) wb_->joinLast();
        step_ = wb_->lastChange();
    }
    busy_ = false;
}
void FormWindow::touched(bool draw) {
    dirty_ = true;
    saveTimer_->start();
    if (draw) drawTimer_->start();
}
void FormWindow::flush() {
    rules_->flush();
    save();
    if (drawTimer_->isActive()) { drawTimer_->stop(); build(); }
}
void FormWindow::fitSize() {
    const QSize room = (screen() ? screen()->availableGeometry().size() : QSize(1200, 800)) - QSize(40, 60);
    resize(QSize(designing_ ? 1180 : 760, 780).boundedTo(room));
}
void FormWindow::showBar() {
    name_->setText(qs(f().name));
    name_->setVisible(forms_.size() < 2);
    which_->setVisible(forms_.size() > 1);
    which_->clear();
    for (auto& x : forms_) which_->addItem(qs(x.name));
    which_->setCurrentIndex(at_);
    setWindowTitle(tr("%1: %2").arg(qs(wb_->sheetName(sheet_)), qs(f().name)));
    edit_->setText(designing_ ? tr("Done editing") : tr("Edit form"));
    edit_->setIcon(icon(designing_ ? "check" : "pencil"));
    edit_->setAccessibleName(edit_->text());
    print_->setVisible(!designing_ && page_ == Filling && f().printing && f().open);
}
void FormWindow::showForm(int i) {
    if (i < 0 || i >= int(forms_.size())) return;
    flush();
    if (!designing_ && i != at_ && typedAnything() && QMessageBox::question(this, tr("Forms"), tr("Leave this form? What you filled in will be lost.")) != QMessageBox::Yes) { which_->setCurrentIndex(at_); return; }
    at_ = i;
    sel_ = -1;
    startOver();
    if (designing_) { fillColumns(); buildSide(); }
}
void FormWindow::reject() {
    if (stay_) return;
    if (wb_->sheet(sheet_)) flush();
    if (!designing_ && page_ == Filling && typedAnything()) {
        stay_ = true;
        const bool leave = QMessageBox::question(this, tr("Close the form"), tr("Close this form? What you filled in will be lost.")) == QMessageBox::Yes;
        stay_ = false;
        if (!leave) return;
    }
    QDialog::reject();
}
void FormWindow::keyPressEvent(QKeyEvent* e) {
    if (!designing_ && page_ == Filling && (e->modifiers() & Qt::ControlModifier) && (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter)) { submit(); return; }
    QDialog::keyPressEvent(e);
}

// ---- filling it in ----

void FormWindow::startOver() {
    renew_->stop();
    if (!designing_ && page_ == Thanks) load();
    page_ = Filling;
    answers_.clear();
    for (auto& q : f().items) {
        if (q.section || q.start.empty()) continue;
        const Value v = answerValue(*wb_, sheet_, q.col, {q.start, {}});
        const ColumnType t = formType(*wb_, sheet_, q.col);
        // "today" becomes the date it is now
        answers_[q.col] = {t.kind == Kind::Date && v.isNumber() ? editText(v, t.format) : t.kind == Kind::Checkbox ? (v.isBool() && v.boolean() ? "TRUE" : "") : q.start, {}};
    }
    start_ = answers_;
    showBar();
    build();
    if (!designing_) for (auto& x : fields_) if (x.focus && x.focus->isEnabled() && shown_[x.item]) { x.focus->setFocus(); break; }
}
bool FormWindow::typedAnything() const {
    auto filled = [](const Answers& a) { Answers o; for (auto& [c, x] : a) if (!x.text.empty()) o[c] = x; return o; };
    return !(filled(answers_) == filled(start_));
}
void FormWindow::answer(int col, Answer a) {
    answers_[col] = std::move(a);
    for (auto& x : fields_) if (!f().items[x.item].section && f().items[x.item].col == col) setError(x.item, {});
    showShown();
}
void FormWindow::setError(int i, const QString& t) {
    for (auto& x : fields_) if (x.item == i && x.error) { x.error->setText(t); x.error->setVisible(!t.isEmpty()); }
}
void FormWindow::showShown() {
    shown_ = designing_ ? std::vector<char>(f().items.size(), 1) : shownItems(*wb_, sheet_, f(), answers_);
    std::map<QWidget*, bool> lines;
    for (auto& x : fields_) {
        x.card->setVisible(shown_[x.item]);
        if (x.line) lines[x.line] = lines[x.line] || shown_[x.item];
    }
    for (auto& [w, on] : lines) w->setVisible(on);
}
ColumnType FormWindow::choices(const FormItem& q) const {
    ColumnType t = formType(*wb_, sheet_, q.col);
    if (t.picks()) {
        if (std::any_of(q.only.begin(), q.only.end(), [&](auto& o) { return t.option(o) >= 0; }))
            std::erase_if(t.options, [&](auto& o) { return std::none_of(q.only.begin(), q.only.end(), [&](auto& n) { return cells::lower(n) == cells::lower(o.name); }); });
        return t;
    }
    ColumnType o;
    o.kind = t.many ? Kind::MultiSelect : Kind::Select;
    if (!wb_->sheet(t.target)) return o;
    std::set<std::string> closed;
    const Arrangement a = q.filtered ? arrange(*wb_, t.target, {}, closed) : Arrangement();
    for (auto& [n, row] : wb_->names(t.target)->list) if (!a.on || a.lineOf(row) >= 0) o.options.push_back({n, kLinkColor});
    return o;
}
void FormWindow::openList(PickBox* box, int i) {
    const FormItem& q = f().items[i];
    const ColumnType t = formType(*wb_, sheet_, q.col);
    box->type = choices(q);
    const QString other = t.kind == Kind::Link ? qs(wb_->sheetName(t.target)) : QString();
    auto* p = new SelectPopup(this, box->type, box->value(), {}, other, true);
    QPointer<PickBox> at = box;  // the sheet can change while the list is open
    p->chosen = [this, at, col = q.col](const std::string& s) { if (!at) return; at->setValue(s); answer(col, {s, {}}); };
    p->where = [this, at] { return at ? QRect(at->mapTo(this, QPoint()), at->size()) : QRect(); };
    connect(p, &CellPopup::closed, this, [at] { if (at) at->setFocus(); });
    connect(p, &CellPopup::moveOn, this, [this, p](int, int right) { p->finish(); if (right < 0) focusPreviousChild(); else focusNextChild(); });
    p->openAt(p->where());
}
void FormWindow::addLinked(int i, const std::function<void(const std::string&)>& took) {
    const int target = formType(*wb_, sheet_, f().items[i].col).target;
    if (!wb_->sheet(target)) return;
    auto chain = chain_;
    chain.push_back(sheet_);
    auto* w = new FormWindow(this, wb_, target, change_, chain);
    connect(w, &FormWindow::submitted, this, [this, target, took](int row) {
        const Sheet* s = wb_->sheet(target);
        const std::string name = s ? trim(wb_->display(target, row, s->primary)) : std::string();
        if (!name.empty()) took(name);
    });
    w->open();
}
QWidget* FormWindow::input(int i, Field& field) {
    const FormItem q = f().items[i];
    const ColumnType t = formType(*wb_, sheet_, q.col);
    const int col = q.col;
    const Answer now = answers_.count(col) ? answers_[col] : Answer{};
    const QString title = qs(questionTitle(*wb_, sheet_, q)), name = QString("answer%1").arg(i);
    const bool on = !q.locked;
    auto named = [&](QWidget* w) { w->setObjectName(name); w->setAccessibleName(title); w->setAccessibleDescription(qs(q.help)); w->setEnabled(on); field.focus = w; return w; };

    if (t.kind == Kind::Checkbox) {
        auto* b = new QCheckBox(tr("Yes"));
        b->setChecked(answerValue(*wb_, sheet_, col, now) == Value::boolean(true));
        connect(b, &QCheckBox::toggled, this, [this, col](bool y) { answer(col, {y ? "TRUE" : "", {}}); });
        return named(b);
    }
    if (t.picks() || t.kind == Kind::Link) {
        const ColumnType o = choices(q);
        const bool many = o.kind == Kind::MultiSelect;
        auto* all = new QWidget;
        auto* v = new QVBoxLayout(all);
        v->setContentsMargins(0, 0, 0, 0);
        v->setSpacing(6);
        const bool add = t.kind == Kind::Link && q.adding && on && wb_->sheet(t.target) && t.target != sheet_ && std::find(chain_.begin(), chain_.end(), t.target) == chain_.end();
        std::function<void(const std::string&)> took;
        if (q.list && o.options.size() <= 100) {
            auto parts = std::make_shared<std::vector<std::string>>(o.parts(now.text));
            auto* box = new QWidget;
            auto* l = new QVBoxLayout(box);
            l->setContentsMargins(0, 0, 0, 0);
            l->setSpacing(7);
            for (size_t k = 0; k < o.options.size(); ++k) {
                const std::string n = o.options[k].name;
                const bool have = std::any_of(parts->begin(), parts->end(), [&](auto& p) { return cells::lower(p) == cells::lower(n); });
                auto* b = many ? static_cast<QAbstractButton*>(new QCheckBox) : new QRadioButton;
                b->setText(qs(n).replace('&', "&&"));
                b->setAutoExclusive(false);
                if (t.picks()) b->setIcon(dot(o.options[k].color, devicePixelRatioF()));
                b->setChecked(have);
                b->setEnabled(on);
                b->setObjectName(name + "." + QString::number(k));
                connect(b, &QAbstractButton::clicked, this, [this, box, parts, many, n, b, col](bool ticked) {
                    if (many) { std::erase_if(*parts, [&](auto& p) { return cells::lower(p) == cells::lower(n); }); if (ticked) parts->push_back(n); }
                    else {
                        for (auto* o : box->findChildren<QAbstractButton*>()) if (o != b) o->setChecked(false);
                        parts->clear();
                        if (ticked) parts->push_back(n);  // a second click takes it back
                    }
                    answer(col, {ColumnType::join(*parts), {}});
                });
                l->addWidget(b);
                if (!field.focus) field.focus = b;
            }
            if (o.options.empty()) l->addWidget(words(tr("There is nothing to choose from yet."), "muted"));
            v->addWidget(box);
            took = [this, col, many](const std::string& n) { const std::string had = answers_[col].text; answer(col, {many && !had.empty() ? had + ", " + n : n, {}}); build(); };
        } else {
            auto* b = new PickBox(o, now.text, many ? tr("Choose any") : tr("Choose one"));
            connect(b, &QAbstractButton::clicked, this, [this, b, i] { openList(b, i); });
            v->addWidget(named(b));
            QPointer<PickBox> at = b;
            took = [this, at, i, col, many](const std::string& n) {
                const std::string had = answers_[col].text, all = many && !had.empty() ? had + ", " + n : n;
                if (at) { at->type = choices(f().items[i]); at->setValue(all); }
                answer(col, {all, {}});
            };
        }
        if (add) {
            auto* b = new QToolButton;
            b->setObjectName(QString("addRow%1").arg(i));
            b->setIcon(icon("plus"));
            b->setText(tr("Add to %1").arg(fontMetrics().elidedText(qs(wb_->sheetName(t.target)), Qt::ElideRight, 200)));
            b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
            connect(b, &QToolButton::clicked, this, [this, i, took] { addLinked(i, took); });
            v->addWidget(b, 0, Qt::AlignLeft);
        }
        return all;
    }
    if (t.kind == Kind::LongText) {
        auto* all = new QWidget;
        auto* v = new QVBoxLayout(all);
        v->setContentsMargins(0, 0, 0, 0);
        v->setSpacing(3);
        auto* e = richBox(now.text, now.rich, font(), 110);
        v->addWidget(richTools(e));
        v->addWidget(named(e));
        v->itemAt(0)->widget()->setEnabled(on);
        connect(e, &QTextEdit::textChanged, this, [this, e, col] { answer(col, {plainOf(e->document()), toRich(e->document())}); });
        connect(e, &RichEdit::done, this, [this] { focusNextChild(); });
        return all;
    }
    auto* e = new QLineEdit(qs(now.text));
    named(e);
    connect(e, &QLineEdit::textChanged, this, [this, col](const QString& s) { answer(col, {ss(s), {}}); });
    if (t.kind == Kind::Currency && !t.look().symbol.empty()) e->setPlaceholderText(qs(t.look().symbol));
    if (t.kind == Kind::Percent) e->setPlaceholderText("%");
    if (t.kind == Kind::Email) e->setPlaceholderText("name@example.com");
    if (t.kind == Kind::Url) e->setPlaceholderText("https://");
    if (t.kind != Kind::Date) return e;
    e->setPlaceholderText(tr("Type a date, or choose one"));
    auto* all = new QWidget;
    auto* row = new QHBoxLayout(all);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(4);
    auto* b = new QToolButton;
    b->setObjectName(QString("calendar%1").arg(i));
    b->setIcon(icon("kdate"));
    b->setToolTip(tr("Choose a date"));
    b->setAccessibleName(b->toolTip());
    b->setEnabled(on);
    connect(b, &QToolButton::clicked, this, [this, e, t, col] {
        const Value v = answerValue(*wb_, sheet_, col, {ss(e->text()), {}});
        auto* p = new DatePopup(this, t, t.fits(v) ? v : Value(), ss(e->text()));
        QPointer<QLineEdit> at = e;
        p->chosen = [at, t](const Value& v) { if (at) at->setText(qs(v.isNumber() ? editText(v, t.format) : valueToText(v))); };
        p->where = [this, at] { return at ? QRect(at->mapTo(this, QPoint()), at->size()) : QRect(); };
        connect(p, &CellPopup::closed, this, [at] { if (at) at->setFocus(); });
        connect(p, &CellPopup::moveOn, this, [p](int, int) { p->finish(); });
        p->openAt(p->where());
    });
    row->addWidget(e, 1);
    row->addWidget(b);
    return all;
}
QWidget* FormWindow::card(int i, bool side) {
    const FormItem& q = f().items[i];
    auto* c = new QFrame;
    c->setObjectName("formCard");
    c->setProperty("item", i);
    c->setProperty("picked", designing_ && sel_ == i);
    Field field{i, c, nullptr, nullptr, nullptr};
    auto* v = new QVBoxLayout(c);
    v->setContentsMargins(designing_ ? 10 : 0, designing_ ? 8 : 4, designing_ ? 10 : 0, designing_ ? 8 : 4);
    v->setSpacing(5);
    if (q.section) {
        if (!q.title.empty() || designing_) v->addWidget(words(q.title.empty() ? tr("Section without a title") : qs(q.title), q.title.empty() ? "muted" : "formSectionTitle"));
        if (!q.help.empty()) v->addWidget(words(qs(q.help), "muted"));
    } else {
        QWidget* in = input(i, field);
        auto* title = words(qs(questionTitle(*wb_, sheet_, q)) + (q.required ? " *" : ""), "formQuestion");
        if (q.required) title->setToolTip(tr("This needs an answer"));
        auto* help = q.help.empty() ? nullptr : words(qs(q.help), "muted");
        field.error = words({}, "formError");
        field.error->hide();
        if (side) {
            auto* row = new QHBoxLayout;
            row->setSpacing(12);
            auto* a = new QVBoxLayout;
            a->setContentsMargins(0, 7, 0, 0);
            a->setSpacing(4);
            a->addWidget(title);
            if (help) a->addWidget(help);
            a->addStretch();
            auto* b = new QVBoxLayout;
            b->setSpacing(4);
            b->addWidget(in);
            b->addWidget(field.error);
            b->addStretch();
            row->addLayout(a, 2);
            row->addLayout(b, 5);
            v->addLayout(row);
        } else {
            v->addWidget(title);
            if (help) v->addWidget(help);
            v->addWidget(in);
            v->addWidget(field.error);
        }
        if (designing_) inert(in);
    }
    if (designing_) {
        if (q.when.filters()) v->addWidget(words(tr("Shows only for some answers"), "formBadge"));
        c->setCursor(Qt::OpenHandCursor);
        c->installEventFilter(this);
        c->setFocusPolicy(Qt::TabFocus);
        c->setAccessibleName(qs(questionTitle(*wb_, sheet_, q)));
    }
    v->addStretch();
    fields_.push_back(field);
    return c;
}
void FormWindow::buildQuestions(QVBoxLayout* v) {
    QVBoxLayout* to = v;
    QWidget* line = nullptr;
    int beside = 0;
    bool side = false;
    for (int i = 0; i < int(f().items.size()); ++i) {
        const FormItem& q = f().items[i];
        if (q.section) {
            auto* box = new QFrame;
            box->setObjectName("formSection");
            if (q.color >= 0) {
                const Theme& th = Theme::current();
                const QColor c{QRgb(q.color)};
                const double a = th.dark ? 0.2 : 0.09;
                auto mix = [a](int x, int y) { return int(x * a + y * (1 - a) + 0.5); };
                box->setStyleSheet(QString("#formSection { background: %1; }").arg(QColor(mix(c.red(), th.bg.red()), mix(c.green(), th.bg.green()), mix(c.blue(), th.bg.blue())).name()));
            }
            to = new QVBoxLayout(box);
            to->setContentsMargins(16, 12, 16, 14);
            to->setSpacing(8);
            to->addWidget(card(i, false));
            fields_.back().line = box;
            v->addWidget(box);
            line = nullptr;
            side = q.side;
            continue;
        }
        if (!line || !q.beside || beside >= kMaxBeside) {
            line = new QWidget;
            auto* row = new QHBoxLayout(line);
            row->setContentsMargins(0, 0, 0, 0);
            row->setSpacing(designing_ ? 6 : 14);
            to->addWidget(line);
            beside = 0;
        }
        ++beside;
        static constexpr int kStretch[] = {2, 4, 7};
        static_cast<QHBoxLayout*>(line->layout())->addWidget(card(i, side), kStretch[std::clamp(q.size, 0, 2)]);
        fields_.back().line = line;
    }
}
void FormWindow::buildThanks(QVBoxLayout* v) {
    v->addSpacing(40);
    auto* t = words(f().thanks.empty() ? tr("Your answers were added to %1.").arg(qs(wb_->sheetName(sheet_))) : qs(f().thanks), "formTitle");
    t->setAlignment(Qt::AlignCenter);
    v->addWidget(t);
    auto* r = words(tr("Row %1").arg(row_ + 1), "muted");
    r->setAlignment(Qt::AlignCenter);
    v->addWidget(r);
    if (f().renew) { auto* n = words(tr("A new form opens in 5 seconds."), "muted"); n->setAlignment(Qt::AlignCenter); v->addWidget(n); }
    v->addSpacing(10);
    auto* row = new QHBoxLayout;
    row->addStretch();
    auto put = [&](const QString& s, const char* name, bool first, std::function<void()> fn) {
        auto* b = new QPushButton(s);
        b->setObjectName(name);
        b->setProperty("primary", first);
        connect(b, &QPushButton::clicked, this, [fn] { fn(); });
        row->addWidget(b);
        if (first) { b->setDefault(true); QTimer::singleShot(0, b, [b] { b->setFocus(); }); }
    };
    if (f().again) put(tr("Fill in another"), "formAgain", true, [this] { startOver(); });
    put(tr("Close"), "formClose", !f().again, [this] { reject(); });
    row->addStretch();
    v->addLayout(row);
}
void FormWindow::build() {
    drawTimer_->stop();
    const int y = scroll_->verticalScrollBar()->value();
    fields_.clear();
    drop_ = nullptr;
    if (auto* old = scroll_->takeWidget()) { old->hide(); old->deleteLater(); }  // one of its controls may be busy
    const Form& x = f();
    sheetPage_ = new QWidget;
    sheetPage_->setObjectName("formPage");
    sheetPage_->setAttribute(Qt::WA_StyledBackground);
    if (designing_) sheetPage_->installEventFilter(this);
    auto* outer = new QVBoxLayout(sheetPage_);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);
    if (const QImage i = picture(x.cover); !i.isNull()) { auto* c = new Cover(i); if (designing_) c->setAttribute(Qt::WA_TransparentForMouseEvents); outer->addWidget(c); }
    auto* wide = new QHBoxLayout;
    wide->setContentsMargins(24, 22, 24, 28);
    auto* in = new QWidget;
    in->setMaximumWidth(680);
    wide->addStretch(1);
    wide->addWidget(in, 1000);
    wide->addStretch(1);
    outer->addLayout(wide);
    outer->addStretch();
    auto* v = new QVBoxLayout(in);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(designing_ ? 6 : 12);
    if (const QImage i = picture(x.logo); !i.isNull()) {
        auto* l = new QLabel;
        QPixmap px = QPixmap::fromImage(i);
        const QSize s = px.size().scaled(QSize(200, 64).boundedTo(px.size()), Qt::KeepAspectRatio);
        px = px.scaled(s * devicePixelRatioF(), Qt::KeepAspectRatio, Qt::SmoothTransformation);
        px.setDevicePixelRatio(devicePixelRatioF());
        l->setPixmap(px);
        l->setObjectName("formLogo");
        v->addWidget(l);
    }
    if (page_ == Thanks && !designing_) buildThanks(v);
    else {
        if (!x.title.empty()) v->addWidget(words(qs(x.title), "formTitle"));
        if (!x.about.empty()) { auto* l = formatted(x.about, font()); l->setObjectName("formAbout"); if (designing_) l->setAttribute(Qt::WA_TransparentForMouseEvents); v->addWidget(l); }
        if (!x.open) v->addWidget(words(x.closed.empty() ? tr("This form is not accepting responses.") : qs(x.closed), designing_ ? "formBadge" : "formShut"));
        if (x.open || designing_) {
            buildQuestions(v);
            if (x.items.empty()) v->addWidget(words(designing_ ? tr("No questions yet. Click a column on the left, or drag it here.") : tr("This form has no questions yet. Choose Edit form to add some."), "muted"));
            auto* row = new QHBoxLayout;
            row->setContentsMargins(0, 8, 0, 0);
            auto* go = new QPushButton(qs(x.button.empty() ? ss(tr("Submit")) : x.button).replace('&', "&&"));
            go->setObjectName("formSubmit");
            go->setProperty("primary", true);
            go->setAutoDefault(false);
            go->setToolTip(tr("Ctrl+Enter"));
            connect(go, &QPushButton::clicked, this, [this] { submit(); });
            auto* clear = new QPushButton(tr("Clear form"));
            clear->setObjectName("formClear");
            clear->setAutoDefault(false);
            connect(clear, &QPushButton::clicked, this, [this] {
                if (typedAnything() && QMessageBox::question(this, tr("Clear form"), tr("Clear everything you filled in?")) == QMessageBox::Yes) QTimer::singleShot(0, this, [this] { startOver(); });
            });
            go->setEnabled(!x.items.empty());
            row->addWidget(go);
            row->addWidget(clear);
            row->addStretch();
            if (designing_) { go->setEnabled(true); inert(go); inert(clear); }
            v->addLayout(row);
            if (const std::string to = linkOf(Kind::Url, x.url); !to.empty()) v->addWidget(words(tr("Then opens %1").arg(QUrl(qs(to)).host()), "muted"));
        }
    }
    v->addStretch();
    showShown();
    scroll_->setWidget(sheetPage_);
    sheetPage_->show();
    sheetPage_->layout()->activate();
    scroll_->verticalScrollBar()->setValue(page_ == Thanks ? 0 : y);
}
bool FormWindow::submit() {
    if (designing_ || page_ != Filling || !f().open || f().items.empty()) return false;
    const auto shown = shownItems(*wb_, sheet_, f(), answers_);
    QWidget *first = nullptr, *at = nullptr;
    bool any = false, bad = false;
    for (auto& x : fields_) {
        const FormItem& q = f().items[x.item];
        if (q.section) continue;
        const Answer a = answers_.count(q.col) ? answers_[q.col] : Answer{};
        const auto p = shown[x.item] ? problem(*wb_, sheet_, q, a) : std::nullopt;
        setError(x.item, p ? qs(*p) : QString());
        any = any || (shown[x.item] && !answerValue(*wb_, sheet_, q.col, a).isBlank());
        if (p && !bad) { bad = true; first = x.card; at = x.focus; }
    }
    if (!bad && !any) {  // an empty row would look as if nothing had happened
        for (auto& x : fields_) if (!bad && x.error && shown[x.item]) { setError(x.item, tr("Fill in at least one answer.")); bad = true; first = x.card; at = x.focus; }
        if (!bad) return false;
    }
    if (bad) {
        if (at) at->setFocus();
        sheetPage_->layout()->activate();
        if (first) scroll_->ensureWidgetVisible(first, 0, 30);
        return false;
    }
    int row = -1;
    busy_ = true;
    change_([&] { row = submitForm(*wb_, sheet_, f(), answers_); });
    busy_ = false;
    if (row < 0) { QMessageBox::warning(this, tr("Forms"), tr("The row couldn't be added. The sheet is full.")); return false; }
    row_ = row;
    page_ = Thanks;
    answers_ = start_;
    emit submitted(row);
    if (!chain_.empty()) { QTimer::singleShot(0, this, [this] { QDialog::accept(); }); return true; }  // back to the form that asked for the row
    if (const std::string to = linkOf(Kind::Url, f().url); !to.empty()) openAddress(qs(to));
    showBar();
    QTimer::singleShot(0, this, [this] { if (page_ == Thanks) build(); });
    if (f().renew) renew_->start();
    return true;
}
QString FormWindow::printable() const {
    const Form& x = form();
    auto h = [](const std::string& s) { return qs(richEscape(s)); };
    QString o;
    if (!x.title.empty()) o += "<h1>" + h(x.title) + "</h1>";
    if (!x.about.empty()) { QTextDocument d; fromRich(&d, x.about); o += d.toHtml(); }
    const auto on = shownItems(*wb_, sheet_, x, answers_);
    for (size_t i = 0; i < x.items.size(); ++i) {
        const FormItem& q = x.items[i];
        if (!on[i]) continue;
        if (q.section) { if (!q.title.empty()) o += "<h2>" + h(q.title) + "</h2>"; if (!q.help.empty()) o += "<p>" + h(q.help) + "</p>"; continue; }
        const auto a = answers_.find(q.col);
        std::string t = a == answers_.end() ? "" : a->second.text;
        if (formType(*wb_, sheet_, q.col).kind == Kind::Checkbox) t = t.empty() ? "No" : "Yes";
        o += "<p><b>" + h(questionTitle(*wb_, sheet_, q)) + "</b><br>" + (t.empty() ? "<br>________________________________" : h(t)) + "</p>";
    }
    return o;
}
void FormWindow::print() {
    QPrinter p(QPrinter::HighResolution);
    p.setDocName(qs(f().title.empty() ? f().name : f().title));
    QPrintDialog d(&p, this);
    if (d.exec() != QDialog::Accepted) return;
    printTo(&p);
}
void FormWindow::printTo(QPrinter* p) const {
    QTextDocument t;
    QFont x = font();
    x.setPointSize(11);
    t.setDefaultFont(x);
    t.setHtml(printable());
    t.print(p);
}

// ---- designing it ----

void FormWindow::design(bool on) {
    if (on != designing_) {
        if (on && page_ == Filling && typedAnything() && QMessageBox::question(this, tr("Edit form"), tr("Edit the form? What you filled in will be lost.")) != QMessageBox::Yes) return;
        flush();
        designing_ = on;
        if (!on) { rules_->shut(); step_ = 0; }
        sel_ = -1;
        if (page_ == Thanks) { page_ = Filling; renew_->stop(); load(); }
        startOver();
        fitSize();
    }
    left_->setVisible(on);
    sideScroll_->setVisible(on);
    showBar();
    if (on) { fillColumns(); buildSide(); }
}
void FormWindow::fillColumns() {
    columns_->clear();
    std::set<int> used;
    for (auto& q : f().items) if (!q.section) used.insert(q.col);
    int formulas = 0;
    for (int c = 0, n = std::min(columnsInUse(*wb_, sheet_), 1000); c < n; ++c) {
        if (used.count(c)) continue;
        if (worksItOut(*wb_, sheet_, c)) { ++formulas; continue; }
        FormItem q;
        q.col = c;
        auto* i = new QListWidgetItem(icon(kindIcon(formType(*wb_, sheet_, c).kind)), qs(questionTitle(*wb_, sheet_, q)), columns_);
        i->setData(Qt::UserRole, c);
        i->setToolTip(i->text().toHtmlEscaped());
    }
    QString t = columns_->count() ? tr("Click a column to ask about it, or drag it to its place.") : tr("Every column is on the form.");
    if (formulas) t += " " + (formulas == 1 ? tr("One column is worked out by a formula, so it can't be asked.") : tr("%1 columns are worked out by formulas, so they can't be asked.").arg(formulas));
    columnsNote_->setText(t);
}
QWidget* FormWindow::cardOf(int i) const {
    for (auto& x : fields_) if (x.item == i) return x.card;
    return nullptr;
}
void FormWindow::select(int i) {
    if (!designing_ || i >= int(f().items.size())) return;
    if (i != sel_) rules_->shut();
    sel_ = i;
    for (auto& x : fields_) { x.card->setProperty("picked", x.item == i); x.card->style()->unpolish(x.card); x.card->style()->polish(x.card); }
    buildSide();
}
void FormWindow::addQuestion(int col, int before, bool beside) {
    if (int(f().items.size()) >= kMaxFormItems || std::any_of(f().items.begin(), f().items.end(), [&](auto& q) { return !q.section && q.col == col; })) return;
    rules_->shut();
    FormItem q;
    q.col = col;
    f().items.push_back(q);
    const int last = int(f().items.size()) - 1;
    sel_ = f().move(last, before < 0 ? (sel_ >= 0 ? sel_ + 1 : last) : before, beside);
    touched();
    build();
    fillColumns();
    buildSide();
    sheetPage_->layout()->activate();
    if (auto* c = cardOf(sel_)) scroll_->ensureWidgetVisible(c);
}
void FormWindow::addSection() {
    if (int(f().items.size()) >= kMaxFormItems) return;
    rules_->shut();
    FormItem q;
    q.section = true;
    q.title = ss(tr("New section"));
    f().items.push_back(q);
    const int last = int(f().items.size()) - 1;
    sel_ = sel_ >= 0 ? f().move(last, sel_ + 1, false) : last;
    touched();
    build();
    buildSide();
}
void FormWindow::removeItem(int i) {
    if (i < 0 || i >= int(f().items.size())) return;
    rules_->shut();
    f().take(i);
    sel_ = -1;
    touched();
    build();
    fillColumns();
    buildSide();
}
void FormWindow::moveItem(int i, int before, bool beside) {
    if (i < 0 || i >= int(f().items.size())) return;
    rules_->shut();
    sel_ = f().move(i, before, beside);
    touched();
    build();
    buildSide();
}
void FormWindow::newForm(bool copy) {
    if (forms_.size() >= size_t(kMaxForms)) return;
    if (!designing_) design(true);
    if (!designing_) return;
    flush();
    Form n = copy ? f() : defaultForm(*wb_, sheet_);
    std::string base = copy ? f().name + " copy" : "Form " + std::to_string(forms_.size() + 1);
    auto taken = [&](const std::string& s) { return std::any_of(forms_.begin(), forms_.end(), [&](auto& x) { return x.name == s; }); };
    n.name = base;
    for (int k = 2; taken(n.name); ++k) n.name = base + " " + std::to_string(k);
    forms_.push_back(n);
    at_ = int(forms_.size()) - 1;
    sel_ = -1;
    touched();
    save();
    startOver();
    fillColumns();
    buildSide();
}
void FormWindow::menu() {
    QMenu m;
    m.addAction(tr("New form"), this, [this] { newForm(); });
    m.addAction(tr("Copy this form"), this, [this] { newForm(true); });
    m.addAction(tr("Rename..."), this, [this] {
        bool ok = false;
        const QString t = QInputDialog::getText(this, tr("Rename form"), tr("Name"), QLineEdit::Normal, qs(f().name), &ok).trimmed();
        if (ok && !t.isEmpty()) { f().name = ss(t.left(200)); touched(); flush(); showBar(); if (designing_) buildSide(); }
    });
    auto* del = m.addAction(tr("Delete this form"), this, [this] {
        if (QMessageBox::question(this, tr("Delete form"), tr("Delete the form \"%1\"? The rows it added stay.").arg(qs(f().name))) != QMessageBox::Yes) return;
        rules_->shut();
        forms_.erase(forms_.begin() + at_);
        at_ = std::max(0, at_ - 1);
        sel_ = -1;
        busy_ = true;
        dirty_ = false;
        saveTimer_->stop();
        change_([&] { wb_->setForms(sheet_, forms_); });
        busy_ = false;
        load();
        startOver();
        if (designing_) { fillColumns(); buildSide(); }
    });
    del->setEnabled(!wb_->sheet(sheet_)->forms.empty());
    m.exec(more_->mapToGlobal(QPoint(0, more_->height())));
}
bool FormWindow::setPicture(bool cover, const QString& file) {
    Picture p;
    if (!file.isEmpty()) {
        QFile d(file);
        QImage i;
        if (d.open(QIODevice::ReadOnly)) i = readPicture(&d);
        if (i.isNull()) return false;
        const QSize most = cover ? QSize(1800, 1200) : QSize(400, 128);
        if (i.width() > most.width() || i.height() > most.height()) i = i.scaled(most, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        QByteArray b;
        QBuffer o(&b);
        o.open(QIODevice::WriteOnly);
        if (!(i.hasAlphaChannel() ? i.save(&o, "PNG") : i.save(&o, "JPG", 88)) || size_t(b.size()) > kMaxPicture) return false;
        p = std::make_shared<const std::string>(b.constData(), b.size());
    }
    (cover ? f().cover : f().logo) = p;
    touched();
    return true;
}
void FormWindow::editColumn(int c, bool add) {
    if (findChild<ColumnDialog*>() || c >= kMaxCols) return;
    flush();
    auto* d = new ColumnDialog(this, *wb_, sheet_, c);
    d->setAttribute(Qt::WA_DeleteOnClose);
    connect(d, &QDialog::accepted, this, [this, d, c, add] {
        const Sheet* s = wb_->sheet(sheet_);
        if (!s) return;
        const auto now = s->colType.find(c);
        const ColumnType t = d->type();
        const bool same = now == s->colType.end() ? t.kind == Kind::Any : now->second == t;
        change_([&] {
            wb_->setColumnTitle(sheet_, c, ss(d->title()));
            if (!same) wb_->setColumnType(sheet_, c, t, d->renamed());
            if (d->primary()) wb_->setPrimary(sheet_, c);
        });
        sync();
        if (add) addQuestion(c);
    });
    d->open();
}

// ---- dragging questions ----

FormWindow::Drop FormWindow::dropAt(const QPoint& g) const {
    const QPoint p = sheetPage_->mapFromGlobal(g);
    Drop last;
    for (auto& x : fields_) {
        const QRect r(x.card->mapTo(sheetPage_, QPoint()), x.card->size());
        const bool section = form().items[x.item].section;
        if (!section && r.contains(p) && p.x() > r.left() + r.width() * 7 / 10) return {x.item + 1, true, QRect(r.right() + 1, r.top(), 3, r.height())};
        if (p.y() < r.center().y()) return {x.item, false, QRect(r.left(), r.top() - 4, r.width(), 3)};
        last = {x.item + 1, false, QRect(r.left(), r.bottom() + 2, r.width(), 3)};
    }
    return last;
}
bool FormWindow::drag(QEvent* e, int i, int col) {
    auto* m = static_cast<QMouseEvent*>(e);
    const QPoint g = m->globalPosition().toPoint();
    if (e->type() == QEvent::MouseButtonPress) {
        if (m->button() != Qt::LeftButton) return false;
        drag_ = {g, true, false};
        return true;
    }
    if (!drag_.down) return false;
    const QRect room(scroll_->viewport()->mapToGlobal(QPoint()), scroll_->viewport()->size());
    if (e->type() == QEvent::MouseMove) {
        if (!drag_.on && (g - drag_.from).manhattanLength() < QApplication::startDragDistance()) return true;
        if (!drag_.on) { drag_.on = true; QApplication::setOverrideCursor(Qt::ClosedHandCursor); }
        auto* bar = scroll_->verticalScrollBar();
        if (g.y() < room.top() + 30) bar->setValue(bar->value() - 16);
        if (g.y() > room.bottom() - 30) bar->setValue(bar->value() + 16);
        if (!drop_) { drop_ = new QFrame(sheetPage_); drop_->setObjectName("formDrop"); drop_->setAttribute(Qt::WA_TransparentForMouseEvents); }
        const Drop d = dropAt(g);
        drop_->setGeometry(d.line);
        drop_->raise();
        drop_->setVisible(room.contains(g));
        return true;
    }
    const bool moved = drag_.on;
    drag_ = {};
    if (moved) QApplication::restoreOverrideCursor();
    if (drop_) drop_->hide();
    const Drop d = dropAt(g);
    QTimer::singleShot(0, this, [=, this] {  // the card goes away, so not while it is busy
        if (!designing_) return;
        if (!moved) { if (col >= 0) addQuestion(col); else select(i); }
        else if (!room.contains(g)) return;
        else if (col >= 0) addQuestion(col, d.before, d.beside);
        else if (d.beside ? d.before != i + 1 : d.before != i && d.before != i + 1) moveItem(i, d.before, d.beside);
        else if (!d.beside && f().items[i].beside) moveItem(i, i, false);  // onto a line of its own
    });
    return true;
}
bool FormWindow::eventFilter(QObject* o, QEvent* e) {
    const auto t = e->type();
    const bool mouse = t == QEvent::MouseButtonPress || t == QEvent::MouseMove || t == QEvent::MouseButtonRelease;
    if (designing_ && o == columns_->viewport() && mouse) {
        static int col = -1;
        if (t == QEvent::MouseButtonPress) { const auto* i = columns_->itemAt(static_cast<QMouseEvent*>(e)->pos()); col = i ? i->data(Qt::UserRole).toInt() : -1; }
        return col >= 0 && drag(e, -1, col);
    }
    if (designing_ && o == sheetPage_ && t == QEvent::MouseButtonPress) { QTimer::singleShot(0, this, [this] { select(-1); }); return true; }
    if (designing_ && o->property("item").isValid()) {
        const int i = o->property("item").toInt();
        if (mouse) { drag(e, i, -1); return true; }
        if (t == QEvent::KeyPress) switch (static_cast<QKeyEvent*>(e)->key()) {
            case Qt::Key_Space: case Qt::Key_Return: QTimer::singleShot(0, this, [this, i] { select(i); }); return true;
            case Qt::Key_Delete: QTimer::singleShot(0, this, [this, i] { removeItem(i); }); return true;
            default: break;
        }
    }
    return QDialog::eventFilter(o, e);
}

// ---- the settings of what is selected ----

void FormWindow::buildSide() {
    if (auto* old = sideScroll_->takeWidget()) { old->hide(); old->deleteLater(); }
    side_ = new QWidget;
    side_->setObjectName("formSettings");
    side_->setAttribute(Qt::WA_StyledBackground);
    auto* v = new QVBoxLayout(side_);
    v->setContentsMargins(14, 12, 14, 16);
    v->setSpacing(6);
    if (sel_ < 0) sideForForm(v); else sideForItem(v);
    v->addStretch();
    sideScroll_->setWidget(side_);
    side_->show();
    // Wide enough for the longest line, whatever the font is
    sideScroll_->setFixedWidth(std::clamp(side_->minimumSizeHint().width() + sideScroll_->verticalScrollBar()->sizeHint().width() + 2, sideScroll_->minimumWidth(), 520));
}
namespace {
struct Maker {  // puts labeled controls under each other
    QVBoxLayout* v;
    std::function<void()> touched;
    void head(const QString& t) { v->addSpacing(8); v->addWidget(words(t, "formHead")); }
    QLineEdit* text(const QString& label, const char* name, const std::string& now, std::function<void(const std::string&)> set, const QString& hint = {}) {
        auto* l = words(label, "muted");
        auto* e = new QLineEdit(qs(now));
        e->setObjectName(name);
        e->setAccessibleName(label);
        e->setPlaceholderText(hint);
        e->setMaxLength(2000);
        v->addWidget(l);
        v->addWidget(e);
        QObject::connect(e, &QLineEdit::textChanged, e, [set, t = touched](const QString& s) { set(ss(s)); t(); });
        return e;
    }
    QCheckBox* tick(const QString& label, const char* name, bool now, std::function<void(bool)> set) {
        auto* b = new QCheckBox(label);
        b->setObjectName(name);
        b->setChecked(now);
        v->addWidget(b);
        QObject::connect(b, &QCheckBox::toggled, b, [set, t = touched](bool y) { set(y); t(); });
        return b;
    }
    QComboBox* pick(const QString& label, const char* name, const QStringList& all, int now, std::function<void(int)> set) {
        auto* b = new QComboBox;
        b->setObjectName(name);
        b->setAccessibleName(label);
        b->addItems(all);
        b->setCurrentIndex(now);
        v->addWidget(words(label, "muted"));
        v->addWidget(b);
        QObject::connect(b, &QComboBox::activated, b, [set, t = touched](int i) { set(i); t(); });
        return b;
    }
    QPushButton* press(const QString& label, const char* name, std::function<void()> fn) {
        auto* b = new QPushButton(label);
        b->setObjectName(name);
        b->setAutoDefault(false);
        v->addWidget(b);
        QObject::connect(b, &QPushButton::clicked, b, [fn] { fn(); });
        return b;
    }
};
}  // namespace
void FormWindow::sideForForm(QVBoxLayout* v) {
    Maker m{v, [this] { touched(); }};
    const Form x = f();
    v->addWidget(words(tr("Form"), "formHead"));
    m.text(tr("Title"), "setTitle", x.title, [this](const std::string& s) { f().title = s; });
    v->addWidget(words(tr("Description"), "muted"));
    auto* about = richBox({}, x.about, font(), 100);
    about->setObjectName("setAbout");
    about->setAccessibleName(tr("Description"));
    v->addWidget(richTools(about));
    v->addWidget(about);
    connect(about, &QTextEdit::textChanged, this, [this, about] {
        const std::string rich = toRich(about->document()), plain = plainOf(about->document());
        f().about = !rich.empty() ? rich : plain.empty() ? "" : "<p>" + richEscape(plain) + "</p>";
        touched();
    });
    auto pictures = [&](bool cover) {
        const bool have = bool(cover ? x.cover : x.logo);
        auto* row = new QHBoxLayout;
        auto* b = new QPushButton(cover ? (have ? tr("Change cover...") : tr("Add a cover picture...")) : have ? tr("Change logo...") : tr("Add a logo..."));
        b->setObjectName(cover ? "setCover" : "setLogo");
        b->setAutoDefault(false);
        connect(b, &QPushButton::clicked, this, [this, cover] {
            const QString file = QFileDialog::getOpenFileName(this, cover ? tr("Cover picture") : tr("Logo"), {}, tr("Pictures (*.png *.jpg *.jpeg)"));
            if (file.isEmpty()) return;
            if (!setPicture(cover, file)) { QMessageBox::warning(this, tr("Picture"), tr("Cells couldn't use that picture. It has to be a PNG or JPEG file.")); return; }
            QTimer::singleShot(0, this, [this] { buildSide(); });
        });
        row->addWidget(b, 1);
        if (have) {
            auto* bin = new QToolButton;
            bin->setIcon(icon("bin"));
            bin->setObjectName(cover ? "noCover" : "noLogo");
            bin->setToolTip(cover ? tr("Remove the cover picture") : tr("Remove the logo"));
            bin->setAccessibleName(bin->toolTip());
            connect(bin, &QToolButton::clicked, this, [this, cover] { setPicture(cover, {}); QTimer::singleShot(0, this, [this] { buildSide(); }); });
            row->addWidget(bin);
        }
        v->addLayout(row);
    };
    v->addSpacing(4);
    pictures(true);
    pictures(false);
    m.text(tr("Words on the button"), "setButton", x.button, [this](const std::string& s) { f().button = s; }, tr("Submit"));
    m.head(tr("After submitting"));
    m.text(tr("Message"), "setThanks", x.thanks, [this](const std::string& s) { f().thanks = s; }, tr("Your answers were added to %1.").arg(qs(wb_->sheetName(sheet_))));
    auto* bad = words(tr("This isn't a web address."), "formError");
    auto* url = m.text(tr("Open a web page"), "setUrl", x.url, [this, bad](const std::string& s) { f().url = s; bad->setVisible(!trim(s).empty() && linkOf(Kind::Url, s).empty()); }, "https://");
    (void)url;
    v->addWidget(bad);
    bad->setVisible(!trim(x.url).empty() && linkOf(Kind::Url, x.url).empty());
    m.tick(tr("Offer to fill in another"), "setAgain", x.again, [this](bool y) { f().again = y; });
    m.tick(tr("Show a new form after 5 seconds"), "setRenew", x.renew, [this](bool y) { f().renew = y; });
    m.head(tr("Use"));
    auto* open = m.tick(tr("Accept answers"), "setOpen", x.open, [this](bool y) { f().open = y; });
    auto* closed = m.text(tr("Message when it doesn't"), "setClosed", x.closed, [this](const std::string& s) { f().closed = s; }, tr("This form is not accepting responses."));
    closed->setEnabled(!x.open);
    connect(open, &QCheckBox::toggled, closed, [closed](bool y) { closed->setEnabled(!y); });
    m.tick(tr("Allow printing"), "setPrinting", x.printing, [this](bool y) { f().printing = y; });
    m.text(tr("Name of this form in lists"), "setName", x.name, [this](const std::string& s) { f().name = trim(s).empty() ? "Form" : s; const int i = at_; which_->setItemText(i, qs(f().name)); name_->setText(qs(f().name)); });
}
void FormWindow::sideForItem(QVBoxLayout* v) {
    Maker m{v, [this] { touched(); }};
    const FormItem q = item();
    const int n = int(f().items.size());
    auto* top = new QHBoxLayout;
    top->setSpacing(0);
    top->addWidget(words(q.section ? tr("Section") : tr("Question"), "formHead"), 1);
    auto tool = [&](const char* name, const char* ic, const QString& tip, bool on, std::function<void()> fn) {
        auto* b = new QToolButton;
        b->setObjectName(name);
        b->setIcon(icon(ic));
        b->setToolTip(tip);
        b->setAccessibleName(tip);
        b->setEnabled(on);
        connect(b, &QToolButton::clicked, this, [this, fn] { QTimer::singleShot(0, this, fn); });
        top->addWidget(b);
    };
    tool("itemUp", "up", tr("Move up"), sel_ > 0, [this] { moveItem(sel_, sel_ - 1, false); });
    tool("itemDown", "down", tr("Move down"), sel_ + 1 < n, [this] { moveItem(sel_, sel_ + 2, false); });
    tool("itemRemove", "bin", q.section ? tr("Remove the section. Its questions stay") : tr("Take this question off the form. The column stays"), true, [this] { removeItem(sel_); });
    v->addLayout(top);

    const ColumnType t = q.section ? ColumnType() : formType(*wb_, sheet_, q.col);
    if (q.section) {
        m.text(tr("Title"), "setLabel", q.title, [this](const std::string& s) { item().title = s; });
        m.text(tr("Description"), "setHelp", q.help, [this](const std::string& s) { item().help = s; });
        QStringList names{tr("None")};
        std::vector<int> colors{-1};
        const char* const all[] = {"Blue", "Orange", "Green", "Purple", "Red", "Teal", "Pink", "Yellow", "Indigo", "Lime", "Brown", "Gray"};
        for (int k = 0; k < 12; ++k) { names << tr(all[k]); colors.push_back(kGroupColors[k]); }
        const auto have = std::find(colors.begin(), colors.end(), q.color);
        auto* b = m.pick(tr("Background color"), "setColor", names, have == colors.end() ? 0 : int(have - colors.begin()), [this, colors](int i) { item().color = colors[i]; });
        for (int k = 1; k < b->count(); ++k) b->setItemIcon(k, dot(colors[k], devicePixelRatioF()));
        m.pick(tr("Names of the questions"), "setSide", {tr("Above the answers"), tr("To the left of the answers")}, q.side, [this](int i) { item().side = i == 1; });
    } else {
        FormItem bare = q;
        bare.title.clear();
        const std::string column = questionTitle(*wb_, sheet_, bare);
        m.text(tr("Question"), "setLabel", q.title, [this](const std::string& s) { item().title = s; }, qs(column));
        m.text(tr("Help text"), "setHelp", q.help, [this](const std::string& s) { item().help = s; });
        auto* row = new QHBoxLayout;
        auto* col = words(tr("Column: %1 (%2)").arg(qs(column), kindTitle(t.kind)), "muted");
        row->addWidget(col, 1);
        auto* b = new QToolButton;
        b->setObjectName("setColumn");
        b->setText(tr("Change..."));
        b->setToolTip(tr("Change the column's title and type, in the sheet too"));
        connect(b, &QToolButton::clicked, this, [this, c = q.col] { editColumn(c, false); });
        row->addWidget(b);
        v->addLayout(row);
        m.tick(t.kind == Kind::Checkbox ? tr("Has to be checked") : tr("Required"), "setRequired", q.required, [this](bool y) { item().required = y; });

        m.head(tr("Look"));
        if (t.picks() || t.kind == Kind::Link) m.pick(tr("Show as"), "setList", {tr("Drop-down"), tr("List")}, q.list, [this](int i) { item().list = i == 1; });
        auto* beside = m.tick(tr("On the same line as the question before"), "setBeside", q.beside, [this](bool y) { item().beside = y; });
        beside->setEnabled(sel_ > 0 && !f().items[sel_ - 1].section);
        m.pick(tr("Width, next to others"), "setSize", {tr("Small"), tr("Medium"), tr("Large")}, q.size, [this](int i) { item().size = i; });

        m.head(tr("Answer"));
        auto* wrong = words({}, "formError");
        auto check = [this, wrong, col = q.col] {
            FormItem x = item();
            x.required = false;
            const auto p = problem(*wb_, sheet_, x, {x.start, {}});
            wrong->setText(p ? qs(*p) : QString());
            wrong->setVisible(bool(p));
        };
        if (t.kind == Kind::Checkbox) m.tick(tr("Checked from the start"), "setStart", answerValue(*wb_, sheet_, q.col, {q.start, {}}) == Value::boolean(true), [this](bool y) { item().start = y ? "TRUE" : ""; });
        else if (t.picks() || t.kind == Kind::Link) {
            v->addWidget(words(tr("Filled in from the start"), "muted"));
            auto* p = new PickBox(choices(q), q.start, tr("Nothing"));
            p->setObjectName("setStart");
            p->setAccessibleName(tr("Filled in from the start"));
            connect(p, &QAbstractButton::clicked, this, [this, p, check] {
                p->type = choices(item());
                auto* l = new SelectPopup(this, p->type, p->value(), {}, {}, true);
                l->chosen = [this, p = QPointer<PickBox>(p), check](const std::string& s) { if (!p || sel_ < 0) return; p->setValue(s); item().start = s; check(); touched(); };
                QPointer<PickBox> at = p;
                l->where = [this, at] { return at ? QRect(at->mapTo(this, QPoint()), at->size()) : QRect(); };
                connect(l, &CellPopup::moveOn, this, [l](int, int) { l->finish(); });
                l->openAt(l->where());
            });
            v->addWidget(p);
        } else m.text(tr("Filled in from the start"), "setStart", q.start, [this, check](const std::string& s) { item().start = s; check(); }, t.kind == Kind::Date ? tr("a date, or today") : QString());
        v->addWidget(wrong);
        check();
        m.tick(tr("People can't change it"), "setLocked", q.locked, [this](bool y) { item().locked = y; });
        if (t.picks() && !t.options.empty()) {
            const bool some = std::any_of(q.only.begin(), q.only.end(), [&](auto& o) { return t.option(o) >= 0; });
            auto* only = m.tick(tr("Only some of the options"), "setOnly", some, [](bool) {});
            auto* list = new QListWidget;
            list->setObjectName("setOptions");
            list->setAccessibleName(tr("Options that can be chosen"));
            for (auto& o : t.options) {
                auto* i = new QListWidgetItem(dot(o.color, devicePixelRatioF()), qs(o.name), list);
                i->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable | Qt::ItemIsSelectable);
                i->setCheckState(!some || std::any_of(q.only.begin(), q.only.end(), [&](auto& x) { return cells::lower(x) == cells::lower(o.name); }) ? Qt::Checked : Qt::Unchecked);
            }
            list->setFixedHeight(std::clamp(int(t.options.size()) * 31 + 6, 40, 190));
            list->setVisible(some);
            v->addWidget(list);
            auto take = [this, list, only, check] {
                item().only.clear();
                if (only->isChecked()) for (int k = 0; k < list->count(); ++k) if (list->item(k)->checkState() == Qt::Checked) item().only.push_back(ss(list->item(k)->text()));
                check();
                touched();
            };
            connect(only, &QCheckBox::toggled, list, [list, take](bool y) { list->setVisible(y); take(); });
            connect(list, &QListWidget::itemChanged, list, [take] { take(); });
        }
        if (t.kind == Kind::Link) {
            const QString other = qs(wb_->sheetName(t.target));
            m.tick(tr("Only rows that the other sheet's filter shows"), "setFiltered", q.filtered, [this](bool y) { item().filtered = y; });
            auto* add = m.tick(tr("People can add rows there, with that sheet's form"), "setAdding", q.adding, [this](bool y) { item().adding = y; });
            add->setEnabled(t.target != sheet_);
            add->setToolTip(other);
        }
        if (t.kind == Kind::Email || t.kind == Kind::Url || t.kind == Kind::Phone)
            m.tick(t.kind == Kind::Email ? tr("Has to look like an email address") : t.kind == Kind::Url ? tr("Has to look like a web address") : tr("Has to look like a phone number"), "setCheck", q.check, [this](bool y) { item().check = y; });
        const bool number = t.numeric() || (t.kind == Kind::Any && columnKind(*wb_, sheet_, q.col) == ColumnKind::Number), date = t.kind == Kind::Date;
        if (!t.picks() && t.kind != Kind::Checkbox && t.kind != Kind::Link) {
            auto* limits = words({}, "formError");
            auto look = [this, limits, t, number, date] {
                auto wrong = [&](const std::string& s) { return !trim(s).empty() && !(number || date ? t.read(s) : parseInput(s).value).isNumber(); };
                limits->setText(date ? tr("That limit isn't a date.") : tr("That limit isn't a number."));
                limits->setVisible(wrong(item().least) || wrong(item().most));
            };
            m.text(date ? tr("Earliest") : number ? tr("Smallest") : tr("Fewest characters"), "setLeast", q.least, [this, look](const std::string& s) { item().least = s; look(); }, tr("No limit"));
            m.text(date ? tr("Latest") : number ? tr("Largest") : tr("Most characters"), "setMost", q.most, [this, look](const std::string& s) { item().most = s; look(); }, tr("No limit"));
            v->addWidget(limits);
            look();
        }
    }
    m.head(tr("When it shows"));
    whenText_ = words({}, "muted");
    v->addWidget(whenText_);
    const auto before = columnsBefore(f(), sel_);
    auto* b = m.press(tr("Conditions..."), "setWhen", [] {});
    b->setEnabled(!before.empty());
    connect(b, &QPushButton::clicked, this, [this, b] {
        if (rules_->isVisible()) { rules_->shut(); return; }
        rules_->only = columnsBefore(f(), sel_);
        if (rules_->only.empty()) return;
        rules_->about = item().section ? tr("Show this section only when the answers above it match your conditions.") : tr("Show this question only when the answers above it match your conditions.");
        rules_->open(wb_, sheet_, ViewPanel::Filter, b, rules_->only.back());
    });
    showWhen();
}
void FormWindow::showWhen() {
    if (!whenText_ || sel_ < 0) return;
    const auto before = columnsBefore(f(), sel_);
    const auto cols = item().when.filterCols();
    QStringList l;
    bool late = false;
    for (int c : cols) {
        FormItem q;
        q.col = c;
        l << qs(questionTitle(*wb_, sheet_, q));
        late = late || std::find(before.begin(), before.end(), c) == before.end();
    }
    whenText_->setText(late ? tr("A condition uses a column that isn't asked about above this, so it is ignored: %1").arg(l.join(", "))
                       : !l.isEmpty() ? tr("Depends on: %1").arg(l.join(", "))
                       : before.empty() ? tr("Always. Put it below another question to make it depend on that answer.") : tr("Always"));
}
