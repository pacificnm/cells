#include "parts.h"

#include <QAbstractButton>
#include <QBuffer>
#include <QDesktopServices>
#include <QFile>
#include <QHBoxLayout>
#include <QImageReader>
#include <QInputDialog>
#include <QPainter>
#include <QTextDocument>
#include <QToolButton>
#include <QUrl>

#include "richtext.h"
#include "theme.h"

using namespace cells;

QLabel* words(const QString& t, const char* name) {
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
Picture loadPicture(const QString& file, bool cover) {
    QFile d(file);
    QImage i;
    if (d.open(QIODevice::ReadOnly)) i = readPicture(&d);
    if (i.isNull()) return nullptr;
    const QSize most = cover ? QSize(1800, 1200) : QSize(400, 128);
    if (i.width() > most.width() || i.height() > most.height()) i = i.scaled(most, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    QByteArray b;
    QBuffer o(&b);
    o.open(QIODevice::WriteOnly);
    if (!(i.hasAlphaChannel() ? i.save(&o, "PNG") : i.save(&o, "JPG", 88)) || size_t(b.size()) > kMaxPicture) return nullptr;
    return std::make_shared<const std::string>(b.constData(), b.size());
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
