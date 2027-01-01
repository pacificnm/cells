#include "chartview.h"

#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QDialog>
#include <QFileDialog>
#include <QHeaderView>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QTableWidget>
#include <QToolTip>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <numbers>
#include <set>

#include "format.h"
#include "parts.h"
#include "profiledialog.h"
#include "theme.h"

using namespace cells;

QString chartKindTitle(ChartKind k) {
    switch (k) {
        case ChartKind::Number: return QObject::tr("Number");
        case ChartKind::Column: return QObject::tr("Columns");
        case ChartKind::Bar: return QObject::tr("Bars");
        case ChartKind::Line: return QObject::tr("Line");
        case ChartKind::Area: return QObject::tr("Area");
        case ChartKind::Pie: return QObject::tr("Pie");
        case ChartKind::Donut: return QObject::tr("Doughnut");
        default: return QObject::tr("Scatter");
    }
}
QString chartKindIcon(ChartKind k) { return QString("chart") + chartKindName(k); }
// Checked for color blindness in this order, on the cards of both looks
QColor seriesColor(int slot, int rgb) {
    static const char* const light[kSeriesColors] = {"#257de0", "#f47230", "#00b894", "#f2a600", "#ee7fac", "#008a17", "#6a4ce2", "#ec4647"};
    static const char* const dark[kSeriesColors] = {"#338ced", "#e76624", "#00a888", "#d28e05", "#e24d8b", "#0aac23", "#9887ef", "#eb6263"};
    if (rgb >= 0) return QColor(QRgb(rgb));
    const bool d = Theme::current().dark;
    return slot < 0 ? QColor(d ? "#7c8894" : "#a3adb7") : QColor((d ? dark : light)[slot % kSeriesColors]);
}
static QFont bold(QFont f) { f.setWeight(QFont::DemiBold); return f; }
static QFont smaller(QFont f) { if (f.pointSizeF() > 0) f.setPointSizeF(f.pointSizeF() * 0.92); else f.setPixelSize(int(f.pixelSize() * 0.92)); return f; }
static QColor faint(QColor c, double a) { c.setAlphaF(float(a)); return c; }

ChartView::ChartView(QWidget* parent) : QWidget(parent) {
    setObjectName("chart");
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
}
void ChartView::setChart(const Workbook& wb, const PageItem& item, ChartData d) {
    chart_ = item.chart;
    data_ = std::move(d);
    title_ = qs(item.title.empty() ? chartTitle(wb, chart_) : item.title).replace('\n', ' ');
    text_ = qs(item.text).replace('\n', ' ');
    overSeries_ = overCategory_ = -1;
    // A row with several options counts for each, so the parts don't add up to the number of rows
    repeats_ = false;
    if (chart_.pie() || stacked()) {
        std::vector<int> all;
        for (auto& s : data_.series) for (auto& l : s.rows) all.insert(all.end(), l.begin(), l.end());
        std::sort(all.begin(), all.end());
        repeats_ = std::adjacent_find(all.begin(), all.end()) != all.end();
    }
    setAccessibleName(tr("%1, %2").arg(title_, chartKindTitle(chart_.kind)));
    QStringList l;
    if (!data_.value.empty()) l << qs(data_.value);
    for (int k = 0; k < std::min<int>(20, int(data_.labels.size())); ++k) l << about(-1, k);
    setAccessibleDescription(data_.problem.empty() ? l.join("; ") : qs(data_.problem));
    update();
}
bool ChartView::stacked() const { return data_.series.size() > 1 && chart_.split >= 0 && chart_.stack != Stack::Beside && (chart_.bars() || chart_.kind == ChartKind::Area); }
QString ChartView::shown(double v, const std::string& f) const {
    if (std::isnan(v)) return "\u2013";
    // Averages of whole numbers and the like don't need more than two places
    if (!f.empty() && f != "General") return qs(formatValue(Value::number(v), f));
    v = std::round(v * 100) / 100;
    return qs(formatValue(Value::number(v), std::abs(v) < 1000 ? "" : v == std::round(v) ? "#,##0" : "#,##0.00"));
}
// At a bar or the end of a line: cents only matter for small amounts
static std::string shorter(double v, std::string f) {
    if (std::abs(v) < 100 || f.find('%') != f.npos) return f;
    for (size_t p; (p = f.find(".0")) != f.npos;) { size_t e = p + 1; while (e < f.size() && f[e] == '0') ++e; f.erase(p, e - p); }
    return f;
}
QColor ChartView::colorOf(int s, int k) const {
    if (!data_.colors.empty() && k >= 0 && k < int(data_.colors.size())) return seriesColor(data_.colors[k].slot, data_.colors[k].rgb);
    return seriesColor(data_.series[s].slot, data_.series[s].rgb);
}

// ---- drawing ----

void ChartView::paintEvent(QPaintEvent*) { QPainter p(this); draw(p, size(), true); }
QPixmap ChartView::picture(qreal scale) {
    QPixmap px(size() * scale);
    px.setDevicePixelRatio(scale);
    px.fill(Theme::current().bar);
    QPainter p(&px);
    draw(p, size(), false);
    return px;
}
QRect ChartView::dots() const { const int s = fontMetrics().height() + 8; return {width() - s - 8, 9, s, s}; }
void ChartView::draw(QPainter& p, const QSize& size, bool live) {
    const Theme& th = Theme::current();
    live_ = live;
    marks_.clear();
    slices_.clear();
    plot_ = {};
    p.setRenderHint(QPainter::Antialiasing);
    p.setFont(font());
    if (live) {
        const bool on = (editing && chosen) || hasFocus();
        p.setPen(QPen(on ? th.acc : th.line, on ? 2 : 1));
        p.setBrush(th.bar);
        p.drawRoundedRect(QRectF(QPointF(0, 0), size).adjusted(1, 1, -1, -1), 9, 9);
    }
    QRectF in = QRectF(QPointF(0, 0), size).adjusted(16, 12, -16, -12);
    const QFontMetricsF fm(font());
    const double line = fm.height();
    const bool number = chart_.kind == ChartKind::Number;
    p.setFont(number ? font() : bold(font()));
    p.setPen(number ? th.mute : th.ink);
    p.drawText(QRectF(in.left(), in.top(), in.width() - (live ? dots().width() : 0), line + 2), Qt::AlignVCenter | Qt::AlignLeft, QFontMetricsF(p.font()).elidedText(title_, Qt::ElideRight, in.width() - (live ? dots().width() : 0)));
    in.setTop(in.top() + line + 4);
    p.setFont(font());
    p.setPen(th.mute);
    if (!text_.isEmpty() && !number) { p.drawText(QRectF(in.left(), in.top(), in.width(), line + 2), Qt::AlignVCenter | Qt::AlignLeft, fm.elidedText(text_, Qt::ElideRight, in.width())); in.setTop(in.top() + line + 4); }
    if (live && (underMouse() || hasFocus()) && !drag_) {
        const QRectF d = dots();
        p.setPen(Qt::NoPen);
        if (d.contains(mapFromGlobal(QCursor::pos()))) { p.setBrush(th.hover); p.drawRoundedRect(d, 5, 5); }
        p.setBrush(th.mute);
        for (int i : {-1, 0, 1}) p.drawEllipse(d.center() + QPointF(i * 5, 0), 1.7, 1.7);
    }
    if (!data_.problem.empty()) {
        p.setPen(th.mute);
        p.drawText(in, Qt::AlignCenter | Qt::TextWordWrap, qs(data_.problem));
        return;
    }
    if (number) { drawNumber(p, in); return; }
    if (!data_.notes.empty() && in.height() > 6 * line) {
        const QFont f = smaller(font());
        const QFontMetricsF s(f);
        QStringList l;
        for (auto& n : data_.notes) l << qs(n);
        p.setFont(f);
        p.setPen(th.mute);
        p.drawText(QRectF(in.left(), in.bottom() - s.height(), in.width(), s.height() + 1), Qt::AlignVCenter | Qt::AlignLeft, s.elidedText(l.join(' '), Qt::ElideRight, in.width()));
        in.setBottom(in.bottom() - s.height() - 6);
        p.setFont(font());
    }
    in.setTop(in.top() + 4);
    if (chart_.pie()) { drawPie(p, in); return; }
    if (data_.series.size() > 1 || data_.target || (chart_.kind == ChartKind::Scatter && chart_.split >= 0)) in.setTop(in.top() + drawLegend(p, in));
    if (in.height() < 2 * line || in.width() < 60) return;
    if (chart_.bars()) drawBars(p, in); else if (chart_.lines()) drawLines(p, in); else drawDots(p, in);
}
void ChartView::drawNumber(QPainter& p, QRectF in) {
    const Theme& th = Theme::current();
    const QFontMetricsF fm(font());
    const QString v = qs(data_.value);
    const double y = data_.series.empty() || data_.series[0].y.empty() ? NAN : data_.series[0].y[0];
    const bool meter = data_.target && *data_.target > 0 && !std::isnan(y);
    QFont f = bold(font());
    for (int px = int(fm.height() * 2); px > int(fm.height() * 0.8); --px) { f.setPixelSize(px); if (QFontMetricsF(f).horizontalAdvance(v) <= in.width()) break; }
    const QFontMetricsF big(f);
    p.setFont(f);
    p.setPen(th.ink);
    p.drawText(QRectF(in.left(), in.top(), in.width(), big.height()), Qt::AlignVCenter | Qt::AlignLeft, big.elidedText(v, Qt::ElideRight, in.width()));
    p.setFont(font());
    double at = in.top() + big.height() + 4;
    if (meter) {
        const QColor c = seriesColor(chart_.color);
        const QRectF bar(in.left(), at + 2, in.width(), 8);
        p.setPen(Qt::NoPen);
        p.setBrush(faint(c, 0.22));
        p.drawRoundedRect(bar, 4, 4);
        p.setBrush(c);
        if (const double part = std::clamp(y / *data_.target, 0.0, 1.0); part > 0) p.drawRoundedRect(QRectF(bar.left(), bar.top(), std::max(8.0, bar.width() * part), 8), 4, 4);
        at += 14;
    }
    QString under = text_;
    if (meter && data_.series[0].format.find('%') == std::string::npos) { const QString of = tr("%1% of %2").arg(std::floor(100 * y / *data_.target)).arg(shown(*data_.target, data_.series[0].format)); under = under.isEmpty() ? of : of + "  \u00B7  " + under; }
    if (!data_.notes.empty()) under = qs(data_.notes[0]);
    p.setPen(th.mute);
    if (at + fm.height() <= in.bottom() + 6) p.drawText(QRectF(in.left(), at, in.width(), fm.height() + 2), Qt::AlignVCenter | Qt::AlignLeft, fm.elidedText(under, Qt::ElideRight, in.width()));
}
double ChartView::drawLegend(QPainter& p, const QRectF& in) {
    const Theme& th = Theme::current();
    const QFontMetricsF fm(font());
    const double h = fm.height() + 4;
    const int lines = in.height() > 12 * h ? 2 : 1, n = int(data_.series.size());
    double x = in.left(), y = in.top();
    int line = 1;
    if (data_.target) {
        const QString t = tr("Target %1").arg(shown(*data_.target, data_.series[0].format));
        QPen pen(th.mute, 1.5);
        pen.setDashPattern({4, 2.7});
        pen.setCapStyle(Qt::FlatCap);
        p.setPen(pen);
        p.drawLine(QPointF(x, y + fm.height() / 2), QPointF(x + 16, y + fm.height() / 2));
        p.setPen(th.mute);
        p.drawText(QPointF(x + 21, y + fm.ascent()), t);
        x += 21 + fm.horizontalAdvance(t) + 14;
    }
    if (n > 1 || chart_.split >= 0) for (int i = 0; i < n; ++i) {
        const QString name = fm.elidedText(qs(data_.series[i].name), Qt::ElideRight, std::min(180.0, in.width() - 20));
        const double w = fm.horizontalAdvance(name) + 15;
        const QString more = tr("%1 more").arg(n - i);
        const bool last = i + 1 == n;
        if (x > in.left() && x + w + (line == lines && !last ? 14 + fm.horizontalAdvance(more) : 0) > in.right()) {
            if (line == lines) { p.setPen(th.mute); p.drawText(QPointF(x, y + fm.ascent()), more); break; }
            ++line; x = in.left(); y += h;
        }
        p.setPen(Qt::NoPen);
        p.setBrush(colorOf(i, -1));
        const double mid = y + fm.height() / 2;
        if (chart_.kind == ChartKind::Line) p.drawRoundedRect(QRectF(x, mid - 1.5, 11, 3), 1.5, 1.5);
        else if (chart_.kind == ChartKind::Scatter) p.drawEllipse(QPointF(x + 5, mid), 4, 4);
        else p.drawRoundedRect(QRectF(x, mid - 5, 10, 10), 2.5, 2.5);
        p.setPen(th.mute);
        p.drawText(QPointF(x + 15, y + fm.ascent()), name);
        x += w + 14;
    }
    return y + h + 6 - in.top();
}
void ChartView::drawPie(QPainter& p, QRectF in) {
    const Theme& th = Theme::current();
    const QFontMetricsF fm(font());
    const auto& s = data_.series[0];
    const int n = int(s.y.size());
    double total = 0;
    for (double y : s.y) total += y;
    if (!(total > 0)) return;
    const double h = fm.height() + 6;
    const QString most = "100%";
    double names = 0;
    for (auto& l : data_.labels) names = std::max(names, fm.horizontalAdvance(qs(l)));
    const bool beside = in.width() > in.height() * 1.15;
    const double legend = std::min(names + fm.horizontalAdvance(most) + 36, beside ? in.width() * 0.5 : in.width());
    const int lines = std::min(n, std::max(1, int((beside ? in.height() : in.height() * 0.45) / h)));
    QRectF round = beside ? in.adjusted(0, 0, -legend - 20, 0) : in.adjusted(0, 0, 0, -lines * h - 8);
    const double side = std::min({round.width(), round.height(), fm.height() * 22}) - 6;
    if (side < 24) return;
    round = QRectF(round.center().x() - side / 2, round.center().y() - side / 2, side, side);
    if (beside) round.moveLeft(std::max(in.left() + 3, in.left() + (in.width() - side - 24 - legend) / 2));
    const QPointF mid = round.center();
    plot_ = round;
    const double hole = chart_.kind == ChartKind::Donut ? side * 0.31 : 0;
    double at = 0;
    for (int i = 0; i < n; ++i) {
        const double part = s.y[i] / total;
        const bool lit = live_ && overCategory_ == i;
        const QRectF r = lit ? round.adjusted(-3, -3, 3, 3) : round;
        QPainterPath path;
        if (part >= 0.99999) { path.addEllipse(r); } else { path.moveTo(mid); path.arcTo(r, 90 - at * 360, -part * 360); path.closeSubpath(); }
        if (hole > 0) { QPainterPath cut; cut.addEllipse(mid, hole, hole); path = path.subtracted(cut); }
        // The gap between slices is a line in the color of the card
        p.setPen(part >= 0.99999 ? QPen(Qt::NoPen) : QPen(th.bar, 2, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
        p.setBrush(colorOf(0, i));
        p.drawPath(path);
        slices_.push_back({at, at + part});
        const double a = (at + part / 2) * 2 * std::numbers::pi, far = hole > 0 ? (hole + side / 2) / 2 : side * 0.32;
        const QPointF c = mid + QPointF(std::sin(a) * far, -std::cos(a) * far);
        marks_.push_back({QRectF(c - QPointF(2, 2), QSizeF(4, 4)), c, 0, i});
        at += part;
    }
    if (hole > 0 && chart_.numbers && !repeats_) {
        const bool counts = chart_.measures[0].calc == Calc::None || chart_.measures[0].calc == Calc::Sum || chart_.measures[0].calc == Calc::Filled || chart_.measures[0].calc == Calc::Checked || chart_.measures[0].calc == Calc::Unchecked;
        const double largest = total;
        QString t = shown(total, s.format);
        QFont f = bold(font());
        f.setPixelSize(int(std::clamp(hole * 0.5, 11.0, fm.height() * 1.9)));
        if (QFontMetricsF(f).horizontalAdvance(t) > hole * 1.7) t = qs(axisText(total >= 1000 ? std::round(total / std::pow(10, std::floor(std::log10(total)) - 2)) * std::pow(10, std::floor(std::log10(total)) - 2) : total, s.format, std::pow(10, std::floor(std::log10(largest)) - 2), largest));
        if (counts && QFontMetricsF(f).horizontalAdvance(t) <= hole * 1.8) { p.setFont(f); p.setPen(th.ink); p.drawText(QRectF(mid.x() - hole, mid.y() - hole, 2 * hole, 2 * hole), Qt::AlignCenter, t); }
        p.setFont(font());
    }
    // Every slice has its name and share next to its color
    const double left = beside ? round.right() + 24 : in.left() + std::max(0.0, (in.width() - legend) / 2), wide = beside ? std::min(legend, in.right() - left) : legend;
    double y = beside ? std::max(in.top(), in.center().y() - lines * h / 2) : round.bottom() + 10;
    for (int i = 0; i < lines; ++i, y += h) {
        const bool rest = i + 1 == lines && lines < n;
        if (rest) { p.setPen(th.mute); p.drawText(QRectF(left + 16, y, wide - 16, h), Qt::AlignVCenter | Qt::AlignLeft, tr("%1 more").arg(n - i)); break; }
        p.setPen(Qt::NoPen);
        p.setBrush(colorOf(0, i));
        p.drawRoundedRect(QRectF(left, y + h / 2 - 5, 10, 10), 2.5, 2.5);
        const double part = 100 * s.y[i] / total;
        const QString share = part > 0 && part < 1 ? tr("<1%") : QString::number(std::lround(part)) + "%";
        const double w = fm.horizontalAdvance(most) + 2;
        p.setPen(th.mute);
        p.drawText(QRectF(left + 16, y, wide - 16 - w - 8, h), Qt::AlignVCenter | Qt::AlignLeft, fm.elidedText(qs(data_.labels[i]), Qt::ElideRight, wide - 16 - w - 8));
        p.setPen(th.ink);
        p.drawText(QRectF(left + wide - w, y, w, h), Qt::AlignVCenter | Qt::AlignRight, share);
    }
}
// Where the axis of the values goes from and to, and the lines on it.
std::vector<double> ChartView::ticksFor(double length, double line, bool zero, double* low, double* high) const {
    double lo = INFINITY, hi = -INFINITY;
    bool whole = true;
    const size_t n = data_.labels.size();
    auto take = [&](double v) { if (std::isnan(v)) return; lo = std::min(lo, v); hi = std::max(hi, v); whole = whole && v == std::floor(v); };
    if (stacked()) for (size_t k = 0; k < n; ++k) {
        double up = 0, down = 0;
        for (auto& s : data_.series) if (!std::isnan(s.y[k])) { (s.y[k] < 0 ? down : up) += s.y[k]; whole = whole && s.y[k] == std::floor(s.y[k]); }
        if (chart_.stack == Stack::Share) { const double all = up - down; whole = false; if (all > 0) { up /= all; down /= all; } }
        lo = std::min(lo, down); hi = std::max(hi, up);
    } else for (auto& s : data_.series) for (double v : s.y) take(v);
    if (data_.target && !(stacked() && chart_.stack == Stack::Share)) { lo = std::min(lo, *data_.target); hi = std::max(hi, *data_.target); }
    if (zero || lo > hi || lo < 0 || hi - lo > 0.2 * std::abs(hi)) { lo = std::min(lo, 0.0); hi = std::max(hi, 0.0); }
    const std::string& f = data_.series[0].format;
    auto t = axisTicks(lo, hi, std::clamp(int(length / line), 1, 8), whole && f.find('%') == f.npos);
    *low = t.front();
    *high = t.back();
    return t;
}
double ChartView::namesHeight(const QRectF& in, double band, const QFontMetricsF& fm) const {
    if (data_.dates) return fm.height() + 6;
    double most = 0;
    for (auto& t : data_.ticks) most = std::max(most, fm.horizontalAdvance(qs(t)));
    return band >= std::min(most + 6, fm.height() * 3.4) ? fm.height() + 6 : std::min({most + 8, in.height() * 0.35, fm.height() * 6});
}
void ChartView::names(QPainter& p, const QRectF& plot, double band, double tall) {
    const Theme& th = Theme::current();
    const QFontMetricsF fm(font());
    const int n = int(data_.ticks.size());
    double most = 0;
    for (auto& t : data_.ticks) most = std::max(most, fm.horizontalAdvance(qs(t)));
    p.setPen(th.mute);
    const double top = plot.bottom() + 5;
    if (data_.dates || band >= std::min(most + 6, fm.height() * 3.4)) {
        const int every = data_.dates ? std::max(1, int(std::ceil((most + 12) / band))) : 1;
        for (int i = 0; i < n; i += every) {
            const double w = data_.dates ? most + 4 : band - 4;
            double x = plot.left() + (i + 0.5) * band - w / 2;
            if (data_.dates) x = std::clamp(x, 0.0, std::max(0.0, width() - w - 4));
            p.drawText(QRectF(x, top, w, fm.height() + 1), Qt::AlignCenter, fm.elidedText(qs(data_.ticks[i]), Qt::ElideRight, w));
        }
        return;
    }
    // Written upwards where they are too long to be beside each other
    const int every = std::max(1, int(std::ceil(fm.height() / band)));
    for (int i = 0; i < n; i += every) {
        p.save();
        p.translate(plot.left() + (i + 0.5) * band - fm.height() / 2, top + tall - 6);
        p.rotate(-90);
        p.drawText(QRectF(0, 0, tall - 6, fm.height()), Qt::AlignVCenter | Qt::AlignRight, fm.elidedText(qs(data_.ticks[i]), Qt::ElideRight, tall - 6));
        p.restore();
    }
}
void ChartView::drawTarget(QPainter& p, const QRectF& plot, double at, bool upright) {
    QPen pen(Theme::current().mute, 1.5);
    pen.setDashPattern({4, 2.7});
    pen.setCapStyle(Qt::FlatCap);
    p.setPen(pen);
    if (upright) p.drawLine(QPointF(at, plot.top()), QPointF(at, plot.bottom())); else p.drawLine(QPointF(plot.left(), at), QPointF(plot.right(), at));
}
void ChartView::drawBars(QPainter& p, QRectF in) {
    const Theme& th = Theme::current();
    const QFontMetricsF fm(font());
    const int n = int(data_.labels.size()), m = int(data_.series.size());
    const bool flat = chart_.kind == ChartKind::Bar, pile = stacked(), share = pile && chart_.stack == Stack::Share;
    const std::string format = share ? "0%" : data_.series[0].format;
    double lo = 0, hi = 1;
    QRectF plot = in;
    std::vector<double> ticks;
    if (flat) {
        double most = 0;
        for (auto& l : data_.ticks) most = std::max(most, fm.horizontalAdvance(qs(l)));
        plot.setLeft(in.left() + std::min(most, in.width() * 0.35) + 8);
        plot.setBottom(in.bottom() - fm.height() - 5);
        double tail = 6;
        if (chart_.numbers && !share && !repeats_) for (size_t k = 0; k < data_.labels.size(); ++k) {
            double sum = 0;
            for (auto& s : data_.series) if (const double v = s.y[k]; v > 0) { sum += v; if (!pile) tail = std::max(tail, fm.horizontalAdvance(shown(v, shorter(v, format))) + 8); }
            if (pile) tail = std::max(tail, fm.horizontalAdvance(shown(sum, shorter(sum, format))) + 8);
        }
        plot.setRight(in.right() - (tail < plot.width() * 0.35 ? tail : 6));
        ticks = ticksFor(plot.width(), fm.height() * 5, true, &lo, &hi);
    } else {
        plot.setTop(in.top() + fm.height() * (chart_.numbers && !share ? 1.1 : 0.5));
        plot.setBottom(in.bottom() - fm.height() - 6);
        ticks = ticksFor(plot.height(), fm.height() * 2.6, true, &lo, &hi);
    }
    const double step = ticks.size() > 1 ? ticks[1] - ticks[0] : 1, largest = std::max(std::abs(lo), std::abs(hi));
    if (!flat) {
        double most = 0;
        for (double t : ticks) most = std::max(most, fm.horizontalAdvance(qs(axisText(t, format, step, largest))));
        plot.setLeft(in.left() + most + 10);
        plot.setBottom(in.bottom() - namesHeight(in, plot.width() / n, fm));
    }
    if (plot.width() < 20 || plot.height() < 16) return;
    plot_ = plot;
    const double band = band_ = (flat ? plot.height() : plot.width()) / n;
    auto at = [&](double v) { const double f = (v - lo) / (hi - lo); return flat ? plot.left() + f * plot.width() : plot.bottom() - f * plot.height(); };
    if (live_ && overCategory_ >= 0 && overCategory_ < n) p.fillRect(flat ? QRectF(plot.left(), plot.top() + overCategory_ * band, plot.width(), band) : QRectF(plot.left() + overCategory_ * band, plot.top(), band, plot.height()), faint(th.hover, 0.7));
    for (double t : ticks) {
        const double q = std::round(at(t)) + 0.5;
        p.setPen(QPen(std::abs(t) < step * 1e-9 ? th.dark ? QColor("#55606b") : QColor("#b7bfc7") : th.grid, 1));
        if (flat) p.drawLine(QPointF(q, plot.top()), QPointF(q, plot.bottom())); else p.drawLine(QPointF(plot.left(), q), QPointF(plot.right(), q));
        p.setPen(th.mute);
        const QString s = qs(axisText(t, format, step, largest));
        if (flat) { const double w = fm.horizontalAdvance(s) + 2; p.drawText(QRectF(std::min(q - w / 2, in.right() - w), plot.bottom() + 4, w, fm.height()), Qt::AlignCenter, s); }
        else p.drawText(QRectF(in.left(), q - fm.height() / 2, plot.left() - in.left() - 8, fm.height()), Qt::AlignVCenter | Qt::AlignRight, s);
    }
    if (flat) {
        p.setPen(th.mute);
        const int every = std::max(1, int(std::ceil(fm.height() / band)));
        for (int i = 0; i < n; i += every) p.drawText(QRectF(in.left(), plot.top() + (i + 0.5) * band - fm.height() / 2, plot.left() - in.left() - 8, fm.height()), Qt::AlignVCenter | Qt::AlignRight, fm.elidedText(qs(data_.ticks[i]), Qt::ElideRight, plot.left() - in.left() - 8));
    } else names(p, plot, band, in.bottom() - plot.bottom());
    const int side = pile ? 1 : m;
    const double gap = band > 8 * side ? 2 : band > 3 * side ? 1 : 0, thick = std::max(1.0, std::min(28.0, (band * (n == 1 ? 0.5 : 0.78) - gap * (side - 1)) / side));
    auto bar = [&](double from, double to, double cross, int s, int k, bool end) {  // along the value axis, then across it
        QRectF r = flat ? QRectF(QPointF(std::min(from, to), cross), QPointF(std::max(from, to), cross + thick)) : QRectF(QPointF(cross, std::min(from, to)), QPointF(cross + thick, std::max(from, to)));
        const double round = end ? std::min({4.0, thick / 2, std::abs(to - from)}) : 0;
        QColor c = colorOf(s, k);
        if (live_ && overSeries_ >= 0 && (overSeries_ != s || overCategory_ != k)) c = faint(c, 0.55);
        p.setPen(Qt::NoPen);
        p.setBrush(c);
        QPainterPath path;
        path.setFillRule(Qt::WindingFill);
        if (round > 0.5) {  // only the end is round
            path.addRoundedRect(r, round, round);
            if (flat) path.addRect(QRectF(to > from ? r.left() : r.left() + round, r.top(), r.width() - round, r.height())); else path.addRect(QRectF(r.left(), to < from ? r.top() + round : r.top(), r.width(), r.height() - round));
        } else path.addRect(r);
        p.drawPath(path);
        marks_.push_back({r, r.center(), s, k});
    };
    auto label = [&](double v, double tip, double cross, double room, bool up) {
        const QString s = shown(v, shorter(v, format));
        const double w = fm.horizontalAdvance(s);
        QRectF r = flat ? QRectF(up ? tip + 5 : tip - 5 - w, cross + thick / 2 - fm.height() / 2, w + 1, fm.height()) : QRectF(cross + thick / 2 - w / 2, up ? tip - fm.height() - 1 : tip + 1, w + 1, fm.height());
        if (flat ? (room < fm.height() || r.right() > in.right() + 2 || r.left() < plot.left()) : (w + 4 > room || r.top() < in.top() - 2 || r.bottom() > plot.bottom() + 1)) return;
        p.setPen(th.ink);
        p.drawText(r, Qt::AlignCenter, s);
    };
    for (int k = 0; k < n; ++k) {
        const double start = (flat ? plot.top() : plot.left()) + k * band + (band - side * thick - (side - 1) * gap) / 2;
        if (!pile) {
            for (int s = 0; s < m; ++s) {
                const double v = data_.series[s].y[k], cross = start + s * (thick + gap);
                if (std::isnan(v)) continue;
                double to = at(v);
                if (v && std::abs(to - at(0)) < 1) to = at(0) + (flat == (v > 0) ? 1 : -1);  // small, but there
                if (v) bar(at(0), to, cross, s, k, true); else marks_.push_back({flat ? QRectF(at(0), cross, 3, thick) : QRectF(cross, at(0) - 3, thick, 3), flat ? QPointF(at(0) + 1, cross + thick / 2) : QPointF(cross + thick / 2, at(0) - 1), s, k});
                if (chart_.numbers) label(v, to, cross, m == 1 ? band : thick + gap, v >= 0);
            }
            continue;
        }
        double up = 0, down = 0, all = 0;
        int last[2] = {-1, -1};
        for (int s = 0; s < m; ++s) if (const double v = data_.series[s].y[k]; !std::isnan(v) && v) { all += std::abs(v); last[v < 0] = s; }
        for (int s = 0; s < m; ++s) {
            double v = data_.series[s].y[k];
            if (std::isnan(v) || !v) continue;
            if (share) v /= all;
            double& sum = v < 0 ? down : up;
            const double a = at(sum), b = at(sum + v);
            const bool end = last[v < 0] == s;
            const double cut = !end && std::abs(b - a) > 3 ? (b > a ? -2 : 2) : 0;  // the gap between parts
            bar(a, b + cut, start, s, k, end);
            sum += v;
        }
        const Calc c = chart_.measures[0].calc;
        if (chart_.numbers && !share && !repeats_ && !down && up && (c == Calc::None || c == Calc::Sum)) label(up, at(up), start, band, true);
    }
    if (data_.target && !share) drawTarget(p, plot, at(*data_.target), flat);
}
void ChartView::drawLines(QPainter& p, QRectF in) {
    const Theme& th = Theme::current();
    const QFontMetricsF fm(font());
    const int n = int(data_.labels.size()), m = int(data_.series.size());
    const bool area = chart_.kind == ChartKind::Area, pile = stacked(), share = pile && chart_.stack == Stack::Share;
    const std::string format = share ? "0%" : data_.series[0].format;
    QRectF plot = in;
    plot.setTop(in.top() + fm.height() * 0.5);
    plot.setBottom(in.bottom() - fm.height() - 6);
    double lo = 0, hi = 1;
    const auto ticks = ticksFor(plot.height(), fm.height() * 2.6, area, &lo, &hi);
    const double step = ticks.size() > 1 ? ticks[1] - ticks[0] : 1, largest = std::max(std::abs(lo), std::abs(hi));
    double most = 0;
    for (double t : ticks) most = std::max(most, fm.horizontalAdvance(qs(axisText(t, format, step, largest))));
    plot.setLeft(in.left() + most + 10);
    // The last number is written after the end of its line
    std::vector<std::pair<double, int>> ends;
    double tail = 6;
    auto lastOf = [&](int s) { for (int k = n - 1; k >= 0; --k) if (!std::isnan(data_.series[s].y[k])) return k; return -1; };
    if (chart_.numbers && !pile && m <= 4) for (int s = 0; s < m; ++s) if (const int k = lastOf(s); k == n - 1) tail = std::max(tail, fm.horizontalAdvance(shown(data_.series[s].y[k], shorter(data_.series[s].y[k], format))) + 12);
    if (tail > in.width() * 0.25) tail = 6;
    if (tail > 6) {  // lines that end close together are told apart by the box under the mouse
        std::vector<double> e;
        for (int s = 0; s < m; ++s) if (lastOf(s) == n - 1) e.push_back(data_.series[s].y[n - 1]);
        std::sort(e.begin(), e.end());
        for (size_t i = 1; i < e.size(); ++i) if ((e[i] - e[i - 1]) / (hi - lo) * plot.height() < fm.height() * 1.1) tail = 6;
    }
    const double half = (plot.width() - tail) / n / 2;
    plot.setRight(in.right() - std::max(0.0, tail - half));
    plot.setBottom(in.bottom() - namesHeight(in, plot.width() / n, fm));
    if (plot.width() < 20 || plot.height() < 16) return;
    plot_ = plot;
    const double band = band_ = plot.width() / n;
    auto y = [&](double v) { return plot.bottom() - (v - lo) / (hi - lo) * plot.height(); };
    auto x = [&](int k) { return plot.left() + (k + 0.5) * band; };
    for (double t : ticks) {
        const double q = std::round(y(t)) + 0.5;
        p.setPen(QPen(std::abs(t) < step * 1e-9 ? th.dark ? QColor("#55606b") : QColor("#b7bfc7") : th.grid, 1));
        p.drawLine(QPointF(plot.left(), q), QPointF(plot.right(), q));
        p.setPen(th.mute);
        p.drawText(QRectF(in.left(), q - fm.height() / 2, plot.left() - in.left() - 8, fm.height()), Qt::AlignVCenter | Qt::AlignRight, qs(axisText(t, format, step, largest)));
    }
    names(p, plot, band, in.bottom() - plot.bottom());
    if (live_ && overCategory_ >= 0 && overCategory_ < n) { p.setPen(QPen(th.mute, 1)); const double q = std::round(x(overCategory_)) + 0.5; p.drawLine(QPointF(q, plot.top()), QPointF(q, plot.bottom())); }
    if (data_.target && !share) drawTarget(p, plot, y(*data_.target), false);
    std::vector<double> under(n, 0), all(n, 0);
    if (pile) for (auto& s : data_.series) for (int k = 0; k < n; ++k) all[k] += std::isnan(s.y[k]) ? 0 : std::abs(s.y[k]);
    const double floor = y(std::clamp(0.0, lo, hi));
    std::vector<std::vector<QPointF>> at(m, std::vector<QPointF>(n));
    for (int s = 0; s < m; ++s) {
        const auto& v = data_.series[s].y;
        const QColor c = colorOf(s, -1);
        std::vector<QPointF> base(n);
        for (int k = 0; k < n; ++k) {
            base[k] = {x(k), pile ? y(under[k]) : floor};
            if (std::isnan(v[k])) { at[s][k] = {NAN, NAN}; continue; }
            if (pile) under[k] += share ? (all[k] ? std::abs(v[k]) / all[k] : 0) : v[k];
            at[s][k] = {x(k), y(pile ? under[k] : v[k])};
        }
        for (int a = 0; a < n;) {  // from one hole to the next
            if (std::isnan(at[s][a].x())) { ++a; continue; }
            int b = a;
            while (b + 1 < n && !std::isnan(at[s][b + 1].x())) ++b;
            QPainterPath path(at[s][a]);
            for (int k = a + 1; k <= b; ++k) path.lineTo(at[s][k]);
            if (area && b > a) {
                QPainterPath fill = path;
                for (int k = b; k >= a; --k) fill.lineTo(base[k]);
                fill.closeSubpath();
                p.fillPath(fill, faint(c, pile ? 0.3 : 0.14));
            }
            p.setPen(QPen(c, 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.setBrush(Qt::NoBrush);
            p.drawPath(path);
            if (a == b && band < 14) { p.setPen(Qt::NoPen); p.setBrush(c); p.drawEllipse(at[s][a], 2.5, 2.5); }
            a = b + 1;
        }
    }
    for (int s = 0; s < m; ++s) for (int k = 0; k < n; ++k) {
        const QPointF q = at[s][k];
        if (std::isnan(q.x())) continue;
        const bool lit = live_ && overCategory_ == k;
        if (lit || (band >= 14 && (!pile || band >= 30)) || (!pile && k == lastOf(s))) {
            p.setPen(QPen(th.bar, 2));
            p.setBrush(colorOf(s, -1));
            p.drawEllipse(q, lit ? 6 : 5, lit ? 6 : 5);
        }
        marks_.push_back({QRectF(q - QPointF(8, 8), QSizeF(16, 16)), q, s, k});
        if (k == n - 1) ends.push_back({q.y(), s});
    }
    if (tail > 6) {
        p.setPen(th.ink);
        for (auto& [q, s] : ends) p.drawText(QRectF(x(n - 1) + 9, q - fm.height() / 2, tail, fm.height()), Qt::AlignVCenter | Qt::AlignLeft, shown(data_.series[s].y[n - 1], shorter(data_.series[s].y[n - 1], format)));
    }
}
void ChartView::drawDots(QPainter& p, QRectF in) {
    const Theme& th = Theme::current();
    const QFontMetricsF fm(font());
    double x0 = INFINITY, x1 = -INFINITY, y0 = INFINITY, y1 = -INFINITY;
    for (auto& s : data_.series) for (auto& q : s.points) { x0 = std::min(x0, q.x); x1 = std::max(x1, q.x); y0 = std::min(y0, q.y); y1 = std::max(y1, q.y); }
    if (x0 > x1) return;
    auto near0 = [](double& lo, double& hi) { if (lo > 0 && lo < hi * 0.5) lo = 0; if (hi < 0 && hi > lo * 0.5) hi = 0; };
    near0(x0, x1); near0(y0, y1);
    const std::string &fx = data_.acrossFormat, &fy = data_.series[0].format;
    // What each direction is: the numbers up at the top, the numbers across at the end
    p.setPen(th.mute);
    p.drawText(QRectF(in.left(), in.top(), in.width(), fm.height()), Qt::AlignLeft | Qt::AlignVCenter, fm.elidedText(tr("Up: %1").arg(qs(data_.up)), Qt::ElideRight, in.width()));
    QRectF plot = in.adjusted(0, fm.height() + 8, -6, -2 * fm.height() - 8);
    const auto ty = axisTicks(y0, y1, std::clamp(int(plot.height() / (fm.height() * 2.6)), 1, 8)), tx = axisTicks(x0, x1, std::clamp(int(plot.width() / (fm.height() * 5)), 1, 10));
    const double sy = ty.size() > 1 ? ty[1] - ty[0] : 1, sx = tx.size() > 1 ? tx[1] - tx[0] : 1, my = std::max(std::abs(ty.front()), std::abs(ty.back())), mx = std::max(std::abs(tx.front()), std::abs(tx.back()));
    double most = 0;
    for (double t : ty) most = std::max(most, fm.horizontalAdvance(qs(axisText(t, fy, sy, my))));
    plot.setLeft(in.left() + most + 10);
    if (plot.width() < 20 || plot.height() < 16) return;
    plot_ = plot;
    auto x = [&](double v) { return plot.left() + (v - tx.front()) / (tx.back() - tx.front()) * plot.width(); };
    auto y = [&](double v) { return plot.bottom() - (v - ty.front()) / (ty.back() - ty.front()) * plot.height(); };
    for (double t : ty) {
        const double q = std::round(y(t)) + 0.5;
        p.setPen(QPen(th.grid, 1));
        p.drawLine(QPointF(plot.left(), q), QPointF(plot.right(), q));
        p.setPen(th.mute);
        p.drawText(QRectF(in.left(), q - fm.height() / 2, plot.left() - in.left() - 8, fm.height()), Qt::AlignVCenter | Qt::AlignRight, qs(axisText(t, fy, sy, my)));
    }
    for (double t : tx) {
        const double q = std::round(x(t)) + 0.5;
        p.setPen(QPen(th.grid, 1));
        p.drawLine(QPointF(q, plot.top()), QPointF(q, plot.bottom()));
        const QString s = qs(axisText(t, fx, sx, mx));
        const double w = fm.horizontalAdvance(s) + 2;
        p.setPen(th.mute);
        p.drawText(QRectF(std::min(q - w / 2, in.right() - w), plot.bottom() + 4, w, fm.height()), Qt::AlignCenter, s);
    }
    p.drawText(QRectF(plot.left(), in.bottom() - fm.height(), plot.width(), fm.height()), Qt::AlignVCenter | Qt::AlignRight, fm.elidedText(tr("Across: %1").arg(qs(data_.across)), Qt::ElideRight, plot.width()));
    size_t total = 0;
    for (auto& s : data_.series) total += s.points.size();
    const double r = total > 2000 ? 2.5 : total > 400 ? 3.5 : 5;
    for (int s = 0; s < int(data_.series.size()); ++s) {
        p.setPen(total > 2000 ? QPen(Qt::NoPen) : QPen(th.bar, total > 400 ? 1 : 2));
        p.setBrush(faint(colorOf(s, -1), total > 2000 ? 0.6 : 0.9));
        for (int k = 0; k < int(data_.series[s].points.size()); ++k) {
            const auto& v = data_.series[s].points[k];
            const QPointF q(x(v.x), y(v.y));
            p.drawEllipse(q, r, r);
            marks_.push_back({QRectF(q - QPointF(r, r), QSizeF(2 * r, 2 * r)), q, s, k});
        }
    }
    if (live_ && overSeries_ >= 0) for (auto& k : marks_) if (k.series == overSeries_ && k.category == overCategory_) { p.setPen(QPen(th.ink, 2)); p.setBrush(colorOf(k.series, -1)); p.drawEllipse(k.tip, r + 2, r + 2); break; }
}

// ---- pointing at things ----

void ChartView::point(const QPoint& at) {
    int s = -1, k = -1;
    if (chart_.pie() && !slices_.empty()) {
        const QPointF d = at - plot_.center();
        const double far = std::hypot(d.x(), d.y()), out = plot_.width() / 2;
        if (far <= out + 3 && far >= (chart_.kind == ChartKind::Donut ? plot_.width() * 0.31 : 0)) {
            double a = std::atan2(d.x(), -d.y()) / (2 * std::numbers::pi);
            if (a < 0) a += 1;
            for (int i = 0; i < int(slices_.size()); ++i) if (a >= slices_[i].from && a < slices_[i].to) { s = 0; k = i; }
        }
    } else if (chart_.kind == ChartKind::Scatter) {
        double best = 14;
        for (auto& m : marks_) if (const double d = std::hypot(m.tip.x() - at.x(), m.tip.y() - at.y()); d < best) { best = d; s = m.series; k = m.category; }
    } else if (band_ > 0 && plot_.adjusted(-2, -2, 2, 2).contains(at)) {
        k = std::clamp(int((chart_.kind == ChartKind::Bar ? at.y() - plot_.top() : at.x() - plot_.left()) / band_), 0, std::max(0, int(data_.labels.size()) - 1));
        double best = 12;
        for (auto& m : marks_) if (m.category == k) {
            if (chart_.bars() ? m.at.adjusted(-1, -1, 1, 1).contains(at) : false) s = m.series;
            if (chart_.lines()) if (const double d = std::hypot(m.tip.x() - at.x(), m.tip.y() - at.y()); d < best) { best = d; s = m.series; }
        }
    }
    if (data_.labels.empty() && chart_.kind != ChartKind::Scatter) k = s = -1;
    if (s != overSeries_ || k != overCategory_) { overSeries_ = s; overCategory_ = k; update(); }
}
QString ChartView::about(int s, int k) const {  // in words, without formatting
    if (chart_.kind == ChartKind::Scatter) {
        if (s < 0) return {};
        const auto& q = data_.series[s].points[k];
        return tr("%1 %2, %3 %4").arg(qs(data_.across), shown(q.x, data_.acrossFormat), qs(data_.up), shown(q.y, data_.series[s].format));
    }
    if (k < 0 || k >= int(data_.labels.size())) return {};
    QStringList l;
    for (int i = 0; i < int(data_.series.size()); ++i) if (s < 0 || i == s) l << (data_.series.size() == 1 ? shown(data_.series[i].y[k], data_.series[i].format) : tr("%1 %2").arg(qs(data_.series[i].name), shown(data_.series[i].y[k], data_.series[i].format)));
    return qs(data_.labels[k]) + ": " + l.join(", ");
}
void ChartView::tell(const QPoint& at) {
    if (overCategory_ < 0 || drag_) { QToolTip::hideText(); return; }
    auto row = [&](const QColor& c, const QString& name, const QString& value, bool strong) {
        return QString("<tr><td style='color:%1'>\u25A0&nbsp;</td><td>%2%3%4&nbsp;&nbsp;</td><td align='right'><b>%5</b></td></tr>").arg(c.name(), strong ? "<b>" : "", name.toHtmlEscaped(), strong ? "</b>" : "", value.toHtmlEscaped());
    };
    QString t = "<table cellspacing='0' cellpadding='1'>";
    if (chart_.kind == ChartKind::Scatter) {
        if (overSeries_ < 0 || overSeries_ >= int(data_.series.size()) || overCategory_ >= int(data_.series[overSeries_].points.size())) return;
        const auto& s = data_.series[overSeries_];
        const auto& q = s.points[overCategory_];
        if (chart_.split >= 0) t = "<b>" + qs(s.name).toHtmlEscaped() + "</b>" + t;
        t += row(colorOf(overSeries_, -1), qs(data_.across), shown(q.x, data_.acrossFormat), false) + row(colorOf(overSeries_, -1), qs(data_.up), shown(q.y, s.format), false);
    } else {
        const int k = overCategory_;
        if (k >= int(data_.labels.size())) return;
        t = "<b>" + qs(data_.labels[k]).left(200).toHtmlEscaped() + "</b>" + t;
        double all = 0;
        for (auto& s : data_.series) if (!std::isnan(s.y[k])) all += std::abs(s.y[k]);
        if (chart_.pie()) { double sum = 0; for (double y : data_.series[0].y) sum += y; t += row(colorOf(0, k), qs(data_.series[0].name), shown(data_.series[0].y[k], data_.series[0].format), false) + row(colorOf(0, k), tr("Share"), QString::number(100 * data_.series[0].y[k] / sum, 'f', 1) + "%", false); }
        else {
            const int n = int(data_.series.size());
            for (int j = 0; j < n; ++j) {
                const int i = stacked() && chart_.kind != ChartKind::Bar ? n - 1 - j : j;  // in the order they are piled up
                const double v = data_.series[i].y[k];
                if (std::isnan(v) || (stacked() && !v)) continue;
                t += row(colorOf(i, k), qs(data_.series[i].name), shown(v, data_.series[i].format) + (stacked() && chart_.stack == Stack::Share && all > 0 ? QString(" (%1%)").arg(std::lround(100 * std::abs(v) / all)) : QString()), i == overSeries_ && n > 1);
            }
            if (data_.target) t += row(Theme::current().mute, tr("Target"), shown(*data_.target, data_.series[0].format), false);
        }
    }
    QToolTip::showText(mapToGlobal(at + QPoint(6, 6)), t + "</table>", this);
}
std::vector<int> ChartView::rowsOf(int s, int k) const {
    if (chart_.kind == ChartKind::Number) return data_.series.empty() || data_.series[0].rows.empty() ? std::vector<int>() : data_.series[0].rows[0];
    if (k < 0) return {};
    if (chart_.kind == ChartKind::Scatter) return s < 0 ? std::vector<int>() : std::vector<int>{data_.series[s].points[k].row};
    std::set<int> all;
    for (int i = 0; i < int(data_.series.size()); ++i) if (s < 0 || i == s) all.insert(data_.series[i].rows[k].begin(), data_.series[i].rows[k].end());
    return {all.begin(), all.end()};
}
QPoint ChartView::markAt(int s, int k) {
    if (marks_.empty()) grab();
    for (auto& m : marks_) if (m.series == s && m.category == k) return m.tip.toPoint();
    return {};
}
void ChartView::mousePressEvent(QMouseEvent* e) {
    if (e->button() != Qt::LeftButton) return;
    if (dots().contains(e->pos())) { menu(mapToGlobal(dots().bottomLeft())); return; }
    pressed_ = true;
    from_ = e->pos();
}
void ChartView::mouseMoveEvent(QMouseEvent* e) {
    if (editing && pressed_ && (e->buttons() & Qt::LeftButton)) {
        if (!drag_ && (e->pos() - from_).manhattanLength() >= QApplication::startDragDistance()) { drag_ = true; overSeries_ = overCategory_ = -1; QToolTip::hideText(); setCursor(Qt::ClosedHandCursor); update(); }
        if (drag_) emit dragged(mapToGlobal(e->pos()), false);
        return;
    }
    const int s = overSeries_, k = overCategory_;
    point(e->pos());
    if (overCategory_ < 0) { if (k >= 0) QToolTip::hideText(); } else if (s != overSeries_ || k != overCategory_ || !QToolTip::isVisible()) tell(e->pos());
    const bool number = chart_.kind == ChartKind::Number && !rowsOf(0, 0).empty();
    setCursor(dots().contains(e->pos()) || (!editing && (overCategory_ >= 0 || number)) ? Qt::PointingHandCursor : Qt::ArrowCursor);
    update(dots());
}
void ChartView::mouseReleaseEvent(QMouseEvent* e) {
    if (e->button() != Qt::LeftButton || !pressed_) return;
    pressed_ = false;
    if (drag_) { drag_ = false; setCursor(Qt::ArrowCursor); emit dragged(mapToGlobal(e->pos()), true); return; }
    if (!rect().contains(e->pos())) return;
    if (editing) { emit clicked(); return; }
    point(e->pos());
    const int s = overSeries_, k = overCategory_;
    const auto rows = rowsOf(s, k);
    QToolTip::hideText();
    if (!rows.empty()) emit rowsWanted(chart_.kind == ChartKind::Number ? title_ + ": " + qs(data_.value) : about(s, k), rows, mapToGlobal(e->pos()));
}
void ChartView::leaveEvent(QEvent*) { if (!drag_) { overSeries_ = overCategory_ = -1; QToolTip::hideText(); } update(); }
void ChartView::focusOutEvent(QFocusEvent*) { if (!underMouse()) overSeries_ = overCategory_ = -1; update(); }
void ChartView::keyPressEvent(QKeyEvent* e) {
    if (drag_ && e->key() == Qt::Key_Escape) { drag_ = pressed_ = false; setCursor(Qt::ArrowCursor); emit dragged(QPoint(-100000, -100000), true); return; }
    const bool dotty = chart_.kind == ChartKind::Scatter;
    const int n = dotty ? (data_.series.empty() ? 0 : int(data_.series[std::max(0, overSeries_)].points.size())) : int(data_.labels.size());
    auto go = [&](int k) {
        overCategory_ = std::clamp(k, 0, n - 1);
        if (dotty || chart_.pie()) overSeries_ = std::max(0, overSeries_); else overSeries_ = -1;
        update();
        for (auto& m : marks_) if (m.category == overCategory_ && (!dotty || m.series == overSeries_)) { tell(m.tip.toPoint()); break; }
    };
    switch (e->key()) {
        case Qt::Key_Left: case Qt::Key_Up: if (n) { go(overCategory_ < 0 ? n - 1 : overCategory_ - 1); return; } break;
        case Qt::Key_Right: case Qt::Key_Down: if (n) { go(overCategory_ + 1); return; } break;
        case Qt::Key_Return: case Qt::Key_Enter: case Qt::Key_Space:
            if (editing) { emit clicked(); return; }
            if (const auto rows = rowsOf(overSeries_, overCategory_); !rows.empty()) { emit rowsWanted(chart_.kind == ChartKind::Number ? title_ + ": " + qs(data_.value) : about(overSeries_, overCategory_), rows, mapToGlobal(rect().center())); return; }
            break;
        default: break;
    }
    QWidget::keyPressEvent(e);
}
void ChartView::contextMenuEvent(QContextMenuEvent* e) { menu(e->reason() == QContextMenuEvent::Keyboard ? mapToGlobal(dots().bottomLeft()) : e->globalPos()); }
void ChartView::menu(const QPoint& at) {
    QToolTip::hideText();
    auto* m = new QMenu(this);
    m->setObjectName("chartMenu");
    m->setAttribute(Qt::WA_DeleteOnClose);
    const bool any = !data_.empty();
    m->addAction(tr("Show the numbers..."), this, &ChartView::showNumbers)->setEnabled(any);
    m->addAction(tr("Copy the numbers"), this, &ChartView::copyNumbers)->setEnabled(any);
    m->addSeparator();
    m->addAction(tr("Copy as a picture"), this, &ChartView::copyPicture);
    m->addAction(tr("Save as a picture..."), this, &ChartView::savePicture);
    m->popup(at);
}

// ---- the same as a table, or as a picture ----

std::vector<QStringList> ChartView::table(bool plain) const {
    std::vector<QStringList> out;
    auto number = [&](double v, const std::string& f) { return std::isnan(v) ? QString() : plain ? qs(numberToText(v)) : shown(v, f); };
    if (chart_.kind == ChartKind::Number) { out.push_back({title_}); out.push_back({plain && !data_.series.empty() ? number(data_.series[0].y[0], {}) : qs(data_.value)}); return out; }
    if (chart_.kind == ChartKind::Scatter) {
        const bool split = chart_.split >= 0;
        out.push_back(split ? QStringList{tr("Color"), qs(data_.across), qs(data_.up)} : QStringList{qs(data_.across), qs(data_.up)});
        for (auto& s : data_.series) for (auto& q : s.points) { QStringList l{number(q.x, data_.acrossFormat), number(q.y, s.format)}; if (split) l.prepend(qs(s.name)); out.push_back(l); }
        return out;
    }
    QStringList top{QString()};
    for (auto& s : data_.series) top << qs(s.name);
    out.push_back(top);
    for (size_t k = 0; k < data_.labels.size(); ++k) { QStringList l{qs(data_.labels[k])}; for (auto& s : data_.series) l << number(s.y[k], s.format); out.push_back(l); }
    return out;
}
void ChartView::showNumbers() {
    auto* d = new QDialog(window());
    d->setObjectName("chartNumbers");
    d->setAttribute(Qt::WA_DeleteOnClose);
    d->setWindowTitle(title_);
    auto* v = new QVBoxLayout(d);
    const auto rows = table(false);
    const int n = std::min<int>(int(rows.size()) - 1, 5000);
    auto* t = new QTableWidget(n, int(rows[0].size()));
    t->setHorizontalHeaderLabels(rows[0]);
    t->verticalHeader()->hide();
    t->setEditTriggers(QAbstractItemView::NoEditTriggers);
    const int words = chart_.kind == ChartKind::Number || (chart_.kind == ChartKind::Scatter && chart_.split < 0) ? 0 : 1;
    for (int r = 0; r < n; ++r) for (int c = 0; c < rows[0].size(); ++c) { auto* i = new QTableWidgetItem(rows[r + 1][c]); if (c >= words) i->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter); t->setItem(r, c, i); }
    t->resizeColumnsToContents();
    for (int c = 0; c < t->columnCount(); ++c) t->setColumnWidth(c, std::min(320, t->columnWidth(c) + 14));
    t->horizontalHeader()->setStretchLastSection(true);
    v->addWidget(t);
    auto* row = new QHBoxLayout;
    auto* copy = new QPushButton(tr("Copy"));
    connect(copy, &QPushButton::clicked, this, &ChartView::copyNumbers);
    auto* close = new QPushButton(tr("Close"));
    connect(close, &QPushButton::clicked, d, &QDialog::accept);
    row->addStretch(); row->addWidget(copy); row->addWidget(close);
    v->addLayout(row);
    d->resize(std::min(760, std::max(360, 200 + 110 * t->columnCount())), std::min(560, 130 + n * t->verticalHeader()->defaultSectionSize()));
    d->show();
}
void ChartView::copyNumbers() {
    QStringList l;
    for (QStringList r : table(true)) { for (auto& x : r) x.replace('\t', ' ').replace('\n', ' '); l << r.join('\t'); }
    QApplication::clipboard()->setText(l.join('\n'));
}
void ChartView::copyPicture() { QApplication::clipboard()->setPixmap(picture(2)); }
void ChartView::savePicture() {
    QString name = title_;
    for (QChar& c : name) if (QString("/\\:*?\"<>|").contains(c)) c = '-';
    QString file = QFileDialog::getSaveFileName(this, tr("Save as a picture"), Prefs::saveFolder() + "/" + name.left(80) + ".png", tr("PNG pictures (*.png)"));
    if (file.isEmpty()) return;
    if (!file.endsWith(".png", Qt::CaseInsensitive)) file += ".png";
    if (!picture(2).save(file, "PNG")) QMessageBox::warning(this, tr("Save as a picture"), tr("The picture couldn't be saved there."));
}

// ---- the grid ----

void ChartGrid::add(QWidget* w, int wide, int tall, int place) { w->setParent(this); parts_.push_back({w, wide, tall, place, section_, color_}); }
void ChartGrid::section(int color) { ++section_; color_ = color; }
static constexpr int kBand = 10;  // of color above and below a section
int ChartGrid::lay(int whole, bool put) const {
    const int gap = 14, side = 8, width = whole - 2 * side, h = fontMetrics().height();
    int y = side, top = 0;
    if (put) bands_.clear();
    auto parted = [&](size_t a, size_t b) { return parts_[a].section != parts_[b].section && (parts_[a].color >= 0 || parts_[b].color >= 0); };  // a color starts or ends between them
    for (size_t i = 0; i < parts_.size();) {
        const size_t first = i;
        if (parts_[i].color >= 0 && (!i || parted(i - 1, i))) { top = y; y += kBand; }
        // As many as fit in twelve columns; on a small page everything is wider
        int used = 0, tall = 0;
        size_t to = i;
        auto span = [&](const Part& q) { return q.tall < 0 || width < 26 * h ? 12 : width < 44 * h ? std::min(12, q.wide * 2) : q.wide; };
        for (; to < parts_.size() && (to == i || (used + span(parts_[to]) <= 12 && !parted(to - 1, to))); ++to) {
            const Part& q = parts_[to];
            used += span(q);
            tall = std::max(tall, q.tall < 0 ? q.w->heightForWidth(width) : q.tall == 0 ? h * 7 + 8 : q.tall == 1 ? h * 18 : h * 27);
        }
        if (put) for (int at = 0; i < to; ++i) {
            const int a = at, b = at += span(parts_[i]);
            auto edge = [&](int c) { return int(std::lround((width + gap) * c / 12.0)); };
            parts_[i].w->setGeometry(side + edge(a), y, edge(b) - gap - edge(a), tall);
        }
        i = to;
        y += tall + gap;
        if (parts_[first].color >= 0 && (to == parts_.size() || parted(to - 1, to))) {
            y += kBand;
            if (put) bands_.push_back({QRect(0, top, whole, y - gap - top), parts_[first].color});
        }
    }
    return std::max(0, y - gap) + side;
}
void ChartGrid::dragging(QWidget* w, const QPoint& global, bool done) {
    const QPoint at = mapFromGlobal(global);
    int to = -1, from = -1;
    for (auto& q : parts_) if (q.w == w) from = q.place;
    line_ = {};
    for (int i = 0; i < int(parts_.size()); ++i) {
        const QRect r = parts_[i].w->geometry().adjusted(-7, -7, 7, 7);
        if (!r.contains(at)) continue;
        const bool after = parts_[i].tall < 0 ? at.y() > r.center().y() : at.x() > r.center().x();
        to = parts_[i].place + after;
        line_ = parts_[i].tall < 0 ? QRect(r.left() + 7, (after ? r.bottom() : r.top()) - 1, r.width() - 14, 3) : QRect((after ? r.right() : r.left()) - 1, r.top() + 7, 3, r.height() - 14);
    }
    if (to > from) --to;  // it leaves its own place
    if (to == from) { to = -1; line_ = {}; }
    if (done) { line_ = {}; update(); if (to >= 0) emit moved(from, to); return; }
    update();
}
void ChartGrid::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    for (auto& [r, color] : bands_) { p.setBrush(sectionBack(color)); p.drawRoundedRect(r, 8, 8); }
    if (!line_.isNull()) p.fillRect(line_.intersected(rect()), Theme::current().acc);
}
