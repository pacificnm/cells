#include "gridview.h"

#include <QDateTime>
#include <QApplication>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QLocale>
#include <QPainter>
#include <QScrollBar>
#include <QAbstractTextDocumentLayout>
#include <QTextDocument>
#include <QToolTip>
#include <algorithm>

#include "borders.h"
#include "celleditors.h"
#include "richtext.h"
#include "theme.h"

static constexpr int kGroupHeight = 34, kSummaryHeight = 30;

using cells::Cell;
using cells::kMaxCols;

static constexpr int kHold = 300;  // milliseconds on a column's header before dragging moves the column
using cells::kMaxRows;
using cells::Range;
using cells::Style;

void Pixels::set(const std::map<int, int>& sizes, int def, int count, double zoom) {
    def_ = def; count_ = count; zoom_ = zoom;
    idx_.clear(); size_.clear(); extra_.assign(1, 0);
    for (auto [i, s] : sizes) {
        idx_.push_back(i);
        size_.push_back(scaled(s));
        extra_.push_back(extra_.back() + size_.back() - scaled(def_));
    }
}
int Pixels::size(int i) const {
    const auto it = std::lower_bound(idx_.begin(), idx_.end(), i);
    return it != idx_.end() && *it == i ? size_[it - idx_.begin()] : scaled(def_);
}
qint64 Pixels::pos(int i) const {
    const auto k = std::lower_bound(idx_.begin(), idx_.end(), i) - idx_.begin();
    return qint64(i) * scaled(def_) + extra_[k];
}
int Pixels::at(qint64 p) const {
    int lo = 0, hi = count_ - 1;
    while (lo < hi) {
        const int m = lo + (hi - lo + 1) / 2;
        if (pos(m) <= p) lo = m; else hi = m - 1;
    }
    return lo;
}

GridView::GridView(QWidget* parent) : QAbstractScrollArea(parent) {
    setFrameShape(NoFrame);
    setFocusPolicy(Qt::StrongFocus);
    setAttribute(Qt::WA_InputMethodEnabled);
    viewport()->setMouseTracking(true);
    viewport()->setAutoFillBackground(false);
    setAccessibleName(tr("Cells"));
    editor_ = new FormulaEdit(viewport());
    editor_->hide();
    connect(editor_, &FormulaEdit::edited, this, [this] { placeEditor(); });
    titleBox_ = new QLineEdit(viewport());
    titleBox_->setAccessibleName(tr("Column title"));
    titleBox_->setMaxLength(200);
    titleBox_->hide();
    titleBox_->installEventFilter(this);
    connect(titleBox_, &QLineEdit::editingFinished, this, [this] { finishTitle(true); });
}
void GridView::setWorkbook(cells::Workbook* wb) {
    finishTitle(false);
    wb_ = wb;
    sheet_ = 0;
    memory_.clear();
    closed_.clear();
    keep_.clear(); added_ = {};
    held_ = -1;
    arr_ = {};
    view_ = {};
    march_.clear();
    refs_.clear();
}
void GridView::setSheet(int id) {
    if (id == sheet_) { refresh(); return; }
    finishTitle(true);
    endHold();
    if (drag_ == MoveCols) dropMove();
    if (sheet_) memory_[sheet_] = {QRect(anchor_, end_), QPoint(horizontalScrollBar()->value(), verticalScrollBar()->value())};
    sheet_ = id;
    QPoint scroll;
    cur_ = anchor_ = end_ = QPoint(0, 0);
    if (const auto i = memory_.find(id); i != memory_.end()) {
        anchor_ = cur_ = i->second.first.topLeft();
        end_ = i->second.first.bottomRight();
        scroll = i->second.second;
    }
    keep_.clear(); added_ = {};
    held_ = -1;
    if (const auto* s = sh()) view_ = s->view;
    arrange();
    settleCursor();
    updateBars();
    horizontalScrollBar()->setValue(scroll.x());
    verticalScrollBar()->setValue(scroll.y());
    placeEditor();
    viewport()->update();
    emit selectionChanged();
}
void GridView::refresh() {
    sums_.clear();
    if (const auto* s = sh()) {
        view_.colors = s->view.colors;  // these move nothing
        view_.summaries = s->view.summaries;
        if (!(view_ == s->view)) { view_ = s->view; keep_.clear(); added_ = {}; held_ = -1; arrange();
            // The same corners would now have other rows between them
            if (!(anchor_.y() == 0 && end_.y() == kMaxRows - 1)) anchor_ = end_ = cur_;
        }
        else if (arr_.on && held_ < 0) {
            const bool there = lineOf(cur_.y()) >= 0;
            arrange();
            if (there && lineOf(cur_.y()) < 0) { keep_.insert(cur_.y()); arrange(); }  // a change shouldn't take the row away from under the person
        }
        settleCursor();
    }
    layoutAxes();
    updateBars();
    placeEditor();
    viewport()->update();
}
void GridView::layoutAxes() {
    static const std::map<int, int> none;
    const auto* s = sh();
    if (!arr_.on) rows_.set(s ? s->rowSize : none, kRowHeight, kMaxRows, zoom_);
    else {
        std::map<int, int> sizes;
        if (s) for (auto [r, px] : s->rowSize) if (const int l = arr_.lineOf(r); l >= 0) sizes[l] = px;
        for (int i = 0; i < int(arr_.lines.size()); ++i) if (arr_.lines[i] < 0) sizes[arr_.header + i] = ~arr_.lines[i] < cells::kSummaryLine ? kGroupHeight : kSummaryHeight;
        rows_.set(sizes, kRowHeight, arr_.lineCount(), zoom_);
    }
    cols_.set(s ? s->colSize : none, kColWidth, kMaxCols, zoom_);
    formRow_ = s && cells::anyColumns(*wb_, sheet_) ? cells::nextRow(*s) : -1;
    if (formRow_ >= kMaxRows) formRow_ = -1;
}
QRect GridView::formButton() const {
    if (formRow_ < 0 || !sh() || (arr_.on && lineOf(formRow_) < 0)) return {};
    const QRect q(0, yOf(formRow_), headW(), rows_.size(nearLine(formRow_)));
    return q.height() < 8 || (formRow_ >= sh()->freezeRows && q.top() < headH() + frozenH()) ? QRect() : q;
}

// ---- other people ----

bool GridView::follow(const Now& now) {
    bool there = true;
    const int old = sheet_, last = kMaxRows - 1, right = kMaxCols - 1;
    // Where things are on screen
    const int top = rowAt(headH() + frozenH() + 1), left = colAt(headW() + frozenW() + 1);
    const qint64 y = rows_.pos(nearLine(std::max(0, top))), x = cols_.pos(std::max(0, left));
    const int vs = verticalScrollBar()->value(), hs = horizontalScrollBar()->value();
    auto corner = [&](int sheet, QPoint& p, bool all, bool wide) {  // whether it is still there
        const int r = all ? p.y() : now(sheet, true, p.y()), c = wide ? p.x() : now(sheet, false, p.x());
        if (r >= 0) p.setY(r);
        if (c >= 0) p.setX(c);
        return r >= 0 && c >= 0;
    };
    auto block = [&](int sheet, QPoint& a, QPoint& b) {
        const bool all = std::min(a.y(), b.y()) == 0 && std::max(a.y(), b.y()) == last, wide = std::min(a.x(), b.x()) == 0 && std::max(a.x(), b.x()) == right;
        const bool one = corner(sheet, a, all, wide), two = corner(sheet, b, all, wide);
        return one && two;
    };
    if (sh()) {
        corner(old, cur_, false, false);
        if (!block(old, anchor_, end_)) anchor_ = end_ = cur_;
        if (selection().r0 > cur_.y() || selection().r1 < cur_.y() || selection().c0 > cur_.x() || selection().c1 < cur_.x()) anchor_ = end_ = cur_;
        std::set<int> keep;
        for (int r : keep_) if (const int n = now(old, true, r); n >= 0) keep.insert(n);
        keep_ = std::move(keep);
        added_ = {};
        if (held_ >= 0) held_ = now(old, true, held_);
        if (titleCol_ >= 0) { const int c = now(old, false, titleCol_); if (c < 0) finishTitle(false); else titleCol_ = c; }
    }
    for (auto& [id, m] : memory_) if (id != old) {
        QPoint a = m.first.topLeft(), b = m.first.bottomRight();
        if (!block(id, a, b)) b = a;
        m.first = QRect(a, b);
    }
    if (editing_) {
        const int r = now(editSheet_, true, editRow_), c = now(editSheet_, false, editCol_);
        there = r >= 0 && c >= 0;
        if (there) { editRow_ = r; editCol_ = c; if (editSheet_ == old) cur_ = anchor_ = end_ = QPoint(c, r); }
    }
    for (auto& m : march_) { QPoint a(m.c0, m.r0), b(m.c1, m.r1); if (block(marchSheet_, a, b)) m = {a.y(), a.x(), b.y(), b.x()}; }
    if (!sh()) return there;
    const int t = arr_.on || top < 0 ? top : now(old, true, top), l = now(old, false, std::max(0, left));
    refresh();
    if (!arr_.on && t >= 0 && vs) verticalScrollBar()->setValue(int(vs + rows_.pos(t) - y));
    if (l >= 0 && hs) horizontalScrollBar()->setValue(int(hs + cols_.pos(l) - x));
    return there;
}
static constexpr int kNameTime = 4000;
void GridView::setPeople(const std::vector<cells::Person>& all) {
    if (all == people_) return;
    const qint64 t = QDateTime::currentMSecsSinceEpoch();
    for (auto& p : all) {
        const auto was = std::find_if(people_.begin(), people_.end(), [&](auto& x) { return x.id == p.id; });
        if (was == people_.end() || was->sheet != p.sheet || was->row != p.row || was->col != p.col) arrived_[p.id] = t;
    }
    people_ = all;
    std::erase_if(arrived_, [&](auto& a) { return std::none_of(people_.begin(), people_.end(), [&](auto& p) { return p.id == a.first; }); });
    if (nameTimer_) killTimer(nameTimer_);
    nameTimer_ = people_.empty() ? 0 : startTimer(kNameTime + 50);
    viewport()->update();
}
void GridView::drawPeople(QPainter& p) {
    const auto* s = sh();
    const qint64 t = QDateTime::currentMSecsSinceEpoch();
    for (auto& who : people_) {
        if (who.sheet != sheet_ || who.row < 0 || who.col < 0 || (arr_.on && lineOf(who.row) < 0)) continue;
        const bool fr = who.row < s->freezeRows, fc = who.col < s->freezeCols;
        const QRect room(headW() + (fc ? 0 : frozenW()), headH() + (fr ? 0 : frozenH()), viewport()->width(), viewport()->height());
        const QRect q = cellRect(who.row, who.col);
        if (q.width() < 2 || q.height() < 2 || !q.intersects(room)) continue;
        const QColor color = Theme::person(who.color);
        p.save();
        p.setClipRect(room);
        p.setPen(QPen(color, 2, Qt::SolidLine, Qt::FlatCap, Qt::MiterJoin));
        p.setBrush(Qt::NoBrush);
        p.drawRect(q.adjusted(0, 0, -1, -1));
        const auto a = arrived_.find(who.id);
        if ((a != arrived_.end() && t - a->second < kNameTime) || overPerson_ == who.id) {
            QFont f = font();
            f.setPixelSize(11);
            f.setWeight(QFont::DemiBold);
            p.setFont(f);
            const QString name = p.fontMetrics().elidedText(who.name.empty() ? tr("Somebody") : qs(who.name), Qt::ElideRight, 160);
            const int h = p.fontMetrics().height() + 2, w = p.fontMetrics().horizontalAdvance(name) + 10;
            const QRect tag(q.left() - 1, q.top() - h >= room.top() ? q.top() - h : q.bottom() + 1, w, h);
            p.fillRect(tag, color);
            p.setPen(Qt::white);
            p.drawText(tag, Qt::AlignCenter, name);
        }
        p.restore();
    }
}

// ---- filters and groups ----

void GridView::arrange() {
    sums_.clear();
    hover_ = {-1, -1};
    arr_ = wb_ ? cells::arrange(*wb_, sheet_, keep_, closed_[sheet_]) : cells::Arrangement();
    placeAdded();
    layoutAxes();
}
void GridView::placeAdded() {
    const int n = added_.to - added_.from + 1;
    if (!arr_.on || n <= 0 || view_.sortBy.empty()) return;
    if (sh()->rowIds != added_.ids) { added_ = {}; return; }  // rows came or went since, so these are others
    std::vector<int> mine;
    for (int r = added_.from; r <= added_.to; ++r) if (r >= arr_.header && r < arr_.end && arr_.lineOf(r) >= 0) mine.push_back(r);
    if (mine.empty() || added_.row < arr_.header || added_.row >= arr_.end || arr_.lineOf(added_.row) < 0) return;
    // Not out of the group that they are in
    int lo = arr_.lineOf(added_.row) - arr_.header, hi = lo;
    for (int r : mine) { const int l = arr_.lineOf(r) - arr_.header; lo = std::min(lo, l); hi = std::max(hi, l); }
    for (int l = lo; l <= hi; ++l) if (arr_.lines[l] < 0) return;
    auto& all = arr_.lines;
    std::erase_if(all, [&](int l) { return l >= added_.from && l <= added_.to; });
    const auto at = std::find(all.begin(), all.end(), added_.row);
    all.insert(added_.row < added_.from ? at + 1 : at, mine.begin(), mine.end());
    for (int l = lo; l <= hi; ++l) arr_.at[all[l] - arr_.header] = l;
}
void GridView::settleCursor() {
    if (!arr_.on || editing_) return;
    if (lineOf(cur_.y()) < 0) {
        const bool cols = anchor_.y() == 0 && end_.y() == kMaxRows - 1;
        cur_.setY(rowOf(nearLine(cur_.y())));
        if (!cols) anchor_ = end_ = cur_;
    } else if (!(anchor_.y() == 0 && end_.y() == kMaxRows - 1) && (lineOf(anchor_.y()) < 0 || lineOf(end_.y()) < 0)) anchor_ = end_ = cur_;
}
void GridView::hold(int r) { if (arr_.on) { held_ = r; keep_.insert(r); } }
void GridView::keep(int from, int to) {
    if (!arr_.on) return;
    for (int r = from; r <= std::min(to, from + 1000); ++r) keep_.insert(r);
    refresh();
}
void GridView::keepBeside(int from, int to, int row) {
    if (!arr_.on) return;
    keep_.clear();
    added_ = {from, std::min(to, from + 1000), row, sh()->rowIds};
    keep(from, to);
}
// The person goes to another row: rows that only stayed for them go where they belong.
void GridView::leaveRow(int to) {
    if (!arr_.on) return;
    bool again = false;
    int gone = -1;
    if (!keep_.empty() && !keep_.count(to)) {
        for (int r : keep_) gone = r;
        keep_.clear(); added_ = {};
        again = true;
    }
    if (held_ >= 0 && held_ != to) { held_ = -1; again = true; }
    if (!again && lineOf(to) >= 0) return;
    if (again) arrange();
    if (lineOf(to) < 0) { keep_.insert(to); arrange(); }
    updateBars();
    const auto* s = sh();
    if (gone < 0 || lineOf(gone) >= 0 || !view_.filters()) return;
    bool any = false;
    s->each({gone, 0, gone, kMaxCols - 1}, [&](int, int, const Cell& x) { any = any || !x.value.isBlank() || x.formula; });
    // Not when it is only inside a closed group
    if (any && arr_.matching < arr_.total) { std::set<std::string> none; if (cells::arrange(*wb_, sheet_, {}, none).lineOf(gone) < 0) QMetaObject::invokeMethod(this, [this, gone] { emit rowLeft(gone); }, Qt::QueuedConnection); }
}
int GridView::nearLine(int r) const {
    if (!arr_.on) return r;
    for (; r < arr_.end; ++r) if (const int l = arr_.lineOf(r); l >= 0) return l;
    return std::min(arr_.lineOf(r), arr_.lineCount() - 1);
}
int GridView::nearRow(int l) const {
    if (!arr_.on) return l;
    while (l < arr_.lineCount() - 1 && arr_.rowOf(l) < 0) ++l;
    return arr_.rowOf(l);
}
int GridView::stepRow(int from, int by) const {
    int at = nearLine(from);
    const int d = by > 0 ? 1 : -1;
    for (int n = std::abs(by); n > 0; --n) {
        int k = at;
        do k += d; while (k >= 0 && k < rows_.count() && (rows_.size(k) == 0 || rowOf(k) < 0));
        if (k < 0 || k >= rows_.count()) break;
        at = k;
    }
    return by ? rowOf(at) : from;
}
Range GridView::selLines() const {
    const Range g = selection();
    if (!arr_.on) return g;
    if (g.r0 == 0 && g.r1 == kMaxRows - 1) return {0, g.c0, rows_.count() - 1, g.c1};
    const int a = nearLine(anchor_.y()), b = nearLine(end_.y());
    return {std::min(a, b), g.c0, std::max(a, b), g.c1};
}
std::vector<int> GridView::pickedRows() const {
    // In the order they show. A selection that runs far past the data stops where the data does.
    const Range l = selLines();
    const int body = arr_.on ? arr_.header + int(arr_.lines.size()) : 0, past = lineOf(std::max(arr_.end, sh()->rowBound()));
    std::vector<int> rows;
    if (!arr_.on) { const Range t = trimmed(); for (int r = t.r0; r <= t.r1; ++r) rows.push_back(r); return rows; }
    for (int k = l.r0; k <= (l.r1 > past ? std::max(body - 1, std::min(l.r0, past)) : l.r1); ++k) if (const int r = rowOf(k); r >= 0) rows.push_back(r);
    return rows;
}
std::vector<Range> GridView::pieces(bool trim) const {
    if (!arr_.on) return {trim ? trimmed() : selection()};
    const Range l = selLines();
    const int c1 = trim ? trimmed().c1 : l.c1;
    std::vector<int> rows = pickedRows();
    std::sort(rows.begin(), rows.end());
    std::vector<Range> out;
    for (int r : rows) if (!out.empty() && out.back().r1 == r - 1) out.back().r1 = r; else out.push_back({r, l.c0, r, c1});
    return out;
}
std::vector<int> GridView::rowsFrom(int r, int n) const {
    std::vector<int> v;
    for (int l = nearLine(r); int(v.size()) < n && l < rows_.count(); ++l) if (const int k = rowOf(l); k >= 0) v.push_back(k);
    return v;
}
void GridView::openGroups(bool open) {
    if (!arr_.on) return;
    auto& shut = closed_[sheet_];
    shut.clear();
    keep_.clear(); added_ = {};
    held_ = -1;
    arrange();
    if (!open) { for (auto& g : arr_.groups) shut.insert(g.path); arrange(); }
    settleCursor();
    refresh();
    emit selectionChanged();
}
void GridView::toggleGroup(int l) {
    const auto* g = arr_.groupAt(l);
    if (!g) return;
    const std::string path = g->path;
    auto& shut = closed_[sheet_];
    if (!shut.erase(path)) shut.insert(path);
    keep_.clear(); added_ = {};
    held_ = -1;
    arrange();
    settleCursor();
    refresh();
    emit selectionChanged();
}
static QColor blend(const QColor& c, const QColor& under, double a) {
    auto mix = [a](int x, int y) { return int(x * a + y * (1 - a) + 0.5); };
    return QColor(mix(c.red(), under.red()), mix(c.green(), under.green()), mix(c.blue(), under.blue()));
}
const GridView::Sum& GridView::sumAt(int l, int c) const {
    static const Sum none;
    const auto* g = arr_.summaryAt(l);
    if (!g) return none;
    const auto [it, fresh] = sums_.try_emplace({int(g - arr_.groups.data()), c});
    if (fresh) {
        Sum& s = it->second;
        s.calc = view_.summary(c);
        s.kind = cells::columnKind(*wb_, sheet_, c);
        s.shown = cells::summarize(*wb_, sheet_, arr_.order.data() + g->first, g->count, c, s.calc);
    }
    return it->second;
}
QString GridView::summaryText(int l, int c) const { return qs(sumAt(l, c).shown.text); }
void GridView::drawSummary(QPainter& p, int l, int W) {
    const Theme& th = Theme::current();
    const auto* g = arr_.summaryAt(l);
    const auto* s = sh();
    const int hw = headW(), fw = frozenW(), m = std::max(3, int(7 * zoom_)), used = cells::columnsInUse(*wb_, sheet_);
    const QRect q(0, yLine(l), W, rows_.size(l));
    const QColor paper = blend(QColor(QRgb(g->color)), th.bg, (th.dark ? 0.18 : 0.1) / (1 + 0.5 * g->level)), quiet = blend(th.ink, paper, 0.7);
    p.fillRect(q, paper);
    QFont f = font(), b = f;
    f.setPixelSize(std::max(8, int(12 * zoom_)));
    b.setPixelSize(std::max(8, int(13 * zoom_)));
    b.setBold(true);
    p.setFont(b);
    p.setPen(quiet);
    p.drawText(QRect(0, q.top(), hw, q.height()), Qt::AlignCenter, QString::fromUtf8("\xCE\xA3"));
    for (int part = 0; part < 2; ++part) {
        p.save();
        p.setClipRect(part ? QRect(hw, q.top(), fw, q.height()) : QRect(hw + fw, q.top(), W, q.height()), Qt::IntersectClip);
        for (int c = part ? 0 : std::max(s->freezeCols, colAt(hw + fw + 1)); c < (part ? s->freezeCols : kMaxCols) && xOf(c) < W; ++c) {
            if (!cols_.size(c)) continue;
            const QRect box = summaryRect(l, c);
            p.setPen(blend(th.line, paper, 0.6));
            p.drawLine(box.right(), box.top(), box.right(), box.bottom());
            const bool over = hover_ == QPoint(c, l);
            if (over) p.fillRect(box.adjusted(0, 0, -1, -1), blend(th.ink, paper, 0.07));
            if (c >= used && !over) continue;
            const Sum& x = sumAt(l, c);
            const QRect in = box.adjusted(m, 0, -m, 0);
            const bool number = x.kind == cells::ColumnKind::Number || x.kind == cells::ColumnKind::Date;
            if (x.calc == cells::Calc::None) {
                // Something to click on, until the first calculation is chosen
                if (!over && !(view_.summaries.empty() && x.kind == cells::ColumnKind::Number)) continue;
                p.setFont(f);
                p.setPen(over ? th.ink : quiet);
                p.drawText(in, Qt::AlignVCenter | (number ? Qt::AlignRight : Qt::AlignLeft), p.fontMetrics().elidedText(tr("Summary..."), Qt::ElideRight, in.width()));
                continue;
            }
            const QString value = x.shown.text.empty() ? QString::fromUtf8("\xE2\x80\x93") : qs(x.shown.text);
            const QFontMetrics big(b), small(f);
            const int wide = big.horizontalAdvance(value), gap = int(6 * zoom_), room = in.width() - wide - gap;
            QString name = calcTitle(x.calc, x.kind, true);
            if (small.horizontalAdvance(name) > room) name = room >= small.horizontalAdvance("Abc...") ? small.elidedText(name, Qt::ElideRight, room) : QString();
            const int all = wide + (name.isEmpty() ? 0 : small.horizontalAdvance(name) + gap);
            int at = number ? in.right() + 1 - all : in.left();
            if (!name.isEmpty()) {
                p.setFont(f);
                p.setPen(quiet);
                p.drawText(QRect(at, box.top(), all, box.height()), Qt::AlignVCenter | Qt::AlignLeft, name);
                at += small.horizontalAdvance(name) + gap;
            }
            p.setFont(b);
            p.setPen(x.shown.error || x.shown.red ? th.neg : th.ink);
            // A number that doesn't fit must not look like a shorter number
            if (wide > box.width() - 4) p.drawText(box, Qt::AlignCenter, QString(std::max(1, (box.width() - 6) / std::max(1, big.horizontalAdvance('#'))), '#'));
            else p.drawText(QRect(std::max(at, box.left() + 2), box.top(), wide + 4, box.height()), Qt::AlignVCenter | Qt::AlignLeft, value);
        }
        p.restore();
    }
    p.setPen(th.line);
    p.drawLine(q.bottomLeft(), q.bottomRight());
}
void GridView::hoverSummary(const QPoint& pt) {
    const int l = pt.y() >= headH() && pt.x() >= headW() ? lineAt(pt.y()) : -1;
    const QPoint now = l >= 0 && arr_.summaryAt(l) && !editing_ ? QPoint(colAt(pt.x()), l) : QPoint(-1, -1);
    if (now == hover_) return;
    hover_ = now;
    viewport()->update();
}
void GridView::drawGroups(QPainter& p, int from, int W, int H) {
    const Theme& th = Theme::current();
    const int hw = headW();
    QFont f = font();
    f.setPixelSize(std::max(8, int(12 * zoom_)));
    QFont b = f;
    b.setPixelSize(std::max(8, int(13 * zoom_)));
    b.setBold(true);
    std::map<int, QString> names;
    // The groups that the first line on screen is in
    int inside[cells::kMaxGroupBy] = {-1, -1, -1};
    if (from < arr_.header + int(arr_.lines.size())) for (int l = from - 1, want = cells::kMaxGroupBy; l >= arr_.header && want > 0; --l) {
        if (const auto* g = arr_.groupAt(l); g && g->level < want) { want = g->level; inside[want] = g->color; }
        else if (const auto* e = arr_.summaryAt(l); e && e->level < want) want = e->level;  // that group has ended
    }
    const int levels = int(view_.groupBy.size()), bar = std::max(3, int(4 * zoom_));
    auto bars = [&](int y, int h, int n) { for (int k = 0; k < n; ++k) if (inside[k] >= 0) p.fillRect(QRect(k * bar, y, bar, h), QColor(QRgb(inside[k]))); };
    p.save();
    p.setClipRect(QRect(0, headH() + frozenH(), W, H));
    for (int l = from; l < rows_.count() && yLine(l) < H; ++l) {
        const auto* g = arr_.groupAt(l);
        if (const auto* e = arr_.summaryAt(l)) {
            inside[e->level] = e->color;
            for (int k = e->level + 1; k < cells::kMaxGroupBy; ++k) inside[k] = -1;
            drawSummary(p, l, W);
            bars(yLine(l), rows_.size(l), e->level + 1);
            inside[e->level] = -1;
            continue;
        }
        if (!g) {
            if (l >= arr_.header + int(arr_.lines.size())) break;
            bars(yLine(l), rows_.size(l), levels);
            continue;
        }
        for (int k = g->level; k < cells::kMaxGroupBy; ++k) inside[k] = k == g->level ? g->color : -1;
        const QRect q(0, yLine(l), W, rows_.size(l));
        const double strength = (th.dark ? 0.34 : 0.22) / (1 + 0.5 * g->level);
        p.fillRect(q, blend(QColor(QRgb(g->color)), th.bg, strength));
        p.setPen(th.line);
        p.drawLine(q.topLeft() - QPoint(0, 1), q.topRight() - QPoint(0, 1));
        p.drawLine(q.bottomLeft(), q.bottomRight());
        bars(q.top(), q.height(), g->level + 1);
        int x = int((16 + 22 * g->level) * zoom_);
        const double y = q.center().y() + 0.5, k = 3.6 * zoom_;
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(th.ink, 1.7 * zoom_, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        const QPointF m(x + k, y);
        if (g->open) p.drawPolyline(QPolygonF({m + QPointF(-k, -k / 2), m + QPointF(0, k / 2), m + QPointF(k, -k / 2)}));
        else p.drawPolyline(QPolygonF({m + QPointF(-k / 2, -k), m + QPointF(k / 2, 0), m + QPointF(-k / 2, k)}));
        p.setRenderHint(QPainter::Antialiasing, false);
        x = std::max(int((34 + 22 * g->level) * zoom_), 0) + int(4 * zoom_);
        auto word = [&](const QString& t, const QFont& font, const QColor& c, int most) {
            p.setFont(font);
            p.setPen(c);
            const QString s = p.fontMetrics().elidedText(t, Qt::ElideRight, most);
            p.drawText(QRect(x, q.top(), most + 4, q.height()), Qt::AlignVCenter | Qt::AlignLeft, s);
            x += p.fontMetrics().horizontalAdvance(s) + int(9 * zoom_);
        };
        auto [name, fresh] = names.try_emplace(g->col);
        if (fresh) {
            const std::string t = cells::columnTitle(*wb_, sheet_, g->col);
            name->second = t.empty() ? tr("Column %1").arg(qs(cells::colName(g->col))) : qs(t);
        }
        const QColor quiet = blend(th.ink, blend(QColor(QRgb(g->color)), th.bg, strength), 0.76);  // readable on any color
        word(name->second, f, quiet, std::max(60, W / 5));
        const auto* type = wb_->lookType(sheet_, g->col);
        const bool box = type && type->kind == cells::Kind::Checkbox;
        word(g->label.empty() ? tr("(Empty)") : box && g->label == "TRUE" ? tr("Checked") : box && g->label == "FALSE" ? tr("Not checked") : qs(g->label), b, g->label.empty() ? quiet : th.ink, std::max(80, W / 2 - hw));
        word(QLocale(QLocale::English).toString(g->count), f, quiet, 120);
    }
    p.restore();
}

void GridView::setZoom(double z) {
    z = std::clamp(z, 0.5, 3.0);
    if (z == zoom_) return;
    const int r = lineAt(headH() + frozenH() + 1), c = colAt(headW() + frozenW() + 1);
    zoom_ = z;
    layoutAxes();
    updateBars();
    verticalScrollBar()->setValue(int(rows_.pos(r) - frozenH()));
    horizontalScrollBar()->setValue(int(cols_.pos(c) - frozenW()));
    placeEditor();
    viewport()->update();
}

int GridView::headW() const {
    const int line = rows_.at(verticalScrollBar()->value() + frozenH() + viewport()->height());
    const int last = arr_.on ? std::max(arr_.end, nearRow(line) + 1) : line + 1;
    QFont f = font();
    f.setPixelSize(std::max(8, int(12 * zoom_)));
    return std::max(int(44 * std::max(0.8, zoom_)), QFontMetrics(f).horizontalAdvance(QString::number(last)) + 14);
}
int GridView::frozenW() const { return sh() ? int(cols_.pos(sh()->freezeCols)) : 0; }
int GridView::frozenH() const { return sh() ? int(rows_.pos(sh()->freezeRows)) : 0; }
int GridView::xOf(int c) const {
    const bool fr = sh() && c < sh()->freezeCols;
    return headW() + int(cols_.pos(c) - (fr ? 0 : horizontalScrollBar()->value()));
}
int GridView::yLine(int l) const {
    const bool fr = sh() && l < sh()->freezeRows;
    return headH() + int(rows_.pos(l) - (fr ? 0 : verticalScrollBar()->value()));
}
int GridView::yOf(int r) const { return yLine(nearLine(r)); }
int GridView::colAt(int x) const {
    const int p = std::max(0, x - headW());
    return cols_.at(p < frozenW() ? p : p + horizontalScrollBar()->value());
}
int GridView::lineAt(int y) const {
    const int p = std::max(0, y - headH());
    return rows_.at(p < frozenH() ? p : p + verticalScrollBar()->value());
}
int GridView::rowAt(int y) const { return nearRow(lineAt(y)); }
QRect GridView::cellRect(int r, int c) const { return {xOf(c), yOf(r), cols_.size(c), rows_.size(nearLine(r))}; }
QRect GridView::lineRect(const Range& g) const {
    // Kept near the view, so that whole columns don't become enormous rectangles.
    const int w = viewport()->width() + 50, h = viewport()->height() + 50;
    const int x0 = std::max(xOf(g.c0), -50), y0 = std::max(yLine(g.r0), -50);
    const int x1 = std::min(xOf(g.c1) + cols_.size(g.c1), w), y1 = std::min(yLine(g.r1) + rows_.size(g.r1), h);
    return QRect(QPoint(x0, y0), QPoint(x1 - 1, y1 - 1));
}
std::vector<QRect> GridView::rowRects(const Range& g) const {
    if (!arr_.on) return {lineRect(g)};
    // Only what is on screen, and a little more so that no edge shows where the screen ends
    std::vector<QRect> out;
    const int top = std::max(sh()->freezeRows, lineAt(headH() + frozenH()) - 2), bottom = std::min(rows_.count() - 1, lineAt(viewport()->height()) + 3);
    int from = -1, last = -1;
    auto close = [&] { if (from >= 0) out.push_back(lineRect({from, g.c0, last, g.c1})); from = -1; };
    auto scan = [&](int a, int b) {
        for (int l = a; l <= b; ++l) {
            const int r = rowOf(l);
            if (r < g.r0 || r > g.r1) { close(); continue; }
            if (from < 0) from = l;
            last = l;
        }
    };
    scan(0, sh()->freezeRows - 1);
    if (top > sh()->freezeRows) close();
    scan(top, bottom);
    close();
    return out;
}

void GridView::updateBars() {
    const auto* s = sh();
    const int vw = viewport()->width() - headW(), vh = viewport()->height() - headH();
    auto setup = [](QScrollBar* b, const Pixels& a, int used, int cur, int view, int line) {
        const int shown = a.at(qint64(b->value()) + view);
        const int last = std::min(a.count() - 1, std::max({used + 50, cur + 20, shown + 20}));
        b->setRange(0, int(std::max<qint64>(0, a.pos(last) + a.size(last) - view)));
        b->setPageStep(std::max(1, view));
        b->setSingleStep(line);
    };
    setup(verticalScrollBar(), rows_, !s ? 0 : arr_.on ? arr_.header + int(arr_.lines.size()) : s->rowBound(), std::min(nearLine(cur_.y()), rows_.count() - 1), vh, int(kRowHeight * zoom_));
    setup(horizontalScrollBar(), cols_, s ? s->colCount() : 0, cur_.x(), vw, int(40 * zoom_));
}
void GridView::resizeEvent(QResizeEvent*) { updateBars(); placeEditor(); }
void GridView::scrollContentsBy(int, int) { updateBars(); placeEditor(); viewport()->update(); }

Range GridView::selection() const {
    return {std::min(anchor_.y(), end_.y()), std::min(anchor_.x(), end_.x()), std::max(anchor_.y(), end_.y()), std::max(anchor_.x(), end_.x())};
}
Range GridView::trimmed() const {
    Range g = selection();
    if (const auto* s = sh()) {
        g.r1 = std::max(g.r0, std::min(g.r1, s->rowBound() - 1));
        g.c1 = std::max(g.c0, std::min(g.c1, s->colCount() - 1));
    }
    return g;
}
void GridView::select(int r, int c, bool extend, bool scroll) {
    r = std::clamp(r, 0, kMaxRows - 1);
    c = std::clamp(c, 0, kMaxCols - 1);
    if (!extend) leaveRow(r);
    if (extend) end_ = QPoint(c, r);
    else cur_ = anchor_ = end_ = QPoint(c, r);
    updateBars();
    if (scroll) scrollTo(r, c);
    viewport()->update();
    emit selectionChanged();
}
void GridView::selectRange(const Range& g, int r, int c) {
    leaveRow(r);
    anchor_ = QPoint(g.c0, g.r0);
    end_ = QPoint(g.c1, g.r1);
    cur_ = QPoint(c, r);
    viewport()->update();
    emit selectionChanged();
}
void GridView::scrollTo(int r, int c) {
    const auto* s = sh();
    if (!s) return;
    if (r >= s->freezeRows) {
        auto* b = verticalScrollBar();
        const int l = nearLine(r);
        const qint64 a = rows_.pos(l) - frozenH(), z = rows_.pos(l) + rows_.size(l) - (viewport()->height() - headH());
        if (b->value() > a) b->setValue(int(a)); else if (b->value() < z) b->setValue(int(std::min(a, z)));
    }
    if (c >= s->freezeCols) {
        auto* b = horizontalScrollBar();
        const qint64 a = cols_.pos(c) - frozenW(), z = cols_.pos(c) + cols_.size(c) - (viewport()->width() - headW());
        if (b->value() > a) b->setValue(int(a)); else if (b->value() < z) b->setValue(int(std::min(a, z)));
    }
}

// ---- drawing ----

QFont GridView::fontFor(const Style& s) const {
    QFont f = font();
    if (!s.font.empty()) f.setFamily(qs(s.font));
    f.setPixelSize(std::max(5, int((s.size ? s.size : 10) * 4.0 / 3 * zoom_ + 0.5)));
    f.setBold(s.bold);
    f.setItalic(s.italic);
    f.setUnderline(s.underline);
    f.setStrikeOut(s.strike);
    return f;
}

void GridView::drawCell(QPainter& p, const Cell& x, int r, int c, const QRect& box, int room) {
    const Style& st = wb_->styleAt(sheet_, r, c);
    bool red = false;
    QString t = qs(wb_->reveal(sheet_, r, c, &red));
    if (t.isEmpty() || box.width() <= 0 || box.height() <= 0) return;  // a hidden row or column
    const Theme& th = Theme::current();
    p.setFont(fontFor(st));
    const bool shut = cells::isSealed(x.value) && t == cells::kMask;
    p.setPen(shut ? th.mute : st.color >= 0 ? QColor(QRgb(st.color)) : red || x.value.isError() ? th.neg : sh()->filledCol(c) && !sh()->lookupCol(c) ? th.mute : th.ink);
    int h = st.align;
    if (!h) h = x.value.isNumber() ? 3 : x.value.isBool() || x.value.isError() ? 2 : 1;
    const int v = st.valign == 1 ? Qt::AlignTop : st.valign == 2 ? Qt::AlignBottom : Qt::AlignVCenter;
    const int m = std::max(3, int(7 * zoom_));
    QRect in = box.adjusted(m, 1, -m, -1);
    int flags = v | (h == 3 ? Qt::AlignRight : h == 2 ? Qt::AlignHCenter : Qt::AlignLeft) | Qt::TextDontClip;
    if (st.wrap && x.value.isText()) flags |= Qt::TextWordWrap;
    else {
        t.replace('\n', ' ');
        const int w = p.fontMetrics().horizontalAdvance(t);
        if (x.value.isNumber() && w > box.width() - 4) {
            // A number that doesn't fit must not look like a shorter number.
            t = QString(std::max(1, (box.width() - 6) / std::max(1, p.fontMetrics().horizontalAdvance('#'))), '#');
            flags = v | Qt::AlignHCenter;
        } else if (x.value.isText() && h == 1 && w > in.width()) in.setRight(in.right() + room);
    }
    p.save();
    p.setClipRect(QRect(box.left() + 1, box.top(), box.width() - 2 + (flags & Qt::TextWordWrap ? 0 : room), box.height()), Qt::IntersectClip);
    p.drawText(in, flags, t);
    p.restore();
}

bool GridView::rowInUse(int r) const {
    return sh()->rowUsed(r);
}
QRect GridView::tickRect(int r, int c) const {
    const auto* s = sh();
    const auto* t = wb_->lookAt(sheet_, r, c);
    if (!t || t->kind != cells::Kind::Checkbox || (arr_.on && lineOf(r) < 0)) return {};
    const Cell& x = s->at(r, c);
    if (!x.value.isBool() && !(x.value.isBlank() && !x.formula && !s->filledCol(c) && (r == cur_.y() || rowInUse(r)))) return {};
    const QRect box = cellRect(r, c);
    const int z = std::min({int(17 * zoom_), box.width() - 6, box.height() - 6});
    if (z < 5) return {};
    const int h = wb_->styleAt(sheet_, r, c).align, m = int(7 * zoom_);
    return {h == 1 ? box.left() + m : h == 3 ? box.right() - m - z : box.center().x() - z / 2, box.center().y() - z / 2, z, z};
}
QRect GridView::cellButton() const {
    const auto* s = sh();
    if (!s || editing_ || drag_ == Fill || !(anchor_ == end_) || (arr_.on && lineOf(cur_.y()) < 0)) return {};
    const auto* t = wb_->lookAt(sheet_, cur_.y(), cur_.x());
    const Cell& x = s->at(cur_.y(), cur_.x());
    if (!t || x.formula || x.spilled || s->filledCol(cur_.x())) { if (!t || (t->kind != cells::Kind::Email && t->kind != cells::Kind::Url)) return {}; }
    using cells::Kind;
    if (t->kind == Kind::Any || t->kind == Kind::Checkbox || t->kind == Kind::Phone || t->kind == Kind::Text || t->kind == Kind::Encrypted || t->numeric()) return {};
    if ((t->kind == Kind::Email || t->kind == Kind::Url) && (!x.value.isText() || cells::linkOf(t->kind, x.value.str()).empty())) return {};
    const QRect q = cellRect(cur_.y(), cur_.x());
    const int z = std::min(int(20 * zoom_), q.height() - 6);
    if (z < 8 || q.width() < z + 14) return {};
    return {q.right() - z - 3, t->kind == Kind::LongText ? q.top() + 3 : q.center().y() - z / 2, z, z};
}
bool GridView::overLink(const QPoint& pt) const {
    if (!sh() || pt.x() < headW() || pt.y() < headH() || heading(lineAt(pt.y()))) return false;
    const int r = rowAt(pt.y()), c = colAt(pt.x());
    const auto* t = wb_->lookAt(sheet_, r, c);
    const auto& v = wb_->valueAt(sheet_, r, c);
    if (Tag g; linkedTag(pt, g)) return true;
    return t && v.isText() && !cells::linkOf(t->kind, v.str()).empty();
}
std::vector<GridView::Tag> GridView::tagsIn(const QFontMetrics& fm, const cells::ColumnType& t, int r, int c, const QRect& box) const {
    std::vector<Tag> all;
    const std::string text = wb_->display(sheet_, r, c);
    if (t.kind == cells::Kind::Link) for (auto& l : wb_->linkParts(t, text)) all.push_back({{}, qs(l.name), l.row >= 0 ? cells::kLinkColor : -1, l.row});
    else for (auto& n : t.parts(text)) { const int i = t.option(n); all.push_back({{}, qs(n), i >= 0 ? t.options[i].color : -1, -1}); }
    const int h = std::min(fm.height() + int(5 * zoom_), box.height() - 4), gap = int(4 * zoom_), valign = wb_->styleAt(sheet_, r, c).valign;
    const int start = box.left() + int(5 * zoom_), right = box.right() - int(4 * zoom_);
    int left = start, wide = -gap;
    for (auto& g : all) wide += tagWidth(fm, g.name, zoom_) + gap;
    const bool one = left + wide <= right || all.size() == 1 || box.height() < 2 * (h + gap) + 2;
    int y = !one || valign == 1 ? box.top() + gap : valign == 2 ? box.bottom() - h - gap : box.center().y() - h / 2;
    for (size_t k = 0; k < all.size(); ++k) {
        const int w = tagWidth(fm, all[k].name, zoom_);
        if (left > start && left + std::min(w, int(30 * zoom_)) > right) {  // the next line, if the row is tall enough
            if (one || y + 2 * h + gap > box.bottom()) { all.resize(k); break; }
            y += h + gap;
            left = start;
        }
        if (!one && left > start && left + w > right && y + 2 * h + gap <= box.bottom()) { y += h + gap; left = start; }
        all[k].at = {left, y, std::min(w, right - left), h};
        left += w + gap;
    }
    return all;
}
const GridView::Tag* GridView::linkedTag(const QPoint& pt, Tag& out) const {
    const int r = rowAt(pt.y()), c = colAt(pt.x());
    const auto* t = wb_->lookAt(sheet_, r, c);
    if (!t || t->kind != cells::Kind::Link || wb_->valueAt(sheet_, r, c).isBlank()) return nullptr;
    for (auto& g : tagsIn(QFontMetrics(fontFor(wb_->styleAt(sheet_, r, c))), *t, r, c, cellRect(r, c))) if (g.row >= 0 && g.at.contains(pt)) { out = g; return &out; }
    return nullptr;
}
void GridView::drawCorner(QPainter& p, const QRect& box) const {
    const int z = std::min(std::max(5, int(7 * zoom_)), box.width());
    if (z <= 0) return;
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(Theme::current().neg);
    p.drawPolygon(QPolygonF({QPointF(box.right() - z, box.top()), QPointF(box.right(), box.top()), QPointF(box.right(), box.top() + z)}));
    p.restore();
}
bool GridView::drawTyped(QPainter& p, const Cell& x, const cells::ColumnType& t, int r, int c, const QRect& box) {
    using cells::Kind;
    if (box.width() <= 0 || box.height() <= 0) return true;
    const Theme& th = Theme::current();
    const Style& st = wb_->styleAt(sheet_, r, c);
    const int m = std::max(3, int(7 * zoom_));
    const QRect inside(box.left() + 1, box.top(), box.width() - 2, box.height() - 1);
    p.save();
    p.setClipRect(inside, Qt::IntersectClip);
    struct Restore { QPainter& p; ~Restore() { p.restore(); } } restore{p};
    if (t.filled()) return false;
    const bool looked = sh()->lookupCol(c);
    if (t.kind == Kind::Checkbox) {
        QRect q = tickRect(r, c);
        if (q.isEmpty()) return x.value.isBlank() || x.value.isBool();
        q.moveTop(box.center().y() - q.height() / 2);
        const bool on = x.value.isBool() && x.value.boolean();
        p.setRenderHint(QPainter::Antialiasing);
        const QColor fill = st.color >= 0 ? QColor(QRgb(st.color)) : th.green;
        p.setPen(QPen(on ? fill : th.mute, 1.3));
        p.setBrush(on ? QBrush(fill) : QBrush(th.bg));
        const double k = q.width() / 17.0;
        p.drawRoundedRect(QRectF(q).adjusted(0.5, 0.5, -0.5, -0.5), 3.5 * k, 3.5 * k);
        if (on) {
            p.setPen(QPen(th.bg, 2 * k, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.setBrush(Qt::NoBrush);
            const QPointF o = QPointF(q.topLeft());
            p.drawPolyline(QPolygonF({o + QPointF(4.2, 8.8) * k, o + QPointF(7.2, 11.8) * k, o + QPointF(12.8, 5.4) * k}));
        }
        return true;
    }
    if (!t.fits(x.value) && !t.picks()) {  // a corner that says it isn't what the column holds
        if (!looked) drawCorner(p, box);
        return false;
    }
    if (t.kind == Kind::Date && r == cur_.y() && c == cur_.x()) if (const QRect b = cellButton(); !b.isEmpty()) {  // beside its button, if there is room
        const QRect left(box.topLeft(), QPoint(b.left() - 1, box.bottom()));
        if (QFontMetrics(fontFor(st)).horizontalAdvance(qs(wb_->reveal(sheet_, r, c))) <= left.width() - 4) { drawCell(p, x, r, c, left, 0); return true; }
        return false;
    }
    QFont f = fontFor(st);
    p.setFont(f);
    if (t.kind == Kind::Link ? !x.value.isBlank() && !x.value.isError() : t.picks() && x.value.isText()) {
        for (auto& g : tagsIn(p.fontMetrics(), t, r, c, box)) drawTag(p, g.at, g.name, g.color, zoom_);
        return true;
    }
    if (!x.value.isText()) return false;
    if (t.kind == Kind::Text) {
        const QString s = qs(x.value.str());
        const QRect in = box.adjusted(m, 1, -m, -1);
        if (st.wrap || p.fontMetrics().horizontalAdvance(s) <= in.width()) return false;
        p.setPen(st.color >= 0 ? QColor(QRgb(st.color)) : th.ink);
        p.drawText(in, (st.valign == 1 ? Qt::AlignTop : st.valign == 2 ? Qt::AlignBottom : Qt::AlignVCenter) | Qt::AlignLeft, p.fontMetrics().elidedText(s, Qt::ElideRight, in.width()));
        return true;
    }
    if (t.kind == Kind::LongText) {
        const bool tall = box.height() >= 2 * p.fontMetrics().lineSpacing() + 6;
        const QColor ink = st.color >= 0 ? QColor(QRgb(st.color)) : th.ink;
        if (!x.rich) {
            QString s = qs(x.value.str()).left(4000);
            p.setPen(ink);
            const QRect in = box.adjusted(m, tall ? 5 : 1, -m, -1);
            if (tall) p.drawText(in, Qt::TextWordWrap | Qt::AlignTop | Qt::AlignLeft, s);
            else p.drawText(in, Qt::AlignVCenter | Qt::AlignLeft, p.fontMetrics().elidedText(s.replace('\n', ' '), Qt::ElideRight, in.width()));
            return true;
        }
        QTextDocument d;
        d.setDefaultFont(f);
        d.setDocumentMargin(0);
        fromRich(&d, *x.rich, true);
        d.setTextWidth(tall ? box.width() - 2 * m : 100000);
        p.translate(box.left() + m, tall ? box.top() + 5 : box.center().y() - p.fontMetrics().height() / 2);
        d.setDefaultStyleSheet({});
        QAbstractTextDocumentLayout::PaintContext how;
        how.palette.setColor(QPalette::Text, ink);
        const int high = tall ? box.height() - 6 : p.fontMetrics().height() + 1;
        p.setClipRect(QRect(0, 0, box.width() - 2 * m, high), Qt::IntersectClip);
        how.clip = QRectF(0, 0, box.width() - 2 * m, high);
        d.documentLayout()->draw(&p, how);
        return true;
    }
    if (t.kind == Kind::Email || t.kind == Kind::Url) {
        f.setUnderline(true);
        p.setFont(f);
        p.setPen(st.color >= 0 ? QColor(QRgb(st.color)) : th.acc);
        const QRect in = box.adjusted(m, 1, -m, -1);
        const int flags = (st.valign == 1 ? Qt::AlignTop : st.valign == 2 ? Qt::AlignBottom : Qt::AlignVCenter) | (st.align == 3 ? Qt::AlignRight : st.align == 2 ? Qt::AlignHCenter : Qt::AlignLeft);
        p.drawText(in, flags, p.fontMetrics().elidedText(qs(x.value.str()), Qt::ElideRight, in.width()));
        return true;
    }
    return false;
}

QRect GridView::typeIcon(int c) const {
    if (!sh() || !sh()->colType.count(c) || sh()->colType.at(c).kind == cells::Kind::Any || cols_.size(c) < 46 * zoom_) return {};
    const int z = int(14 * std::max(0.8, zoom_));
    return {xOf(c) + int(6 * zoom_), headH() / 2 - z / 2, z, z};
}

QRect GridView::primaryIcon(int c) const {  // only in sheets used as tables
    if (!sh() || c != sh()->primary || cols_.size(c) < 62 * zoom_ || (!c && sh()->colType.empty() && !wb_->linkedTo(sheet_))) return {};
    const int z = int(13 * std::max(0.8, zoom_));
    return {xOf(c) + cols_.size(c) - z - int(6 * zoom_), headH() / 2 - z / 2, z, z};
}
QRect GridView::aboutIcon(int c) const {
    const QRect key = primaryIcon(c);
    if (!sh() || !sh()->colAbout.count(c) || cols_.size(c) < (key.isEmpty() ? 62 : 80) * zoom_) return {};
    const int z = int(14 * std::max(0.8, zoom_));
    return {(key.isEmpty() ? xOf(c) + cols_.size(c) - int(6 * zoom_) : key.left() - int(3 * zoom_)) - z, headH() / 2 - z / 2, z, z};
}

void GridView::drawBorders(QPainter& p, int r0, int c0, int r1, int c1, bool fr, bool fc) {
    const auto* s = sh();
    const Theme& th = Theme::current();
    // The rows and columns that show, and one more on each side: the edges they share are drawn here too
    auto shown = [](const Pixels& a, int from, int to) {
        std::vector<int> v;
        int k = from - 1;
        for (int n = 0; k >= 0 && !a.size(k) && n < 5000; ++n) --k;
        if (k >= 0) v.push_back(k);
        for (k = from; k <= to; ++k) if (a.size(k)) v.push_back(k);
        for (int n = 0; k < a.count() && !a.size(k) && n < 5000; ++n) ++k;
        if (k < a.count()) v.push_back(k);
        return v;
    };
    const auto ls = shown(rows_, r0, r1), cs = shown(cols_, c0, c1);
    if (ls.empty() || cs.empty()) return;
    LineGrid g;
    bool any = false;
    for (int l : ls) for (int c : cs) {
        const int id = rowOf(l) < 0 ? 0 : s->styleAt(rowOf(l), c);
        const Style* st = id ? &wb_->style(id) : nullptr;
        g.cells.push_back(st && st->borders.any() ? &st->borders : nullptr);
        g.fills.push_back(st ? st->fill : -1);
        any = any || g.cells.back();
    }
    if (!any) return;
    const int dx = headW() - (fc ? 0 : horizontalScrollBar()->value()), dy = headH() - (fr ? 0 : verticalScrollBar()->value());
    for (int c : cs) g.x.push_back(dx + int(cols_.pos(c)));
    g.x.push_back(g.x.back() + cols_.size(cs.back()));
    for (int l : ls) g.y.push_back(dy + int(rows_.pos(l)));
    g.y.push_back(g.y.back() + rows_.size(ls.back()));
    g.scale = std::max(1, int(zoom_ + 0.25));
    g.phaseX = -dx; g.phaseY = -dy;
    g.startsX = cols_.pos(cs.front()) == 0; g.startsY = rows_.pos(ls.front()) == 0;
    g.ink = th.ink; g.paper = th.bg;
    drawLines(p, g);
}

void GridView::drawPane(QPainter& p, const QRect& clip, int r0, int c0) {  // rows are lines here
    if (clip.isEmpty()) return;
    const auto* s = sh();
    const Theme& th = Theme::current();
    const bool fr = r0 < s->freezeRows, fc = c0 < s->freezeCols;
    const int r1 = fr ? s->freezeRows - 1 : lineAt(clip.bottom()), c1 = fc ? s->freezeCols - 1 : colAt(clip.right());
    p.save();
    p.setClipRect(clip);
    std::vector<int> xs, ys;
    for (int c = c0; c <= c1 + 1; ++c) xs.push_back(headW() + int(cols_.pos(c)) - (fc ? 0 : horizontalScrollBar()->value()));
    for (int r = r0; r <= r1 + 1; ++r) ys.push_back(headH() + int(rows_.pos(r)) - (fr ? 0 : verticalScrollBar()->value()));
    auto box = [&](int r, int c) { return QRect(xs[c - c0], ys[r - r0], xs[c - c0 + 1] - xs[c - c0], ys[r - r0 + 1] - ys[r - r0]); };
    p.setPen(th.grid);
    for (int x : xs) p.drawLine(x - 1, clip.top(), x - 1, clip.bottom());
    for (int y : ys) p.drawLine(clip.left(), y - 1, clip.right(), y - 1);
    for (int r = r0; r <= r1; ++r)
        for (int c = c0; c <= c1; ++c)
            if (const int id = box(r, c).isEmpty() || rowOf(r) < 0 ? 0 : s->styleAt(rowOf(r), c)) if (const Style& st = wb_->style(id); st.fill >= 0) p.fillRect(box(r, c).adjusted(-1, -1, 0, 0), QColor(QRgb(st.fill)));

    const Range sel = selection(), lines = selLines();
    if (sel.r0 != sel.r1 || sel.c0 != sel.c1) {
        const QRect all = lineRect(lines);
        QColor t = th.acc;
        t.setAlpha(th.dark ? 48 : 28);
        QRegion reg(all);
        if (lines.contains(nearLine(cur_.y()), cur_.x())) reg -= cellRect(cur_.y(), cur_.x());
        for (const QRect& q : reg) p.fillRect(q, t);
    }
    for (const auto& ref : refs_) {
        const int on = ref.sheet.isEmpty() ? editSheet_ : wb_->sheetByName(ss(ref.sheet));
        if (on != sheet_) continue;
        QColor t = Theme::ref(ref.color);
        t.setAlpha(th.dark ? 50 : 28);
        for (const QRect& q : rowRects(ref.range)) p.fillRect(q, t);
    }
    for (int l = r0; l <= r1; ++l) {
        const int r = rowOf(l);
        if (r < 0 || ys[l - r0] == ys[l - r0 + 1]) continue;
        auto room = [&](int c) {  // empty space to the right that long text can use
            int w = 0;
            for (int k = c + 1; k < std::min(c + 60, kMaxCols); ++k) {
                if (!s->at(r, k).value.isBlank() || s->at(r, k).formula || s->typeAt(r, k)) break;
                w += cols_.size(k);
            }
            return w;
        };
        // Long text that starts to the left of what is visible, or in the frozen columns until the rest scrolls away from them
        const int from = horizontalScrollBar()->value() ? s->freezeCols : 0;
        if (!fc && s->at(r, c0).value.isBlank())
            for (int c = c0 - 1; c >= std::max(from, c0 - 60); --c)
                if (const Cell& x = s->at(r, c); !x.value.isBlank()) { if (x.value.isText() && !s->typeAt(r, c)) drawCell(p, x, r, c, cellRect(r, c), room(c)); break; }
        for (int c = c0; c <= c1; ++c)
            if (const Cell& x = s->at(r, c); const auto* t = wb_->lookAt(sheet_, r, c)) { if (!x.value.isBlank() || t->kind == cells::Kind::Checkbox) if (!drawTyped(p, x, *t, r, c, box(l, c))) drawCell(p, x, r, c, box(l, c), 0); }
            else if (!x.value.isBlank()) drawCell(p, x, r, c, box(l, c), x.value.isText() ? room(c) : 0);
        if (!s->colType.empty()) for (int c = c0; c <= c1; ++c) if (s->rulesAt(r, c) && wb_->breaksAt(sheet_, r, c)) drawCorner(p, box(l, c));
    }
    drawBorders(p, r0, c0, r1, c1, fr, fc);
    // Outlines
    auto outline = [&](const QRect& q, const QColor& c, int w, Qt::PenStyle style = Qt::SolidLine) {
        QPen pen(c, w, style, Qt::FlatCap, Qt::MiterJoin);
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        p.drawRect(q.adjusted(0, 0, -1, -1));
    };
    for (const auto& ref : refs_) {
        const int on = ref.sheet.isEmpty() ? editSheet_ : wb_->sheetByName(ss(ref.sheet));
        if (on == sheet_) for (const QRect& q : rowRects(ref.range)) outline(q, Theme::ref(ref.color), 2);
    }
    if (!editing_ || editSheet_ == sheet_) {
        outline(lineRect(lines), th.acc, 2);
        if (const QRect b = cellButton(); !b.isEmpty()) {
            using cells::Kind;
            const Kind k = wb_->lookAt(sheet_, cur_.y(), cur_.x())->kind;
            p.setRenderHint(QPainter::Antialiasing);
            p.setPen(Qt::NoPen);
            p.setBrush(th.bg);
            p.drawRect(b.adjusted(-3, 0, 0, 0));
            p.setBrush(th.tint);
            p.drawRoundedRect(b, 4, 4);
            const int z = std::max(6, b.width() - 6);
            const QString ic = k == Kind::Date ? "kdate" : k == Kind::LongText ? "expand" : k == Kind::Email || k == Kind::Url ? "open" : "down";
            p.drawPixmap(QRect(b.center().x() - z / 2, b.center().y() - z / 2, z, z), icon(ic).pixmap(QSize(z, z), p.device()->devicePixelRatioF(), QIcon::Normal, QIcon::On));
            p.setRenderHint(QPainter::Antialiasing, false);
        }
        if (!editing_ && drag_ != Fill) {
            const QRect h = fillHandle();
            p.fillRect(h.adjusted(-1, -1, 1, 1), th.bg);
            p.fillRect(h, th.acc);
        }
    }
    if (drag_ == Fill) outline(lineRect(fillTo_), th.acc, 1, Qt::DashLine);
    if (drag_ == Lines) {
        const QRect q = lineRect(pen_);
        const QColor c = pencil_ == Erase ? th.neg : th.acc;
        if (penSide_ < 0) outline(q, c, 2, Qt::DashLine);
        else {
            p.setPen(QPen(c, 3, Qt::SolidLine, Qt::FlatCap));
            if (penSide_ % 2 == 0) { const int y = penSide_ == cells::Top ? q.top() - (q.top() > headH()) : q.bottom(); p.drawLine(q.left(), y, q.right() + 1, y); }
            else { const int x = penSide_ == cells::Left ? q.left() - (q.left() > headW()) : q.right(); p.drawLine(x, q.top(), x, q.bottom() + 1); }
        }
    }
    if (marchSheet_ == sheet_) for (auto& m : march_) {
        if (march_.size() > 1 && lineOf(m.r0) < 0) continue;
        for (const QRect& q : rowRects(m)) outline(q, th.acc, 2, Qt::DashLine);
    }
    p.restore();
}

void GridView::paintEvent(QPaintEvent*) {
    QPainter p(viewport());
    const Theme& th = Theme::current();
    p.fillRect(viewport()->rect(), th.bg);
    const auto* s = sh();
    if (!s) return;
    const int W = viewport()->width(), H = viewport()->height(), hw = headW(), hh = headH(), fw = frozenW(), fh = frozenH();
    const int r = lineAt(hh + fh), c = colAt(hw + fw);
    drawPane(p, QRect(hw + fw, hh + fh, W - hw - fw, H - hh - fh), std::max(r, s->freezeRows), std::max(c, s->freezeCols));
    if (fh) drawPane(p, QRect(hw + fw, hh, W - hw - fw, fh), 0, std::max(c, s->freezeCols));
    if (fw) drawPane(p, QRect(hw, hh + fh, fw, H - hh - fh), std::max(r, s->freezeRows), 0);
    if (fw && fh) drawPane(p, QRect(hw, hh, fw, fh), 0, 0);
    drawPeople(p);
    // Headers
    const Range sel = selection(), lines = selLines();
    QFont f = font();
    f.setPixelSize(std::max(8, int(12 * zoom_)));
    QFont fb = f;
    fb.setBold(true);
    auto head = [&](const QRect& q, const QString& t, bool on, bool all) {
        p.fillRect(q, all ? th.acc : on ? th.tint : th.chrome);
        p.setPen(all ? th.accInk : on ? th.acc : th.mute);
        p.setFont(on ? fb : f);
        p.drawText(q, Qt::AlignCenter, t);
        p.setPen(th.line);
        p.drawLine(q.topRight(), q.bottomRight());
        p.drawLine(q.bottomLeft(), q.bottomRight());
    };
    std::vector<int> filtered, grouped, sorted;
    if (arr_.on) { filtered = s->view.filterCols(); for (auto& x : s->view.groupBy) grouped.push_back(x.col); for (auto& x : s->view.sortBy) sorted.push_back(x.col); }
    auto mark = [&](const QRect& q, int c) {  // a line under the names of columns that sort, filter or group
        auto in = [c](const std::vector<int>& v) { return std::find(v.begin(), v.end(), c) != v.end(); };
        std::vector<QColor> marks;
        if (in(sorted)) marks.push_back(Theme::ref(1));
        if (in(filtered)) marks.push_back(th.green);
        if (in(grouped)) marks.push_back(th.key);
        const int n = int(marks.size()), w = q.width() - 1;
        for (int i = 0; i < n; ++i) p.fillRect(QRect(q.left() + w * i / n, q.bottom() - 2, w * (i + 1) / n - w * i / n, 3), marks[i]);
    };
    const bool wholeC = sel.r0 == 0 && sel.r1 == kMaxRows - 1, wholeR = sel.c0 == 0 && sel.c1 == kMaxCols - 1;
    for (int part = 0; part < 2; ++part) {
        p.save();
        p.setClipRect(part ? QRect(hw, 0, fw, hh) : QRect(hw + fw, 0, W, hh));
        for (int k = part ? 0 : std::max(c, s->freezeCols); k < (part ? s->freezeCols : kMaxCols) && xOf(k) < W; ++k)
            if (cols_.size(k)) {
                const QRect q(xOf(k), 0, cols_.size(k), hh);
                const bool on = k >= sel.c0 && k <= sel.c1;
                const auto t = s->colTitle.find(k);
                auto sign = [&] {  // the type's icon, in the corner
                    for (const QRect i : {typeIcon(k), primaryIcon(k), aboutIcon(k)}) {
                    if (i.isEmpty()) continue;
                    const bool all = wholeC && on;
                    p.setOpacity(all ? 1 : 0.8);
                    QPixmap px = icon(i == typeIcon(k) ? (s->colType.at(k).kind == cells::Kind::Encrypted && wb_->canOpen(sheet_, k) ? QString("kunlock") : kindIcon(s->colType.at(k).kind)) : QString(i == primaryIcon(k) ? "key" : "info")).pixmap(i.size(), p.device()->devicePixelRatioF(), QIcon::Normal, on ? QIcon::On : QIcon::Off);
                    if (all) { QPainter q(&px); q.setCompositionMode(QPainter::CompositionMode_SourceIn); q.fillRect(px.rect(), th.accInk); }
                    p.drawPixmap(i, px);
                    p.setOpacity(1);
                    }
                };
                if (t == s->colTitle.end()) { head(q, qs(cells::colName(k)), on, wholeC && on); mark(q, k); sign(); continue; }
                head(q, {}, on, wholeC && on);
                p.setPen(wholeC && on ? th.accInk : on ? th.acc : th.ink);
                p.setFont(fb);
                const QRect a = typeIcon(k), z = aboutIcon(k).isEmpty() ? primaryIcon(k) : aboutIcon(k);
                QRect in = q.adjusted(5, 0, -5, 0);
                if (!a.isEmpty()) in.setLeft(a.right() + 4);
                if (!z.isEmpty()) in.setRight(z.left() - 4);
                // In the middle of the column if it fits there, or else in the middle of what the icons leave
                if (const int side = std::max(in.left() - q.left(), q.right() - in.right()), w = p.fontMetrics().horizontalAdvance(qs(t->second)); w <= q.width() - 2 * side) in = q.adjusted(side, 0, -side, 0);
                p.drawText(in, Qt::AlignCenter, p.fontMetrics().elidedText(qs(t->second), Qt::ElideRight, in.width()));
                mark(q, k);
                sign();
            }
        p.setClipRect(part ? QRect(0, hh, hw, fh) : QRect(0, hh + fh, hw, H));
        for (int k = part ? 0 : std::max(r, s->freezeRows); k < (part ? s->freezeRows : rows_.count()) && yLine(k) < H; ++k)
            if (rows_.size(k) && rowOf(k) >= 0) head(QRect(0, yLine(k), hw, rows_.size(k)), QString::number(rowOf(k) + 1), k >= lines.r0 && k <= lines.r1, wholeR && k >= lines.r0 && k <= lines.r1);
        p.restore();
    }
    if (const QRect q = formButton(); !q.isEmpty()) {  // a plus instead of the row's number
        p.fillRect(q.adjusted(0, 0, -1, -1), th.chrome);
        const int z = std::min({q.height() - 5, q.width() - 8, int(24 * zoom_)}), i = z * 3 / 4;
        const QRect b(q.center().x() - z / 2, q.center().y() - z / 2, z, z);
        p.save();
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(overForm_ ? th.acc : th.tint);
        p.drawRoundedRect(b, 5, 5);
        p.setPen(QPen(overForm_ ? th.accInk : th.acc, std::max(1.5, 2 * zoom_), Qt::SolidLine, Qt::RoundCap));
        const QPointF m = QRectF(b).center();
        p.drawLine(m - QPointF(i / 3.0, 0), m + QPointF(i / 3.0, 0));
        p.drawLine(m - QPointF(0, i / 3.0), m + QPointF(0, i / 3.0));
        p.restore();
    }
    head(QRect(0, 0, hw, hh), {}, false, false);
    p.setPen(th.mute);
    if (fh) p.drawLine(0, hh + fh - 1, W, hh + fh - 1);
    if (fw) p.drawLine(hw + fw - 1, 0, hw + fw - 1, H);
    if (arr_.on) drawGroups(p, std::max(r, s->freezeRows), W, H);
    if (dragGuide_ >= 0) {
        p.setPen(QPen(th.acc, 1, Qt::DashLine));
        if (drag_ == SizeCol) p.drawLine(dragGuide_, 0, dragGuide_, H); else p.drawLine(0, dragGuide_, W, dragGuide_);
    }
    if (drag_ == MoveCols) {
        // The columns in their old place, their name next to the mouse, and a line where they would go
        QColor shade = th.acc;
        shade.setAlpha(36);
        p.save();
        p.setClipRect(QRect(hw, 0, W - hw, H));
        const int last = moveFrom_ + moveCount_ - 1;
        p.fillRect(QRect(QPoint(xOf(moveFrom_), hh), QPoint(xOf(last) + cols_.size(last) - 1, H)), shade);
        if (moveTo_ != moveFrom_) p.fillRect(QRect(std::max(moveX_ - 2, hw), 0, 3, H), th.acc);
        const auto t = s->colTitle.find(moveFrom_);
        const QString name = moveCount_ > 1 ? tr("%1 columns").arg(moveCount_) : t == s->colTitle.end() ? qs(cells::colName(moveFrom_)) : qs(t->second);
        p.setFont(fb);
        const QString text = p.fontMetrics().elidedText(name, Qt::ElideRight, int(220 * zoom_));
        const int w = std::max(p.fontMetrics().horizontalAdvance(text) + 28, 56);
        const QRect tag(dragPos_.x() + 12, hh / 2 + 4, w, hh);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(th.acc, 1));
        p.setBrush(th.bg);
        p.drawRoundedRect(QRectF(tag).adjusted(0.5, 0.5, -0.5, -0.5), 5, 5);
        p.setPen(th.ink);
        p.drawText(tag, Qt::AlignCenter, text);
        p.restore();
    }
}

// ---- mouse ----

QRect GridView::fillHandle() const {
    const Range g = selection();
    if (g.r1 == kMaxRows - 1 || g.c1 == kMaxCols - 1) return {};
    const int l = selLines().r1;
    const QRect q(xOf(g.c1), yLine(l), cols_.size(g.c1), rows_.size(l));
    return QRect(q.right() - 4, q.bottom() - 4, 7, 7);
}
int GridView::borderAt(const QPoint& pt, bool rows) const {
    if (rows ? pt.x() >= headW() || pt.y() < headH() : pt.y() >= headH() || pt.x() < headW()) return -1;
    const int at = rows ? pt.y() : pt.x();
    const Pixels& a = rows ? rows_ : cols_;
    const int k = rows ? lineAt(at) : colAt(at);
    if (rows && rowOf(k) < 0) return -1;
    const int start = rows ? yLine(k) : xOf(k);
    if (start + a.size(k) - at <= 4) return k;
    if (at - start <= 4 && k > 0 && (!rows || rowOf(k - 1) >= 0)) return k - 1;  // also finds a hidden line, so it can be pulled open
    return -1;
}

void GridView::mousePressEvent(QMouseEvent* e) {
    const QPoint pt = e->pos();
    if (drag_ == MoveCols) return;  // another button
    endHold();
    dragPos_ = pt;
    if (!sh()) return;
    const bool shift = e->modifiers() & Qt::ShiftModifier;
    const int hw = headW(), hh = headH();
    if (e->button() == Qt::LeftButton)
        for (int k = 0; k < 2; ++k)
            if (const int line = borderAt(pt, k); line >= 0) {
                drag_ = k ? SizeRow : SizeCol;
                dragLine_ = line;
                dragStart_ = k ? pt.y() : pt.x();
                dragSize_ = (k ? rows_ : cols_).size(line);
                dragGuide_ = dragStart_;
                viewport()->update();
                return;
            }
    if (formButton().contains(pt)) {
        if (editing_) { emit leaveEdit(); if (editing_) return; }
        setFocus();
        if (e->button() == Qt::LeftButton) emit formRequested();
        return;
    }
    const int r = rowAt(pt.y()), c = colAt(pt.x()), line = lineAt(pt.y());
    if (const auto* g = pt.y() >= hh ? arr_.summaryAt(line) : nullptr) {
        if (editing_) { emit leaveEdit(); if (editing_) return; }
        setFocus();
        if (e->button() != Qt::LeftButton || pt.x() < hw) return;  // the right button has its own event
        menuGroup_ = *g;
        menuCol_ = c;
        emit menuRequested(viewport()->mapToGlobal(QPoint(std::max(xOf(c), hw), yLine(line) + rows_.size(line))), 4);
        return;
    }
    if (pt.y() >= hh && arr_.groupAt(line)) {
        if (editing_) { emit leaveEdit(); if (editing_) return; }
        setFocus();
        if (e->button() == Qt::LeftButton) toggleGroup(lineAt(pt.y()));
        return;
    }
    // While a formula is being typed, clicking a cell writes its name.
    if (editing_ && e->button() == Qt::LeftButton && pt.x() >= hw && pt.y() >= hh) {
        FormulaEdit* t = refTarget ? refTarget() : editor_;
        if (t && t->wantsRef() && !(r == editRow_ && c == editCol_ && sheet_ == editSheet_)) {
            drag_ = Ref;
            refStart_ = QPoint(c, r);
            t->setFocus();
            dragTo(pt);
            return;
        }
    }
    if (editing_) emit leaveEdit();
    if (editing_) return;  // the edit had a mistake in it
    setFocus();
    linkAt_ = {-1, -1};
    if (pencil_ != NoPencil && e->button() == Qt::LeftButton && pt.x() >= hw && pt.y() >= hh) {
        const QRect q(xOf(c), yLine(line), cols_.size(c), rows_.size(line));
        penFrom_ = {line, c, pt.y() - q.top(), q.bottom() - pt.y(), pt.x() - q.left(), q.right() - pt.x()};
        penStart_ = pt;
        drag_ = Lines;
        dragTo(pt);
        return;
    }
    if (e->button() == Qt::LeftButton && !shift) {
        if (pt.y() >= hh && cellButton().contains(pt)) {
            const auto k = wb_->lookAt(sheet_, cur_.y(), cur_.x())->kind;
            if (k == cells::Kind::Email || k == cells::Kind::Url) emit linkRequested(cur_.y(), cur_.x()); else emit openRequested();
            return;
        }
        if (pt.y() < hh && typeIcon(c).contains(pt)) { emit typeRequested(c); return; }
        if (pt.y() < hh && aboutIcon(c).contains(pt)) { emit aboutRequested(c); return; }
        if (pt.x() >= hw && pt.y() >= hh && tickRect(r, c).adjusted(-3, -3, 3, 3).contains(pt)) {
            if (!(cur_ == QPoint(c, r) && anchor_ == end_)) select(r, c, false, false);
            emit ticked(r, c);
            return;
        }
        if ((e->modifiers() & Qt::ControlModifier) && overLink(pt)) { Tag g; linkRow = linkedTag(pt, g) ? g.row : -1; linkAt_ = {c, r}; }
    }
    if (e->button() == Qt::LeftButton && pt.x() >= hw && pt.y() >= hh && fillHandle().adjusted(-3, -3, 3, 3).contains(pt)) {
        drag_ = Fill;
        fillTo_ = selLines();
        return;
    }
    const Range sel = selection();
    if (pt.x() < hw && pt.y() < hh) { selectRange({0, 0, kMaxRows - 1, kMaxCols - 1}, 0, 0); return; }
    if (pt.y() < hh) {
        if (e->button() == Qt::RightButton && sel.r0 == 0 && sel.r1 == kMaxRows - 1 && c >= sel.c0 && c <= sel.c1) return;
        drag_ = Cols;
        if (e->button() == Qt::LeftButton && !shift) { held0_ = sel; holdAt_ = pt; holdTimer_ = startTimer(kHold); }
        dragLine_ = shift ? anchor_.x() : c;
        selectRange({0, std::min(dragLine_, c), kMaxRows - 1, std::max(dragLine_, c)}, rowAt(hh + 1), dragLine_);
        return;
    }
    if (pt.x() < hw) {
        if (e->button() == Qt::RightButton && sel.c0 == 0 && sel.c1 == kMaxCols - 1 && r >= sel.r0 && r <= sel.r1) return;
        drag_ = Rows;
        dragLine_ = shift ? anchor_.y() : r;
        selectRange({std::min(dragLine_, r), 0, std::max(dragLine_, r), kMaxCols - 1}, dragLine_, colAt(hw + 1));
        return;
    }
    if (e->button() == Qt::RightButton && sel.contains(r, c)) return;
    if (e->button() == Qt::LeftButton) drag_ = Cells;
    select(r, c, shift, false);
}

void GridView::setPencil(Pencil p) {
    if (drag_ == Lines) drag_ = None;
    pencil_ = p;
    viewport()->update();
}
void GridView::penTo(const QPoint& pt) {
    constexpr int kNear = 5;
    const Stroke& a = penFrom_;
    const int l = lineAt(std::max(pt.y(), headH())), c = colAt(std::max(pt.x(), headW()));
    const int side[4] = {a.dTop, a.dRight, a.dBottom, a.dLeft};
    const int over = std::min(a.dTop, a.dBottom), beside = std::min(a.dLeft, a.dRight);
    if ((pt - penStart_).manhattanLength() < 4 && l == a.line && c == a.col) {  // a click: the nearest edge
        penSide_ = int(std::min_element(side, side + 4) - side);
        pen_ = {l, c, l, c};
        return;
    }
    // Along a gridline: one line
    const int dx = std::abs(pt.x() - penStart_.x()), dy = std::abs(pt.y() - penStart_.y());
    if (over <= kNear && dy <= 8 && dx > dy) { penSide_ = a.dTop <= a.dBottom ? cells::Top : cells::Bottom; pen_ = {a.line, std::min(a.col, c), a.line, std::max(a.col, c)}; return; }
    if (beside <= kNear && dx <= 8 && dy > dx) { penSide_ = a.dLeft <= a.dRight ? cells::Left : cells::Right; pen_ = {std::min(a.line, l), a.col, std::max(a.line, l), a.col}; return; }
    // Across cells: all of them. One that is only touched at its far edge doesn't count
    penSide_ = -1;
    int l0 = a.line, l1 = l, c0 = a.col, c1 = c;
    if (l1 > l0) { if (a.dBottom <= kNear) ++l0; if (l1 > l0 && pt.y() - yLine(l1) <= kNear) --l1; }
    else if (l1 < l0) { if (a.dTop <= kNear) --l0; if (l1 < l0 && yLine(l1) + rows_.size(l1) - pt.y() <= kNear) ++l1; }
    if (c1 > c0) { if (a.dRight <= kNear) ++c0; if (c1 > c0 && pt.x() - xOf(c1) <= kNear) --c1; }
    else if (c1 < c0) { if (a.dLeft <= kNear) --c0; if (c1 < c0 && xOf(c1) + cols_.size(c1) - pt.x() <= kNear) ++c1; }
    pen_ = {std::min(l0, l1), std::min(c0, c1), std::max(l0, l1), std::max(c0, c1)};
}

void GridView::lift() {
    endHold();
    if (drag_ != Cols || !sh()) return;
    const int c = dragLine_;
    const Range g = held0_;
    const bool several = g.r0 == 0 && g.r1 == kMaxRows - 1 && g.c1 - g.c0 < kMaxCols - 1 && c >= g.c0 && c <= g.c1;  // all that were selected
    moveFrom_ = several ? g.c0 : c;
    moveCount_ = several ? g.c1 - g.c0 + 1 : 1;
    if (several) selectRange(g, cur_.y(), c);
    drag_ = MoveCols;
    viewport()->setCursor(Qt::ClosedHandCursor);
    dragTo(holdAt_);
}
void GridView::dropMove() {
    drag_ = None;
    if (scrollTimer_) { killTimer(scrollTimer_); scrollTimer_ = 0; }
    viewport()->setCursor(Qt::ArrowCursor);
    viewport()->update();
}
void GridView::dragTo(const QPoint& pt) {
    dragPos_ = pt;
    const int r = rowAt(std::max(pt.y(), headH())), c = colAt(std::max(pt.x(), headW()));
    switch (drag_) {
        case Cells: if (end_ != QPoint(c, r)) select(r, c, true, false); break;
        case Rows: selectRange({std::min(dragLine_, r), 0, std::max(dragLine_, r), kMaxCols - 1}, dragLine_, cur_.x()); break;
        case Cols: selectRange({0, std::min(dragLine_, c), kMaxRows - 1, std::max(dragLine_, c)}, cur_.y(), dragLine_); break;
        case Fill: {
            const Range sel = selLines();
            const int r = lineAt(std::max(pt.y(), headH()));
            const int down = r > sel.r1 ? r - sel.r1 : r < sel.r0 ? sel.r0 - r : 0, side = c > sel.c1 ? c - sel.c1 : c < sel.c0 ? sel.c0 - c : 0;
            fillTo_ = sel;
            if (down >= side) { fillTo_.r0 = std::min(sel.r0, r); fillTo_.r1 = std::max(sel.r1, r); }
            else { fillTo_.c0 = std::min(sel.c0, c); fillTo_.c1 = std::max(sel.c1, c); }
            viewport()->update();
            break;
        }
        case Lines: penTo(pt); viewport()->update(); break;
        case MoveCols: {  // to the nearest edge between two columns
            const bool after = pt.x() - xOf(c) > cols_.size(c) / 2;
            const int edge = c + after;
            moveTo_ = edge <= moveFrom_ ? edge : edge >= moveFrom_ + moveCount_ ? edge - moveCount_ : moveFrom_;
            moveX_ = after ? xOf(c) + cols_.size(c) : xOf(c);
            viewport()->update();
            break;
        }
        case SizeRow:
        case SizeCol:
            dragGuide_ = std::max(drag_ == SizeRow ? pt.y() : pt.x(), dragStart_ - dragSize_);
            viewport()->update();
            break;
        case Ref: {
            const Range g{std::min(refStart_.y(), r), std::min(refStart_.x(), c), std::max(refStart_.y(), r), std::max(refStart_.x(), c)};
            std::string t = cells::rangeName(g);
            if (sheet_ != editSheet_) t = cells::quoteSheet(wb_->sheetName(sheet_)) + "!" + t;
            if (FormulaEdit* f = refTarget ? refTarget() : editor_) f->putRef(qs(t));
            break;
        }
        default: break;
    }
}
void GridView::mouseMoveEvent(QMouseEvent* e) {
    const QPoint pt = e->pos();
    if (drag_ == None) {
        int over = -1;
        for (auto& w : people_) if (w.sheet == sheet_ && w.row >= 0 && w.col >= 0 && (!arr_.on || lineOf(w.row) >= 0) && cellRect(w.row, w.col).contains(pt) && pt.x() > headW() && pt.y() > headH()) over = w.id;
        if (over != overPerson_) { overPerson_ = over; viewport()->update(); }
        const bool form = borderAt(pt, true) < 0 && formButton().contains(pt);
        if (form != overForm_) { overForm_ = form; viewport()->update(); }
        if (form) { viewport()->setCursor(Qt::PointingHandCursor); return; }
        hoverSummary(pt);
        if (hover_.x() >= 0) { viewport()->setCursor(Qt::PointingHandCursor); return; }
        if (pencil_ != NoPencil && !editing_ && pt.x() > headW() && pt.y() > headH()) {
            viewport()->setCursor(QCursor(icon(pencil_ == Erase ? "eraser" : "pencil").pixmap(QSize(18, 18), devicePixelRatioF()), pencil_ == Erase ? 6 : 3, pencil_ == Erase ? 14 : 15));
            return;
        }
        viewport()->setCursor(borderAt(pt, false) >= 0 ? Qt::SplitHCursor : borderAt(pt, true) >= 0 ? Qt::SplitVCursor
                              : !editing_ && pt.x() > headW() && pt.y() > headH() && fillHandle().adjusted(-3, -3, 3, 3).contains(pt) ? Qt::CrossCursor
                              : !editing_ && (cellButton().contains(pt) || (pt.y() < headH() && (typeIcon(colAt(pt.x())).contains(pt) || aboutIcon(colAt(pt.x())).contains(pt))) || ((e->modifiers() & Qt::ControlModifier) && overLink(pt))) ? Qt::PointingHandCursor : Qt::ArrowCursor);
        return;
    }
    if (holdTimer_) {
        if ((pt - holdAt_).manhattanLength() < QApplication::startDragDistance()) return;  // a hand is never quite still
        endHold();
    }
    dragTo(pt);
    const bool sizing = drag_ == SizeRow || drag_ == SizeCol;
    const QRect in = scrollArea();
    if (drag_ == MoveCols ? pt.x() >= in.left() && pt.x() <= in.right() : in.contains(pt)) { if (scrollTimer_) { killTimer(scrollTimer_); scrollTimer_ = 0; } return; }
    if (!sizing && !scrollTimer_) scrollTimer_ = startTimer(40);
}
// Dragging past this area scrolls. Moving columns already does so near its sides, because a window can fill the screen.
QRect GridView::scrollArea() const {
    const int side = drag_ == MoveCols ? 24 : 0;
    return viewport()->rect().adjusted(headW() + side, headH(), -side, 0);
}
void GridView::timerEvent(QTimerEvent* e) {
    if (e->timerId() == holdTimer_) { lift(); return; }
    if (e->timerId() == nameTimer_) { killTimer(nameTimer_); nameTimer_ = 0; viewport()->update(); return; }
    if (e->timerId() != scrollTimer_) return QAbstractScrollArea::timerEvent(e);
    const QRect in = scrollArea();
    auto far = [](int v, int lo, int hi) { return v < lo ? v - lo : v > hi ? v - hi : 0; };
    if (drag_ != Cols && drag_ != MoveCols) if (const int d = far(dragPos_.y(), in.top(), in.bottom())) verticalScrollBar()->setValue(verticalScrollBar()->value() + d);
    if (drag_ != Rows) if (const int d = far(dragPos_.x(), in.left(), in.right())) horizontalScrollBar()->setValue(horizontalScrollBar()->value() + d);
    dragTo(dragPos_);
}
void GridView::mouseReleaseEvent(QMouseEvent* e) {
    if (drag_ == MoveCols) {
        if (e->button() != Qt::LeftButton) return;
        dropMove();
        emit selectionDone();
        if (moveTo_ != moveFrom_) emit moveRequested(moveFrom_, moveCount_, moveTo_);
        return;
    }
    endHold();
    if (scrollTimer_) { killTimer(scrollTimer_); scrollTimer_ = 0; }
    const Drag d = drag_;
    drag_ = None;
    if (d == Cells || d == Rows || d == Cols) emit selectionDone();
    if (d == Cells && linkAt_.x() >= 0 && cur_ == linkAt_ && anchor_ == end_) emit linkRequested(cur_.y(), cur_.x());
    linkAt_ = {-1, -1};
    if (d == Lines) {
        std::vector<int> rows;
        for (int l = pen_.r0; l <= pen_.r1; ++l) if (const int r = rowOf(l); r >= 0) rows.push_back(r);
        std::sort(rows.begin(), rows.end());
        std::vector<Range> block;
        for (int r : rows) if (!block.empty() && block.back().r1 == r - 1) block.back().r1 = r; else block.push_back({r, pen_.c0, r, pen_.c1});
        if (!block.empty()) emit linesDrawn(block, penSide_);
    }
    if (d == Fill) {
        Range from = selLines(), to = fillTo_;
        std::vector<int> rows;
        if (arr_.on) {  // count only the lines that are rows
            const int base = std::min(from.r0, to.r0), last = std::max(from.r1, to.r1);
            std::vector<int> place(1, 0);
            for (int l = base; l <= last; ++l) { if (const int r = rowOf(l); r >= 0) rows.push_back(r); place.push_back(int(rows.size())); }
            for (Range* g : {&from, &to}) { g->r1 = place[g->r1 - base + 1] - 1; g->r0 = place[g->r0 - base]; }
        }
        if (!(from == to)) emit fillRequested(from, to, rows);
    }
    else if (d == SizeRow || d == SizeCol) {
        const bool rows = d == SizeRow;
        const int moved = dragGuide_ - dragStart_;
        dragGuide_ = -1;
        if (moved) {
            const Range g = selection();
            const Range on = selLines();
            const bool many = rows ? g.c0 == 0 && g.c1 == kMaxCols - 1 && dragLine_ >= on.r0 && dragLine_ <= on.r1 : g.r0 == 0 && g.r1 == kMaxRows - 1 && dragLine_ >= g.c0 && dragLine_ <= g.c1;
            const int one = rows ? rowOf(dragLine_) : dragLine_;
            emit sizeRequested(rows, many ? (rows ? g.r0 : g.c0) : one, many ? (rows ? g.r1 : g.c1) : one, std::max(0, int((dragSize_ + moved) / zoom_ + 0.5)));
        }
    }
    viewport()->update();
}
void GridView::mouseDoubleClickEvent(QMouseEvent* e) {
    const QPoint pt = e->pos();
    if (e->button() != Qt::LeftButton) return;
    endHold();
    drag_ = None;
    dragGuide_ = -1;
    for (int k = 0; k < 2; ++k) if (int line = borderAt(pt, k); line >= 0) { if (k) line = rowOf(line); emit autoFitRequested(k, line, line); return; }
    if (pt.y() >= headH() && arr_.summaryAt(lineAt(pt.y()))) return;
    if (pt.y() >= headH() && arr_.groupAt(lineAt(pt.y()))) { toggleGroup(lineAt(pt.y())); return; }  // two quick clicks open and close it
    if (!editing_ && pt.x() >= headW() && pt.y() < headH() && (typeIcon(colAt(pt.x())).contains(pt) || aboutIcon(colAt(pt.x())).contains(pt))) return;
    if (!editing_ && pt.x() >= headW() && pt.y() < headH()) { editTitle(colAt(pt.x())); return; }
    if (editing_ || pt.x() < headW() || pt.y() < headH()) return;
    if (pencil_ != NoPencil) { mousePressEvent(e); return; }
    if (tickRect(cur_.y(), cur_.x()).adjusted(-3, -3, 3, 3).contains(pt)) { emit ticked(cur_.y(), cur_.x()); return; }  // the second of two quick clicks
    if (cellButton().contains(pt)) return;
    emit editRequested(qs(wb_->editable(sheet_, cur_.y(), cur_.x())), false);
}
void GridView::contextMenuEvent(QContextMenuEvent* e) {
    if (editing_) return;
    endHold();
    if (drag_ == MoveCols) { dropMove(); return; }
    if (e->reason() == QContextMenuEvent::Keyboard) { emit menuRequested(viewport()->mapToGlobal(cellRect(cur_.y(), cur_.x()).bottomLeft()), 0); return; }
    drag_ = None;
    if (formButton().contains(e->pos())) { emit formMenuRequested(e->globalPos()); return; }
    if (e->pos().y() >= headH() && arr_.groupAt(lineAt(e->pos().y()))) {
        menuGroup_ = *arr_.groupAt(lineAt(e->pos().y()));
        emit menuRequested(e->globalPos(), 3);
        return;
    }
    if (const auto* g = e->pos().y() >= headH() ? arr_.summaryAt(lineAt(e->pos().y())) : nullptr) {
        menuGroup_ = *g;
        menuCol_ = e->pos().x() < headW() ? -1 : colAt(e->pos().x());
        emit menuRequested(e->globalPos(), 4);
        return;
    }
    emit menuRequested(e->globalPos(), e->pos().x() < headW() ? 1 : e->pos().y() < headH() ? 2 : 0);
}
void GridView::wheelEvent(QWheelEvent* e) {
    if (e->modifiers() & Qt::ControlModifier) {
        if (e->angleDelta().y()) emit zoomRequested(std::round((zoom_ + (e->angleDelta().y() > 0 ? 0.1 : -0.1)) * 10) / 10);
        return;
    }
    QAbstractScrollArea::wheelEvent(e);
}
bool GridView::viewportEvent(QEvent* e) {
    if (e->type() == QEvent::Leave && (hover_.x() >= 0 || overForm_)) { hover_ = {-1, -1}; overForm_ = false; viewport()->update(); }
    if (e->type() == QEvent::ToolTip && sh()) {
        auto* h = static_cast<QHelpEvent*>(e);
        const int r = rowAt(h->pos().y()), c = colAt(h->pos().x());
        const auto& v = wb_->valueAt(sheet_, r, c);
        if (formButton().contains(h->pos())) { QToolTip::showText(h->globalPos(), tr("Add a row with a form (row %1). Right-click to change the form").arg(formRow_ + 1), viewport(), formButton()); return true; }
        if (h->pos().y() < headH() && typeIcon(c).contains(h->pos())) { QToolTip::showText(h->globalPos(), tr("%1. %2Click to change it").arg(sh()->lookupCol(c) && !wb_->lookupText(sheet_, c).empty() ? tr("Lookup: %1").arg(qs(wb_->lookupText(sheet_, c))) : kindTitle(sh()->colType.at(c).kind), [](const std::string& s) { return s.empty() ? QString() : qs(s) + " "; }(sh()->colType.at(c).rulesText())), viewport(), typeIcon(c)); return true; }
        if (h->pos().y() < headH() && primaryIcon(c).contains(h->pos())) { QToolTip::showText(h->globalPos(), tr("Primary column: it names each row when another sheet links to this one"), viewport(), primaryIcon(c)); return true; }
        if (h->pos().x() >= headW() && h->pos().y() < headH()) {
            const auto t = sh()->colTitle.find(c);
            if (const std::string about = cells::columnAbout(*wb_, sheet_, c); !about.empty()) {
                const QString name = t == sh()->colTitle.end() ? tr("Column %1").arg(qs(cells::colName(c))) : tr("Column %1: %2").arg(qs(cells::colName(c)), qs(t->second));
                QToolTip::showText(h->globalPos(), "<p><b>" + name.toHtmlEscaped() + "</b></p>" + aboutTip(about), viewport(), headerRect(c));
            } else if (t != sh()->colTitle.end()) QToolTip::showText(h->globalPos(), (tr("Column %1: %2").arg(qs(cells::colName(c)), qs(t->second)) + (sh()->sync.cols.count(c) ? tr(". It comes from the file, as %1").arg(qs(sh()->sync.cols.at(c))) : QString())).toHtmlEscaped(), viewport(), headerRect(c));
            else QToolTip::showText(h->globalPos(), tr("Double-click to give column %1 a title").arg(qs(cells::colName(c))), viewport(), headerRect(c));
            return true;
        }
        if (const int l = lineAt(h->pos().y()); h->pos().x() >= headW() && h->pos().y() >= headH() && arr_.summaryAt(l)) {
            const Sum& x = sumAt(l, c);
            const QString name = qs(cells::columnTitle(*wb_, sheet_, c));
            const QString of = (name.isEmpty() ? tr("Column %1").arg(qs(cells::colName(c))) : name);
            QToolTip::showText(h->globalPos(), (x.calc == cells::Calc::None ? tr("Click to choose a summary for %1").arg(of)
                : tr("%1, %2: %3").arg(of, calcTitle(x.calc, x.kind), x.shown.text.empty() ? tr("nothing to work it out from") : qs(x.shown.text))).toHtmlEscaped(), viewport(), summaryRect(l, c));
            return true;
        }
        if (h->pos().x() >= headW() && h->pos().y() >= headH() && !arr_.groupAt(lineAt(h->pos().y())) && v.isError() && !v.str().empty()) QToolTip::showText(h->globalPos(), qs(v.str()).toHtmlEscaped(), viewport(), cellRect(r, c));
        else if (const auto why = wb_->breaksAt(sheet_, r, c); why && h->pos().x() >= headW() && h->pos().y() >= headH() && !arr_.groupAt(lineAt(h->pos().y()))) QToolTip::showText(h->globalPos(), "<p style='white-space:pre-wrap'>" + qs(*why).toHtmlEscaped() + "</p>", viewport(), cellRect(r, c));
        else if (const auto* t = wb_->lookAt(sheet_, r, c); t && h->pos().x() >= headW() && h->pos().y() >= headH() && !arr_.groupAt(lineAt(h->pos().y())) && !v.isBlank()) {
            using cells::Kind;
            QString tip;
            if (cells::isSealed(v)) tip = wb_->reveal(sheet_, r, c) == cells::kMask ? tr("Encrypted. Double-click to enter the password") : qs(wb_->reveal(sheet_, r, c)).left(600);
            else if (!t->fits(v)) tip = sh()->lookupCol(c) ? qs(v.isText() ? v.str() : std::string()).left(600) : qs(wb_->wrongAt(sheet_, r, c).value_or(std::string()));
            else if (t->kind == Kind::Email || t->kind == Kind::Url) tip = tr("%1\nCtrl+click to open").arg(qs(v.str()));
            else if (t->kind == Kind::Link) {
                const QString sheet = qs(wb_->sheetName(t->target));
                for (auto& l : wb_->linkParts(*t, wb_->display(sheet_, r, c))) tip += (tip.isEmpty() ? "" : "\n") + (sheet.isEmpty() ? tr("%1: the sheet it links to is gone") : l.row < 0 ? tr("%1: not in %2") : tr("%1: row %3 of %2. Ctrl+click to go there")).replace("%2", sheet).replace("%3", QString::number(l.row + 1)).replace("%1", qs(l.name));
                tip = tip.left(1000);
            }
            else if (t->picks() || t->kind == Kind::LongText || t->kind == Kind::Text) tip = qs(v.str()).left(600);
            if (tip.isEmpty()) QToolTip::hideText(); else QToolTip::showText(h->globalPos(), "<p style='white-space:pre-wrap'>" + tip.toHtmlEscaped() + "</p>", viewport(), cellRect(r, c));
        }
        else QToolTip::hideText();
        return true;
    }
    return QAbstractScrollArea::viewportEvent(e);
}

// ---- keyboard ----

int GridView::stepCol(int from, int d) const {
    int k = from;
    do k += d > 0 ? 1 : -1; while (k >= 0 && k < cols_.count() && cols_.size(k) == 0);
    return k < 0 || k >= cols_.count() ? from : k;
}
int GridView::edge(int r, int c, int dr, int dc) const {
    const auto* s = sh();
    const bool rows = dr != 0;
    if (rows && arr_.on) {  // the same walk over the rows that show
        auto full = [&](int k) { const Cell& x = s->at(k, c); return !x.value.isBlank() || x.formula; };
        auto beyond = [&](int k) { return dr > 0 && lineOf(k) >= arr_.header + int(arr_.lines.size()); };
        int k = r, n = stepRow(k, dr);
        if (n == k) return k;
        if (full(k) && full(n)) { while (n != k && full(n)) { k = n; n = stepRow(k, dr); } return k; }
        for (; n != k; k = n, n = stepRow(k, dr)) { if (full(n)) return n; if (beyond(n)) return kMaxRows - 1; }
        return k;
    }
    const int d = dr + dc, limit = rows ? kMaxRows : kMaxCols;
    auto full = [&](int k) { const Cell& x = rows ? s->at(k, c) : s->at(r, k); return !x.value.isBlank() || x.formula; };
    int k = rows ? r : c;
    const int bound = rows ? s->rowBound() : s->colCount();
    if (k + d < 0 || k + d >= limit) return k;
    if (full(k) && full(k + d)) { while (k + d >= 0 && k + d < limit && full(k + d)) k += d; return k; }
    for (k += d; k > 0 && k < limit - 1; k += d) { if (full(k)) return k; if (d > 0 && k > bound) return limit - 1; }
    return k;
}
void GridView::keyPressEvent(QKeyEvent* e) {
    if (!sh()) return;
    if (drag_ == MoveCols) { if (e->key() == Qt::Key_Escape) dropMove(); return; }
    const bool shift = e->modifiers() & Qt::ShiftModifier, ctrl = e->modifiers() & Qt::ControlModifier;
    const QPoint at = shift ? end_ : cur_;
    int dr = 0, dc = 0;
    switch (e->key()) {
        case Qt::Key_Up: dr = -1; break;
        case Qt::Key_Down: if (e->modifiers() & Qt::AltModifier) { emit openRequested(); return; } dr = 1; break;
        case Qt::Key_Space: if (const auto* t = sh()->typeAt(cur_.y(), cur_.x()); t && t->kind == cells::Kind::Checkbox && !ctrl && !shift) { emit ticked(cur_.y(), cur_.x()); return; } break;
        case Qt::Key_Left: dc = -1; break;
        case Qt::Key_Right: dc = 1; break;
        case Qt::Key_Tab: select(cur_.y(), stepCol(cur_.x(), 1)); return;
        case Qt::Key_Backtab: select(cur_.y(), stepCol(cur_.x(), -1)); return;
        case Qt::Key_Return: case Qt::Key_Enter: select(stepRow(cur_.y(), shift ? -1 : 1), cur_.x()); return;
        case Qt::Key_PageDown: case Qt::Key_PageUp: {
            const int page = std::max(1, lineAt(viewport()->height()) - lineAt(headH() + frozenH() + 1) - 1);
            const int l = std::clamp(nearLine(at.y()) + (e->key() == Qt::Key_PageDown ? page : -page), 0, rows_.count() - 1);
            select(nearRow(l), at.x(), shift);
            return;
        }
        case Qt::Key_Home: select(ctrl ? nearRow(0) : at.y(), 0, shift); return;
        case Qt::Key_End: {
            const Range u = sh()->used();
            if (u.r1 >= 0) select(!ctrl ? at.y() : arr_.on ? stepRow(arr_.end, -1) : u.r1, u.c1, shift);
            return;
        }
        case Qt::Key_Delete: case Qt::Key_Backspace: emit clearRequested(); return;
        case Qt::Key_F2: emit editRequested(qs(wb_->editable(sheet_, cur_.y(), cur_.x())), false); return;
        case Qt::Key_Escape: march_.clear(); viewport()->update(); emit escaped(); return;
        default: break;
    }
    if (dr || dc) {
        if (ctrl) select(dr ? edge(at.y(), at.x(), dr, 0) : at.y(), dc ? edge(at.y(), at.x(), 0, dc) : at.x(), shift);
        else select(dr ? stepRow(at.y(), dr) : at.y(), dc ? stepCol(at.x(), dc) : at.x(), shift);
        return;
    }
    const QString t = e->text();
    const bool altGr = (e->modifiers() & Qt::ControlModifier) && (e->modifiers() & Qt::AltModifier);
    if (!t.isEmpty() && t[0].isPrint() && (altGr || !(e->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)))) { emit editRequested(t, true); return; }
    e->ignore();
}
void GridView::inputMethodEvent(QInputMethodEvent* e) {
    if (editing_ || (e->commitString().isEmpty() && e->preeditString().isEmpty())) return;
    emit editRequested({}, true);
    if (editing_) QApplication::sendEvent(editor_, e);
    else if (QWidget* f = QApplication::focusWidget(); f && f != this) QApplication::sendEvent(f, e);  // the box that opened on the cell
}

// ---- editing ----

void GridView::startEdit(const QString& text, bool typing, bool focusCell) {
    editing_ = true;
    editSheet_ = sheet_;
    editRow_ = cur_.y();
    editCol_ = cur_.x();
    anchor_ = end_ = cur_;
    editor_->typing = typing;
    editor_->setText(text);
    scrollTo(editRow_, editCol_);
    showRefs(text);
    placeEditor();
    if (focusCell) editor_->setFocus();
}
void GridView::stopEdit() {
    editing_ = false;
    editor_->hideHelp();
    editor_->hide();
    refs_.clear();
    viewport()->update();
}
void GridView::showRefs(const QString& t) { refs_ = colorRefs(t); placeEditor(); viewport()->update(); }
void GridView::setMarch(int s, const std::vector<Range>& r) { marchSheet_ = s; march_ = r; viewport()->update(); }
void GridView::editTitle(int c) {
    if (!sh() || editing_ || c < 0 || c >= kMaxCols) return;
    finishTitle(true);
    scrollTo(cur_.y(), c);
    selectRange({0, c, kMaxRows - 1, c}, rowAt(headH() + 1), c);
    const auto t = sh()->colTitle.find(c);
    titleCol_ = c;
    titleBox_->setText(t == sh()->colTitle.end() ? QString() : qs(t->second));
    titleBox_->setPlaceholderText(tr("Title"));
    titleBox_->selectAll();
    const Theme& th = Theme::current();
    titleBox_->setStyleSheet(QString("QLineEdit { background: %1; color: %2; border: 2px solid %3; border-radius: 0; padding: 0 3px; }").arg(th.bg.name(), th.ink.name(), th.acc.name()));
    placeEditor();
    titleBox_->show();
    titleBox_->raise();
    titleBox_->setFocus();
}
void GridView::finishTitle(bool keep) {
    if (titleCol_ < 0) return;
    const int c = titleCol_;
    titleCol_ = -1;
    const bool had = titleBox_->hasFocus();
    titleBox_->hide();
    if (had) setFocus();
    if (keep) emit titleRequested(c, titleBox_->text());
}
bool GridView::eventFilter(QObject* o, QEvent* e) {
    if (o == titleBox_ && e->type() == QEvent::KeyPress) {
        const int k = static_cast<QKeyEvent*>(e)->key(), c = titleCol_;
        if (k == Qt::Key_Escape) { finishTitle(false); return true; }
        if (k == Qt::Key_Return || k == Qt::Key_Enter) { finishTitle(true); return true; }
        if (k == Qt::Key_Tab || k == Qt::Key_Backtab) { finishTitle(true); editTitle(stepCol(c, k == Qt::Key_Tab ? 1 : -1)); return true; }
    }
    return QAbstractScrollArea::eventFilter(o, e);
}
void GridView::placeEditor() {
    if (titleCol_ >= 0) {
        QRect q = headerRect(titleCol_).adjusted(-1, 0, 0, 0);
        if (q.width() < 90) q.setWidth(90);
        titleBox_->setGeometry(q);
    }
    if (!editing_ || sheet_ != editSheet_ || !sh()) { if (editor_->isVisible()) editor_->hide(); return; }
    const Style& st = wb_->styleAt(sheet_, editRow_, editCol_);
    QFont f = fontFor(st);
    f.setUnderline(false);
    f.setStrikeOut(false);
    editor_->setFont(f);
    editor_->setStyleSheet(QString("QPlainTextEdit { background: %1; color: %2; border: 2px solid %3; }").arg(Theme::current().bg.name(), Theme::current().ink.name(), Theme::current().acc.name()));
    const QRect q = cellRect(editRow_, editCol_);
    int w = 0;
    const QStringList lines = editor_->text().split('\n');
    const QFontMetrics fm(f);
    for (auto& l : lines) w = std::max(w, fm.horizontalAdvance(l));
    w = std::clamp(w + 24, q.width() + 1, std::max(q.width() + 1, viewport()->width() - q.left() - 4));
    const int h = std::max(q.height() + 1, int(lines.size()) * fm.lineSpacing() + 10);
    editor_->document()->setDocumentMargin(lines.size() > 1 || st.valign == 1 ? 3 : std::max(1, (h - 4 - fm.height()) / 2));
    editor_->setGeometry(q.left() - 1, q.top() - 1, w, h);
    // Hidden behind the headers or frozen lines when scrolled away
    const bool gone = q.left() < headW() - 1 || q.top() < headH() - 1 || q.top() > viewport()->height();
    editor_->setVisible(!gone || editor_->hasFocus());
}

void GridView::autoFit(bool rows, int from, int to, bool growOnly) {
    const auto* s = sh();
    if (!s) return;
    const double z = zoom_;
    zoom_ = 1;
    std::map<int, int> need;
    const Range g = rows ? Range{from, 0, std::min(to, s->rowBound()), kMaxCols - 1} : Range{0, from, kMaxRows - 1, to};
    s->each(g, [&](int r, int c, const Cell& x) {
        if (x.value.isBlank()) return;
        const Style& st = wb_->styleAt(sheet_, r, c);
        const QFontMetrics fm(fontFor(st));
        const QString t = qs(wb_->reveal(sheet_, r, c));
        int& n = need[rows ? r : c];
        if (const auto* type = wb_->lookAt(sheet_, r, c); type && (x.value.isText() || type->kind == cells::Kind::Link) && !x.value.isError()) {
            const int width = cols_.size(c);
            if (type->picks() || type->kind == cells::Kind::Link) {
                std::vector<std::string> names;
                if (type->picks()) names = type->parts(x.value.str()); else for (auto& l : wb_->linkParts(*type, wb_->display(sheet_, r, c))) names.push_back(l.name);
                int w = 9, line = 0, all = 1;
                for (auto& o : names) {
                    const int k = tagWidth(fm, qs(o)) + 4;
                    w += k;
                    if (line && line + k > width - 5) { ++all; line = 0; }
                    line += k;
                }
                n = std::max(n, rows ? (all < 2 ? 0 : all * (fm.height() + 9) + 6) : w + 24);
                return;
            }
            if (type->kind == cells::Kind::LongText && rows) {
                QTextDocument d;
                d.setDefaultFont(fontFor(st));
                d.setDocumentMargin(0);
                if (x.rich) fromRich(&d, *x.rich, true); else d.setPlainText(t);
                d.setTextWidth(std::max(20, width - 14));
                n = std::max(n, std::min(600, d.blockCount() > 1 || d.size().height() > fm.height() * 1.5 ? int(d.size().height()) + 12 : 0));
                return;
            }
            if (!rows) { n = std::max(n, fm.horizontalAdvance(t) + (type->kind == cells::Kind::Phone || type->kind == cells::Kind::Text ? 18 : 42)); return; }  // room for the button
        }
        if (rows) n = std::max(n, 10 + (st.wrap ? fm.boundingRect(QRect(0, 0, std::max(10, cols_.size(c) - 14), 100000), Qt::TextWordWrap, t).height() : fm.height()));
        else if (!st.wrap) n = std::max(n, fm.horizontalAdvance(t) + 18);
    });
    if (!rows && !growOnly) {
        QFont f = font();
        f.setPixelSize(12);
        f.setBold(true);
        for (auto t = s->colTitle.lower_bound(from); t != s->colTitle.end() && t->first <= to; ++t) { int& n = need[t->first]; n = std::max(n, QFontMetrics(f).horizontalAdvance(qs(t->second)) + 18 + (s->colType.count(t->first) ? 20 : 0) + (primaryIcon(t->first).isEmpty() ? 0 : 20) + (s->colAbout.count(t->first) ? 20 : 0)); }
    }
    zoom_ = z;
    wb_->begin();
    if (!growOnly) wb_->setSize(sheet_, rows, from, to, -1);
    for (auto [k, v] : need) {
        v = rows ? std::max(v, kRowHeight) : std::clamp(v, 30, 600);
        const auto& have = rows ? s->rowSize : s->colSize;
        const auto i = have.find(k);
        const int was = i != have.end() ? i->second : rows ? kRowHeight : kColWidth;
        if (!growOnly || (was > 0 && v > was)) wb_->setSize(sheet_, rows, k, k, v);
    }
    wb_->commit();
}
