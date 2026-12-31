#include "richtext.h"

#include <QKeyEvent>
#include <QMimeData>
#include <QTextBlock>
#include <QTextDocumentFragment>
#include <QTextList>

#include "coltype.h"
#include "theme.h"

using namespace cells;

// Never fetches the pictures and styles that text from elsewhere points at.
namespace {
struct Quiet : QTextDocument { QVariant loadResource(int, const QUrl&) override { return QByteArray(); } };
}

static QTextCharFormat plainFormat(const QTextDocument* d) {
    QTextCharFormat f;
    f.setFont(d->defaultFont());
    return f;
}
static QTextCharFormat linkFormat(QTextCharFormat f, const QString& to) {
    f.setAnchor(true);
    f.setAnchorHref(to);
    f.setForeground(Theme::current().acc);
    return f;
}
static bool safe(const QString& link) { return !linkOf(Kind::Url, ss(link)).empty() || (link.startsWith("mailto:") && !linkOf(Kind::Email, ss(link)).empty()); }
static int headingSize(const QTextDocument* d) { return int(d->defaultFont().pixelSize() * 1.35 + 0.5); }

void fromRich(QTextDocument* d, const std::string& rich, bool flat) {
    d->clear();
    d->setIndentWidth(flat ? 18 : 22);
    QTextCursor c(d);
    const QTextCharFormat base = plainFormat(d);
    int bold = 0, italic = 0, under = 0, strike = 0;
    bool heading = false, first = true;
    QString href;
    QTextList* list = nullptr;
    auto style = QTextListFormat::ListDisc;
    auto format = [&] {
        QTextCharFormat f = base;
        if (bold || heading) f.setFontWeight(QFont::Bold);
        if (heading && !flat) f.setProperty(QTextFormat::FontPixelSize, headingSize(d));
        f.setFontItalic(italic > 0);
        f.setFontUnderline(under > 0);
        f.setFontStrikeOut(strike > 0);
        return href.isEmpty() ? f : linkFormat(f, href);
    };
    const QString t = qs(rich);
    for (qsizetype p = 0; p < t.size();) {
        const qsizetype a = t.indexOf('<', p) < 0 ? t.size() : t.indexOf('<', p);
        if (a > p) c.insertText(t.mid(p, a - p).replace("&lt;", "<").replace("&gt;", ">").replace("&quot;", "\"").replace("&amp;", "&"), format());
        if (a >= t.size()) break;
        const qsizetype e = t.indexOf('>', a) < 0 ? t.size() : t.indexOf('>', a);
        const QString tag = t.mid(a + 1, e - a - 1);
        p = e + 1;
        const bool end = tag.startsWith('/');
        const QString n = end ? tag.mid(1) : tag;
        const int by = end ? -1 : 1;
        if (n == "b") bold += by;
        else if (n == "i") italic += by;
        else if (n == "u") under += by;
        else if (n == "s") strike += by;
        else if (n == "br") c.insertText(QString(QChar::LineSeparator), format());
        else if (n == "a" && end) href.clear();
        else if (tag.startsWith("a href=\"") && tag.endsWith('"')) { const QString to = tag.mid(8, tag.size() - 9).replace("&quot;", "\"").replace("&amp;", "&"); if (safe(to)) href = to; }
        else if (n == "ul" || n == "ol") { list = nullptr; style = n == "ul" ? QTextListFormat::ListDisc : QTextListFormat::ListDecimal; }
        else if (!end && (n == "p" || n == "h2" || n == "li")) {
            heading = n == "h2";
            QTextBlockFormat b;
            if (heading) b.setHeadingLevel(2);
            if (first) c.setBlockFormat(b); else c.insertBlock(b, base);
            first = false;
            c.setBlockCharFormat(format());
            if (n != "li") list = nullptr;
            else if (list) list->add(c.block());
            else { QTextListFormat l; l.setStyle(style); l.setIndent(1); list = c.createList(l); }
        }
    }
}

static bool isHeading(const QTextBlock& b) { return b.blockFormat().headingLevel() > 0; }
static QString cleaned(QString t) { return t.replace(QChar::Nbsp, ' ').remove(QChar::ObjectReplacementCharacter); }
std::string toRich(const QTextDocument* d) {
    std::string o, open;
    bool any = false;
    for (QTextBlock b = d->begin(); b.isValid(); b = b.next()) {
        const QTextList* l = b.textList();
        const std::string want = !l ? "" : l->format().style() <= QTextListFormat::ListDecimal ? "ol" : "ul";  // Qt numbers the numbered kinds lower
        if (want != open) { if (!open.empty()) o += "</" + open + ">"; if (!want.empty()) o += "<" + want + ">"; open = want; }
        const bool h = !l && isHeading(b);
        const std::string tag = l ? "li" : h ? "h2" : "p";
        any = any || l || h;
        o += "<" + tag + ">";
        for (auto i = b.begin(); !i.atEnd(); ++i) {
            const QTextCharFormat f = i.fragment().charFormat();
            std::string x = richEscape(ss(cleaned(i.fragment().text()).replace(QChar::LineSeparator, '\n')));
            if (x.empty()) continue;
            const bool a = f.isAnchor() && safe(f.anchorHref());
            auto wrap = [&](bool on, const char* t) { if (on) { x = std::string("<") + t + ">" + x + "</" + t + ">"; any = true; } };
            wrap(f.fontStrikeOut(), "s");
            wrap(f.fontUnderline() && !a, "u");
            wrap(f.fontItalic(), "i");
            wrap(f.fontWeight() >= QFont::DemiBold && !h, "b");
            if (a) { x = "<a href=\"" + richEscape(ss(f.anchorHref())) + "\">" + x + "</a>"; any = true; }
            o += x;
        }
        o += "</" + tag + ">";
    }
    if (!open.empty()) o += "</" + open + ">";
    return any && !richToPlain(o).empty() ? o : std::string();
}
std::string plainOf(const QTextDocument* d) {
    QStringList l;
    for (QTextBlock b = d->begin(); b.isValid(); b = b.next()) l << cleaned(b.text()).replace(QChar::LineSeparator, '\n');
    return ss(l.join('\n'));
}

RichEdit::RichEdit(QWidget* parent) : QTextEdit(parent) {
    setObjectName("richEdit");
    setFrameShape(NoFrame);
    setTabChangesFocus(true);
}
bool RichEdit::has(What w) const {
    const QTextCharFormat f = currentCharFormat();
    const QTextList* l = textCursor().currentList();
    switch (w) {
        case Bold: return f.fontWeight() >= QFont::DemiBold && !isHeading(textCursor().block());
        case Italic: return f.fontItalic();
        case Underline: return f.fontUnderline() && !f.isAnchor();
        case Strike: return f.fontStrikeOut();
        case Heading: return isHeading(textCursor().block());
        case Bullets: return l && l->format().style() > QTextListFormat::ListDecimal;
        default: return l && l->format().style() == QTextListFormat::ListDecimal;
    }
}
void RichEdit::toggle(What w) {
    const bool on = !has(w);
    QTextCharFormat f;
    QTextCursor c = textCursor();
    if (w <= Strike) {
        if (w == Bold) f.setFontWeight(on ? QFont::Bold : QFont::Normal);
        if (w == Italic) f.setFontItalic(on);
        if (w == Underline) f.setFontUnderline(on);
        if (w == Strike) f.setFontStrikeOut(on);
        mergeCurrentCharFormat(f);
        return;
    }
    c.beginEditBlock();
    QTextBlock b = document()->findBlock(c.selectionStart());
    const int last = document()->findBlock(c.selectionEnd()).blockNumber();
    QTextList* list = nullptr;
    for (; b.isValid() && b.blockNumber() <= last; b = b.next()) {
        QTextCursor k(b);
        if (QTextList* l = b.textList()) l->remove(b);
        const bool h = w == Heading && on;
        const bool was = isHeading(b);
        QTextBlockFormat bf;
        if (h) bf.setHeadingLevel(2);
        k.setBlockFormat(bf);
        if (h != was) {
            k.select(QTextCursor::BlockUnderCursor);
            if (b.position() > 0 && k.selectionStart() < b.position()) { k.setPosition(b.position()); k.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor); }
            f.setFontWeight(h ? QFont::Bold : QFont::Normal);
            f.setProperty(QTextFormat::FontPixelSize, h ? headingSize(document()) : document()->defaultFont().pixelSize());
            k.mergeCharFormat(f);
            k.mergeBlockCharFormat(f);
        }
        if (w == Heading || !on) continue;
        if (list) list->add(b);
        else { QTextListFormat l; l.setStyle(w == Bullets ? QTextListFormat::ListDisc : QTextListFormat::ListDecimal); l.setIndent(1); list = QTextCursor(b).createList(l); }
    }
    c.endEditBlock();
    if (w == Heading && textCursor().block().length() == 1) mergeCurrentCharFormat(f);
}
QString RichEdit::link() const { return textCursor().charFormat().anchorHref(); }
void RichEdit::setLink(const QString& to) {
    QTextCursor c = textCursor();
    if (!c.hasSelection() && c.charFormat().isAnchor()) {  // the whole link that the cursor is in
        const QString at = c.charFormat().anchorHref();
        const QTextBlock b = c.block();
        for (auto i = b.begin(); !i.atEnd(); ++i) {
            const auto f = i.fragment();
            if (f.charFormat().anchorHref() == at && c.position() > f.position() && c.position() <= f.position() + f.length()) { c.setPosition(f.position()); c.setPosition(f.position() + f.length(), QTextCursor::KeepAnchor); break; }
        }
    }
    QTextCharFormat plain = plainFormat(document());
    if (to.isEmpty()) {
        QTextCharFormat f;
        f.setAnchor(false);
        f.setAnchorHref({});
        f.setForeground(Theme::current().ink);
        c.mergeCharFormat(f);
        return;
    }
    const std::string full = to.startsWith("mailto:") ? ss(to) : !linkOf(Kind::Url, ss(to)).empty() ? linkOf(Kind::Url, ss(to)) : linkOf(Kind::Email, ss(to));
    if (full.empty()) return;
    if (c.hasSelection()) c.mergeCharFormat(linkFormat({}, qs(full)));
    else c.insertText(to, linkFormat(plain, qs(full)));
    c.clearSelection();
    setTextCursor(c);
    setCurrentCharFormat(plain);  // what is typed next isn't part of the link
}
static int toolFor(const QKeyEvent* e) {
    if (!(e->modifiers() & Qt::ControlModifier) || e->modifiers() & Qt::AltModifier) return -1;
    const bool shift = e->modifiers() & Qt::ShiftModifier;
    if (!shift && e->key() == Qt::Key_B) return RichEdit::Bold;
    if (!shift && e->key() == Qt::Key_I) return RichEdit::Italic;
    if (!shift && e->key() == Qt::Key_U) return RichEdit::Underline;
    if (shift && e->key() == Qt::Key_X) return RichEdit::Strike;
    return -1;
}
bool RichEdit::event(QEvent* e) {
    if (e->type() == QEvent::ShortcutOverride) {  // these keys belong to the text, not to the cell underneath
        auto* k = static_cast<QKeyEvent*>(e);
        if (toolFor(k) >= 0 || k->key() == Qt::Key_Escape || ((k->modifiers() & Qt::ControlModifier) && (k->key() == Qt::Key_K || k->key() == Qt::Key_Y || k->key() == Qt::Key_D || k->key() == Qt::Key_R))) { e->accept(); return true; }
    }
    return QTextEdit::event(e);
}
void RichEdit::keyPressEvent(QKeyEvent* e) {
    const bool ctrl = e->modifiers() & Qt::ControlModifier, enter = e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter;
    if (e->key() == Qt::Key_Escape || (ctrl && enter)) { emit done(); return; }
    if (const int t = toolFor(e); t >= 0) { toggle(What(t)); emit cursorPositionChanged(); return; }
    if (ctrl && e->key() == Qt::Key_K) { emit linkWanted(); return; }
    if (ctrl && e->key() == Qt::Key_Y) { redo(); return; }
    QTextCursor c = textCursor();
    const bool start = !c.hasSelection() && c.atBlockStart();
    if (c.currentList() && start && (e->key() == Qt::Key_Backspace || (enter && c.block().length() == 1))) { toggle(has(Bullets) ? Bullets : Numbers); return; }  // out of the list
    if (enter && isHeading(c.block()) && !c.hasSelection() && c.atBlockEnd()) {  // normal text goes on after a heading
        c.insertBlock(QTextBlockFormat(), plainFormat(document()));
        setTextCursor(c);
        return;
    }
    if (e->key() == Qt::Key_Space && start == false && !c.hasSelection() && !c.currentList()) {  // "- " and "1. " start a list
        const QString t = c.block().text().left(c.positionInBlock());
        if (t == "-" || t == "*" || t == "1.") {
            c.beginEditBlock();
            c.movePosition(QTextCursor::StartOfBlock, QTextCursor::KeepAnchor);
            c.removeSelectedText();
            c.endEditBlock();
            setTextCursor(c);
            toggle(t == "1." ? Numbers : Bullets);
            return;
        }
    }
    QTextEdit::keyPressEvent(e);
}
bool RichEdit::canInsertFromMimeData(const QMimeData* m) const { return m->hasHtml() || m->hasText(); }
void RichEdit::insertFromMimeData(const QMimeData* m) {
    if (!m->hasHtml()) { textCursor().insertText(m->text(), currentCharFormat()); return; }
    // Text from elsewhere keeps only the formatting that a cell can hold
    Quiet from, clean;
    from.setHtml(m->html());
    clean.setDefaultFont(document()->defaultFont());
    const std::string rich = toRich(&from);
    if (rich.empty()) { textCursor().insertText(qs(plainOf(&from)), currentCharFormat()); return; }
    fromRich(&clean, rich);
    textCursor().insertFragment(QTextDocumentFragment(&clean));
    ensureCursorVisible();
}
QMimeData* RichEdit::createMimeDataFromSelection() const {
    auto* m = QTextEdit::createMimeDataFromSelection();
    m->setText(textCursor().selectedText().replace(QChar::ParagraphSeparator, '\n').replace(QChar::LineSeparator, '\n'));
    return m;
}
