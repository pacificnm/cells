#include "reportchart.h"

#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QDialog>
#include <QFileDialog>
#include <QHeaderView>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QScrollBar>
#include <QTableWidget>
#include <QToolTip>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <numbers>

#include "chartview.h"
#include "format.h"
#include "profiledialog.h"
#include "theme.h"

using namespace cells;

QString markTitle(MarkKind k) {
    switch (k) {
        case MarkKind::Auto: return QObject::tr("Automatic");
        case MarkKind::Bar: return QObject::tr("Bar");
        case MarkKind::Line: return QObject::tr("Line");
        case MarkKind::Area: return QObject::tr("Area");
        case MarkKind::Square: return QObject::tr("Square");
        case MarkKind::Circle: return QObject::tr("Circle");
        case MarkKind::Text: return QObject::tr("Text");
        default: return QObject::tr("Pie");
    }
}
QString markIcon(MarkKind k) {
    static const char* const n[kMarkKinds] = {"markauto", "chartcolumn", "chartline", "chartarea", "marksquare", "markcircle", "ktext", "chartpie"};
    return n[int(k)];
}
static QFont bold(QFont f) { f.setWeight(QFont::DemiBold); return f; }
static QFont smaller(QFont f) { if (f.pointSizeF() > 0) f.setPointSizeF(f.pointSizeF() * 0.92); else f.setPixelSize(int(f.pixelSize() * 0.92)); return f; }
static QColor faint(QColor c, double a) { c.setAlphaF(float(a)); return c; }
static QColor mixed(const QColor& a, const QColor& b, double part) {  // part: of b
    return QColor::fromRgbF(float(a.redF() + (b.redF() - a.redF()) * part), float(a.greenF() + (b.greenF() - a.greenF()) * part), float(a.blueF() + (b.blueF() - a.blueF()) * part));
}
static double light(const QColor& c) {
    auto f = [](double v) { return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); };
    return 0.2126 * f(c.redF()) + 0.7152 * f(c.greenF()) + 0.0722 * f(c.blueF());
}
static QColor inkOn(const QColor& c) { return light(c) > 0.3 ? QColor("#14191f") : QColor("#ffffff"); }
static std::string shorter(double v, std::string f) {  // cents only matter for small amounts
    if (std::abs(v) < 100 || f.find('%') != f.npos) return f;
    for (size_t p; (p = f.find(".0")) != f.npos;) { size_t e = p + 1; while (e < f.size() && f[e] == '0') ++e; f.erase(p, e - p); }
    return f;
}

ReportChart::ReportChart(QWidget* parent) : QAbstractScrollArea(parent) {
    setObjectName("reportChart");
    setFrameShape(QFrame::NoFrame);
    setFocusPolicy(Qt::StrongFocus);
    viewport()->setMouseTracking(true);
    viewport()->setAutoFillBackground(false);
    for (auto* b : {horizontalScrollBar(), verticalScrollBar()}) b->setSingleStep(24);
}
void ReportChart::setReport(const Workbook& wb, const Report& r, ReportData d, const std::string& title, const std::string& text) {
    report_ = r;
    data_ = std::move(d);
    title_ = qs(title.empty() ? reportTitle(wb, r) : title).replace('\n', ' ');
    text_ = qs(text.empty() ? r.about : text).replace('\n', ' ');
    over_ = -1;
    in_.clear();
    for (int i = 0; i < int(data_.marks.size()); ++i) in_[{data_.marks[i].down, data_.marks[i].across}].push_back(i);
    pack();
    setAccessibleName(tr("%1, %2").arg(title_, markTitle(data_.mark)));
    QStringList l;
    for (size_t i = 0; i < std::min<size_t>(20, data_.marks.size()); ++i) { QStringList m; for (auto& [n, v] : data_.about(data_.marks[i])) m << qs(n) + " " + qs(v); l << m.join(", "); }
    setAccessibleDescription(data_.problem.empty() ? l.join("; ") : qs(data_.problem));
    fit();
    viewport()->update();
}
QString ReportChart::shown(double v, const std::string& f) const {
    if (std::isnan(v)) return "\u2013";
    if (!f.empty() && f != "General") return qs(formatValue(Value::number(v), f));
    v = std::abs(v) < 0.01 ? v : std::round(v * 100) / 100;
    return qs(formatValue(Value::number(v), std::abs(v) < 1000 ? "" : v == std::round(v) ? "#,##0" : "#,##0.00"));
}
QString ReportChart::words(const ReportMark& m) const { QStringList l; for (auto& x : m.label) l << qs(x); return l.join('\n'); }
bool ReportChart::additive() const { const auto& l = flat() ? data_.xs : data_.ys; return std::all_of(l.begin(), l.end(), [](auto& a) { return a.adds; }); }
bool ReportChart::piled() const { return report_.stack != Stack::Beside && additive() && (data_.mark == MarkKind::Bar || data_.mark == MarkKind::Area); }
int ReportChart::beside() const {
    if (data_.mark != MarkKind::Bar || piled()) return 1;
    size_t n = 1;
    for (auto& [k, l] : in_) n = std::max(n, l.size());
    return int(n);
}
QColor ReportChart::colorOf(const ReportMark& m) const {
    const Theme& th = Theme::current();
    if (m.color >= 0) return seriesColor(data_.colors[m.color].slot, data_.colors[m.color].rgb);
    if (!data_.shaded) return seriesColor(report_.tone);
    if (std::isnan(m.shade)) return seriesColor(-1);
    const double lo = data_.shadeLow, hi = data_.shadeHigh;
    const QColor full = seriesColor(report_.tone), deep = mixed(full, th.dark ? QColor("#ffffff") : QColor("#000000"), th.dark ? 0.12 : 0.28);
    if (lo < 0 && hi > 0) {  // under and above zero are two colors
        const double most = std::max(-lo, hi), t = std::abs(m.shade) / most;
        return mixed(th.dark ? QColor("#4a545e") : QColor("#dfe4e8"), m.shade < 0 ? seriesColor(1) : deep, 0.12 + 0.88 * t);
    }
    return mixed(mixed(th.bar, full, 0.2), deep, hi > lo ? (m.shade - lo) / (hi - lo) : 1);
}

// ---- bubbles: the largest in the middle, the others as near to it as they fit ----

static constexpr size_t kBubbles = 400;
void ReportChart::pack() {
    packed_.clear();
    spread_.clear();
    if (data_.mark != MarkKind::Circle || !data_.xs.empty() || !data_.ys.empty() || !data_.sized) return;
    const double most = std::max(std::abs(data_.sizeLow), std::abs(data_.sizeHigh));
    if (!(most > 0)) return;
    for (auto& [k, l] : in_) {
        if (l.size() < 2) continue;
        std::vector<int> order;
        for (int i : l) if (data_.marks[i].size > 0) order.push_back(i);
        std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return data_.marks[a].size > data_.marks[b].size; });
        if (order.size() > kBubbles) order.resize(kBubbles);
        struct C { double x, y, r; };
        std::vector<C> put;
        QRectF all;
        for (int i : order) {
            const double r = std::max(0.02, std::sqrt(data_.marks[i].size / most));
            C c{0, 0, r};
            for (double a = 0;; a += std::min(0.5, r * 0.5 / std::max(0.2, a * 0.05))) {
                c.x = std::cos(a) * a * 0.05; c.y = std::sin(a) * a * 0.05;
                if (std::none_of(put.begin(), put.end(), [&](const C& o) { const double g = o.r + r + 0.03; return (o.x - c.x) * (o.x - c.x) + (o.y - c.y) * (o.y - c.y) < g * g; })) break;
            }
            put.push_back(c);
            packed_[i] = {c.x, c.y};
            all |= QRectF(c.x - r, c.y - r, 2 * r, 2 * r);
        }
        spread_[k] = all;
    }
}

// ---- where everything goes ----

static constexpr double kGap = 6, kSide = 12, kTopSpace = 9;
// Room at the far end of an axis: more when there is another one above it, for its first number
double ReportChart::padUp(double room) const { return data_.down.size() * std::max<size_t>(1, data_.ys.size()) > 1 && tall() ? std::min(fontMetrics().height() * 0.9, room * 0.2) : std::min(8.0, room * 0.1); }
double ReportChart::padSide(double room) const { return data_.across.size() * std::max<size_t>(1, data_.xs.size()) > 1 ? std::min(fontMetrics().height() * 2.4, room * 0.2) : std::min(10.0, room * 0.06); }
std::vector<ReportChart::Axis> ReportChart::axes(bool across, double length) const {
    std::vector<Axis> out;
    const auto& l = across ? data_.xs : data_.ys;
    const bool solid = data_.mark == MarkKind::Bar || data_.mark == MarkKind::Area, pile = piled();
    for (size_t i = 0; i < l.size(); ++i) {
        double lo = INFINITY, hi = -INFINITY;
        bool whole = l[i].format.find('%') == std::string::npos;
        auto value = [&](const ReportMark& m) { return across ? m.x[i] : m.y[i]; };
        if (share()) { for (auto& m : data_.marks) { if (value(m) < 0) lo = -1; if (value(m) > 0) hi = 1; } lo = std::min(lo, 0.0); hi = std::max(hi, 0.0); whole = false; }
        else if (pile) for (auto& [k, in] : in_) { double up = 0, down = 0; for (int m : in) if (const double v = value(data_.marks[m]); !std::isnan(v)) { (v < 0 ? down : up) += v; whole = whole && v == std::floor(v); } lo = std::min(lo, down); hi = std::max(hi, up); }
        else for (auto& m : data_.marks) if (const double v = value(m); !std::isnan(v)) { lo = std::min(lo, v); hi = std::max(hi, v); whole = whole && v == std::floor(v); }
        if (!i && data_.target && !share() && (across ? data_.ys.empty() : true)) { lo = std::min(lo, *data_.target); hi = std::max(hi, *data_.target); }
        const bool date = isDateFormat(l[i].format);
        if (lo > hi) { lo = 0; hi = 1; }
        if (solid || (!date && (lo < 0 || hi - lo > 0.2 * std::abs(hi)))) { lo = std::min(lo, 0.0); hi = std::max(hi, 0.0); }
        Axis a;
        a.ticks = axisTicks(lo, hi, std::clamp(int(length / (across ? fontMetrics().height() * 5 : fontMetrics().height() * 2.6)), 1, 8), whole);
        a.low = a.ticks.front();
        a.high = a.ticks.back();
        if (data_.mark == MarkKind::Circle && !data_.xs.empty() && !data_.ys.empty()) { const double room = (a.high - a.low) * 0.02; if (a.low) a.low -= room; a.high += room; }
        out.push_back(a);
    }
    return out;
}
static QString tickText(double v, const std::string& f, const std::vector<double>& t, bool share) {
    return qs(axisText(v, share ? "0%" : f, t.size() > 1 ? t[1] - t[0] : 1, std::max(std::abs(t.front()), std::abs(t.back()))));
}
ReportChart::Plan ReportChart::plan(QRectF box) const {
    Plan g;
    const QFontMetricsF fm(font());
    const double h = fm.height();
    const int nx = int(data_.across.size()) * std::max<int>(1, int(data_.xs.size())), ny = int(data_.down.size()) * std::max<int>(1, int(data_.ys.size()));
    const bool table = data_.mark == MarkKind::Text || data_.mark == MarkKind::Square || data_.mark == MarkKind::Pie || (data_.mark == MarkKind::Circle && data_.xs.empty() && data_.ys.empty());
    size_t crowd = 1;
    for (auto& [k, l] : in_) crowd = std::max(crowd, l.size());
    // The headings at the left
    for (size_t i = 0; i < data_.downNames.size(); ++i) {
        double w = fm.horizontalAdvance(qs(data_.downNames[i]));
        for (auto& d : data_.down) w = std::max(w, fm.horizontalAdvance(qs(d.labels[i])));
        g.sides.push_back(std::min(w, h * 11) + 12);
    }
    double left = 0;
    for (double w : g.sides) left += w;
    if (left > box.width() * 0.5) { const double by = box.width() * 0.5 / left; left = 0; for (double& w : g.sides) left += w *= by; }
    if (tall()) {
        g.name = h + 4;
        const auto l = axes(false, std::max(h * 6, box.height() / ny - 3 * h));
        for (size_t i = 0; i < l.size(); ++i) for (double t : l[i].ticks) g.ticks = std::max(g.ticks, fm.horizontalAdvance(tickText(t, data_.ys[i].format, l[i].ticks, share())));
        g.ticks += 8;
    }
    g.inner = tall() && !data_.acrossNames.empty();
    g.over = int(data_.acrossNames.size()) - g.inner;
    g.top = (g.over + (data_.written && !data_.xs.empty() ? 1 : 0)) * (h + kGap);
    if (!data_.downNames.empty()) g.top = std::max(g.top, h + kGap);
    if (data_.written && !data_.ys.empty()) { double w = 0; for (auto& y : data_.ys) w = std::max(w, fm.horizontalAdvance(qs(y.name))); g.ticks = std::min(w, h * 10) + 12; }
    // What one place needs at least, and how much it takes at most
    double needW = 8, mostW = 1e9, needH = h + 6, mostH = 1e9;
    double label = 0;
    int rows = 0;
    if (!report_.label.empty() || data_.written) for (auto& m : data_.marks) {
        int n = 0;
        for (auto& x : m.label) { label = std::max(label, fm.horizontalAdvance(qs(x))); ++n; }
        if (data_.written) { for (size_t i = 0; i < m.x.size(); ++i) label = std::max(label, fm.horizontalAdvance(shown(m.x[i], data_.xs[i].format))); for (size_t i = 0; i < m.y.size(); ++i) label = std::max(label, fm.horizontalAdvance(shown(m.y[i], data_.ys[i].format))); n = std::max(n, 1); }
        rows = std::max(rows, n * int(std::min<size_t>(data_.mark == MarkKind::Text ? m.color >= 0 || !m.details.empty() ? crowd : 1 : 1, 6)));
    }
    label = std::min(label, h * 14);
    double headW = 0;  // of the last heading, and of names of numbers that are written
    if (g.over) for (auto& d : data_.across) headW = std::max(headW, std::min(h * 8, fm.horizontalAdvance(qs(d.labels[g.over - 1]))));
    if (data_.written) for (auto& x : data_.xs) headW = std::max(headW, std::min(h * 11, fm.horizontalAdvance(qs(x.name))));
    if (table) {
        const bool many = crowd > 1 && data_.mark != MarkKind::Text;
        needW = std::max({label + 16, headW + 14, many || data_.mark == MarkKind::Pie ? h * 6 : h * 1.8});
        needH = std::max({rows * h + 8, many || data_.mark == MarkKind::Pie ? h * 6 : h * 1.7});
        if (!many && data_.mark != MarkKind::Pie) { mostW = std::max(needW, h * (data_.mark == MarkKind::Text ? 9 : 7)); mostH = data_.mark == MarkKind::Text ? needH : std::max(needH, h * 3.6); }
        if (data_.mark == MarkKind::Pie) { mostW = std::max(h * 24, box.width() / 2); mostH = std::max(h * 24, box.height()); }
        if (nx == 1 && ny == 1) mostW = mostH = 1e9;
    } else {
        if (!data_.xs.empty()) needW = h * 9; else if (tall()) needW = data_.mark == MarkKind::Bar ? std::max(9.0, beside() * 6.0) : data_.mark == MarkKind::Circle ? 12 : data_.acrossFollows ? 2 : 14;
        if (!data_.ys.empty()) needH = h * 7; else { needH = std::max(h + 4, data_.mark == MarkKind::Bar ? beside() * 7.0 : h); mostH = std::max(needH, data_.mark == MarkKind::Bar ? std::max(h * 2.6, beside() * h * 1.2) : h * 4); }
        if (g.over) needW = std::max(needW, h * 1.5);
    }
    QRectF plot = box.adjusted(left + g.name + g.ticks, g.top, tall() || table ? 0 : -6, 0);
    if (flat() || !(data_.xs.empty() || data_.written)) plot.setBottom(plot.bottom() - 2 * h - 8);
    g.wide = std::clamp(plot.width() / nx, std::min(needW, mostW), mostW);
    if (g.inner) {
        double w = 0;
        for (auto& d : data_.across) w = std::max(w, fm.horizontalAdvance(qs(d.ticks.back())));
        g.upright = !data_.acrossFollows && g.wide < std::min(w + 6, h * 3.4);
        g.under = g.upright ? std::min({w + 10, box.height() * 0.35, h * 7}) : h + 7;
        plot.setBottom(plot.bottom() - g.under - h - 2);  // and the name of the field
    }
    if (plot.height() < 10) plot.setHeight(10);
    g.tall = std::clamp(plot.height() / ny, std::min(needH, mostH), mostH);
    g.whole = g.wide * nx;
    g.height = g.tall * ny;
    // Axes stay next to what they measure
    if (g.height < plot.height()) plot.setHeight(g.height);
    if (g.whole < plot.width()) plot.setWidth(g.whole);
    g.plot = plot;
    return g;
}
void ReportChart::fit() {
    auto *x = horizontalScrollBar(), *y = verticalScrollBar();
    if (!data_.problem.empty() || data_.marks.empty() || data_.number()) { x->setRange(0, 0); y->setRange(0, 0); return; }
    const QSize s = viewport()->size();
    const QRectF in = QRectF(QPointF(0, 0), s).adjusted(kSide, kTopSpace, -kSide, -kTopSpace);
    const Plan g = plan(in.adjusted(0, head(nullptr, in, true), 0, 0));
    x->setPageStep(std::max(1, int(g.plot.width())));
    x->setRange(0, std::max(0, int(std::ceil(g.whole - g.plot.width() - 0.5))));
    y->setPageStep(std::max(1, int(g.plot.height())));
    y->setRange(0, std::max(0, int(std::ceil(g.height - g.plot.height() - 0.5))));
}

// ---- drawing ----

bool ReportChart::event(QEvent* e) {
    if (e->type() == QEvent::Paint && card) {  // of the widget; paintEvent is about the viewport
        const Theme& th = Theme::current();
        const bool on = (editing && chosen) || hasFocus();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(on ? th.acc : th.line, on ? 2 : 1));
        p.setBrush(th.bar);
        p.drawRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), 9, 9);
        return true;
    }
    return QAbstractScrollArea::event(e);
}
void ReportChart::paintEvent(QPaintEvent*) {
    QPainter p(viewport());
    draw(p, viewport()->size(), {double(horizontalScrollBar()->value()), double(verticalScrollBar()->value())}, true);
}
QPixmap ReportChart::picture(qreal scale) {
    QSize s = size();
    if (!data_.number()) s += QSize(horizontalScrollBar()->maximum(), verticalScrollBar()->maximum());
    s = s.boundedTo({8000, 8000});
    QPixmap px(s * scale);
    px.setDevicePixelRatio(scale);
    px.fill(Theme::current().bar);
    { QPainter p(&px); draw(p, s, {}, false); }
    spots_.clear();  // they belong to the picture
    viewport()->update();
    return px;
}
QRect ReportChart::dotsRect() const { const int s = fontMetrics().height() + 8; return {viewport()->width() - s - 8, 8, s, s}; }
double ReportChart::head(QPainter* p, QRectF in, bool live) {
    const Theme& th = Theme::current();
    const QFontMetricsF fm(font());
    const double h = fm.height(), top = in.top();
    const double wide = in.width() - (live ? dotsRect().width() : 0);
    const bool named = card || !live;  // on its own page the title is above it
    if (p && named) {
        const QFont f = bold(font());
        p->setFont(f);
        p->setPen(th.ink);
        p->drawText(QRectF(in.left(), in.top(), wide, h + 2), Qt::AlignVCenter | Qt::AlignLeft, QFontMetricsF(f).elidedText(title_, Qt::ElideRight, wide));
        p->setFont(font());
        p->setPen(th.mute);
    }
    if (named) in.setTop(in.top() + h + 4);
    if (named && !text_.isEmpty()) { if (p) p->drawText(QRectF(in.left(), in.top(), in.width(), h + 2), Qt::AlignVCenter | Qt::AlignLeft, fm.elidedText(text_, Qt::ElideRight, in.width())); in.setTop(in.top() + h + 4); }
    if (named) in.setTop(in.top() + 4);
    // What the colors mean, unless the headings say so
    auto heading = [&](const std::string& n) { return std::find(data_.acrossNames.begin(), data_.acrossNames.end(), n) != data_.acrossNames.end() || std::find(data_.downNames.begin(), data_.downNames.end(), n) != data_.downNames.end(); };
    double x = in.left(), y = in.top();
    bool any = false;
    if (data_.target && (flat() || tall())) {
        const QString t = tr("Target %1").arg(shown(*data_.target, (tall() ? data_.ys : data_.xs)[0].format));
        if (p) { QPen pen(th.mute, 1.5); pen.setDashPattern({4, 2.7}); pen.setCapStyle(Qt::FlatCap); p->setPen(pen); p->drawLine(QPointF(x, y + h / 2), QPointF(x + 16, y + h / 2)); p->setPen(th.mute); p->drawText(QPointF(x + 21, y + fm.ascent()), t); }
        x += 21 + fm.horizontalAdvance(t) + 16;
        any = true;
    }
    if (!data_.colors.empty() && !heading(data_.colorName)) {
        any = true;
        const int n = int(data_.colors.size()), most = in.height() > 14 * h ? 2 : 1;
        int line = 1;
        for (int i = 0; i < n; ++i) {
            const QString name = fm.elidedText(qs(data_.colors[i].name), Qt::ElideRight, std::min(180.0, in.width() - 20));
            const double w = fm.horizontalAdvance(name) + 15;
            const QString more = tr("%1 more").arg(n - i);
            if (x > in.left() && x + w + (line == most && i + 1 < n ? 14 + fm.horizontalAdvance(more) : 0) > in.right()) {
                if (line == most) { if (p) { p->setPen(th.mute); p->drawText(QPointF(x, y + fm.ascent()), more); } break; }
                ++line; x = in.left(); y += h + 4;
            }
            if (p) {
                p->setPen(Qt::NoPen);
                p->setBrush(seriesColor(data_.colors[i].slot, data_.colors[i].rgb));
                const double mid = y + h / 2;
                if (data_.mark == MarkKind::Line) p->drawRoundedRect(QRectF(x, mid - 1.5, 11, 3), 1.5, 1.5);
                else if (data_.mark == MarkKind::Circle) p->drawEllipse(QPointF(x + 5, mid), 4, 4);
                else p->drawRoundedRect(QRectF(x, mid - 5, 10, 10), 2.5, 2.5);
                p->setPen(th.mute);
                p->drawText(QPointF(x + 15, y + fm.ascent()), name);
            }
            x += w + 14;
        }
    } else if (data_.shaded && data_.shadeHigh > data_.shadeLow) {
        any = true;
        const QString a = shown(data_.shadeLow, shorter(data_.shadeLow, data_.shadeFormat)), b = shown(data_.shadeHigh, shorter(data_.shadeHigh, data_.shadeFormat)), name = fm.elidedText(qs(data_.colorName), Qt::ElideRight, std::max(40.0, in.width() - 90 - fm.horizontalAdvance(a + b)));
        if (p) {
            p->setPen(th.mute);
            p->drawText(QPointF(x, y + fm.ascent()), name);
            x += fm.horizontalAdvance(name) + 10;
            p->drawText(QPointF(x, y + fm.ascent()), a);
            x += fm.horizontalAdvance(a) + 6;
            ReportMark m;
            for (int i = 0; i < 50; ++i) { m.shade = data_.shadeLow + (data_.shadeHigh - data_.shadeLow) * i / 49; p->fillRect(QRectF(x + i, y + h / 2 - 5, 1.5, 10), colorOf(m)); }
            p->drawText(QPointF(x + 57, y + fm.ascent()), b);
        }
    }
    if (any) y += h + 8;
    return y - top;
}
void ReportChart::draw(QPainter& p, const QSize& size, QPointF scroll, bool live) {
    const Theme& th = Theme::current();
    live_ = live;
    spots_.clear();
    p.setRenderHint(QPainter::Antialiasing);
    p.setFont(font());
    if (live) {
        const bool on = (card && editing && chosen) || hasFocus();
        if (!card) p.fillRect(QRectF(QPointF(0, 0), size), th.bar);
        if (!card && on) { p.setPen(QPen(th.acc, 1)); p.setBrush(Qt::NoBrush); p.drawRect(QRectF(QPointF(0, 0), size).adjusted(0.5, 0.5, -0.5, -0.5)); }
    }
    QRectF in = QRectF(QPointF(0, 0), size).adjusted(kSide, kTopSpace, -kSide, -kTopSpace);
    if (data_.problem.empty() && data_.number()) drawNumber(p, in);
    else {
        in.setTop(in.top() + head(&p, in, live));
        if (!data_.problem.empty()) { p.setPen(th.mute); p.drawText(in, Qt::AlignCenter | Qt::TextWordWrap, qs(data_.problem)); }
        else if (in.height() > 20 && in.width() > 40) {
            const Plan g = plan(in);
            headings(p, g, in, scroll);
            drawAxes(p, g, in, scroll);
            p.save();
            p.setClipRect(g.plot.adjusted(-1, -1, 1, 1));
            marks(p, g, scroll);
            p.restore();
        }
    }
    if (live && (underMouse() || hasFocus()) && !drag_) {
        const QRectF d = dotsRect();
        p.setPen(Qt::NoPen);
        if (d.contains(viewport()->mapFromGlobal(QCursor::pos()))) { p.setBrush(th.hover); p.drawRoundedRect(d, 5, 5); }
        p.setBrush(th.mute);
        for (int i : {-1, 0, 1}) p.drawEllipse(d.center() + QPointF(i * 5, 0), 1.7, 1.7);
    }
}
void ReportChart::drawNumber(QPainter& p, QRectF in) {
    const Theme& th = Theme::current();
    const QFontMetricsF fm(font());
    const ReportMark& m = data_.marks[0];
    const double wide = in.width() - (live_ ? dotsRect().width() : 0);
    p.setPen(th.mute);
    const bool named = card || !live_;
    if (named) p.drawText(QRectF(in.left(), in.top(), wide, fm.height() + 2), Qt::AlignVCenter | Qt::AlignLeft, fm.elidedText(title_, Qt::ElideRight, wide));
    double at = in.top() + (named ? fm.height() + 4 : 0);
    const QString v = m.label.empty() ? (m.size == m.size ? shown(m.size, data_.sizeFormat) : QString()) : qs(m.label[0]);
    QFont f = bold(font());
    for (int px = int(fm.height() * (card ? 2 : 3)); px > int(fm.height() * 0.8); --px) { f.setPixelSize(px); if (QFontMetricsF(f).horizontalAdvance(v) <= in.width()) break; }
    const QFontMetricsF big(f);
    p.setFont(f);
    p.setPen((data_.shaded && data_.shadeHigh > data_.shadeLow) || m.color >= 0 ? colorOf(m) : th.ink);
    const QRectF where(in.left(), at, in.width(), big.height());
    p.drawText(where, Qt::AlignVCenter | Qt::AlignLeft, big.elidedText(v, Qt::ElideRight, in.width()));
    spots_.push_back({where, where.center(), 0, {}});
    p.setFont(font());
    at += big.height() + 4;
    QString under = named ? text_ : QString();
    std::string of;
    const auto got = m.label.empty() ? std::optional<double>() : textToNumber(m.label[0], &of);
    if (data_.target && *data_.target > 0 && got) {
        const QColor c = seriesColor(report_.tone);
        const QRectF bar(in.left(), at + 2, std::min(in.width(), fm.height() * 24), 8);
        p.setPen(Qt::NoPen);
        p.setBrush(faint(c, 0.22));
        p.drawRoundedRect(bar, 4, 4);
        p.setBrush(c);
        if (const double part = std::clamp(*got / *data_.target, 0.0, 1.0); part > 0) p.drawRoundedRect(QRectF(bar.left(), bar.top(), std::max(8.0, bar.width() * part), 8), 4, 4);
        at += 14;
        if (m.label[0].find('%') == std::string::npos) { const QString t = tr("%1% of %2").arg(std::floor(100 * *got / *data_.target)).arg(shown(*data_.target, of)); under = under.isEmpty() ? t : t + "  \u00B7  " + under; }
    }
    if (!data_.notes.empty()) under = qs(data_.notes[0]);
    p.setPen(th.mute);
    QStringList l;
    for (size_t i = 1; i < m.label.size(); ++i) l << tr("%1 %2").arg(qs(data_.labelNames[i]), qs(m.label[i]));
    if (!under.isEmpty()) l << under;
    for (auto& t : l) { if (at + fm.height() > in.bottom() + 6) break; p.drawText(QRectF(in.left(), at, in.width(), fm.height() + 2), Qt::AlignVCenter | Qt::AlignLeft, fm.elidedText(t, Qt::ElideRight, in.width())); at += fm.height() + 3; }
}
// Headings that are the same next to each other are written once, where they can be seen
template <class F> static void runs(const std::vector<ReportData::Head>& all, int level, F fn) {
    for (size_t i = 0; i < all.size();) {
        size_t e = i + 1;
        while (e < all.size() && std::equal(all[i].labels.begin(), all[i].labels.begin() + level + 1, all[e].labels.begin())) ++e;
        fn(int(i), int(e), all[i]);
        i = e;
    }
}
void ReportChart::headings(QPainter& p, const Plan& g, const QRectF& box, QPointF scroll) {
    const Theme& th = Theme::current();
    const QFontMetricsF fm(font());
    const double h = fm.height(), line = h + kGap;
    const int kx = std::max<int>(1, int(data_.xs.size())), ky = std::max<int>(1, int(data_.ys.size()));
    auto text = [&](const QRectF& r, int flags, const QString& t) { p.drawText(r, flags | Qt::TextSingleLine, fm.elidedText(QString(t).replace('\n', ' '), Qt::ElideRight, r.width())); };
    // At the left
    double x = box.left();
    for (size_t d = 0; d < g.sides.size(); ++d) {
        p.setPen(th.mute);
        p.setFont(font());
        text(QRectF(x, g.plot.top() - line, g.sides[d] - 8, h + 2), Qt::AlignLeft | Qt::AlignVCenter, qs(data_.downNames[d]));
        p.save();
        p.setClipRect(QRectF(x, g.plot.top(), box.right() - x, g.plot.height() + 1));
        runs(data_.down, int(d), [&](int a, int b, const ReportData::Head& k) {
            const double y0 = g.plot.top() + a * ky * g.tall - scroll.y(), y1 = g.plot.top() + b * ky * g.tall - scroll.y();
            if (y1 < g.plot.top() || y0 > g.plot.bottom()) return;
            if (a && (d + 1 < g.sides.size() || ky > 1 || tall())) { p.setPen(QPen(th.line, 1)); p.drawLine(QPointF(x, std::round(y0) + 0.5), QPointF(g.plot.right(), std::round(y0) + 0.5)); }
            const double t = std::max(y0, g.plot.top()), e = std::min(y1, g.plot.bottom());
            p.setPen(th.ink);
            const bool one = d + 1 == g.sides.size() && !tall();
            if (g.tall * (b - a) * ky >= h * 0.8 || !((a * int(std::ceil(h / g.tall))) % std::max(1, a))) text(QRectF(x, one ? y0 : t + 2, g.sides[d] - 8, one ? y1 - y0 : std::min(h + 4, std::max(h, e - t))), Qt::AlignLeft | Qt::AlignVCenter, qs(k.labels[d]));
        });
        p.restore();
        x += g.sides[d];
    }
    if (data_.written && !data_.ys.empty()) {
        p.save();
        p.setClipRect(QRectF(x, g.plot.top(), g.ticks, g.plot.height()));
        p.setPen(th.mute);
        for (int i = 0; i < int(data_.down.size()) * ky; ++i) text(QRectF(x, g.plot.top() + i * g.tall - scroll.y(), g.ticks - 8, g.tall), Qt::AlignLeft | Qt::AlignVCenter, qs(data_.ys[i % ky].name));
        p.restore();
    }
    // Over it
    p.save();
    p.setClipRect(QRectF(g.plot.left(), box.top(), g.plot.width(), g.plot.bottom() - box.top() + 1));
    double y = g.plot.top() - g.top;
    if (const double used = (g.over + (data_.written && !data_.xs.empty() ? 1 : 0)) * line; used < g.top) y += g.top - used;
    const bool right = data_.mark == MarkKind::Text;
    for (int d = 0; d < g.over; ++d, y += line) runs(data_.across, d, [&](int a, int b, const ReportData::Head& k) {
        const double x0 = g.plot.left() + a * kx * g.wide - scroll.x(), x1 = g.plot.left() + b * kx * g.wide - scroll.x();
        if (x1 < g.plot.left() || x0 > g.plot.right()) return;
        if (a && (d + 1 < int(data_.acrossNames.size()) || kx > 1)) { p.setPen(QPen(th.line, 1)); p.drawLine(QPointF(std::round(x0) + 0.5, y), QPointF(std::round(x0) + 0.5, g.plot.bottom())); }
        const double s = std::max(x0, g.plot.left()), e = std::min(x1, g.plot.right());
        p.setPen(th.ink);
        const bool last = right && d + 1 == g.over && kx == 1;
        text(QRectF(s + 3, y, e - s - (last ? 10 : 6), h + 2), (last ? Qt::AlignRight : Qt::AlignHCenter) | Qt::AlignVCenter, qs(k.labels[d]));
    });
    if (data_.written && !data_.xs.empty()) for (int i = 0; i < int(data_.across.size()) * kx; ++i) {
        const double x0 = g.plot.left() + i * g.wide - scroll.x();
        if (x0 + g.wide < g.plot.left() || x0 > g.plot.right()) continue;
        p.setPen(th.mute);
        text(QRectF(x0 + 3, y, g.wide - (right ? 10 : 6), h + 2), (right ? Qt::AlignRight : Qt::AlignHCenter) | Qt::AlignVCenter, qs(data_.xs[i % kx].name));
    }
    p.restore();
    if (data_.mark == MarkKind::Text && (!data_.downNames.empty() || !data_.acrossNames.empty())) { p.setPen(QPen(th.line, 1)); const double at = std::round(g.plot.top()) - 1.5; p.drawLine(QPointF(box.left(), at), QPointF(g.plot.right(), at)); }
    if (!g.inner) return;
    // Under it
    const int n = int(data_.across.size()), d = int(data_.acrossNames.size()) - 1;
    const double top = g.plot.bottom() + (data_.xs.empty() ? 5 : 2 * h + 8);
    p.setPen(th.mute);
    p.save();
    p.setClipRect(QRectF(g.plot.left() - 40, top - 2, g.plot.width() + 80, g.under + h + 6));
    double most = 0, drawn = -1e9;
    for (auto& k : data_.across) most = std::max(most, fm.horizontalAdvance(qs(k.ticks[d])));
    const int every = g.upright ? std::max(1, int(std::ceil(h / g.wide))) : data_.acrossFollows ? std::max(1, int(std::ceil((most + 12) / g.wide))) : 1;
    int since = 0;
    for (int i = 0; i < n; ++i, ++since) {
        if (i && d && !std::equal(data_.across[i].labels.begin(), data_.across[i].labels.end() - 1, data_.across[i - 1].labels.begin())) since = 0;
        if (since % every) continue;
        const double c = g.plot.left() + (i + 0.5) * g.wide * kx - scroll.x();
        if (c < g.plot.left() - 1 || c > g.plot.right() + 1) continue;
        if (g.upright) {
            p.save();
            p.translate(c - h / 2, top + g.under - 6);
            p.rotate(-90);
            text(QRectF(0, 0, g.under - 8, h), Qt::AlignVCenter | Qt::AlignRight, qs(data_.across[i].ticks[d]));
            p.restore();
        } else { const double w = data_.acrossFollows ? most + 4 : g.wide * kx - 4, half = std::min(w, fm.horizontalAdvance(qs(data_.across[i].ticks[d]))) / 2; const double at = std::min(c, g.plot.right() + kSide - 1 - half); if (at - half < drawn + 4) continue; drawn = at + half; text(QRectF(at - half - 1, top, 2 * half + 2, h + 1), Qt::AlignCenter, qs(data_.across[i].ticks[d])); }
    }
    p.restore();
    text(QRectF(g.plot.left(), top + g.under - 3, std::min(g.plot.width(), g.whole), h + 1), Qt::AlignCenter, qs(data_.acrossNames[d]));
}
void ReportChart::drawAxes(QPainter& p, const Plan& g, const QRectF& box, QPointF scroll) {
    if (data_.written) return;
    const Theme& th = Theme::current();
    const QFontMetricsF fm(font());
    const double h = fm.height();
    const QColor zero = th.dark ? QColor("#55606b") : QColor("#b7bfc7");
    (void)box;
    if (!data_.ys.empty()) {
        const auto l = axes(false, g.tall);
        const int ky = int(l.size());
        p.save();
        p.setClipRect(QRectF(g.plot.left() - g.ticks - g.name, g.plot.top() - h / 2, g.plot.width() + g.ticks + g.name, g.plot.height() + h));
        for (int i = 0; i < int(data_.down.size()) * ky; ++i) {
            const Axis& a = l[i % ky];
            const double b = g.plot.top() + (i + 1) * g.tall - scroll.y() - 1, pad = padUp(g.tall), up = g.tall - pad - 1;
            if (b < g.plot.top() || b - g.tall > g.plot.bottom()) continue;
            if (i % ky) { p.setPen(QPen(th.line, 1)); p.drawLine(QPointF(g.plot.left() - g.ticks - g.name, std::round(b - g.tall) + 0.5), QPointF(g.plot.right(), std::round(b - g.tall) + 0.5)); }
            for (double t : a.ticks) {
                const double y = std::round(b - (t - a.low) / (a.high - a.low) * up) + 0.5;
                if (y < g.plot.top() - 1 || y > g.plot.bottom() + 1) continue;
                p.setPen(QPen(std::abs(t) < 1e-9 * std::max(1e-9, a.high - a.low) ? zero : th.grid, 1));
                p.drawLine(QPointF(g.plot.left(), y), QPointF(g.plot.right(), y));
                p.setPen(th.mute);
                p.drawText(QRectF(g.plot.left() - g.ticks, y - h / 2, g.ticks - 7, h), Qt::AlignVCenter | Qt::AlignRight, tickText(t, data_.ys[i % ky].format, a.ticks, share()));
            }
            p.save();
            p.translate(g.plot.left() - g.ticks - g.name, b);
            p.rotate(-90);
            p.setPen(th.mute);
            p.drawText(QRectF(0, 0, g.tall, h), Qt::AlignCenter, fm.elidedText(qs(data_.ys[i % ky].name), Qt::ElideRight, g.tall - 4));
            p.restore();
        }
        p.restore();
    }
    if (!data_.xs.empty()) {
        const auto l = axes(true, g.wide);
        const int kx = int(l.size());
        double after = -1e9;  // where the last number ended
        p.save();
        p.setClipRect(QRectF(g.plot.left() - 24, g.plot.top(), g.plot.width() + 48, g.plot.height() + 2 * h + 10));
        for (int i = 0; i < int(data_.across.size()) * kx; ++i) {
            const Axis& a = l[i % kx];
            const double x0 = g.plot.left() + i * g.wide - scroll.x(), pad = padSide(g.wide), wide = g.wide - pad;
            if (x0 > g.plot.right() || x0 + g.wide < g.plot.left()) continue;
            if (i) { p.setPen(QPen(th.line, 1)); p.drawLine(QPointF(std::round(x0) + 0.5, g.plot.top()), QPointF(std::round(x0) + 0.5, g.plot.bottom())); }
            for (double t : a.ticks) {
                const double x = std::round(x0 + (t - a.low) / (a.high - a.low) * wide) + 0.5;
                if (x < g.plot.left() - 1 || x > g.plot.right() + 1) continue;
                p.setPen(QPen(std::abs(t) < 1e-9 * std::max(1e-9, a.high - a.low) ? zero : th.grid, 1));
                p.drawLine(QPointF(x, g.plot.top()), QPointF(x, g.plot.bottom()));
                const QString s = tickText(t, data_.xs[i % kx].format, a.ticks, share());
                const double w = fm.horizontalAdvance(s);
                if (x - w / 2 < after) continue;
                after = x + w / 2 + 6;
                p.setPen(th.mute);
                p.drawText(QRectF(x - w / 2 - 2, g.plot.bottom() + 4, w + 4, h), Qt::AlignCenter, s);
            }
            p.setPen(th.mute);
            p.drawText(QRectF(x0, g.plot.bottom() + h + 5, g.wide, h), Qt::AlignCenter, fm.elidedText(qs(data_.xs[i % kx].name), Qt::ElideRight, g.wide - 4));
        }
        p.restore();
    }
}
void ReportChart::marks(QPainter& p, const Plan& g, QPointF scroll) {
    const bool x = !data_.xs.empty() && !data_.written, y = !data_.ys.empty() && !data_.written;
    if (!x && !y) cells(p, g, scroll);
    else if (data_.mark == MarkKind::Bar) bars(p, g, scroll);
    else if (data_.mark == MarkKind::Line || data_.mark == MarkKind::Area) lines(p, g, scroll);
    else dots(p, g, scroll);
    if (data_.target && x != y) {
        const auto l = axes(x, x ? g.wide : g.tall);
        const int k = int(l.size());
        const Axis& a = l[0];
        const double part = (*data_.target - a.low) / (a.high - a.low);
        QPen pen(Theme::current().mute, 1.5);
        pen.setDashPattern({4, 2.7});
        pen.setCapStyle(Qt::FlatCap);
        p.setPen(pen);
        if (x) for (size_t i = 0; i < data_.across.size(); ++i) { const double at = g.plot.left() + double(i) * k * g.wide - scroll.x() + part * (g.wide - padSide(g.wide)); p.drawLine(QPointF(at, g.plot.top()), QPointF(at, g.plot.bottom())); }
        else for (size_t i = 0; i < data_.down.size(); ++i) { const double at = g.plot.top() + (double(i) * k + 1) * g.tall - scroll.y() - 1 - part * (g.tall - padUp(g.tall) - 1); p.drawLine(QPointF(g.plot.left(), at), QPointF(g.plot.right(), at)); }
    }
}
// The place of a value along an axis that is in the nth place
static double along(const ReportChart*, double v, double low, double high, double start, double room, double pad, bool up) {
    const double t = (v - low) / (high - low);
    return up ? start + room - 1 - t * (room - pad - 1) : start + t * (room - pad);
}
void ReportChart::bars(QPainter& p, const Plan& g, QPointF scroll) {
    const Theme& th = Theme::current();
    const QFontMetricsF fm(font());
    const double h = fm.height();
    const bool lie = flat(), pile = piled(), part = share();
    const auto l = axes(lie, lie ? g.wide : g.tall);
    const int k = int(l.size()), side = beside();
    const double band = lie ? g.tall : g.wide, room = lie ? g.wide : g.tall, pad = lie ? padSide(room) : padUp(room);
    const double gap = band > 8 * side ? 2 : band > 3 * side ? 1 : 0, thick = std::max(1.0, std::min(h * 2.4, (band * (side > 1 ? 0.84 : 0.74) - gap * (side - 1)) / side));
    const double largest = std::max(std::abs(data_.sizeLow), std::abs(data_.sizeHigh));
    for (auto& [key, in] : in_) for (int i = 0; i < k; ++i) {
        const double start = lie ? g.plot.left() + (key.second * k + i) * g.wide - scroll.x() : g.plot.top() + (key.first * k + i) * g.tall - scroll.y();
        const double cross = lie ? g.plot.top() + key.first * g.tall - scroll.y() : g.plot.left() + key.second * g.wide - scroll.x();
        if (cross > (lie ? g.plot.bottom() : g.plot.right()) || cross + band < (lie ? g.plot.top() : g.plot.left())) continue;
        const Axis& a = l[i];
        auto at = [&](double v) { return along(this, v, a.low, a.high, start, room, pad, !lie); };
        double all = 0, up = 0, down = 0;
        for (int m : in) if (const double v = lie ? data_.marks[m].x[i] : data_.marks[m].y[i]; !std::isnan(v)) all += std::abs(v);
        int last[2] = {-1, -1};
        for (int m : in) { const double v = lie ? data_.marks[m].x[i] : data_.marks[m].y[i]; if (v > 0) last[0] = m; else if (v < 0) last[1] = m; }
        const double wholeSet = side * thick + (side - 1) * gap;
        // With as many colors as bars, each color has its own place
        const bool places = side > 1 && data_.colors.size() == size_t(side);
        const double first = cross + (band - (places || in.size() == size_t(side) ? wholeSet : double(in.size()) * thick + double(in.size() - 1) * gap)) / 2;
        int n = 0;
        for (int m : in) {
            const ReportMark& mk = data_.marks[m];
            double v = lie ? mk.x[i] : mk.y[i];
            const int place = pile ? 0 : places && mk.color >= 0 ? mk.color : n;
            ++n;
            if (std::isnan(v)) continue;
            const double value = v;
            if (part) v = all > 0 ? v / all : 0;
            double& sum = v < 0 ? down : up;
            const double from = pile ? sum : 0, to = from + v;
            if (pile) sum = to;
            double c = pile ? cross + (band - thick) / 2 : first + place * (thick + gap), t = thick;
            if (data_.sized && largest > 0 && !std::isnan(mk.size)) { t = thick * (0.2 + 0.8 * std::abs(mk.size) / largest); c += (thick - t) / 2; }
            const double f = at(from), e = at(to);
            QRectF r = lie ? QRectF(QPointF(std::min(f, e), c), QPointF(std::max(f, e), c + t)) : QRectF(QPointF(c, std::min(f, e)), QPointF(c + t, std::max(f, e)));
            QColor color = colorOf(mk);
            if (live_ && over_ >= 0 && over_ != m) color = faint(color, 0.55);
            p.setPen(Qt::NoPen);
            p.setBrush(color);
            const bool end = !pile || m == last[v < 0];
            const double round = end ? std::min({4.0, t / 2, std::abs(e - f)}) : 0;
            QPainterPath path;
            path.setFillRule(Qt::WindingFill);
            if (round > 0.5) {
                path.addRoundedRect(r, round, round);
                if (lie) path.addRect(QRectF(e > f ? r.left() : r.left() + round, r.top(), r.width() - round, r.height())); else path.addRect(QRectF(r.left(), e < f ? r.top() + round : r.top(), r.width(), r.height() - round));
            } else path.addRect(r);
            p.drawPath(path);
            if (pile && !end && (lie ? r.width() : r.height()) > 3) { p.setPen(QPen(th.bar, 1)); if (lie) p.drawLine(QPointF(e, r.top()), QPointF(e, r.bottom())); else p.drawLine(QPointF(r.left(), e), QPointF(r.right(), e)); }
            const QRectF hit = lie ? r.adjusted(0, std::min(0.0, (r.height() - 8) / 2), std::max(0.0, 6 - r.width()), std::max(0.0, (8 - r.height()) / 2)) : r.adjusted(0, std::min(0.0, r.height() - 6), 0, 0);
            spots_.push_back({hit, r.center(), m, {}});
            // What is on Label, or the number, inside or past the end
            QString text = mk.label.empty() ? (report_.numbers && !part ? shown(value, shorter(value, (lie ? data_.xs : data_.ys)[i].format)) : QString()) : words(mk).replace('\n', "  ");
            if (text.isEmpty() || (pile && in.size() > 1 && mk.label.empty() && !end)) { if (!(pile && in.size() > 1 && mk.label.empty()) || text.isEmpty()) continue; }
            const double w = fm.horizontalAdvance(text) + 4;
            const bool inside = pile && in.size() > 1;
            if (inside) {
                if ((lie ? r.width() : r.height()) < (lie ? w + 4 : h) || (lie ? r.height() : r.width()) < (lie ? h * 0.9 : w)) continue;
                p.setPen(inkOn(colorOf(mk)));
                p.drawText(r, Qt::AlignCenter, text);
            } else if (lie) {
                if (t < h * 0.75) continue;
                QRectF box(v < 0 ? e - w - 3 : e + 5, r.center().y() - h / 2, w, h);
                if (box.right() > start + room || box.left() < start) { if (r.width() < w + 6) continue; box.moveLeft(v < 0 ? e + 4 : e - w - 2); p.setPen(inkOn(colorOf(mk))); } else p.setPen(th.ink);
                p.drawText(box, Qt::AlignVCenter | Qt::AlignLeft, text);
            } else {
                if (w > band + (side > 1 ? -band + thick + gap : 2)) continue;
                QRectF box(r.center().x() - w / 2, v < 0 ? e + 1 : e - h - 1, w, h);
                if (box.top() < start || box.bottom() > start + room) { if (r.height() < h + 2) continue; box.moveTop(v < 0 ? e - h - 2 : e + 2); p.setPen(inkOn(colorOf(mk))); } else p.setPen(th.ink);
                p.drawText(box, Qt::AlignCenter, text);
            }
        }
    }
}
void ReportChart::lines(QPainter& p, const Plan& g, QPointF scroll) {
    const Theme& th = Theme::current();
    const QFontMetricsF fm(font());
    const double h = fm.height();
    const bool side = flat(), area = data_.mark == MarkKind::Area, pile = area && piled(), part = share();
    const auto l = axes(side, side ? g.wide : g.tall);
    const int k = int(l.size());
    const auto& heads = side ? data_.down : data_.across;
    const auto& others = side ? data_.across : data_.down;
    const bool follows = side ? data_.downFollows : data_.acrossFollows;
    const int n = int(heads.size());
    const double band = side ? g.tall : g.wide, room = side ? g.wide : g.tall, pad = side ? padSide(room) : padUp(room);
    const double largest = std::max(std::abs(data_.sizeLow), std::abs(data_.sizeHigh));
    int count = 0;
    for (auto& m : data_.marks) count = std::max(count, m.line + 1);
    struct End { QPointF at; QString text; };
    for (int o = 0; o < int(others.size()); ++o) for (int i = 0; i < k; ++i) {
        const double start = side ? g.plot.left() + (o * k + i) * g.wide - scroll.x() : g.plot.top() + (o * k + i) * g.tall - scroll.y();
        const Axis& a = l[i];
        auto spot = [&](int j, double v) {
            const double c = (side ? g.plot.top() - scroll.y() : g.plot.left() - scroll.x()) + (j + 0.5) * band, q = along(this, v, a.low, a.high, start, room, pad, !side);
            return side ? QPointF(q, c) : QPointF(c, q);
        };
        std::vector<std::vector<int>> at(count, std::vector<int>(n, -1));
        std::vector<int> order;  // of the lines, by color
        for (int m = 0; m < int(data_.marks.size()); ++m) { const auto& x = data_.marks[m]; if ((side ? x.across : x.down) != o) continue; at[x.line][side ? x.down : x.across] = m; }
        for (int s = 0; s < count; ++s) if (std::any_of(at[s].begin(), at[s].end(), [](int m) { return m >= 0; })) order.push_back(s);
        auto tone = [&](int s) { for (int m : at[s]) if (m >= 0) return data_.marks[m].color; return -1; };
        std::stable_sort(order.begin(), order.end(), [&](int x, int y) { return tone(x) < tone(y); });
        std::vector<double> floor(n, 0), all(n, 0);
        auto value = [&](int s, int j) { const int m = at[s][j]; if (m < 0) return follows && additive() ? 0.0 : double(NAN); return side ? data_.marks[m].x[i] : data_.marks[m].y[i]; };
        if (part) for (int s : order) for (int j = 0; j < n; ++j) if (const double v = value(s, j); !std::isnan(v)) all[j] += std::abs(v);
        std::vector<End> ends;
        for (int s : order) {
            int one = -1;
            for (int m : at[s]) if (m >= 0) one = one < 0 ? m : one;
            const ReportMark& like = data_.marks[one];
            const bool lit = live_ && over_ >= 0 && data_.marks[over_].line == s;
            QColor color = data_.shaded ? seriesColor(report_.tone) : colorOf(like);
            if (live_ && over_ >= 0 && !lit && order.size() > 1) color = faint(color, 0.4);
            for (int j = 0; j < n;) {
                // As far as it goes: to a hole, or to where the headings before the last one change
                auto same = [&](int x, int y) { return std::equal(heads[x].labels.begin(), heads[x].labels.end() - (heads[x].labels.empty() ? 0 : 1), heads[y].labels.begin()); };
                if (std::isnan(value(s, j)) && !(pile)) { ++j; continue; }
                int e = j + 1;
                while (e < n && same(j, e) && (pile || !std::isnan(value(s, e)))) ++e;
                QPolygonF top, bottom;
                std::vector<double> sums;
                for (int q = j; q < e; ++q) {
                    double v = value(s, q);
                    if (std::isnan(v)) v = 0;
                    if (part) v = all[q] > 0 ? v / all[q] : 0;
                    const double from = pile ? floor[q] : 0;
                    top << spot(q, from + v);
                    bottom << spot(q, from);
                    if (pile) floor[q] = from + v;
                }
                if (area) {
                    QPolygonF all2 = top;
                    for (int q = int(bottom.size()) - 1; q >= 0; --q) all2 << bottom[q];
                    p.setPen(Qt::NoPen);
                    p.setBrush(faint(color, (pile && order.size() > 1 ? 0.85 : 0.28) * color.alphaF()));
                    p.drawPolygon(all2);
                }
                if (!area || !pile || order.size() == 1) {
                    for (int q = 0; q + 1 < top.size(); ++q) {
                        double w = lit ? 3 : 2;
                        if (data_.sized && largest > 0 && at[s][j + q] >= 0) w = 1.5 + 8 * std::abs(data_.marks[at[s][j + q]].size) / largest;
                        p.setPen(QPen(color, w, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
                        if (!data_.sized) { p.drawPolyline(top); break; }
                        p.drawLine(top[q], top[q + 1]);
                    }
                }
                for (int q = j; q < e; ++q) if (const int m = at[s][q]; m >= 0) {
                    const QPointF t = top[q - j];
                    spots_.push_back({QRectF(t - QPointF(6, 6), QSizeF(12, 12)), t, m, {}});
                    if (top.size() == 1 || over_ == m || (!area && band > 22 && n <= 40)) { p.setPen(QPen(th.bar, 1.5)); p.setBrush(data_.shaded ? colorOf(data_.marks[m]) : color); p.drawEllipse(t, over_ == m ? 5 : 3.5, over_ == m ? 5 : 3.5); }
                    if (!data_.marks[m].label.empty() && !(area && pile && order.size() > 1)) ends.push_back({t, words(data_.marks[m]).replace('\n', "  ")});
                    else if (report_.numbers && q + 1 == e && data_.marks[m].label.empty() && order.size() == 1) ends.push_back({t, shown(value(s, q), shorter(value(s, q), (side ? data_.xs : data_.ys)[i].format))});
                }
                j = e;
            }
        }
        // Written where there is room
        std::vector<QRectF> taken;
        p.setPen(th.ink);
        for (auto& x : ends) {
            const double w = fm.horizontalAdvance(x.text) + 2;
            QRectF r(std::clamp(x.at.x() - w / 2, g.plot.left(), std::max(g.plot.left(), g.plot.right() - w)), x.at.y() - h - 4, w, h);
            if (r.top() < g.plot.top()) r.moveTop(x.at.y() + 5);
            if (std::any_of(taken.begin(), taken.end(), [&](const QRectF& t) { return t.adjusted(-3, 0, 3, 0).intersects(r); })) continue;
            taken.push_back(r);
            p.drawText(r, Qt::AlignCenter, x.text);
        }
    }
}
void ReportChart::dots(QPainter& p, const Plan& g, QPointF scroll) {
    const Theme& th = Theme::current();
    const QFontMetricsF fm(font());
    const double h = fm.height();
    const auto lx = data_.xs.empty() ? std::vector<Axis>() : axes(true, g.wide), ly = data_.ys.empty() ? std::vector<Axis>() : axes(false, g.tall);
    const int kx = std::max<int>(1, int(lx.size())), ky = std::max<int>(1, int(ly.size()));
    const double largest = std::max(std::abs(data_.sizeLow), std::abs(data_.sizeHigh)), padX = padSide(g.wide), padY = padUp(g.tall);
    std::vector<int> order(data_.marks.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = int(i);
    if (data_.sized) std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return data_.marks[a].size > data_.marks[b].size; });  // small ones in front
    std::vector<QRectF> taken;
    for (int m : order) for (int i = 0; i < kx; ++i) for (int j = 0; j < ky; ++j) {
        const ReportMark& mk = data_.marks[m];
        const double x0 = g.plot.left() + (mk.across * kx + i) * g.wide - scroll.x(), y0 = g.plot.top() + (mk.down * ky + j) * g.tall - scroll.y();
        const double vx = lx.empty() ? 0 : mk.x[i], vy = ly.empty() ? 0 : mk.y[j];
        if (std::isnan(vx) || std::isnan(vy)) continue;
        const QPointF c(lx.empty() ? x0 + g.wide / 2 : along(this, vx, lx[i].low, lx[i].high, x0, g.wide, padX, false), ly.empty() ? y0 + g.tall / 2 : along(this, vy, ly[j].low, ly[j].high, y0, g.tall, padY, true));
        double r = data_.marks.size() > 2000 ? 2.5 : data_.marks.size() > 300 ? 3.5 : 5;
        if (data_.sized && largest > 0) r = std::isnan(mk.size) ? 2 : 3 + h * 1.1 * std::sqrt(std::abs(mk.size) / largest);
        if (!g.plot.adjusted(-r, -r, r, r).contains(c)) continue;
        QColor color = colorOf(mk);
        const bool lit = live_ && over_ == m;
        p.setPen(QPen(lit ? th.ink : th.bar, 1));
        p.setBrush(faint(color, lit ? 1 : data_.sized || data_.marks.size() > 60 ? 0.7 : 0.9));
        if (data_.mark == MarkKind::Square) p.drawRect(QRectF(c.x() - r, c.y() - r, 2 * r, 2 * r)); else p.drawEllipse(c, r, r);
        spots_.push_back({QRectF(c.x() - r - 2, c.y() - r - 2, 2 * r + 4, 2 * r + 4), c, m, {}});
        if (!mk.label.empty()) {
            const QString t = words(mk).replace('\n', "  ");
            const double w = fm.horizontalAdvance(t) + 2;
            QRectF b(c.x() + r + 3, c.y() - h / 2, w, h);
            if (b.right() > g.plot.right()) b.moveRight(c.x() - r - 3);
            if (std::any_of(taken.begin(), taken.end(), [&](const QRectF& q) { return q.intersects(b); })) continue;
            taken.push_back(b);
            p.setPen(th.ink);
            p.drawText(b, Qt::AlignVCenter | Qt::AlignLeft, t);
        }
    }
}
// Rectangles as square as they can be, each as large as its number. `v` goes from large to small
static std::vector<QRectF> treemap(const std::vector<double>& v, QRectF box) {
    std::vector<QRectF> out;
    double left = 0;
    for (double x : v) left += x;
    for (size_t i = 0; i < v.size();) {
        const bool tall = box.height() > box.width();
        const double side = tall ? box.width() : box.height(), area = box.width() * box.height();
        if (!(left > 0) || !(side > 0) || !(area > 0)) { out.resize(v.size()); break; }
        double sum = 0, worst = INFINITY;
        size_t e = i;
        for (; e < v.size(); ++e) {  // one more in this row, as long as that makes them squarer
            const double s = (sum + v[e]) / left * area, deep = s / side;
            double bad = 0;
            for (size_t j : {i, e}) { const double a = v[j] / left * area / deep; bad = std::max({bad, a / deep, deep / a}); }
            if (e > i && bad > worst) break;
            worst = bad;
            sum += v[e];
        }
        const double deep = sum / left * area / side;
        double at = tall ? box.left() : box.top();
        for (; i < e; ++i) { const double a = v[i] / sum * side; out.push_back(tall ? QRectF(at, box.top(), a, deep) : QRectF(box.left(), at, deep, a)); at += a; }
        if (tall) box.setTop(box.top() + deep); else box.setLeft(box.left() + deep);
        left -= sum;
    }
    return out;
}
void ReportChart::cells(QPainter& p, const Plan& g, QPointF scroll) {
    const Theme& th = Theme::current();
    const QFontMetricsF fm(font());
    const double h = fm.height(), largest = std::max(std::abs(data_.sizeLow), std::abs(data_.sizeHigh));
    const int kx = std::max<int>(1, int(data_.xs.size())), ky = std::max<int>(1, int(data_.ys.size()));
    const bool many = data_.across.size() * kx * data_.down.size() * ky > 1;
    if (data_.mark == MarkKind::Text && many) for (size_t i = 1; i <= data_.down.size() * ky; ++i) {
        const double y = std::round(g.plot.top() + double(i) * g.tall - scroll.y()) - 0.5;
        p.setPen(QPen(th.grid, 1));
        p.drawLine(QPointF(g.plot.left(), y), QPointF(g.plot.right(), y));
    }
    auto inside = [&](const QRectF& r, const QColor& on, QStringList l) {  // as many lines as fit
        while (!l.isEmpty() && l.size() * h > r.height() + 2) l.removeLast();
        if (l.isEmpty() || r.width() < h * 1.2) return;
        p.setPen(inkOn(on));
        double y = r.center().y() - l.size() * h / 2;
        for (auto& t : l) { p.drawText(QRectF(r.left() + 3, y, r.width() - 6, h), Qt::AlignCenter, fm.elidedText(t, Qt::ElideRight, r.width() - 6)); y += h; }
    };
    for (auto& [key, in] : in_) for (int i = 0; i < kx; ++i) for (int j = 0; j < ky; ++j) {
        const QRectF cell(g.plot.left() + (key.second * kx + i) * g.wide - scroll.x(), g.plot.top() + (key.first * ky + j) * g.tall - scroll.y(), g.wide, g.tall);
        if (!cell.intersects(g.plot)) continue;
        if (data_.mark == MarkKind::Pie) {
            double total = 0;
            for (int m : in) total += data_.marks[m].size;
            const double side = std::min({cell.width(), cell.height(), h * 24}) - 10;
            if (!(total > 0) || side < 8) continue;
            const QRectF round(cell.center().x() - side / 2, cell.center().y() - side / 2, side, side);
            double at = 0;
            for (int m : in) {
                const double part = data_.marks[m].size / total;
                const bool lit = live_ && over_ == m;
                const QRectF r = lit ? round.adjusted(-3, -3, 3, 3) : round;
                QPainterPath path;
                if (part >= 0.99999) path.addEllipse(r); else { path.moveTo(r.center()); path.arcTo(r, 90 - at * 360, -part * 360); path.closeSubpath(); }
                p.setPen(part >= 0.99999 ? QPen(Qt::NoPen) : QPen(th.bar, 2, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
                p.setBrush(colorOf(data_.marks[m]));
                p.drawPath(path);
                const double a = (at + part / 2) * 2 * std::numbers::pi;
                const QPointF c = round.center() + QPointF(std::sin(a), -std::cos(a)) * side * 0.33;
                spots_.push_back({path.boundingRect(), c, m, path});
                QStringList l;
                if (!data_.marks[m].label.empty()) l = words(data_.marks[m]).split('\n'); else if (report_.numbers) l << QString::number(std::lround(part * 100)) + "%";
                const double w = [&] { double x = 0; for (auto& t : l) x = std::max(x, fm.horizontalAdvance(t)); return x; }();
                if (!l.isEmpty() && part * side * 2.1 > std::max(h * l.size(), w * 0.9) && side * 0.34 > w * 0.55) inside(QRectF(c.x() - w / 2 - 5, c.y() - h * l.size() / 2, w + 10, h * l.size()), colorOf(data_.marks[m]), l);
                at += part;
            }
            continue;
        }
        if (data_.mark == MarkKind::Text) {
            QStringList l;
            std::vector<QColor> tones;
            for (int m : in) {
                const ReportMark& mk = data_.marks[m];
                QString t = !data_.xs.empty() ? shown(mk.x[i], data_.xs[i].format) : !data_.ys.empty() ? shown(mk.y[j], data_.ys[j].format) : mk.label.empty() && !data_.acrossNames.empty() + !data_.downNames.empty() == 0 ? QString() : words(mk);
                if (mk.label.empty() && data_.xs.empty() && data_.ys.empty()) t = in.size() > 1 || data_.sized ? shown(mk.size, data_.sizeFormat) : QString();
                for (auto& x : t.split('\n')) { l << x; tones.push_back(mk.color >= 0 || data_.shaded ? mixed(colorOf(mk), th.ink, 0.25) : th.ink); }
            }
            const bool single = !many;
            const double tall = l.size() * h;
            double y = std::max(cell.top(), cell.center().y() - tall / 2);
            if (live_ && over_ >= 0 && std::find(in.begin(), in.end(), over_) != in.end()) p.fillRect(cell, faint(th.hover, 0.7));
            for (int n = 0; n < l.size(); ++n, y += h) {
                if (y + h > cell.bottom() + 2) break;
                p.setPen(tones[n]);
                p.drawText(QRectF(cell.left() + 6, y, cell.width() - 13, h), (single ? Qt::AlignHCenter : Qt::AlignRight) | Qt::AlignVCenter, fm.elidedText(l[n], Qt::ElideRight, cell.width() - 13));
            }
            for (size_t n = 0; n < in.size(); ++n) { QRectF r = cell; if (in.size() > 1) { r.setTop(cell.top() + cell.height() * double(n) / double(in.size())); r.setHeight(cell.height() / double(in.size())); } spots_.push_back({r, r.center(), in[n], {}}); }
            continue;
        }
        const bool square = data_.mark == MarkKind::Square;
        if (in.size() == 1 || !data_.sized) {
            for (size_t n = 0; n < in.size(); ++n) {
                const ReportMark& mk = data_.marks[in[n]];
                QRectF c = cell;
                if (in.size() > 1) { const int cols = std::max(1, int(std::ceil(std::sqrt(double(in.size()) * cell.width() / cell.height())))), lines = int((in.size() + cols - 1) / cols); c = QRectF(cell.left() + double(n % cols) * cell.width() / cols, cell.top() + double(n / cols) * cell.height() / lines, cell.width() / cols, cell.height() / lines); }
                QColor color = colorOf(mk);
                if (data_.written && !data_.shaded && mk.color < 0) color = th.bar;
                if (live_ && over_ >= 0 && over_ != in[n]) color = mixed(color, th.bar, 0.25);
                QRectF r = c.adjusted(1, 1, -1, -1);
                if (data_.sized && largest > 0) { const double part = std::isnan(mk.size) ? 0 : std::sqrt(std::abs(mk.size) / largest), side = std::max(3.0, (std::min(c.width(), c.height()) - 4) * part); r = QRectF(c.center().x() - side / 2, c.center().y() - side / 2, side, side); }
                else if (!square) { const double side = std::min({c.width(), c.height(), h * 1.6}) - 4; r = QRectF(c.center().x() - side / 2, c.center().y() - side / 2, side, side); }
                p.setPen(Qt::NoPen);
                p.setBrush(color);
                if (square) p.drawRoundedRect(r, std::min(2.0, r.width() / 6), std::min(2.0, r.width() / 6)); else p.drawEllipse(r);
                spots_.push_back({r.width() < 10 ? c : r, r.center(), in[n], {}});
                QStringList l;
                if (!data_.xs.empty()) l << shown(mk.x[i], data_.xs[i].format); else if (!data_.ys.empty()) l << shown(mk.y[j], data_.ys[j].format);
                if (!mk.label.empty()) l << words(mk).split('\n');
                if (data_.sized) { if (!l.isEmpty() && fm.horizontalAdvance(l[0]) < r.width() - 4) inside(r, color, l); } else if (square) inside(r, color, l); else inside(c, th.bar, l);
            }
            continue;
        }
        if (square) {
            std::vector<int> order;
            std::vector<double> v;
            for (int m : in) if (data_.marks[m].size > 0) order.push_back(m);
            std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return data_.marks[a].size > data_.marks[b].size; });
            for (int m : order) v.push_back(data_.marks[m].size);
            const auto boxes = treemap(v, cell.adjusted(1, 1, -1, -1));
            for (size_t n = 0; n < order.size(); ++n) {
                const QRectF r = boxes[n].adjusted(0.8, 0.8, -0.8, -0.8);
                if (r.width() <= 0 || r.height() <= 0) continue;
                QColor color = colorOf(data_.marks[order[n]]);
                if (live_ && over_ >= 0 && over_ != order[n]) color = mixed(color, th.bar, 0.25);
                p.setPen(Qt::NoPen);
                p.setBrush(color);
                p.drawRoundedRect(r, 2, 2);
                spots_.push_back({r, r.center(), order[n], {}});
                if (!data_.marks[order[n]].label.empty()) inside(r.adjusted(2, 1, -2, -1), color, words(data_.marks[order[n]]).split('\n'));
            }
            continue;
        }
        const QRectF all = spread_.count(key) ? spread_.at(key) : QRectF(-1, -1, 2, 2);
        const double by = std::min((cell.width() - 8) / std::max(0.1, all.width()), (cell.height() - 8) / std::max(0.1, all.height()));
        for (int m : in) if (const auto at = packed_.find(m); at != packed_.end()) {
            const double r = std::max(0.02, std::sqrt(data_.marks[m].size / largest)) * by;
            const QPointF c = cell.center() + (at->second - all.center()) * by;
            QColor color = colorOf(data_.marks[m]);
            if (live_ && over_ >= 0 && over_ != m) color = mixed(color, th.bar, 0.25);
            p.setPen(Qt::NoPen);
            p.setBrush(color);
            p.drawEllipse(c, r, r);
            QPainterPath path;
            path.addEllipse(c, r, r);
            spots_.push_back({path.boundingRect(), c, m, path});
            if (!data_.marks[m].label.empty() && r > h) inside(QRectF(c.x() - r * 0.86, c.y() - r * 0.5, r * 1.72, r), color, words(data_.marks[m]).split('\n'));
        }
    }
}

// ---- the mouse and the keyboard ----

int ReportChart::at(const QPoint& q) const {
    const bool thin = data_.mark == MarkKind::Line || data_.mark == MarkKind::Area || data_.mark == MarkKind::Circle;
    int found = -1;
    double best = 16;
    for (auto& s : spots_) {
        if (!s.path.isEmpty()) { if (s.path.contains(q)) return s.mark; }
        else if (thin) { const double d = std::hypot(s.tip.x() - q.x(), s.tip.y() - q.y()), reach = std::max(best, 0.0); if ((s.at.contains(q) && d <= std::max(s.at.width() / 2, best)) || d < reach) if (d < best || (s.at.contains(q) && found < 0)) { best = std::min(d, best); found = s.mark; } }
        else if (s.at.contains(q)) found = s.mark;
    }
    return found;
}
QPoint ReportChart::markAt(int m) {
    viewport()->grab();
    for (auto& s : spots_) if (s.mark == m) return s.tip.toPoint();
    return {};
}
void ReportChart::tell(int m, const QPoint& q) {
    if (m < 0 || drag_) { QToolTip::hideText(); return; }
    const ReportMark& mk = data_.marks[m];
    QString t = "<table cellspacing='0' cellpadding='1'>";
    for (auto& [n, v] : data_.about(mk)) t += QString("<tr><td style='color:%1'>%2&nbsp;&nbsp;&nbsp;</td><td><b>%3</b></td></tr>").arg(Theme::current().mute.name(), qs(n).toHtmlEscaped(), qs(v).left(200).toHtmlEscaped());
    t += "</table>" + QString("<span style='color:%1'>%2</span>").arg(Theme::current().mute.name(), mk.rows.size() == 1 ? tr("1 row") : tr("%1 rows").arg(QLocale(QLocale::English).toString(int(mk.rows.size()))));
    QToolTip::showText(viewport()->mapToGlobal(q + QPoint(8, 8)), t, viewport());
}
bool ReportChart::viewportEvent(QEvent* e) {
    if (e->type() == QEvent::Leave) { if (!drag_ && over_ >= 0) over_ = -1; if (!drag_) QToolTip::hideText(); viewport()->update(); }
    if (e->type() == QEvent::Enter) viewport()->update();
    return QAbstractScrollArea::viewportEvent(e);
}
void ReportChart::mousePressEvent(QMouseEvent* e) {
    if (e->button() != Qt::LeftButton) return;
    if (dotsRect().contains(e->pos())) { menu(viewport()->mapToGlobal(dotsRect().bottomLeft())); return; }
    pressed_ = true;
    from_ = e->pos();
}
void ReportChart::mouseMoveEvent(QMouseEvent* e) {
    if (card && editing && pressed_ && (e->buttons() & Qt::LeftButton)) {
        if (!drag_ && (e->pos() - from_).manhattanLength() >= QApplication::startDragDistance()) { drag_ = true; over_ = -1; QToolTip::hideText(); viewport()->setCursor(Qt::ClosedHandCursor); viewport()->update(); }
        if (drag_) emit dragged(viewport()->mapToGlobal(e->pos()), false);
        return;
    }
    const int was = over_;
    over_ = at(e->pos());
    if (over_ != was) viewport()->update(); else viewport()->update(dotsRect());
    if (over_ != was || (over_ >= 0 && !QToolTip::isVisible())) tell(over_, e->pos());
    viewport()->setCursor(dotsRect().contains(e->pos()) || (over_ >= 0 && !(card && editing)) ? Qt::PointingHandCursor : Qt::ArrowCursor);
}
void ReportChart::choose(int m, const QPoint& q) {
    if (m < 0 || m >= int(data_.marks.size()) || data_.marks[m].rows.empty()) return;
    QStringList l;
    for (auto& [n, v] : data_.about(data_.marks[m])) l << tr("%1: %2").arg(qs(n), qs(v));
    QToolTip::hideText();
    emit rowsWanted(l.join(", "), data_.marks[m].rows, viewport()->mapToGlobal(q));
}
void ReportChart::mouseReleaseEvent(QMouseEvent* e) {
    if (e->button() != Qt::LeftButton || !pressed_) return;
    pressed_ = false;
    if (drag_) { drag_ = false; viewport()->setCursor(Qt::ArrowCursor); emit dragged(viewport()->mapToGlobal(e->pos()), true); return; }
    if (!viewport()->rect().contains(e->pos())) return;
    if (card && editing) { emit clicked(); return; }
    choose(at(e->pos()), e->pos());
}
void ReportChart::wheelEvent(QWheelEvent* e) {
    if ((card && !hasFocus()) || (!horizontalScrollBar()->maximum() && !verticalScrollBar()->maximum())) { e->ignore(); return; }  // the page scrolls
    QAbstractScrollArea::wheelEvent(e);
}
void ReportChart::keyPressEvent(QKeyEvent* e) {
    if (drag_ && e->key() == Qt::Key_Escape) { drag_ = pressed_ = false; viewport()->setCursor(Qt::ArrowCursor); emit dragged(QPoint(-100000, -100000), true); return; }
    const int n = int(data_.marks.size());
    auto go = [&](int m) { over_ = std::clamp(m, 0, n - 1); viewport()->update(); const QPoint q = markAt(over_); if (!q.isNull()) tell(over_, q); };
    switch (e->key()) {
        case Qt::Key_Left: case Qt::Key_Up: if (n) { go(over_ < 0 ? n - 1 : over_ - 1); return; } break;
        case Qt::Key_Right: case Qt::Key_Down: if (n) { go(over_ + 1); return; } break;
        case Qt::Key_Return: case Qt::Key_Enter: case Qt::Key_Space:
            if (card && editing) { emit clicked(); return; }
            if (over_ >= 0) { choose(over_, markAt(over_)); return; }
            break;
        default: break;
    }
    QWidget::keyPressEvent(e);
}
void ReportChart::contextMenuEvent(QContextMenuEvent* e) { menu(e->reason() == QContextMenuEvent::Keyboard ? viewport()->mapToGlobal(dotsRect().bottomLeft()) : e->globalPos()); }
void ReportChart::menu(const QPoint& q) {
    QToolTip::hideText();
    auto* m = new QMenu(this);
    m->setObjectName("chartMenu");
    m->setAttribute(Qt::WA_DeleteOnClose);
    const bool any = !data_.empty();
    if (card) {
        for (auto& n : data_.notes) m->addAction(fontMetrics().elidedText(qs(n), Qt::ElideRight, 380).replace('&', "&&"))->setEnabled(false);
        if (!data_.notes.empty()) m->addSeparator();
    }
    m->addAction(tr("Show the numbers..."), this, &ReportChart::showNumbers)->setEnabled(any);
    m->addAction(tr("Copy the numbers"), this, &ReportChart::copyNumbers)->setEnabled(any);
    m->addSeparator();
    m->addAction(tr("Copy as a picture"), this, &ReportChart::copyPicture);
    m->addAction(tr("Save as a picture..."), this, &ReportChart::savePicture);
    m->popup(q);
}

// ---- the same as a table, or as a picture ----

void ReportChart::showNumbers() {
    auto* d = new QDialog(window());
    d->setObjectName("chartNumbers");
    d->setAttribute(Qt::WA_DeleteOnClose);
    d->setWindowTitle(title_);
    auto* v = new QVBoxLayout(d);
    const auto rows = data_.table(false);
    const int n = std::min<int>(int(rows.size()) - 1, 5000), cols = int(rows[0].size());
    auto* t = new QTableWidget(n, cols);
    QStringList names;
    for (auto& x : rows[0]) names << qs(x);
    t->setHorizontalHeaderLabels(names);
    t->verticalHeader()->hide();
    t->setEditTriggers(QAbstractItemView::NoEditTriggers);
    const int words = int(data_.acrossNames.size() + data_.downNames.size() + !data_.colors.empty() + data_.detailNames.size());
    for (int r = 0; r < n; ++r) for (int c = 0; c < cols; ++c) { auto* i = new QTableWidgetItem(qs(rows[r + 1][c])); if (c >= words) i->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter); t->setItem(r, c, i); }
    t->resizeColumnsToContents();
    for (int c = 0; c < cols; ++c) t->setColumnWidth(c, std::min(320, t->columnWidth(c) + 14));
    t->horizontalHeader()->setStretchLastSection(true);
    v->addWidget(t);
    auto* row = new QHBoxLayout;
    auto* copy = new QPushButton(tr("Copy"));
    connect(copy, &QPushButton::clicked, this, &ReportChart::copyNumbers);
    auto* close = new QPushButton(tr("Close"));
    connect(close, &QPushButton::clicked, d, &QDialog::accept);
    row->addStretch(); row->addWidget(copy); row->addWidget(close);
    v->addLayout(row);
    d->resize(std::min(860, std::max(360, 200 + 110 * cols)), std::min(560, 130 + n * t->verticalHeader()->defaultSectionSize()));
    d->show();
}
void ReportChart::copyNumbers() {
    QStringList l;
    for (auto& r : data_.table(true)) { QStringList c; for (auto& x : r) c << qs(x).replace('\t', ' ').replace('\n', ' '); l << c.join('\t'); }
    QApplication::clipboard()->setText(l.join('\n'));
}
void ReportChart::copyPicture() { QApplication::clipboard()->setPixmap(picture(2)); }
void ReportChart::savePicture() {
    QString name = title_;
    for (QChar& c : name) if (QString("/\\:*?\"<>|").contains(c)) c = '-';
    QString file = QFileDialog::getSaveFileName(this, tr("Save as a picture"), Prefs::saveFolder() + "/" + name.left(80) + ".png", tr("PNG pictures (*.png)"));
    if (file.isEmpty()) return;
    if (!file.endsWith(".png", Qt::CaseInsensitive)) file += ".png";
    if (!picture(2).save(file, "PNG")) QMessageBox::warning(this, tr("Save as a picture"), tr("The picture couldn't be saved there."));
}
void ReportChart::setCard(bool edit, bool pick) { card = true; editing = edit; chosen = pick; setViewportMargins(3, 3, 3, 3); }
