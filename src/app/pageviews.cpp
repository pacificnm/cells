#include "pageviews.h"

#include <QAbstractListModel>
#include <QApplication>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QMenu>
#include <QScrollBar>
#include <QStyledItemDelegate>
#include <QTextLayout>
#include <QToolTip>
#include <algorithm>
#include <cmath>

#include "arrange.h"
#include "celleditors.h"
#include "format.h"
#include "theme.h"

using namespace cells;

QDate dayOfSerial(int n) { const Ymd d = dateFromSerial(n); return QDate(d.y, d.m, d.d); }
int serialOfDay(const QDate& d) { return int(serialFromDate(d.year(), d.month(), d.day())); }
QString pageKindTitle(PageKind k) {
    switch (k) {
        case PageKind::Overview: return QObject::tr("Overview");
        case PageKind::Calendar: return QObject::tr("Calendar");
        case PageKind::Cards: return QObject::tr("Cards");
        case PageKind::Dashboard: return QObject::tr("Dashboard");
        default: return QObject::tr("Details");
    }
}
QString pageKindIcon(PageKind k) { return pageKindName(k); }
int rowColor(const Workbook& wb, const Page& p, int row) {
    const Sheet* s = wb.sheet(p.sheet);
    if (!s || p.colorCol < 0) return -1;
    const auto t = s->colType.find(p.colorCol);
    if (t == s->colType.end() || !t->second.picks()) return -1;
    const auto parts = t->second.parts(trim(wb.display(p.sheet, row, p.colorCol)));
    const int i = parts.empty() ? -1 : t->second.option(parts[0]);
    return i < 0 ? -1 : t->second.options[i].color;
}
static QColor mixed(const QColor& c, const QColor& on, double a) {
    auto m = [a](int x, int y) { return int(x * a + y * (1 - a) + 0.5); };
    return {m(c.red(), on.red()), m(c.green(), on.green()), m(c.blue(), on.blue())};
}
static QFont bold(QFont f) { f.setWeight(QFont::DemiBold); return f; }
static QString nameOf(const Workbook& wb, int sheet, int row) {
    const std::string n = rowName(wb, sheet, row);
    return n.empty() ? QObject::tr("No name") : qs(n).replace('\n', ' ');
}

void drawField(QPainter& p, const QRect& box, const Workbook& wb, int id, int row, int col) {
    const Theme& th = Theme::current();
    const Sheet* s = wb.sheet(id);
    if (!s || box.width() < 8) return;
    const ColumnType* t = s->typeAt(row, col);
    const Value& v = s->at(row, col).value;
    bool red = false;
    const std::string text = wb.display(id, row, col, &red);
    const auto fm = p.fontMetrics();
    if (v.isBool() || (t && t->kind == Kind::Checkbox && v.isBlank())) {
        const bool on = v.isBool() && v.boolean();
        p.save();
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF q(box.left() + 0.5, box.center().y() - 7.5, 15, 15);
        p.setPen(QPen(on ? th.green : th.mute, 1.3));
        p.setBrush(on ? th.green : th.bg);
        p.drawRoundedRect(q, 3.5, 3.5);
        if (on) { p.setPen(QPen(th.bg, 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin)); p.setBrush(Qt::NoBrush); p.drawPolyline(QPolygonF({q.topLeft() + QPointF(3.6, 7.8), q.topLeft() + QPointF(6.4, 10.6), q.topLeft() + QPointF(11.4, 4.8)})); }
        p.restore();
        return;
    }
    if (t && !v.isError() && !trim(text).empty() && (t->picks() || t->kind == Kind::Link)) {
        struct Tag { QString name; int color; };
        std::vector<Tag> tags;
        if (t->picks()) for (auto& n : t->parts(text)) { const int i = t->option(n); tags.push_back({qs(n), i < 0 ? -1 : t->options[i].color}); }
        else for (auto& l : wb.linkParts(*t, text)) tags.push_back({qs(l.name), l.row < 0 ? -1 : kLinkColor});
        int x = box.left();
        const int h = std::min(box.height(), fm.height() + 5), y = box.center().y() - h / 2;
        for (size_t i = 0; i < tags.size(); ++i) {
            const QString rest = i + 1 < tags.size() ? QString("+%1").arg(tags.size() - i - 1) : QString();
            const int keep = rest.isEmpty() ? 0 : fm.horizontalAdvance(rest) + 6, room = box.right() + 1 - x;
            const int w = std::min(tagWidth(fm, tags[i].name), std::max(room - (i ? keep : 0), i ? 0 : room));
            if (i && w < std::min(44, tagWidth(fm, tags[i].name))) { p.setPen(th.mute); p.drawText(QRect(x, box.top(), room, box.height()), Qt::AlignVCenter | Qt::AlignLeft, QString("+%1").arg(tags.size() - i)); return; }
            drawTag(p, QRect(x, y, w, h), tags[i].name, tags[i].color);
            x += w + 4;
        }
        return;
    }
    p.setPen(red || v.isError() ? th.neg : th.ink);
    p.drawText(box, Qt::AlignVCenter | Qt::AlignLeft, fm.elidedText(qs(text).left(600).replace('\n', ' '), Qt::ElideRight, box.width()));
}

// ---- cards ----

static constexpr int kGap = 14, kPad = 14;
CardsView::CardsView(QWidget* parent) : QAbstractScrollArea(parent) {
    setObjectName("cardsView");
    setFrameShape(QFrame::NoFrame);
    setFocusPolicy(Qt::StrongFocus);
    setAccessibleName(tr("Cards"));
    viewport()->setMouseTracking(true);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    viewport()->setAutoFillBackground(false);
}
void CardsView::setRows(const Workbook* wb, const Page& page, std::vector<int> rows) {
    wb_ = wb;
    page_ = page;
    rows_ = std::move(rows);
    cols_.clear();
    for (auto& i : page.items) if (i.type == PageItem::Field) cols_.push_back(i.col);
    now_ = std::clamp(now_, 0, std::max(0, count() - 1));
    down_ = over_ = -1;
    fit();
}
void CardsView::setOpen(int row) {
    open_ = row;
    for (int i = 0; i < count(); ++i) if (rows_[i] == row) now_ = i;
    viewport()->update();
}
void CardsView::fit() {
    static constexpr int kWide[] = {190, 250, 340};
    const int w = viewport()->width() - 2 * kGap - 4;
    across_ = std::max(1, (w + kGap) / (kWide[page_.size] + kGap));
    wide_ = (w - (across_ - 1) * kGap) / across_;
    const int h = fontMetrics().height();
    tall_ = kPad + 4 + QFontMetrics(bold(font())).height() + int(cols_.size()) * (2 * h + 13) + kPad;
    const int lines = (count() + across_ - 1) / across_;
    verticalScrollBar()->setPageStep(viewport()->height());
    verticalScrollBar()->setSingleStep(40);
    verticalScrollBar()->setRange(0, std::max(0, lines * (tall_ + kGap) + kGap - viewport()->height()));
    viewport()->update();
}
QRect CardsView::cardRect(int i) const { return {kGap + 2 + i % across_ * (wide_ + kGap), kGap / 2 + i / across_ * (tall_ + kGap) - verticalScrollBar()->value(), wide_, tall_}; }
int CardsView::at(const QPoint& p) const {
    const int line = (p.y() + verticalScrollBar()->value()) / (tall_ + kGap);
    for (int i = line * across_; i < std::min(count(), (line + 1) * across_); ++i) if (i >= 0 && cardRect(i).contains(p)) return i;
    return -1;
}
void CardsView::paintEvent(QPaintEvent* e) {
    if (!wb_ || !wb_->sheet(page_.sheet)) return;
    const Theme& th = Theme::current();
    QPainter p(viewport());
    p.setRenderHint(QPainter::Antialiasing);
    const int h = fontMetrics().height(), top = verticalScrollBar()->value();
    for (int i = std::max(0, top / (tall_ + kGap) * across_); i < count(); ++i) {
        const QRect q = cardRect(i);
        if (q.top() > e->rect().bottom()) break;
        const int row = rows_[i], color = rowColor(*wb_, page_, row);
        const bool open = row == open_, here = hasFocus() && i == now_;
        p.setPen(QPen(open || here ? th.acc : i == over_ && page_.opens ? th.mute : th.line, open || here ? 2 : 1));
        p.setBrush(th.bar);
        p.drawRoundedRect(QRectF(q).adjusted(1, 1, -1, -1), 8, 8);
        if (color >= 0) {
            p.save();
            p.setClipRect(QRect(q.left(), q.top(), q.width(), 7));
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(QRgb(color)));
            p.drawRoundedRect(QRectF(q).adjusted(1, 1, -1, -1), 8, 8);
            p.restore();
        }
        const QFont f = bold(font());
        const int th2 = QFontMetrics(f).height();
        int y = q.top() + kPad + 4;
        const QRect in(q.left() + kPad, y, q.width() - 2 * kPad, th2);
        p.setFont(f);
        p.setPen(rowName(*wb_, page_.sheet, row).empty() ? th.mute : th.ink);
        p.drawText(in, Qt::AlignVCenter | Qt::AlignLeft, p.fontMetrics().elidedText(nameOf(*wb_, page_.sheet, row), Qt::ElideRight, in.width()));
        p.setFont(font());
        y += th2 + 8;
        for (int c : cols_) {
            p.setPen(th.mute);
            const std::string label = columnLabel(*wb_, page_.sheet, c);
            p.drawText(QRect(in.left(), y, in.width(), h), Qt::AlignVCenter | Qt::AlignLeft, p.fontMetrics().elidedText(qs(label), Qt::ElideRight, in.width()));
            drawField(p, {in.left(), y + h, in.width(), h + 6}, *wb_, page_.sheet, row, c);
            y += 2 * h + 13;
        }
    }
}
void CardsView::mousePressEvent(QMouseEvent* e) { if (e->button() == Qt::LeftButton && (down_ = at(e->pos())) >= 0) { now_ = down_; viewport()->update(); } }
void CardsView::mouseReleaseEvent(QMouseEvent* e) {
    if (const int i = std::exchange(down_, -1); i >= 0 && e->button() == Qt::LeftButton && at(e->pos()) == i && page_.opens) emit picked(rows_[i]);
}
void CardsView::mouseMoveEvent(QMouseEvent* e) {
    const int i = at(e->pos());
    if (i != over_) { over_ = i; viewport()->setCursor(i >= 0 && page_.opens ? Qt::PointingHandCursor : Qt::ArrowCursor); viewport()->update(); }
}
void CardsView::keyPressEvent(QKeyEvent* e) {
    int to = now_;
    const int page = std::max(1, viewport()->height() / (tall_ + kGap)) * across_;
    switch (e->key()) {
        case Qt::Key_Left: --to; break;
        case Qt::Key_Right: ++to; break;
        case Qt::Key_Up: to -= across_; break;
        case Qt::Key_Down: to += across_; break;
        case Qt::Key_PageUp: to -= page; break;
        case Qt::Key_PageDown: to += page; break;
        case Qt::Key_Home: to = 0; break;
        case Qt::Key_End: to = count() - 1; break;
        case Qt::Key_Return: case Qt::Key_Enter: case Qt::Key_Space: if (page_.opens && now_ < count()) emit picked(rows_[now_]); return;
        default: QAbstractScrollArea::keyPressEvent(e); return;
    }
    if (!count()) return;
    now_ = std::clamp(to, 0, count() - 1);
    const QRect q = cardRect(now_);
    auto* bar = verticalScrollBar();
    if (q.top() < 0) bar->setValue(bar->value() + q.top() - kGap / 2);
    else if (q.bottom() > viewport()->height()) bar->setValue(bar->value() + q.bottom() - viewport()->height() + kGap / 2);
    viewport()->update();
}

// ---- the calendar ----

CalendarView::CalendarView(QWidget* parent) : QWidget(parent) {
    setObjectName("calendarView");
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setMinimumSize(320, 260);
    setAccessibleName(tr("Calendar"));
    go(Span::Month, QDate::currentDate());
}
void CalendarView::setRows(const Workbook* wb, const Page& page, const std::vector<int>& rows, bool adds) {
    wb_ = wb;
    page_ = page;
    adds_ = adds;
    drag_ = {};
    entries_ = dayEntries(*wb, page, rows);
    // The ones that last longest take the top lines, then by time
    std::stable_sort(entries_.begin(), entries_.end(), [](auto& a, auto& b) { return a.from != b.from ? a.from < b.from : a.to != b.to ? a.to > b.to : a.time < b.time; });
    lay();
}
static QDate startOfWeek(const QDate& d) { return d.addDays(-((d.dayOfWeek() - int(QLocale().firstDayOfWeek()) + 7) % 7)); }
void CalendarView::go(Span span, const QDate& d) {
    const QDate low(1900, 3, 1), high(9999, 11, 30);
    span_ = span;
    day_ = std::clamp(d, low, high);
    weeks_ = 1;
    across_ = 7;
    if (span == Span::Month) {
        const QDate one(day_.year(), day_.month(), 1);
        first_ = startOfWeek(one);
        weeks_ = int(first_.daysTo(one) + one.daysInMonth() + 6) / 7;
    } else if (span == Span::TwoWeeks || span == Span::Week) {
        first_ = startOfWeek(day_);
        weeks_ = span == Span::Week ? 1 : 2;
    } else {
        first_ = day_;
        across_ = span == Span::Day ? 1 : 3;
    }
    lay();
    emit turned();
}
void CalendarView::step(int n) {
    switch (span_) {
        case Span::Month: go(span_, day_.addMonths(n)); break;
        case Span::TwoWeeks: go(span_, day_.addDays(14 * n)); break;
        case Span::Week: go(span_, day_.addDays(7 * n)); break;
        case Span::ThreeDays: go(span_, day_.addDays(3 * n)); break;
        default: go(span_, day_.addDays(n));
    }
}
QString CalendarView::title() const {
    const QLocale l(QLocale::English);
    if (span_ == Span::Month) return l.toString(day_, "MMMM yyyy");
    if (span_ == Span::Day) return l.toString(day_, "dddd, MMMM d, yyyy");
    const QDate end = first_.addDays(weeks_ * across_ - 1);
    const QString a = l.toString(first_, first_.year() == end.year() ? "MMM d" : "MMM d, yyyy");
    return a + " \u2013 " + l.toString(end, first_.month() == end.month() && first_.year() == end.year() ? "d, yyyy" : "MMM d, yyyy");
}
QRect CalendarView::dayRect(const QDate& d) const {
    const int n = int(first_.daysTo(d));
    if (n < 0 || n >= weeks_ * across_) return {};
    const int w = width(), h = height() - head(), c = n % across_, r = n / across_;
    const int x = w * c / across_, y = head() + h * r / weeks_;
    return {x, y, w * (c + 1) / across_ - x, head() + h * (r + 1) / weeks_ - y};
}
QRect CalendarView::addRect(const QDate& d) const { const QRect q = dayRect(d); return q.isEmpty() ? q : QRect(q.right() - 26, q.top() + 3, 22, 22); }
QRect CalendarView::barRect(int row) const { for (auto& b : bars_) if (entries_[b.entry].row == row) return b.at; return {}; }
QString CalendarView::label(const DayEntry& e, bool name) const {
    QString t;
    if (e.time >= 0) {
        const QString& f = qs(wb_->formatAt(*wb_->sheet(page_.sheet), e.row, page_.dateCol));
        t = qs(formatValue(Value::number(e.time), f.contains("AM") ? "h:mm AM/PM" : "h:mm")) + "  ";
    }
    return name ? t + nameOf(*wb_, page_.sheet, e.row) : t;
}
void CalendarView::lay() {
    bars_.clear();
    more_.clear();
    update();
    if (!wb_ || !wb_->sheet(page_.sheet) || width() < 50) return;
    int fields = 0;
    for (auto& i : page_.items) fields += i.type == PageItem::Field;
    // With one week or less there is room for the fields under the name
    const int lines = weeks_ == 1 ? 1 + std::min(fields, 4) : 1, tall = lines * (fontMetrics().height() + 2) + 6, gap = 3;
    const int start = serialOfDay(first_);
    size_t from = 0;
    for (int w = 0; w < weeks_; ++w) {
        const int a = start + w * across_, b = a + across_ - 1;
        const QRect head = dayRect(first_.addDays(w * across_));
        const int room = std::max(0, (head.height() - numberLine() - 2) / (tall + gap));
        std::vector<int> busy;                      // the last day that each line is taken
        std::vector<std::pair<int, int>> placed;    // entry and line
        std::vector<int> need(across_, 0);          // lines that each day would take
        for (size_t i = from; i < entries_.size() && entries_[i].from <= b; ++i) {
            const DayEntry& e = entries_[i];
            if (e.to < a) continue;
            const int x = std::max(e.from, a), y = std::min(e.to, b);
            size_t l = 0;
            while (l < busy.size() && busy[l] >= x) ++l;
            if (l == busy.size()) busy.push_back(0);
            busy[l] = y;
            placed.emplace_back(int(i), int(l));
            for (int d = x; d <= y; ++d) need[d - a] = std::max(need[d - a], int(l) + 1);
        }
        const bool full = int(busy.size()) > room;
        std::vector<int> hidden(across_, 0);
        for (auto [i, l] : placed) {
            const DayEntry& e = entries_[i];
            const int x = std::max(e.from, a), y = std::min(e.to, b);
            // The last line of a day that has too many says how many more there are
            bool fits = l < room;
            if (full && l == room - 1) for (int d = x; d <= y; ++d) fits = fits && need[d - a] <= room;
            if (!fits) { for (int d = x; d <= y; ++d) ++hidden[d - a]; continue; }
            const QRect p = dayRect(dayOfSerial(x)), q = dayRect(dayOfSerial(y));
            bars_.push_back({QRect(QPoint(p.left() + (e.from >= a ? 4 : 0), p.top() + numberLine() + l * (tall + gap)), QSize(q.right() - p.left() - (e.from >= a ? 4 : 0) - (e.to <= b ? 4 : -1), tall)), i, e.from >= a, e.to <= b});
        }
        for (int d = 0; d < across_; ++d) if (hidden[d]) {
            const QRect q = dayRect(dayOfSerial(a + d));
            const int line = std::max(0, room - 1);
            more_.push_back({QRect(q.left() + 4, std::min(q.top() + numberLine() + line * (tall + gap), q.bottom() - fontMetrics().height() - 1), q.width() - 8, std::min(tall, fontMetrics().height() + 4)), dayOfSerial(a + d), hidden[d]});
        }
    }
}
void CalendarView::paintEvent(QPaintEvent*) {
    const Theme& th = Theme::current();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(), th.bg);
    const QLocale l(QLocale::English);
    const QDate today = QDate::currentDate();
    p.fillRect(0, 0, width(), head(), th.chrome);
    for (int c = 0; c < across_; ++c) {
        const QRect q = dayRect(first_.addDays(c));
        p.setPen(th.mute);
        p.drawText(QRect(q.left() + 8, 0, q.width() - 10, head()), Qt::AlignVCenter | Qt::AlignLeft, l.toString(first_.addDays(c), q.width() > 110 ? "dddd" : "ddd"));
    }
    for (int i = 0; i < weeks_ * across_; ++i) {
        const QDate d = first_.addDays(i);
        const QRect q = dayRect(d);
        const bool out = span_ == Span::Month && d.month() != day_.month();
        if (out) p.fillRect(q, th.sect);
        if (drag_.on && d >= drag_.to && d <= drag_.to.addDays(entries_[drag_.entry].to - entries_[drag_.entry].from)) p.fillRect(q, th.tint);
        p.setRenderHint(QPainter::Antialiasing, false);
        p.setPen(th.line);
        p.drawLine(q.topLeft(), q.topRight());
        if (i % across_) p.drawLine(q.topLeft(), q.bottomLeft());
        p.setRenderHint(QPainter::Antialiasing);
        const QString n = d.day() == 1 || (i == 0 && span_ != Span::Month) ? l.toString(d, "MMM d") : QString::number(d.day());
        const int w = fontMetrics().horizontalAdvance(n);
        QRect at(q.left() + 8, q.top() + 4, w, fontMetrics().height() + 2);
        if (d == today) {
            p.setPen(Qt::NoPen);
            p.setBrush(th.acc);
            const int side = std::max(at.width() + 10, at.height());
            at = QRect(q.left() + 4, q.top() + 4, side, at.height());
            p.drawRoundedRect(at, at.height() / 2.0, at.height() / 2.0);
        }
        p.setPen(d == today ? th.accInk : out ? th.mute : th.ink);
        p.drawText(at, Qt::AlignCenter, n);
        if (hasFocus() && d == day_) { p.setPen(QPen(th.acc, 2)); p.setBrush(Qt::NoBrush); p.drawRect(QRectF(q).adjusted(1, 1, -1, -1)); }
        if (adds_ && d == over_ && !drag_.on) p.drawPixmap(addRect(d).adjusted(2, 2, -2, -2), ::icon("plus").pixmap(QSize(18, 18), devicePixelRatioF()));
    }
    if (!wb_ || !wb_->sheet(page_.sheet)) return;
    for (auto& b : bars_) {
        const DayEntry& e = entries_[b.entry];
        const int color = rowColor(*wb_, page_, e.row);
        const QColor c = color >= 0 ? QColor(QRgb(color)) : th.acc;
        p.save();
        p.setClipRect(b.at.adjusted(-1, -1, 1, 1));
        if (drag_.on && b.entry == drag_.entry) p.setOpacity(0.5);
        p.setPen(e.row == open_ ? QPen(th.acc, 2) : Qt::NoPen);
        p.setBrush(mixed(c, th.bg, th.dark ? 0.4 : 0.2));
        // A side that goes on in another week is cut off square
        p.drawRoundedRect(QRectF(b.at).adjusted(b.starts ? 0.5 : -8, 0.5, b.ends ? -0.5 : 8, -0.5), 5, 5);
        if (b.starts) { p.setPen(Qt::NoPen); p.setBrush(c); p.drawRoundedRect(QRectF(b.at.left() + 1, b.at.top() + 2, 4, b.at.height() - 4), 2, 2); }
        QRect in = b.at.adjusted(10, 3, -5, -3);
        const int h = fontMetrics().height() + 2;
        const QString time = label(e, false);
        p.setPen(th.ink);
        p.drawText(QRect(in.topLeft(), QSize(in.width(), h)), Qt::AlignVCenter | Qt::AlignLeft, fontMetrics().elidedText(b.starts ? time + nameOf(*wb_, page_.sheet, e.row) : nameOf(*wb_, page_.sheet, e.row), Qt::ElideRight, in.width()));
        if (weeks_ > 1) {  // on the same line, as far as there is room
            QString t = b.starts ? time + nameOf(*wb_, page_.sheet, e.row) : nameOf(*wb_, page_.sheet, e.row);
            int x = in.left() + fontMetrics().horizontalAdvance(t) + 8;
            p.setPen(th.mute);
            for (auto& i : page_.items) if (i.type == PageItem::Field && x < in.right() - 24) {
                const QString s = qs(wb_->display(page_.sheet, e.row, i.col)).left(200).replace('\n', ' ');
                if (s.trimmed().isEmpty()) continue;
                p.drawText(QRect(x, in.top(), in.right() - x, h), Qt::AlignVCenter | Qt::AlignLeft, fontMetrics().elidedText(s, Qt::ElideRight, in.right() - x));
                x += fontMetrics().horizontalAdvance(s) + 8;
            }
        } else {
            int y = in.top() + h;
            for (auto& i : page_.items) if (i.type == PageItem::Field && y + h <= in.bottom() + 4) { drawField(p, {in.left(), y, in.width(), h}, *wb_, page_.sheet, e.row, i.col); y += h; }
        }
        p.restore();
    }
    p.setPen(th.mute);
    for (auto& m : more_) p.drawText(m.at.adjusted(6, 0, 0, 0), Qt::AlignVCenter | Qt::AlignLeft, fontMetrics().elidedText(tr("%1 more").arg(m.count), Qt::ElideRight, m.at.width() - 6));
}
QDate CalendarView::dayAt(const QPoint& p) const {
    for (int i = 0; i < weeks_ * across_; ++i) if (dayRect(first_.addDays(i)).contains(p)) return first_.addDays(i);
    return {};
}
int CalendarView::barAt(const QPoint& p) const { for (auto& b : bars_) if (b.at.contains(p)) return b.entry; return -1; }
void CalendarView::list(const QDate& d) {
    auto* m = new QMenu(this);
    m->setObjectName("dayMenu");
    m->setAttribute(Qt::WA_DeleteOnClose);
    const int n = serialOfDay(d);
    m->addSection(QLocale(QLocale::English).toString(d, "dddd, MMMM d"));
    int k = 0;
    for (auto& e : entries_) if (e.from <= n && e.to >= n) {
        if (++k > 40) { m->addAction(tr("Choose Day at the top to see them all"))->setEnabled(false); break; }
        auto* a = m->addAction(fontMetrics().elidedText(label(e, true), Qt::ElideRight, 320).replace('&', "&&"));
        connect(a, &QAction::triggered, this, [this, r = e.row] { if (page_.opens) emit picked(r); });
    }
    if (adds_) { m->addSeparator(); connect(m->addAction(tr("Add a row on this day...")), &QAction::triggered, this, [this, d] { emit addWanted(d); }); }
    const QRect q = dayRect(d);
    m->popup(mapToGlobal(QPoint(q.left() + 8, std::min(q.top() + numberLine(), q.bottom()))));
}
void CalendarView::mousePressEvent(QMouseEvent* e) {
    if (e->button() != Qt::LeftButton) return;
    const QDate d = dayAt(e->pos());
    if (!d.isValid()) return;
    if (span_ != Span::ThreeDays) day_ = span_ == Span::Month && d.month() != day_.month() ? day_ : d;  // the month that shows stays
    drag_ = {};
    if (adds_ && addRect(d).contains(e->pos()) && barAt(e->pos()) < 0) { emit addWanted(d); return; }
    for (auto& m : more_) if (m.at.contains(e->pos())) { list(m.day); return; }
    drag_.entry = barAt(e->pos());
    drag_.from = e->pos();
    drag_.day = drag_.to = d;
    update();
}
void CalendarView::mouseMoveEvent(QMouseEvent* e) {
    const QDate d = dayAt(e->pos());
    if (d != over_) { over_ = d; update(); }
    if (drag_.entry >= 0 && (e->buttons() & Qt::LeftButton)) {
        if (!drag_.on && (e->pos() - drag_.from).manhattanLength() >= QApplication::startDragDistance() && canMove(*wb_, page_, entries_[drag_.entry].row)) { drag_.on = true; setCursor(Qt::ClosedHandCursor); }
        if (drag_.on && d.isValid()) { drag_.to = dayOfSerial(entries_[drag_.entry].from).addDays(drag_.day.daysTo(d)); update(); }
        return;
    }
    bool hand = barAt(e->pos()) >= 0 && page_.opens;
    for (auto& m : more_) hand = hand || m.at.contains(e->pos());
    hand = hand || (adds_ && d.isValid() && addRect(d).contains(e->pos()));
    setCursor(hand ? Qt::PointingHandCursor : Qt::ArrowCursor);
}
void CalendarView::mouseReleaseEvent(QMouseEvent* e) {
    if (e->button() != Qt::LeftButton) return;
    const auto was = drag_;
    drag_ = {};
    setCursor(Qt::ArrowCursor);
    update();
    if (was.entry < 0 || was.entry >= int(entries_.size())) return;
    const DayEntry x = entries_[was.entry];
    if (was.on) { if (dayAt(e->pos()).isValid()) if (const int n = int(dayOfSerial(x.from).daysTo(was.to))) emit moved(x.row, n); }
    else if (page_.opens && barAt(e->pos()) == was.entry) emit picked(x.row);
}
void CalendarView::mouseDoubleClickEvent(QMouseEvent* e) {
    const QDate d = dayAt(e->pos());
    if (adds_ && d.isValid() && barAt(e->pos()) < 0 && !addRect(d).contains(e->pos())) emit addWanted(d);
}
void CalendarView::wheelEvent(QWheelEvent* e) {
    // One notch is one step; touchpads send many small ones
    static int sum = 0;
    sum += e->angleDelta().y();
    if (std::abs(sum) >= 120) { step(sum > 0 ? -1 : 1); sum = 0; }
    e->accept();
}
void CalendarView::keyPressEvent(QKeyEvent* e) {
    auto to = [&](int n) {
        const QDate d = day_.addDays(n);
        if (dayRect(d).isEmpty() || (span_ == Span::Month && d.month() != day_.month())) go(span_, d); else { day_ = d; update(); }
    };
    switch (e->key()) {
        case Qt::Key_Escape: if (drag_.entry < 0) { QWidget::keyPressEvent(e); return; } drag_ = {}; update(); return;
        case Qt::Key_Left: to(-1); return;
        case Qt::Key_Right: to(1); return;
        case Qt::Key_Up: to(-7); return;
        case Qt::Key_Down: to(7); return;
        case Qt::Key_PageUp: step(-1); return;
        case Qt::Key_PageDown: step(1); return;
        case Qt::Key_Home: go(span_, QDate::currentDate()); return;
        case Qt::Key_Return: case Qt::Key_Enter: case Qt::Key_Space: list(day_); return;
        default: QWidget::keyPressEvent(e);
    }
}
bool CalendarView::event(QEvent* e) {
    if (e->type() == QEvent::ToolTip && wb_) {
        auto* h = static_cast<QHelpEvent*>(e);
        const int i = barAt(h->pos());
        if (i < 0) { QToolTip::hideText(); return true; }
        QString t = label(entries_[i], true);
        for (auto& x : page_.items) if (const std::string s = x.type == PageItem::Field ? wb_->display(page_.sheet, entries_[i].row, x.col) : std::string(); !trim(s).empty()) t += "\n" + qs(columnLabel(*wb_, page_.sheet, x.col)) + ": " + qs(s).left(200);
        QToolTip::showText(h->globalPos(), "<p style='white-space:pre-wrap'>" + t.toHtmlEscaped() + "</p>", this);
        return true;
    }
    return QWidget::event(e);
}

// ---- the list of names ----

class NameList::Names : public QAbstractListModel {
public:
    using QAbstractListModel::QAbstractListModel;
    const Workbook* wb = nullptr;
    Page page;
    std::vector<int> rows;
    int rowCount(const QModelIndex& p = {}) const override { return p.isValid() ? 0 : int(rows.size()); }
    QVariant data(const QModelIndex& i, int role) const override {
        if (!wb || !i.isValid() || i.row() >= int(rows.size()) || !wb->sheet(page.sheet)) return {};
        if (role == Qt::DisplayRole) return nameOf(*wb, page.sheet, rows[i.row()]);
        return {};
    }
    void set(const Workbook* w, const Page& p, std::vector<int> r) { beginResetModel(); wb = w; page = p; rows = std::move(r); endResetModel(); }
};
namespace {
struct NameLook : QStyledItemDelegate {
    std::function<void(QPainter&, const QRect&, int)> under;
    std::function<bool()> two;
    using QStyledItemDelegate::QStyledItemDelegate;
    QSize sizeHint(const QStyleOptionViewItem& o, const QModelIndex&) const override { return {100, (two() ? 2 : 1) * (o.fontMetrics.height() + 6) + 12}; }
    void paint(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const override {
        const Theme& th = Theme::current();
        const bool on = o.state & QStyle::State_Selected;
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        if (on || (o.state & QStyle::State_MouseOver)) { p->setPen(Qt::NoPen); p->setBrush(on ? th.tint : th.hover); p->drawRoundedRect(QRectF(o.rect).adjusted(4, 1, -4, -1), 6, 6); }
        const QRect in = o.rect.adjusted(14, 6, -12, -6);
        p->setFont(bold(o.font));
        p->setPen(on ? th.acc : th.ink);
        const int h = o.fontMetrics.height() + 6;
        p->drawText(QRect(in.topLeft(), QSize(in.width(), h)), Qt::AlignVCenter | Qt::AlignLeft, p->fontMetrics().elidedText(i.data().toString(), Qt::ElideRight, in.width()));
        p->setFont(o.font);
        if (two()) under(*p, QRect(in.left(), in.top() + h, in.width(), h), i.row());
        p->restore();
    }
};
}  // namespace
NameList::NameList(QWidget* parent) : QListView(parent), names_(new Names(this)) {
    setObjectName("nameList");
    setFrameShape(QFrame::NoFrame);
    setAccessibleName(tr("Rows"));
    setUniformItemSizes(true);
    setMouseTracking(true);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollMode(ScrollPerPixel);
    setEditTriggers(NoEditTriggers);
    setModel(names_);
    auto* d = new NameLook(this);
    d->two = [this] { return names_->page.underCol >= 0; };
    d->under = [this](QPainter& p, const QRect& box, int i) { if (names_->wb && i < int(names_->rows.size())) drawField(p, box, *names_->wb, names_->page.sheet, names_->rows[i], names_->page.underCol); };
    setItemDelegate(d);
}
int NameList::count() const { return int(names_->rows.size()); }
void NameList::setRows(const Workbook* wb, const Page& page, std::vector<int> rows) {
    const bool same = names_->rows == rows && names_->wb == wb && names_->page.sheet == page.sheet && names_->page.underCol == page.underCol;
    if (same) { viewport()->update(); return; }
    const int y = verticalScrollBar()->value();
    quiet_ = true;
    names_->set(wb, page, std::move(rows));
    quiet_ = false;
    verticalScrollBar()->setValue(y);
}
void NameList::setOpen(int row) {
    const auto i = std::find(names_->rows.begin(), names_->rows.end(), row);
    quiet_ = true;
    if (i == names_->rows.end()) setCurrentIndex({});
    else if (const auto at = names_->index(int(i - names_->rows.begin())); at != currentIndex()) { setCurrentIndex(at); scrollTo(at); }
    quiet_ = false;
}
void NameList::currentChanged(const QModelIndex& now, const QModelIndex& before) {
    QListView::currentChanged(now, before);
    if (!quiet_ && now.isValid()) emit picked(names_->rows[now.row()]);
}

// ---- tiles ----

LinkTile::LinkTile(const QString& ic, const QString& title, const QString& text, bool slim) : icon_(ic), title_(title), text_(text), slim_(slim) {
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::StrongFocus);
    setAccessibleName(title);
    setAccessibleDescription(text);
    setToolTip(text);
}
QSize LinkTile::sizeHint() const { const int h = fontMetrics().height(); return {240, slim_ ? h + 16 : std::max(62, 3 * h + 32)}; }
void LinkTile::paintEvent(QPaintEvent*) {
    const Theme& th = Theme::current();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const bool lit = underMouse() || hasFocus();
    p.setPen(chosen || hasFocus() ? QPen(th.acc, 2) : slim_ ? Qt::NoPen : QPen(lit ? th.mute : th.line));
    p.setBrush(slim_ ? (lit ? th.hover : QColor(Qt::transparent)) : th.bar);
    p.drawRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), slim_ ? 6 : 9, slim_ ? 6 : 9);
    const int h = fontMetrics().height();
    if (slim_) {
        p.drawPixmap(8, height() / 2 - 8, ::icon(icon_).pixmap(QSize(16, 16), devicePixelRatioF()));
        p.setPen(th.acc);
        p.drawText(QRect(32, 0, width() - 40, height()), Qt::AlignVCenter | Qt::AlignLeft, fontMetrics().elidedText(title_, Qt::ElideRight, width() - 40));
        return;
    }
    const QRect badge(14, 14, 34, 34);
    p.setPen(Qt::NoPen);
    p.setBrush(th.tint);
    p.drawRoundedRect(badge, 8, 8);
    p.drawPixmap(badge.adjusted(7, 7, -7, -7), ::icon(icon_).pixmap(QSize(20, 20), devicePixelRatioF(), QIcon::Normal, QIcon::On));
    const int x = 60, w = width() - x - 12;
    p.setFont(bold(font()));
    p.setPen(th.ink);
    p.drawText(QRect(x, text_.isEmpty() ? 14 : 12, w, text_.isEmpty() ? 34 : h + 4), Qt::AlignVCenter | Qt::AlignLeft, p.fontMetrics().elidedText(title_, Qt::ElideRight, w));
    if (text_.isEmpty()) return;
    p.setFont(font());
    p.setPen(th.mute);
    QTextLayout t(text_, font());  // two lines; the second one ends in dots if there is more
    t.beginLayout();
    for (int i = 0; i < 2; ++i) {
        QTextLine l = t.createLine();
        if (!l.isValid()) break;
        l.setLineWidth(w);
        const QString s = i ? fontMetrics().elidedText(text_.mid(l.textStart()), Qt::ElideRight, w) : text_.mid(l.textStart(), l.textLength());
        p.drawText(QRect(x, 12 + (i + 1) * h + 5, w, h), Qt::AlignVCenter | Qt::AlignLeft, s);
    }
    t.endLayout();
}
void LinkTile::keyPressEvent(QKeyEvent* e) {
    if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) { click(); return; }
    QAbstractButton::keyPressEvent(e);
}
int TileGrid::heightForWidth(int w) const {
    const int n = across(w), lines = (int(tiles_.size()) + n - 1) / n;
    return tiles_.empty() ? 0 : lines * (tiles_[0]->sizeHint().height() + 12) - 12;
}
void TileGrid::resizeEvent(QResizeEvent*) {
    const int n = across(width()), w = (width() - (n - 1) * 12) / n;
    for (int i = 0; i < int(tiles_.size()); ++i) { const int h = tiles_[i]->sizeHint().height(); tiles_[i]->setGeometry(i % n * (w + 12), i / n * (h + 12), w, h); }
}
