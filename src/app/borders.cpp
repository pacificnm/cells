#include "borders.h"

#include <QColorDialog>
#include <QCoreApplication>
#include <QPushButton>
#include <QDialogButtonBox>
#include <QGridLayout>
#include <QGroupBox>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QToolButton>
#include <QVBoxLayout>
#include <cmath>
#include <map>

#include "theme.h"

using namespace cells;

// Pixels on, off, on, off... at 100%. Empty: no gaps.
static const std::vector<int>& dashes(LineKind k) {
    static const std::vector<int> none, hair{1, 1}, dots{2, 2}, dash{3, 1}, dashDot{9, 3, 3, 3}, dashDots{9, 3, 3, 3, 3, 3}, wide{9, 3}, slant{11, 1, 5, 1};
    switch (k) {
        case LineKind::Hair: return hair;
        case LineKind::Dotted: return dots;
        case LineKind::Dashed: return dash;
        case LineKind::DashDot: case LineKind::MediumDashDot: return dashDot;
        case LineKind::DashDotDot: case LineKind::MediumDashDotDot: return dashDots;
        case LineKind::MediumDashed: return wide;
        case LineKind::SlantDashDot: return slant;
        default: return none;
    }
}

namespace {
struct Strokes {
    std::map<std::pair<int, QRgb>, QList<QRect>> by;  // stronger lines go on top
    int scale;
    // One line from a to b, both included, at `pos` across it
    void add(const Line& l, QRgb c, bool flat, int a, int b, int pos, int width, qint64 phase) {
        if (b < a) return;
        auto& to = by[{l.rank(), c}];
        auto rect = [&](int s, int e, int at, int w) { to.push_back(flat ? QRect(s, at, e - s + 1, w) : QRect(at, s, w, e - s + 1)); };
        const auto& d = dashes(l.kind);
        if (d.empty()) { rect(a, b, pos, width); return; }
        int turn = 0;
        for (int n : d) turn += n * scale;
        const bool slant = l.kind == LineKind::SlantDashDot;
        for (int row = 0; row < (slant ? 2 : 1); ++row) {
            const int w = slant ? width / 2 : width, at = pos + row * w;
            qint64 m = (a + phase + (row ? scale : 0)) % turn;
            if (m < 0) m += turn;
            size_t k = 0;
            while (m >= d[k] * scale) { m -= d[k] * scale; k = (k + 1) % d.size(); }
            for (int s = a; s <= b;) {
                const int e = std::min<qint64>(b, s + d[k] * scale - m - 1);
                if (k % 2 == 0) rect(s, e, at, w);
                s = e + 1; m = 0; k = (k + 1) % d.size();
            }
        }
    }
};
// The pixels a line takes up around an edge. The edge itself is the pixel before the next cell.
struct Span { int lo = -1, hi = -1; };
Span span(int width, int scale) { const int w = std::max(1, width) * scale, lo = -1 - w / 2; return {lo, lo + w - 1}; }
}  // namespace

void drawLines(QPainter& p, const LineGrid& g) {
    const int nc = int(g.x.size()) - 1, nr = int(g.y.size()) - 1;
    if (nc < 1 || nr < 1) return;
    const int k = std::max(1, g.scale);
    auto cell = [&](int r, int c) -> const Borders* { return r < 0 || c < 0 || r >= nr || c >= nc ? nullptr : g.cells[size_t(r) * nc + c]; };
    static const Line nothing;
    auto side = [&](int r, int c, Side s) -> const Line& { const Borders* b = cell(r, c); return b ? b->side[s] : nothing; };
    // Every edge once, whichever of its two cells has the line
    std::vector<Line> h(size_t(nr + 1) * nc), v(size_t(nr) * (nc + 1));
    for (int j = 0; j <= nr; ++j) for (int c = 0; c < nc; ++c) h[size_t(j) * nc + c] = stronger(side(j - 1, c, Bottom), side(j, c, Top));
    for (int r = 0; r < nr; ++r) for (int i = 0; i <= nc; ++i) v[size_t(r) * (nc + 1) + i] = stronger(side(r, i - 1, Right), side(r, i, Left));
    auto H = [&](int j, int c) -> const Line& { return c < 0 || c >= nc ? nothing : h[size_t(j) * nc + c]; };
    auto V = [&](int r, int i) -> const Line& { return r < 0 || r >= nr ? nothing : v[size_t(r) * (nc + 1) + i]; };
    std::vector<int> x = g.x, y = g.y;
    // The first edges would be under the headers
    if (g.startsX) { int in = 0; for (int r = 0; r < nr; ++r) if (V(r, 0)) in = std::max(in, -span(V(r, 0).width(), k).lo); x[0] += in; }
    if (g.startsY) { int in = 0; for (int c = 0; c < nc; ++c) if (H(0, c)) in = std::max(in, -span(H(0, c).width(), k).lo); y[0] += in; }
    auto color = [&](const Line& l) { return l.color >= 0 ? QColor(QRgb(l.color)).rgb() : g.ink.rgb(); };
    auto widest = [&](const Line& a, const Line& b) { return span(std::max(a.width(), b.width()), k); };

    // Between the two lines of a double one is the cell's color, not the gridline
    auto paper = [&](int r, int c, int r2, int c2) {
        auto at = [&](int r, int c) { return r < 0 || c < 0 || r >= nr || c >= nc ? -1 : g.fills[size_t(r) * nc + c]; };
        const int a = at(r2, c2), b = a >= 0 ? a : at(r, c);
        return b >= 0 ? QColor(QRgb(b)) : g.paper;
    };
    for (int j = 0; j <= nr; ++j) for (int c = 0; c < nc; ++c) if (H(j, c).kind == LineKind::Double) p.fillRect(QRect(QPoint(x[c] - 1, y[j] + span(3, k).lo + k), QPoint(x[c + 1] - 1, y[j] + span(3, k).lo + 2 * k - 1)), paper(j - 1, c, j, c));
    for (int r = 0; r < nr; ++r) for (int i = 0; i <= nc; ++i) if (V(r, i).kind == LineKind::Double) p.fillRect(QRect(QPoint(x[i] + span(3, k).lo + k, y[r] - 1), QPoint(x[i] + span(3, k).lo + 2 * k - 1, y[r + 1] - 1)), paper(r, i - 1, r, i));

    Strokes s;
    s.scale = k;
    // Where one end of a line stops, at a corner. `before` and `after` are the lines across it on either side of this one,
    // `half` is 0 for a whole line, or -1 or 1 for the two halves of a double one.
    auto end = [&](int at, bool start, const Line& before, const Line& after, int half) {
        const Span w = span(3, k);
        if (half) {
            const Line &near = half < 0 ? before : after, &far = half < 0 ? after : before;
            if (near.kind == LineKind::Double) return start ? at + w.lo + 2 * k : at + w.lo + k - 1;  // opens into the crossing
            if (far.kind == LineKind::Double) return start ? at + w.lo : at + w.hi;                  // goes around the corner
        }
        // Other lines stop at the near half of a double one
        else if (before.kind == LineKind::Double || after.kind == LineKind::Double) return start ? at + w.hi : at + w.lo;
        const Span q = widest(before, after);
        return start ? at + q.lo : at + q.hi;
    };
    auto run = [&](const Line& l, bool flat, int from, int to, int pos, const Line& b0, const Line& a0, const Line& b1, const Line& a1) {
        const qint64 phase = flat ? g.phaseX : g.phaseY;
        const Span w = span(l.width(), k);
        if (l.kind == LineKind::Double) {
            for (int half : {-1, 1}) s.add(l, color(l), flat, end(from, true, b0, a0, half), end(to, false, b1, a1, half), pos + (half < 0 ? w.lo : w.lo + 2 * k), k, phase);
        } else s.add(l, color(l), flat, end(from, true, b0, a0, 0), end(to, false, b1, a1, 0), pos + w.lo, l.width() * k, phase);
    };
    for (int j = 0; j <= nr; ++j) for (int c = 0; c < nc; ++c) if (const Line& l = H(j, c)) run(l, true, x[c], x[c + 1], y[j], V(j - 1, c), V(j, c), V(j - 1, c + 1), V(j, c + 1));
    for (int r = 0; r < nr; ++r) for (int i = 0; i <= nc; ++i) if (const Line& l = V(r, i)) run(l, false, y[r], y[r + 1], x[i], H(r, i - 1), H(r, i), H(r + 1, i - 1), H(r + 1, i));

    for (int r = 0; r < nr; ++r) for (int c = 0; c < nc; ++c) {
        const Borders* b = cell(r, c);
        if (!b || !b->crossed()) continue;
        const QRect q(QPoint(x[c], y[r]), QPoint(x[c + 1] - 2, y[r + 1] - 2));
        if (q.width() < 2 || q.height() < 2) continue;
        p.save();
        p.setClipRect(q, Qt::IntersectClip);
        p.setRenderHint(QPainter::Antialiasing);
        const Line& l = b->diagonal;
        const bool two = l.kind == LineKind::Double;
        const double w = (two ? 1 : l.width()) * k;
        QPen pen(QColor(color(l)), w, Qt::SolidLine, Qt::FlatCap);
        if (const auto& d = dashes(l.kind); !d.empty()) { QList<qreal> on; for (int n : d) on << std::max(n * k / w, 0.1); pen.setDashPattern(on); }
        p.setPen(pen);
        const QRectF f = QRectF(q);
        for (int up = 0; up < 2; ++up) {
            if (!(up ? b->up : b->down)) continue;
            QLineF line(up ? f.bottomLeft() : f.topLeft(), up ? f.topRight() : f.bottomRight());
            if (!two) { p.drawLine(line); continue; }
            const QPointF off(-line.dy() / line.length() * 1.25 * k, line.dx() / line.length() * 1.25 * k);
            p.drawLine(line.translated(off));
            p.drawLine(line.translated(-off));
        }
        p.restore();
    }
    p.save();
    p.setPen(Qt::NoPen);
    p.setRenderHint(QPainter::Antialiasing, false);
    for (auto& [key, rects] : s.by) { p.setBrush(QColor(key.second)); p.drawRects(rects.constData(), int(rects.size())); }
    p.restore();
}

void drawSample(QPainter& p, const QRect& box, const Line& line, const QColor& ink) {
    LineGrid g;
    Borders b;
    b.side[Top] = line;
    g.x = {box.left() + 1, box.right() + 1};
    g.y = {box.center().y() + 1, box.bottom() + 40};
    g.cells = {&b};
    g.fills = {-1};
    g.ink = ink;
    g.paper = Qt::transparent;
    drawLines(p, g);
}

QPixmap borderPicture(const BorderChange& c, qreal dpr) {
    const Theme& th = Theme::current();
    QPixmap px(QSize(34, 24) * dpr);
    px.setDevicePixelRatio(dpr);
    px.fill(Qt::transparent);
    QPainter p(&px);
    LineGrid g;
    g.x = {3, 17, 31};
    g.y = {3, 12, 21};
    p.fillRect(QRect(2, 2, 29, 19), th.bg);
    QColor faint = th.mute;
    faint.setAlpha(70);
    p.setPen(faint);
    for (int x : g.x) p.drawLine(x - 1, 2, x - 1, 20);
    for (int y : g.y) p.drawLine(2, y - 1, 30, y - 1);
    std::array<Borders, 4> all;
    for (int r = 0; r < 2; ++r) for (int i = 0; i < 2; ++i) {
        auto& s = all[r * 2 + i].side;
        s[Top] = (r ? c.insideH : c.top).value_or(Line{}); s[Bottom] = (r ? c.bottom : c.insideH).value_or(Line{});
        s[Left] = (i ? c.insideV : c.left).value_or(Line{}); s[Right] = (i ? c.right : c.insideV).value_or(Line{});
        g.cells.push_back(&all[r * 2 + i]);
        g.fills.push_back(-1);
    }
    g.ink = th.ink; g.paper = th.bg;
    drawLines(p, g);
    return px;
}

QString lineTitle(LineKind k) {
    static const char* const t[kLineKinds] = {QT_TRANSLATE_NOOP("Lines", "None"), QT_TRANSLATE_NOOP("Lines", "Thin"), QT_TRANSLATE_NOOP("Lines", "Hairline"), QT_TRANSLATE_NOOP("Lines", "Dotted"), QT_TRANSLATE_NOOP("Lines", "Dashed"),
        QT_TRANSLATE_NOOP("Lines", "Dash, dot"), QT_TRANSLATE_NOOP("Lines", "Dash, dot, dot"), QT_TRANSLATE_NOOP("Lines", "Double"), QT_TRANSLATE_NOOP("Lines", "Medium"), QT_TRANSLATE_NOOP("Lines", "Medium dashed"),
        QT_TRANSLATE_NOOP("Lines", "Medium dash, dot"), QT_TRANSLATE_NOOP("Lines", "Medium dash, dot, dot"), QT_TRANSLATE_NOOP("Lines", "Slanted dash, dot"), QT_TRANSLATE_NOOP("Lines", "Thick")};
    return QCoreApplication::translate("Lines", t[int(k)]);
}

void PictureMenu::paintEvent(QPaintEvent* e) {
    QMenu::paintEvent(e);
    QPainter p(this);
    for (auto* a : actions()) {
        if (a->isSeparator() || a->icon().isNull()) continue;
        const QRect in = actionGeometry(a);
        const QSize most(34, 24), size = a->icon().actualSize(most);
        const QRect at(QPoint(in.left() + 10 + (most.width() - size.width()) / 2, in.center().y() + 1 - size.height() / 2), size);
        p.drawPixmap(at, a->icon().pixmap(size, devicePixelRatioF(), QIcon::Normal, a->isChecked() ? QIcon::On : QIcon::Off));
    }
}

LineButton::LineButton(LineKind kind, QWidget* parent) : QAbstractButton(parent), kind_(kind) {
    setCheckable(true);
    setFocusPolicy(Qt::TabFocus);
    setAccessibleName(lineTitle(kind));
    setToolTip(lineTitle(kind));
    setObjectName(QString("line-") + kLineNames[int(kind)]);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}
void LineButton::paintEvent(QPaintEvent*) {
    QPainter p(this);
    const Theme& th = Theme::current();
    p.setPen(isChecked() || hasFocus() ? QPen(th.acc, 1) : QPen(Qt::NoPen));
    p.setBrush(isChecked() || underMouse() ? QBrush(th.tint) : QBrush(Qt::NoBrush));
    p.setRenderHint(QPainter::Antialiasing);
    p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 4, 4);
    p.setRenderHint(QPainter::Antialiasing, false);
    if (kind_ == LineKind::None) { p.setPen(th.ink); p.drawText(rect(), Qt::AlignCenter, lineTitle(kind_)); }
    else drawSample(p, rect().adjusted(9, 0, -9, 0), {kind_, color_}, th.ink);
}

// ---- the preview ----

BorderPreview::BorderPreview(bool rows, bool cols, QWidget* parent) : QWidget(parent), rows_(rows), cols_(cols) {
    setMinimumSize(250, 150);
    setCursor(Qt::PointingHandCursor);
    setAccessibleName(tr("Preview. The buttons around it do the same as clicking its edges"));
}
QPoint BorderPreview::middle(int e) const {
    const QRect b = box();
    const int qx = b.left() + b.width() / 4, qy = b.top() + b.height() / 4;
    switch (e) {
        case ETop: return {qx, b.top()};
        case ERight: return {b.right(), qy};
        case EBottom: return {qx, b.bottom()};
        case ELeft: return {b.left(), qy};
        case EInsideH: return {qx, b.center().y()};
        case EInsideV: return {b.center().x(), qy};
        default: {
            const QPoint c(cols_ ? qx : b.center().x(), rows_ ? qy : b.center().y());
            return {c.x() - b.width() / (cols_ ? 8 : 4), c.y() + (e == EDown ? -1 : 1) * b.height() / (rows_ ? 8 : 4)};
        }
    }
}
int BorderPreview::edgeAt(const QPoint& p) const {
    const QRect b = box();
    int best = -1, near = 14;
    auto test = [&](int e, int d) { if (d < near) { near = d; best = e; } };
    const bool inX = p.x() > b.left() - 14 && p.x() < b.right() + 14, inY = p.y() > b.top() - 14 && p.y() < b.bottom() + 14;
    if (inX) { test(ETop, std::abs(p.y() - b.top())); test(EBottom, std::abs(p.y() - b.bottom())); if (rows_) test(EInsideH, std::abs(p.y() - b.center().y())); }
    if (inY) { test(ELeft, std::abs(p.x() - b.left())); test(ERight, std::abs(p.x() - b.right())); if (cols_) test(EInsideV, std::abs(p.x() - b.center().x())); }
    if (best >= 0 || !b.contains(p)) return best;
    const double w = b.width() / (cols_ ? 2.0 : 1.0), h = b.height() / (rows_ ? 2.0 : 1.0);
    const double fx = std::fmod(p.x() - b.left(), w) / w, fy = std::fmod(p.y() - b.top(), h) / h;
    return std::abs(fx - fy) < std::abs(fx - (1 - fy)) ? EDown : EUp;
}
void BorderPreview::mousePressEvent(QMouseEvent* e) {
    if (e->button() == Qt::LeftButton) if (const int k = edgeAt(e->pos()); k >= 0) emit clicked(k);
}
void BorderPreview::paintEvent(QPaintEvent*) {
    QPainter p(this);
    const Theme& th = Theme::current();
    p.setPen(th.line);
    p.setBrush(th.bg);
    p.drawRect(rect().adjusted(0, 0, -1, -1));
    const QRect b = box();
    const int nc = cols_ ? 2 : 1, nr = rows_ ? 2 : 1;
    LineGrid g;
    g.x = {b.left() + 1}; g.y = {b.top() + 1};
    if (cols_) g.x.push_back(b.center().x() + 1);
    if (rows_) g.y.push_back(b.center().y() + 1);
    g.x.push_back(b.right() + 1); g.y.push_back(b.bottom() + 1);
    // Corners, as marks for where the cells are
    p.setPen(th.mute);
    for (int i = 0; i <= nc; ++i) for (int j = 0; j <= nr; ++j) {
        const int x = g.x[i] - 1, y = g.y[j] - 1;
        if (i == 0 || i == nc) p.drawLine(x + (i ? 4 : -4), y, x + (i ? 10 : -10), y);
        if (j == 0 || j == nr) p.drawLine(x, y + (j ? 4 : -4), x, y + (j ? 10 : -10));
    }
    for (int r = 0; r < nr; ++r) for (int c = 0; c < nc; ++c) p.drawText(QRect(QPoint(g.x[c], g.y[r]), QPoint(g.x[c + 1] - 1, g.y[r + 1] - 1)), Qt::AlignCenter, tr("Text"));
    // Edges that differ from cell to cell are a gray band
    QColor gray = th.mute;
    gray.setAlpha(90);
    auto band = [&](int e, const QLine& l) { if (!edges[e]) { p.setPen(QPen(gray, 5, Qt::SolidLine, Qt::FlatCap)); p.drawLine(l); } };
    const int x0 = g.x.front() - 1, x1 = g.x.back() - 1, y0 = g.y.front() - 1, y1 = g.y.back() - 1;
    band(ETop, {x0, y0, x1, y0}); band(EBottom, {x0, y1, x1, y1}); band(ELeft, {x0, y0, x0, y1}); band(ERight, {x1, y0, x1, y1});
    if (rows_) band(EInsideH, {x0, g.y[1] - 1, x1, g.y[1] - 1});
    if (cols_) band(EInsideV, {g.x[1] - 1, y0, g.x[1] - 1, y1});
    auto line = [&](int e) { return edges[e].value_or(Line{}); };
    std::vector<Borders> all(size_t(nr) * nc);
    for (int r = 0; r < nr; ++r) for (int c = 0; c < nc; ++c) {
        Borders& q = all[size_t(r) * nc + c];
        q.side[Top] = line(r ? EInsideH : ETop); q.side[Bottom] = line(r + 1 < nr ? EInsideH : EBottom);
        q.side[Left] = line(c ? EInsideV : ELeft); q.side[Right] = line(c + 1 < nc ? EInsideV : ERight);
        q.down = bool(line(EDown)); q.up = bool(line(EUp));
        q.diagonal = q.down ? line(EDown) : line(EUp);
        p.save();
        p.setRenderHint(QPainter::Antialiasing);
        band(EDown, {g.x[c], g.y[r], g.x[c + 1] - 1, g.y[r + 1] - 1});
        band(EUp, {g.x[c], g.y[r + 1] - 1, g.x[c + 1] - 1, g.y[r]});
        p.restore();
    }
    for (auto& q : all) { g.cells.push_back(&q); g.fills.push_back(-1); }
    g.ink = th.ink; g.paper = th.bg;
    drawLines(p, g);
}

// ---- the window ----

BorderDialog::BorderDialog(QWidget* parent, const BorderChange& now, bool rows, bool cols, const Line& pen) : QDialog(parent), rows_(rows), cols_(cols), pen_(pen) {
    using P = BorderPreview;
    setObjectName("borderDialog");
    setWindowTitle(tr("Borders"));
    if (!pen_) pen_.kind = LineKind::Thin;
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(18, 16, 18, 14);
    v->setSpacing(12);
    auto* across = new QHBoxLayout;
    across->setSpacing(22);
    v->addLayout(across);
    auto head = [](const QString& t) { auto* l = new QLabel(t); l->setObjectName("muted"); return l; };

    auto* left = new QVBoxLayout;
    left->setSpacing(6);
    left->addWidget(head(tr("Line style")));
    auto* kinds = new QGridLayout;
    kinds->setSpacing(2);
    using K = LineKind;  // in the places Excel has them
    static constexpr K order[2][7] = {{K::None, K::Hair, K::Dotted, K::DashDotDot, K::DashDot, K::Dashed, K::Thin}, {K::MediumDashDotDot, K::SlantDashDot, K::MediumDashDot, K::MediumDashed, K::Medium, K::Thick, K::Double}};
    for (int c = 0; c < 2; ++c) for (int r = 0; r < 7; ++r) {
        auto* b = new LineButton(order[c][r]);
        connect(b, &QAbstractButton::clicked, this, [this, b] { pen_.kind = b->kind(); sync(); });
        kinds->addWidget(b, r, c);
        kinds_.push_back(b);
    }
    left->addLayout(kinds);
    left->addSpacing(8);
    left->addWidget(head(tr("Line color")));
    color_ = new QToolButton;
    color_->setObjectName("borderColor");
    color_->setAccessibleName(tr("Line color"));
    color_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    color_->setPopupMode(QToolButton::InstantPopup);
    color_->setIconSize({40, 16});
    color_->setStyleSheet(QString("QToolButton { border: 1px solid %1; padding: 5px 10px; } QToolButton::menu-indicator { image: none; }").arg(Theme::current().line.name()));
    auto* menu = new QMenu(color_);
    menu->addAction(tr("Automatic"), this, [this] { setColor(-1); });
    static const std::pair<const char*, int> colors[] = {{QT_TR_NOOP("Black"), 0x000000}, {QT_TR_NOOP("Gray"), 0x7A8590}, {QT_TR_NOOP("Light gray"), 0xB7BFC7}, {QT_TR_NOOP("White"), 0xFFFFFF}, {QT_TR_NOOP("Red"), 0xB3261E}, {QT_TR_NOOP("Orange"), 0xC05A00},
                                                         {QT_TR_NOOP("Green"), 0x1C6B3F}, {QT_TR_NOOP("Teal"), 0x0B6A80}, {QT_TR_NOOP("Blue"), 0x1F5FC4}, {QT_TR_NOOP("Purple"), 0x8A3FA8}};
    for (auto& [n, c] : colors) {
        QPixmap px(16, 16);
        px.fill(QColor(QRgb(c)));
        menu->addAction(QIcon(px), tr(n), this, [this, c = c] { setColor(c); })->setIconVisibleInMenu(true);
    }
    menu->addAction(tr("More colors..."), this, [this] { const QColor c = QColorDialog::getColor(pen_.color < 0 ? QColor(Qt::black) : QColor(QRgb(pen_.color)), this); if (c.isValid()) setColor(int(c.rgb() & 0xFFFFFF)); });
    color_->setMenu(menu);
    left->addWidget(color_, 0, Qt::AlignLeft);
    left->addStretch();
    across->addLayout(left);

    auto* right = new QVBoxLayout;
    right->setSpacing(6);
    right->addWidget(head(tr("Presets")));
    auto* presets = new QHBoxLayout;
    presets->setSpacing(6);
    auto preset = [&](const char* name, const char* ic, const QString& t, std::function<void()> fn) {
        auto* b = new QToolButton;
        b->setObjectName(name);
        b->setIcon(icon(ic));
        b->setIconSize({18, 18});
        b->setText(t);
        b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        connect(b, &QToolButton::clicked, this, [this, fn] { fn(); sync(); });
        presets->addWidget(b);
        return b;
    };
    preset("presetNone", "bnone", tr("None"), [this] { for (int e = 0; e < 8; ++e) if (has(e)) set(e, {}); });
    preset("presetOutline", "boutside", tr("Outline"), [this] { for (int e = 0; e < 4; ++e) set(e, pen_); });
    preset("presetInside", "binside", tr("Inside"), [this] { for (int e : {P::EInsideH, P::EInsideV}) if (has(e)) set(e, pen_); })->setEnabled(rows || cols);
    presets->addStretch();
    right->addLayout(presets);
    right->addSpacing(4);
    auto* mid = new QGridLayout;
    mid->setSpacing(4);
    preview_ = new BorderPreview(rows, cols);
    const std::optional<Line>* from[] = {&now.top, &now.right, &now.bottom, &now.left, &now.insideH, &now.insideV, &now.down, &now.up};
    for (int e = 0; e < 8; ++e) preview_->edges[e] = has(e) ? *from[e] : Line{};
    connect(preview_, &BorderPreview::clicked, this, &BorderDialog::toggle);
    auto side = [&](int e, const char* ic, const QString& t) {
        auto* b = new QToolButton;
        b->setObjectName(QString("edge%1").arg(e));
        b->setCheckable(true);
        b->setIcon(icon(ic));
        b->setIconSize({18, 18});
        b->setToolTip(t);
        b->setAccessibleName(t);
        b->setEnabled(has(e));
        connect(b, &QToolButton::clicked, this, [this, e] { toggle(e); });
        return sides_[e] = b;
    };
    auto* up = new QVBoxLayout;
    up->addWidget(side(P::ETop, "btop", tr("Top")), 0, Qt::AlignTop);
    up->addWidget(side(P::EInsideH, "bmidh", tr("Between rows")), 0, Qt::AlignVCenter);
    up->addWidget(side(P::EBottom, "bbottom", tr("Bottom")), 0, Qt::AlignBottom);
    auto* down = new QHBoxLayout;
    down->addWidget(side(P::EUp, "bup", tr("Diagonal up")));
    down->addStretch();
    down->addWidget(side(P::ELeft, "bleft", tr("Left")));
    down->addWidget(side(P::EInsideV, "bmidv", tr("Between columns")));
    down->addWidget(side(P::ERight, "bright", tr("Right")));
    down->addStretch();
    down->addWidget(side(P::EDown, "bdown", tr("Diagonal down")));
    mid->addLayout(up, 0, 0);
    mid->addWidget(preview_, 0, 1);
    mid->addLayout(down, 1, 1);
    right->addLayout(mid, 1);
    across->addLayout(right, 1);
    auto* note = head(tr("Choose a line style and color, then click a preset, the preview or the buttons around it."));
    note->setWordWrap(true);
    v->addWidget(note);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Ok)->setProperty("primary", true);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    v->addWidget(buttons);
    buttons->button(QDialogButtonBox::Ok)->setFocus();
    sync();
}
void BorderDialog::set(int e, const Line& l) {
    auto& now = preview_->edges;
    now[e] = l;
    touched_[e] = true;
    // A cell's two diagonals look the same
    const int other = e == BorderPreview::EDown ? BorderPreview::EUp : e == BorderPreview::EUp ? BorderPreview::EDown : -1;
    if (other >= 0 && l && now[other] && *now[other]) { now[other] = l; touched_[other] = true; }
}
void BorderDialog::toggle(int e) {
    if (!has(e)) return;
    const auto& now = preview_->edges[e];
    set(e, now && *now == pen_ ? Line{} : pen_);
    sync();
}
void BorderDialog::setColor(int c) {
    pen_.color = c;
    sync();
}
void BorderDialog::sync() {
    for (auto* b : kinds_) { b->setChecked(b->kind() == pen_.kind); b->setColor(pen_.color); }
    for (int e = 0; e < 8; ++e) sides_[e]->setChecked(preview_->edges[e] && *preview_->edges[e]);
    QPixmap px(QSize(40, 16) * devicePixelRatioF());
    px.setDevicePixelRatio(devicePixelRatioF());
    px.fill(pen_.color < 0 ? Theme::current().ink : QColor(QRgb(pen_.color)));
    color_->setIcon(px);
    color_->setText(pen_.color < 0 ? tr("Automatic") : QColor(QRgb(pen_.color)).name().toUpper());
    preview_->update();
}
BorderChange BorderDialog::change() const {
    BorderChange c;
    std::optional<Line>* to[] = {&c.top, &c.right, &c.bottom, &c.left, &c.insideH, &c.insideV, &c.down, &c.up};
    for (int e = 0; e < 8; ++e) if (touched_[e]) *to[e] = preview_->edges[e];
    return c;
}
