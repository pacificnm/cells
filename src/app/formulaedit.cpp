#include "formulaedit.h"

#include <QKeyEvent>
#include <QLabel>
#include <QMimeData>
#include <QRegularExpression>
#include <QSyntaxHighlighter>
#include <QTextBlock>

#include "eval.h"
#include "theme.h"

std::vector<RefColor> colorRefs(const QString& t) {
    std::vector<RefColor> out;
    if (!t.startsWith('=')) return out;
    const std::string s = ss(t);
    int next = 0;
    for (auto& r : cells::findRefs(s)) {
        RefColor c{int(QString::fromUtf8(s.data(), int(r.start)).size()), int(QString::fromUtf8(s.data() + r.start, int(r.length)).size()), qs(r.sheet), r.range, -1};
        for (auto& o : out) if (o.range == c.range && o.sheet.compare(c.sheet, Qt::CaseInsensitive) == 0) c.color = o.color;
        if (c.color < 0) c.color = next++;
        out.push_back(c);
    }
    return out;
}

class RefHighlighter : public QSyntaxHighlighter {
public:
    using QSyntaxHighlighter::QSyntaxHighlighter;
    void highlightBlock(const QString& text) override {
        const int base = currentBlock().position();
        for (auto& r : colorRefs(document()->toPlainText())) {
            const int a = std::max(r.start - base, 0), b = std::min(r.start + r.length - base, int(text.size()));
            if (b > a) setFormat(a, b - a, Theme::ref(r.color));
        }
    }
};

FormulaEdit::FormulaEdit(QWidget* parent) : QPlainTextEdit(parent), hl_(new RefHighlighter(document())) {
    setFrameShape(QFrame::NoFrame);
    setLineWrapMode(NoWrap);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setTabChangesFocus(false);
    setContextMenuPolicy(Qt::DefaultContextMenu);
    document()->setDocumentMargin(3);
    connect(this, &QPlainTextEdit::textChanged, this, [this] {
        if (quiet_) return;
        emit edited();
        updateHelp();
    });
    connect(this, &QPlainTextEdit::cursorPositionChanged, this, [this] { if (!quiet_ && hasFocus()) updateHelp(); });
}

void FormulaEdit::setText(const QString& t) {
    if (t == toPlainText()) return;
    quiet_ = true;
    setPlainText(t);
    moveCursor(QTextCursor::End);
    quiet_ = false;
    refLength_ = 0;
}

bool FormulaEdit::wantsRef() const {
    if (!isFormula()) return false;
    if (refLength_ > 0) return true;
    const QString left = text().left(textCursor().selectionStart());
    if (left.count('"') % 2) return false;
    const QString t = left.trimmed();
    return !t.isEmpty() && QStringLiteral("=(,+-*/^&<>:").contains(t.back());
}
void FormulaEdit::putRef(const QString& ref) {
    QTextCursor c = textCursor();
    if (refLength_ > 0) {
        c.setPosition(refStart_);
        c.setPosition(refStart_ + refLength_, QTextCursor::KeepAnchor);
    }
    const int start = c.selectionStart();
    c.insertText(ref);
    setTextCursor(c);
    refStart_ = start;
    refLength_ = int(ref.size());
}

void FormulaEdit::insertFromMimeData(const QMimeData* m) {
    refLength_ = 0;
    QString t = m->text();
    while (t.endsWith('\n') || t.endsWith('\r')) t.chop(1);
    insertPlainText(t);
}
void FormulaEdit::focusOutEvent(QFocusEvent* e) {
    hideHelp();
    QPlainTextEdit::focusOutEvent(e);
}

void FormulaEdit::keyPressEvent(QKeyEvent* e) {
    const bool open = list_ && list_->isVisible();
    if (open && (e->key() == Qt::Key_Down || e->key() == Qt::Key_Up)) {
        const int n = list_->count();
        list_->setCurrentRow((list_->currentRow() + (e->key() == Qt::Key_Down ? 1 : n - 1)) % n);
        return;
    }
    switch (e->key()) {
        case Qt::Key_Escape:
            if (open) { list_->hide(); return; }
            emit canceled();
            return;
        case Qt::Key_Tab:
            if (open) { complete(); return; }
            emit accepted(0, 1);
            return;
        case Qt::Key_Backtab: emit accepted(0, -1); return;
        case Qt::Key_Return:
        case Qt::Key_Enter:
            if (e->modifiers() & Qt::AltModifier) { insertPlainText("\n"); return; }
            emit accepted(e->modifiers() & Qt::ShiftModifier ? -1 : 1, 0);
            return;
        case Qt::Key_Up: case Qt::Key_Down: case Qt::Key_Left: case Qt::Key_Right:
            if (typing && !isFormula() && e->modifiers() == Qt::NoModifier) {
                const int k = e->key();
                emit accepted(k == Qt::Key_Up ? -1 : k == Qt::Key_Down ? 1 : 0, k == Qt::Key_Left ? -1 : k == Qt::Key_Right ? 1 : 0);
                return;
            }
            break;
        default: break;
    }
    refLength_ = 0;
    QPlainTextEdit::keyPressEvent(e);
}

static QString wordBefore(const QString& left) {
    static const QRegularExpression re("[A-Za-z_][A-Za-z0-9_.]*$");
    return re.match(left).captured();
}

void FormulaEdit::hideHelp() {
    if (list_) list_->hide();
    if (hint_) hint_->hide();
}

void FormulaEdit::updateHelp() {
    if (!hasFocus() || !isFormula()) { hideHelp(); return; }
    if (!list_) {
        list_ = new QListWidget(window());
        list_->setObjectName("suggest");
        list_->setFocusPolicy(Qt::NoFocus);
        list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        connect(list_, &QListWidget::itemClicked, this, [this] { complete(); });
        hint_ = new QLabel(window());
        hint_->setObjectName("suggest");
        hint_->setMargin(6);
    }
    const QString left = text().left(textCursor().position());
    list_->clear();
    hint_->hide();
    if (left.count('"') % 2) { list_->hide(); return; }
    const QString w = wordBefore(left).toUpper();
    const bool afterSheet = left.size() > w.size() && left[left.size() - w.size() - 1] == '$';
    if (!w.isEmpty() && !afterSheet && !cells::looksLikeCell(ss(w))) {
        auto add = [&](const QString& n, const QString& help) {
            if (!n.startsWith(w) || n == w || list_->count() >= 40) return;
            auto* i = new QListWidgetItem(n + "   " + help, list_);
            i->setData(Qt::UserRole, n);
        };
        if (engine_) for (auto& f : engine_->functions()) add(qs(f.name), qs(f.description));
        for (auto& f : cells::builtinFunctions()) add(f.name, f.help);
    }
    const QPoint at = viewport()->mapTo(window(), QPoint(std::min(cursorRect().left(), viewport()->width() - 20), viewport()->height() + 4));
    auto place = [&](QWidget* p, QSize s) {
        const int x = std::clamp(at.x(), 4, std::max(4, window()->width() - s.width() - 4));
        const int y = at.y() + s.height() > window()->height() ? at.y() - viewport()->height() - s.height() - 8 : at.y();
        p->setGeometry(QRect(QPoint(x, std::max(0, y)), s));
        p->raise();
        p->show();
    };
    if (list_->count()) {
        list_->setCurrentRow(0);
        place(list_, QSize(430, std::min(list_->count(), 7) * list_->sizeHintForRow(0) + 8));
        return;
    }
    list_->hide();
    // Inside a function's brackets: say what it takes.
    int depth = 0;
    for (int i = int(left.size()) - 1; i > 0; --i) {
        if (left[i] == ')') ++depth;
        else if (left[i] == '(' && depth-- == 0) {
            const QString fn = wordBefore(left.left(i)).toUpper();
            QString args, help;
            if (auto* b = cells::findBuiltin(ss(fn))) { args = b->args; help = b->help; }
            else if (auto* c = engine_ ? engine_->find(ss(fn)) : nullptr) {
                QStringList l;
                for (auto& p : c->params) l << (p.hasDefault ? "[" + qs(p.name) + "]" : qs(p.name));
                args = l.join(", ");
                help = qs(c->description);
            } else return;
            hint_->setTextFormat(Qt::PlainText);
            hint_->setText(fn + "(" + args + ")\n" + help);
            place(hint_, hint_->sizeHint());
            return;
        }
    }
}

void FormulaEdit::complete() {
    auto* i = list_->currentItem();
    if (!i) return;
    const QString n = i->data(Qt::UserRole).toString();
    QTextCursor c = textCursor();
    const int w = int(wordBefore(text().left(c.position())).size());
    c.setPosition(c.position() - w, QTextCursor::KeepAnchor);
    const bool hasBracket = text().mid(textCursor().position()).startsWith('(');
    list_->hide();
    setFocus();
    c.insertText(hasBracket ? n : n + "(");
    setTextCursor(c);
}
