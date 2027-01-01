#include "parts.h"

#include <QAbstractButton>
#include <QBuffer>
#include <QDesktopServices>
#include <QFile>
#include <QHBoxLayout>
#include <QImageReader>
#include <QInputDialog>
#include <QLocale>
#include <QMenu>
#include <QPainter>
#include <QTextDocument>
#include <QToolButton>
#include <QUrl>
#include <algorithm>

#include "interface.h"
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

QColor sectionBack(int color) {
    const Theme& th = Theme::current();
    const QColor c{QRgb(color)};
    const double a = th.dark ? 0.2 : 0.09;
    auto mix = [a](int x, int y) { return int(x * a + y * (1 - a) + 0.5); };
    return QColor(mix(c.red(), th.bg.red()), mix(c.green(), th.bg.green()), mix(c.blue(), th.bg.blue()));
}
QWidget* sectionBox(int color, QVBoxLayout** in) {
    auto* b = new QFrame;
    b->setObjectName("faceSection");
    b->setStyleSheet(QString("#faceSection { background: %1; border: 0; border-radius: 8px; }").arg(sectionBack(color).name()));
    *in = new QVBoxLayout(b);
    (*in)->setContentsMargins(16, 12, 16, 14);
    return b;
}
QComboBox* Maker::back(const char* name, int now, std::function<void(int)> set) {
    QStringList names{QObject::tr("None")};
    std::vector<int> colors{-1};
    const char* const all[] = {"Blue", "Orange", "Green", "Purple", "Red", "Teal", "Pink", "Yellow", "Indigo", "Lime", "Brown", "Gray"};
    for (int k = 0; k < 12; ++k) { names << QObject::tr(all[k]); colors.push_back(cells::kGroupColors[k]); }
    const auto have = std::find(colors.begin(), colors.end(), now);
    auto* b = pick(QObject::tr("Background color"), name, names, have == colors.end() ? 0 : int(have - colors.begin()), [colors, set](int i) { set(colors[i]); });
    for (int k = 1; k < b->count(); ++k) b->setItemIcon(k, dot(colors[k], b->devicePixelRatioF()));
    return b;
}
void showRowsMenu(QWidget* parent, const Workbook& wb, int sheet, const QString& about, const std::vector<int>& rows, const QPoint& at, const std::function<void(int, int)>& go) {
    auto* m = new QMenu(parent);
    m->setObjectName("chartRows");
    m->setAttribute(Qt::WA_DeleteOnClose);
    auto cut = [parent](const QString& t) { return parent->fontMetrics().elidedText(QString(t).replace('\n', ' '), Qt::ElideRight, 340).replace('&', "&&"); };
    m->addAction(cut(about))->setEnabled(false);
    m->addAction(rows.size() == 1 ? QObject::tr("1 row. Choose it to see it in the sheet") : QObject::tr("%1 rows. Choose one to see it in the sheet").arg(QLocale(QLocale::English).toString(int(rows.size()))))->setEnabled(false);
    m->addSeparator();
    for (size_t i = 0; i < rows.size() && i < 20; ++i) {
        const std::string n = rowName(wb, sheet, rows[i]);
        QObject::connect(m->addAction(n.empty() ? QObject::tr("Row %1").arg(rows[i] + 1) : cut(qs(n))), &QAction::triggered, parent, [go, sheet, r = rows[i]] { go(sheet, r); });
    }
    if (rows.size() > 20) m->addAction(QObject::tr("And %1 more").arg(QLocale(QLocale::English).toString(int(rows.size()) - 20)))->setEnabled(false);
    m->popup(at);
}
