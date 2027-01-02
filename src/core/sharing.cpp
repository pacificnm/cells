#include "sharing.h"

#include <zlib.h>

#include <algorithm>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <random>
#include <set>

#include "format.h"
#include "storage.h"

namespace cells {

using LineOp = Workbook::LineOp;
using K = Expr::Kind;

// ---- messages ----

Pack& Pack::num(int64_t v) {
    for (uint64_t u = uint64_t(v) << 1 ^ uint64_t(v >> 63);; u >>= 7) { out += char((u & 127) | (u > 127 ? 128 : 0)); if (u <= 127) return *this; }
}
Pack& Pack::real(double v) { uint64_t u; std::memcpy(&u, &v, 8); for (int i = 0; i < 8; ++i) out += char(u >> 8 * i); return *this; }
int Unpack::byte() { if (p_ >= s_.size()) { ok = false; return 0; } return uint8_t(s_[p_++]); }
int64_t Unpack::num() {
    uint64_t u = 0;
    for (int shift = 0; shift < 64; shift += 7) {
        const int b = byte();
        u |= uint64_t(b & 127) << shift;
        if (!(b & 128)) return int64_t(u >> 1) ^ -int64_t(u & 1);
    }
    ok = false;
    return 0;
}
double Unpack::real() { uint64_t u = 0; for (int i = 0; i < 8; ++i) u |= uint64_t(byte()) << 8 * i; double v; std::memcpy(&v, &u, 8); return ok ? v : 0; }
std::string Unpack::str() {
    const size_t n = count(INT64_MAX);
    if (!ok) return {};
    p_ += n;
    return s_.substr(p_ - n, n);
}
std::string squeeze(const std::string& s) {
    uLongf n = compressBound(uLong(s.size()));
    std::string o(n, 0);
    if (compress2(reinterpret_cast<Bytef*>(o.data()), &n, reinterpret_cast<const Bytef*>(s.data()), uLong(s.size()), 3) != Z_OK) return {};
    o.resize(n);
    return Pack().num(int64_t(s.size())).out + o;
}
bool unsqueeze(const std::string& s, std::string& out, size_t most) {
    Unpack u(s);
    const int64_t n = u.num();
    if (!u.ok || n < 0 || uint64_t(n) > most) return false;
    const size_t head = Pack().num(n).out.size();
    if (head > s.size() || uint64_t(n) / 1100 > s.size()) return false;  // nothing gets that much smaller
    out.assign(size_t(n), 0);
    uLongf len = uLongf(n);
    return uncompress(reinterpret_cast<Bytef*>(out.data()), &len, reinterpret_cast<const Bytef*>(s.data() + head), uLong(s.size() - head)) == Z_OK && len == uLongf(n);
}

// ---- what a step changed ----

struct CellEdit { int row = 0, col = 0; bool content = false, look = false; Cell cell; };
struct Delta {
    struct Part {
        std::shared_ptr<const Sheet> was, now;  // the sheet before and after, with lines already in place. No `was`: the sheet is new
        bool listed = false;                    // from a message: `now` has no cells, and `was` is what is here
        bool layout = true;
        std::vector<CellEdit> cells;
        std::vector<std::pair<int, RowLog>> logs;
    };
    struct Op { LineOp op; std::vector<Axis::Run> ids; };
    std::vector<Op> ops;
    std::map<int, Part> sheets;
    std::vector<int> removed;
    std::map<int, std::shared_ptr<const Sheet>> gone;  // what the removed ones held
    std::vector<int> orderWas, order;
    std::vector<Script> scriptsWas, scripts;
    Interfaces facesWas, faces;
    Reports reportsWas, reports;
    std::map<int, std::pair<AxisPtr, AxisPtr>> axes;  // of what `now` says
};

static bool same(const ExprPtr& a, const ExprPtr& b) { return a == b || (a && b && printFormula(a, {}, true) == printFormula(b, {}, true)); }
static bool sameText(const std::shared_ptr<const std::string>& a, const std::shared_ptr<const std::string>& b) { return a == b || (a && b && *a == *b); }
static bool sameContent(const Cell& a, const Cell& b) {
    static const Value blank;
    if (a.formula || b.formula) return same(a.formula, b.formula);
    return (a.spilled ? blank : a.value) == (b.spilled ? blank : b.value) && sameText(a.spilled ? nullptr : a.rich, b.spilled ? nullptr : b.rich);
}
static void eachEdit(const Sheet& was, const Sheet& now, const std::function<void(int, int, bool, bool, const Cell&, const Cell&)>& fn) {
    Sheet::diff(was, now, [&](int r, int c, const Cell& a, const Cell& b) {
        const bool content = !now.filledCol(c) && !sameContent(a, b), look = a.style != b.style;
        if (content || look) fn(r, c, content, look, a, b);
    });
}
static bool sameLayout(const Sheet& a, const Sheet& b) {  // but for filters and groups
    return a.name == b.name && a.rowSize == b.rowSize && a.colSize == b.colSize && a.rowStyle == b.rowStyle && a.colStyle == b.colStyle && a.colTitle == b.colTitle && a.colAbout == b.colAbout && a.colType == b.colType &&
           a.primary == b.primary && a.freezeRows == b.freezeRows && a.freezeCols == b.freezeCols && a.nameRows == b.nameRows && a.forms == b.forms && a.sync == b.sync;
}
static std::shared_ptr<Sheet> withoutCells(const Sheet& s, bool view) {
    auto n = std::make_shared<Sheet>();
    n->id = s.id; n->name = s.name;
    n->rowSize = s.rowSize; n->colSize = s.colSize; n->rowStyle = s.rowStyle; n->colStyle = s.colStyle;
    n->colTitle = s.colTitle; n->colAbout = s.colAbout; n->colType = s.colType; n->primary = s.primary;
    n->freezeRows = s.freezeRows; n->freezeCols = s.freezeCols; n->nameRows = s.nameRows; n->forms = s.forms; n->sync = s.sync;
    if (view) n->view = s.view;
    return n;
}

static LineOp inverse(const LineOp& o) {
    LineOp n = o;
    std::swap(n.before, n.after);
    if (o.kind == LineOp::Insert) n.kind = LineOp::Delete;
    else if (o.kind == LineOp::Delete) n.kind = LineOp::Insert;
    else if (o.kind == LineOp::Move) std::swap(n.at, n.to);
    else for (size_t i = 0; i < o.from.size(); ++i) n.from[o.from[i] - o.at] = o.at + int(i);
    return n;
}

void Workbook::runOp(const LineOp& o, const std::vector<Axis::Run>* ids) {
    if (!sheet(o.sheet) || o.count < 1) return;
    if (o.kind == LineOp::Insert) insertLines(o.sheet, o.rows, o.at, o.count, ids);
    else if (o.kind == LineOp::Delete) insertLines(o.sheet, o.rows, o.at, -o.count, nullptr);
    else if (o.kind == LineOp::Move) moveColumns(o.sheet, o.at, o.count, o.to);
    else { unspill(o.sheet); reorder(o.sheet, {o.at, o.c0, o.at + o.count - 1, o.c1}, o.from, o.whole); }
}

std::map<int, std::pair<AxisPtr, AxisPtr>> Workbook::axes() const {
    std::map<int, std::pair<AxisPtr, AxisPtr>> m;
    for (auto& [id, s] : sheets_) m[id] = {s->rowIds, s->colIds};
    return m;
}

Delta Workbook::delta(const Step& s, bool backward) {
    Delta d;
    d.orderWas = backward ? s.orderAfter : s.orderBefore; d.order = backward ? s.orderBefore : s.orderAfter;
    d.scriptsWas = backward ? s.scriptsAfter : s.scriptsBefore; d.scripts = backward ? s.scriptsBefore : s.scriptsAfter;
    d.facesWas = backward ? s.facesAfter : s.facesBefore; d.faces = backward ? s.facesBefore : s.facesAfter;
    d.reportsWas = backward ? s.reportsAfter : s.reportsBefore; d.reports = backward ? s.reportsBefore : s.reportsAfter;
    d.axes = backward ? s.axesBefore : s.axesAfter;
    std::map<int, std::shared_ptr<const Sheet>> from, to;
    for (auto& [id, snap] : s.sheets) {
        if (const auto& x = backward ? snap.after : snap.before) from[id] = x;
        if (const auto& x = backward ? snap.before : snap.after) to[id] = x;
    }
    auto add = [&](const LineOp& o) {
        if (!from.count(o.sheet) || !to.count(o.sheet)) return;  // a sheet that came or went goes as a whole
        d.ops.push_back({o, o.kind == LineOp::Insert ? o.after->cut(o.at, o.count) : std::vector<Axis::Run>()});
    };
    if (backward) for (auto i = s.ops.rbegin(); i != s.ops.rend(); ++i) add(inverse(*i)); else for (auto& o : s.ops) add(o);
    if (!d.ops.empty()) {
        // Move the lines in a copy of what was there, to see what else changed
        std::unordered_map<int, std::shared_ptr<Sheet>> live;
        std::vector<int> order;
        for (auto& [id, x] : from) { live[id] = std::make_shared<Sheet>(*x); order.push_back(id); }
        Step step;
        int depth = 1;
        bool again = true;
        auto flip = [&] { std::swap(sheets_, live); std::swap(order_, order); std::swap(step_, step); std::swap(depth_, depth); std::swap(faces_, d.facesWas); std::swap(reports_, d.reportsWas); std::swap(replaying_, again); names_.clear(); looks_.clear(); };
        flip();
        for (auto& o : d.ops) runOp(o.op, &o.ids);
        flip();
        for (auto& [id, x] : live) from[id] = x;
    }
    for (auto& [id, x] : to) {
        const auto was = from.find(id);
        d.sheets[id] = {was == from.end() ? nullptr : was->second, x, false, true, {}, {}};
    }
    for (auto& [id, x] : from) if (!to.count(id)) { d.removed.push_back(id); d.gone[id] = x; }
    return d;
}

// ---- where a line is now ----

namespace {
class Lines {
public:
    Lines(AxisPtr from, AxisPtr to) : from_(std::move(from)), to_(std::move(to)) {
        same_ = from_ == to_ || *from_ == *to_;
        if (same_) return;
        int64_t at = 0;
        for (auto& r : to_->runs) { now_.push_back({r.id, r.count, at}); at += r.count; }
        std::sort(now_.begin(), now_.end());
        at = 0;
        for (auto& r : from_->runs) { was_.push_back({at, r.count, r.id}); at += r.count; }
    }
    bool same() const { return same_; }
    int operator()(int pos, int limit) const {  // -1: it is gone
        if (same_) return pos;
        auto i = std::upper_bound(was_.begin(), was_.end(), pos, [](int64_t p, auto& w) { return p < w[0]; });
        const auto& w = *--i;
        const int64_t n = of(w[2] + (pos - w[0]));
        return n < limit ? int(n) : -1;
    }
    int64_t of(int64_t id) const {
        auto i = std::upper_bound(now_.begin(), now_.end(), id, [](int64_t p, auto& w) { return p < w[0]; });
        if (i == now_.begin()) return -1;
        --i;
        return id < (*i)[0] + (*i)[1] ? (*i)[2] + (id - (*i)[0]) : -1;
    }
private:
    AxisPtr from_, to_;
    bool same_ = false;
    std::vector<std::array<int64_t, 3>> now_, was_;
};
struct Maps {
    struct Two { Lines rows, cols; };
    std::map<int, Two> by;
    bool moved = false;
    void add(int id, const std::pair<AxisPtr, AxisPtr>& from, const Sheet& to) {
        const auto [i, fresh] = by.try_emplace(id, Two{Lines(from.first, to.rowIds), Lines(from.second, to.colIds)});
        moved = moved || !i->second.rows.same() || !i->second.cols.same();
    }
    int row(int s, int r) const { const auto i = by.find(s); return i == by.end() ? r : i->second.rows(r, kMaxRows); }
    int col(int s, int c) const { const auto i = by.find(s); return i == by.end() ? c : i->second.cols(c, kMaxCols); }
    ExprPtr formula(const ExprPtr& e, int own) const {
        if (!e || !moved) return e;
        return mapRefs(e, [&](const ExprPtr& r) -> ExprPtr {
            const auto i = by.find(r->sheet ? r->sheet : own);
            if (i == by.end() || (i->second.rows.same() && i->second.cols.same())) return r;
            auto n = std::make_shared<Expr>(*r);
            auto ends = [&](const Lines& l, int a, int b, int limit, int& x, int& y) {
                if (l.same()) { x = a; y = b; return true; }
                x = y = -1;
                for (int k = a; k <= b && x < 0; ++k) x = l(k, limit);
                for (int k = b; k >= a && y < 0; --k) y = l(k, limit);
                if (x > y) std::swap(x, y);
                return x >= 0;
            };
            const bool range = r->kind == K::Range;
            int x, y;
            if (!r->wholeCols) { if (!ends(i->second.rows, r->a.row, range ? r->b.row : r->a.row, kMaxRows, x, y)) return refError(); n->a.row = x; if (range) n->b.row = y; }
            if (!r->wholeRows) { if (!ends(i->second.cols, r->a.col, range ? r->b.col : r->a.col, kMaxCols, x, y)) return refError(); n->a.col = x; if (range) n->b.col = y; }
            return n;
        });
    }
};
// What came of a list after two people changed it: `mine` is `was` after my change, and `live` is `was` after theirs.
template <class T, class Fuse> std::vector<T> merged(const std::vector<T>& was, const std::vector<T>& mine, const std::vector<T>& live, Fuse fuse) {
    auto find = [](const std::vector<T>& l, int id) { const T* p = nullptr; for (auto& x : l) if (x.id == id) { p = &x; break; } return p; };
    auto ids = [](const std::vector<T>& l, const std::vector<T>& only) { std::vector<int> o; for (auto& x : l) for (auto& y : only) if (x.id == y.id) { o.push_back(x.id); break; } return o; };
    std::vector<T> out;
    auto put = [&](const T& m) {
        const T *w = find(was, m.id), *l = find(live, m.id);
        if (!w) { out.push_back(m); return; }
        if (l) out.push_back(*w == m ? *l : *l == *w ? m : fuse(*w, m, *l));
    };
    if (ids(was, mine) == ids(mine, was)) {  // I didn't change the order
        size_t next = 0;
        auto mineUpTo = [&](int id) { for (; next < mine.size() && mine[next].id != id; ++next) if (!find(was, mine[next].id)) put(mine[next]); };
        for (auto& l : live) {
            const T *w = find(was, l.id), *m = find(mine, l.id);
            if (!w) { if (!m) out.push_back(l); continue; }
            if (!m) continue;
            bool ahead = false;
            for (size_t k = next; k < mine.size(); ++k) ahead = ahead || mine[k].id == l.id;
            if (ahead) { mineUpTo(l.id); ++next; }
            put(*m);
        }
        mineUpTo(-1);
    } else {
        for (auto& m : mine) put(m);
        for (auto& l : live) if (!find(was, l.id) && !find(mine, l.id)) out.push_back(l);
    }
    return out;
}
struct Tab { int id; bool operator==(const Tab&) const = default; };
}  // namespace

void Workbook::apply(const Delta& d, How how, int* lost) {
    // Lines first. Their numbers say where they are by now
    for (auto& [o, ids] : d.ops) {
        const Sheet* s = sheet(o.sheet);
        if (!s) continue;
        if (how == How::Exact) { runOp(o, ids.empty() ? nullptr : &ids); continue; }
        const int limit = o.rows ? kMaxRows : kMaxCols;
        const Lines at(o.before, o.rows ? s->rowIds : s->colIds);
        LineOp n = o;
        auto next = [&](int pos) { int p = -1; while (pos < limit && (p = at(pos, limit)) < 0) ++pos; return p < 0 ? limit : p; };
        std::vector<int> there;
        if (o.kind != LineOp::Insert) for (int k = 0; k < o.count; ++k) if (const int p = at(o.at + k, limit); p >= 0) there.push_back(p);
        if (o.kind == LineOp::Insert) {
            // Some can be there still, when they weren't taken away because somebody had filled them in
            std::vector<Axis::Run> missing;
            n.count = 0;
            for (auto& r : ids) for (int64_t k = 0; k < r.count; ++k) {
                if (std::any_of((o.rows ? s->rowIds : s->colIds)->runs.begin(), (o.rows ? s->rowIds : s->colIds)->runs.end(), [&](auto& x) { return r.id + k >= x.id && r.id + k < x.id + x.count; })) continue;
                if (!missing.empty() && missing.back().id + missing.back().count == r.id + k) ++missing.back().count; else missing.push_back({r.id + k, 1});
                ++n.count;
            }
            n.at = next(o.at);
            if (n.at < limit && n.count) runOp(n, &missing);
        } else if (o.kind == LineOp::Delete) {
            if (const auto part = d.sheets.find(o.sheet); how == How::Undo && part != d.sheets.end()) {
                // Lines that somebody else has filled in since stay
                std::erase_if(there, [&](int p) {
                    bool theirs = false;
                    s->each(o.rows ? Range{p, 0, p, kMaxCols - 1} : Range{0, p, kMaxRows - 1, p}, [&](int r, int c, const Cell& x) {
                        if (theirs || x.spilled || s->filledCol(c) || (x.value.isBlank() && !x.formula)) return;
                        const auto i = step_.undone.find(o.sheet);
                        if (i == step_.undone.end()) return;
                        const Lines rows(s->rowIds, i->second->rowIds), cols(s->colIds, i->second->colIds);
                        const int r0 = rows(r, kMaxRows), c0 = cols(c, kMaxCols);
                        const Cell& w = r0 < 0 || c0 < 0 ? Cell() : i->second->at(r0, c0);
                        theirs = x.formula ? !w.formula : !(w.value == x.value);
                    });
                    return theirs;
                });
            }
            std::sort(there.begin(), there.end());
            for (size_t e = there.size(); e > 0;) {
                size_t b = e - 1;
                while (b > 0 && there[b - 1] == there[b] - 1) --b;
                n.at = there[b]; n.count = int(e - b);
                runOp(n, nullptr);
                e = b;
            }
        } else if (there.empty()) continue;
        else if (o.kind == LineOp::Move) {
            bool together = true;
            for (size_t k = 1; k < there.size(); ++k) together = together && there[k] == there[k - 1] + 1;
            if (!together) continue;
            n.at = there[0]; n.count = int(there.size());
            const int to = next(o.to > o.at ? o.to + o.count : o.to);
            n.to = std::min(to > n.at ? to - n.count : to, kMaxCols - n.count);
            if (n.to >= 0) runOp(n, nullptr);
        } else {
            std::vector<int> order;  // rows, in the order they should get
            for (int f : o.from) if (const int p = at(f, limit); p >= 0) order.push_back(p);
            const auto [lo, hi] = std::minmax_element(there.begin(), there.end());
            n.at = *lo; n.count = *hi - *lo + 1;
            n.from.resize(n.count);
            for (int k = 0; k < n.count; ++k) n.from[k] = n.at + k;
            std::vector<int> places = order;
            std::sort(places.begin(), places.end());
            for (size_t k = 0; k < places.size(); ++k) n.from[places[k] - n.at] = order[k];
            if (const auto a = d.axes.find(o.sheet); a != d.axes.end()) {
                const Lines cols(a->second.second, s->colIds);
                const int c0 = cols(o.c0, kMaxCols), c1 = cols(o.c1, kMaxCols);
                if (c0 >= 0) n.c0 = c0;
                if (c1 >= 0) n.c1 = c1;
                if (o.whole) { n.c0 = 0; n.c1 = std::max(n.c1, s->used().c1); }
            }
            if (n.c0 <= n.c1) runOp(n, nullptr);
        }
    }
    // Sheets that go, and new ones
    std::vector<Tab> was, mine, live;
    for (int id : d.orderWas) was.push_back({id});
    for (int id : d.order) mine.push_back({id});
    for (int id : order_) live.push_back({id});
    for (int id : d.removed) {
        if (!sheet(id)) continue;
        if (how != How::Exact && sheets_.size() < 2) { mine.push_back({id}); continue; }  // somebody else took the others away
        if (how == How::Undo) {  // not if somebody else worked in it
            bool theirs = false;
            eachEdit(*d.gone.at(id), *sheet(id), [&](int, int, bool content, bool, const Cell&, const Cell&) { theirs = theirs || content; });
            if (theirs) { mine.push_back({id}); continue; }
        }
        touch(id);
        sheets_.erase(id);
    }
    Maps maps;
    if (how != How::Exact) for (auto& [id, two] : d.axes) if (const Sheet* s = sheet(id)) maps.add(id, two, *s);
    auto name = [&](const std::string& want, int id) {
        std::string n = want;
        for (int k = 2;; ++k) {
            bool taken = false;
            for (auto& [o, s] : sheets_) taken = taken || (o != id && lower(s->name) == lower(n));
            if (!taken) return n;
            n = want + " " + std::to_string(k);
        }
    };
    auto type = [&](ColumnType t, int own) {
        if (t.kind == Kind::Lookup) { if (t.via >= 0) t.via = maps.col(own, t.via); if (t.show >= 0) t.show = maps.col(t.target, t.show); }
        return t;
    };
    auto put = [&](Sheet& s, const CellEdit& e, int r, int c) {
        Cell& x = s.edit(r, c);
        if (e.content) { x.value = e.cell.spilled ? Value() : e.cell.value; x.formula = maps.formula(e.cell.formula, s.id); x.rich = e.cell.spilled ? nullptr : e.cell.rich; x.spilled = false; }
        if (e.look) x.style = e.cell.style;
    };
    for (auto& [id, p] : d.sheets) if (!p.was && !sheet(id)) {
        step_.sheets[id];
        std::shared_ptr<Sheet> s = std::make_shared<Sheet>(*p.now);
        s->id = id;
        s->name = name(s->name, id);
        s->spills.clear();
        sheets_[id] = s;
        for (auto& e : p.cells) put(*s, e, e.row, e.col);
        for (auto& [r, l] : p.logs) s->setLog(r, l);
        if (p.listed) continue;
        std::vector<std::pair<int, int>> fix;
        s->each({0, 0, kMaxRows - 1, kMaxCols - 1}, [&](int r, int c, const Cell& x) { if (x.formula || x.spilled) fix.emplace_back(r, c); });
        for (auto [r, c] : fix) { Cell& x = s->edit(r, c); if (x.spilled) { x.spilled = false; x.value = Value(); } else x.formula = maps.formula(x.formula, id); }
        for (auto& [c, t] : s->colType) t = type(t, id);
    }
    std::erase_if(mine, [&](const Tab& t) { return !sheet(t.id); });
    for (auto& [id, p] : d.sheets) if (!p.was && std::find(live.begin(), live.end(), Tab{id}) == live.end() && std::find(was.begin(), was.end(), Tab{id}) != was.end()) std::erase(was, Tab{id});
    std::vector<int> order;
    for (auto& t : merged(was, mine, live, [](auto&, auto& m, auto&) { return m; })) if (sheet(t.id) && std::find(order.begin(), order.end(), t.id) == order.end()) order.push_back(t.id);
    for (int id : order_) if (sheet(id) && std::find(order.begin(), order.end(), id) == order.end()) order.push_back(id);
    order_ = std::move(order);

    // What sheets look like, and what is in them
    const bool mineOnly = how == How::Undo;
    for (auto& [id, p] : d.sheets) {
        if (!p.was || !sheet(id)) continue;
        Sheet& s = *touch(id);
        const Sheet &a = *p.was, &b = *p.now;
        const auto row = [&](int r) { return maps.row(id, r); };
        const auto col = [&](int c) { return maps.col(id, c); };
        if (p.layout) {
            auto keys = [&](const auto& x, const auto& y, auto& to, auto at, auto fix) {
                if (x == y) return;
                std::set<int> all;
                for (auto& [k, v] : x) all.insert(k);
                for (auto& [k, v] : y) all.insert(k);
                for (int k : all) {
                    const auto i = x.find(k);
                    const auto j = y.find(k);
                    if ((i == x.end()) == (j == y.end()) && (i == x.end() || i->second == j->second)) continue;
                    const int n = at(k);
                    if (n < 0) continue;
                    if (mineOnly) { const auto l = to.find(n); if ((l == to.end()) != (i == x.end()) || (l != to.end() && !(l->second == fix(i->second)))) continue; }
                    if (j == y.end()) to.erase(n); else to[n] = fix(j->second);
                }
            };
            const auto as = [](const auto& v) { return v; };
            keys(a.rowSize, b.rowSize, s.rowSize, row, as); keys(a.rowStyle, b.rowStyle, s.rowStyle, row, as);
            keys(a.colSize, b.colSize, s.colSize, col, as); keys(a.colStyle, b.colStyle, s.colStyle, col, as);
            keys(a.colTitle, b.colTitle, s.colTitle, col, as); keys(a.colAbout, b.colAbout, s.colAbout, col, as);
            keys(a.colType, b.colType, s.colType, col, [&](const ColumnType& t) { return type(t, id); });
            auto one = [&](const auto& x, const auto& y, auto& to) { if (!(x == y) && (!mineOnly || to == x)) to = y; };
            if (a.primary != b.primary) if (const int c = col(b.primary); c >= 0) s.primary = c;
            one(a.freezeRows, b.freezeRows, s.freezeRows); one(a.freezeCols, b.freezeCols, s.freezeCols); one(a.nameRows, b.nameRows, s.nameRows);
            if (a.name != b.name && (!mineOnly || s.name == a.name)) s.name = name(b.name, id);
            if (!(a.forms == b.forms)) { s.forms = b.forms; remapForms(s.forms, col); }
            if (!(a.sync == b.sync) && (!mineOnly || s.sync == a.sync)) { s.sync = b.sync; std::map<int, std::string> to; for (auto& [c, n] : b.sync.cols) if (const int x = col(c); x >= 0) to[x] = n; s.sync.cols = std::move(to); }
            if (!p.listed && !(a.view == b.view)) { s.view = b.view; s.view.remap(col); }
        }
        std::vector<CellEdit> own;
        if (!p.listed) eachEdit(a, b, [&](int r, int c, bool content, bool look, const Cell& x, const Cell& y) {
            CellEdit e{row(r), col(c), content, look, y};
            if (e.row < 0 || e.col < 0) { if (lost && content && !y.spilled && (y.formula || !y.value.isBlank())) ++*lost; return; }
            if (mineOnly) {  // not where somebody else changed it since
                const Cell& now = s.at(e.row, e.col);
                Cell then = x;
                then.formula = maps.formula(x.formula, id);
                if (!sameContent(now, then)) e.content = false;
                if (now.style != x.style) e.look = false;
            }
            if (e.content || e.look) own.push_back(std::move(e));
        });
        for (auto& e : p.listed ? p.cells : own) put(s, e, e.row, e.col);
        if (p.listed) for (auto& [r, l] : p.logs) s.setLog(r, l);
        else Sheet::diffLogs(a, b, [&](int r, const RowLog& l) { const int n = row(r); if (n >= 0 && (!mineOnly || s.logAt(n) == a.logAt(r))) s.setLog(n, l); });
    }

    // The rest of the workbook
    const auto last = [](auto&, auto& m, auto&) { return m; };
    if (d.scripts != d.scriptsWas) scripts_ = merged(d.scriptsWas, d.scripts, scripts_, last);
    if (!(d.reports == d.reportsWas)) {
        Reports was = d.reportsWas, mine = d.reports;
        if (maps.moved) for (auto& [id, two] : maps.by) { const auto fn = [&, id = id](int c) { return maps.col(id, c); }; was.remap(id, fn); mine.remap(id, fn); }
        reports_.fields = merged(was.fields, mine.fields, reports_.fields, last);
        reports_.sheets = merged(was.sheets, mine.sheets, reports_.sheets, last);
    }
    if (!(d.faces == d.facesWas)) {
        Interfaces was = d.facesWas, mine = d.faces;
        if (maps.moved) for (auto* l : {&was, &mine}) for (auto& f : *l) for (auto& p : f.pages) for (auto& [id, two] : maps.by) p.remap(id, [&, id = id](int c) { return maps.col(id, c); });
        faces_ = merged(was, mine, faces_, [&](const Interface& w, const Interface& m, const Interface& l) {
            Interface o;
            o.id = l.id;
            o.name = m.name == w.name ? l.name : m.name;
            o.pages = merged(w.pages, m.pages, l.pages, last);
            return o;
        });
    }
}

Workbook::Step Workbook::finish() {
    sealPlain();
    bool locks = false;
    for (auto& [id, snap] : step_.sheets) if (const auto i = sheets_.find(id); i != sheets_.end() && snap.before && i->second->newLocks(*snap.before)) {
        locks = true;
        const auto &was = snap.before->colType, &now = i->second->colType;
        const auto sealed = [](const auto& m, int c) { const auto t = m.find(c); return t != m.end() && t->second.kind == Kind::Encrypted; };
        i->second->view.remap([&](int c) { return sealed(now, c) && !sealed(was, c) ? -1 : c; });  // filters can have texts from it
    }
    clearLookups();
    fillRowColumns();
    depth_ = 0;
    replaying_ = exact_ = false;
    Step s = std::move(step_);
    step_ = {};
    std::unordered_map<int, std::shared_ptr<const Sheet>> before;
    for (auto& [id, snap] : s.sheets) before[id] = snap.before;
    if (scripts_ != s.scriptsBefore) reloadScripts();
    settle(before, sheetsDiffer(s.orderBefore, order_));
    for (auto& [id, snap] : s.sheets) { snap.base = nullptr; if (const Sheet* now = sheet(id)) { snap.after = std::make_shared<Sheet>(*now); s.focus = id; } }
    s.undone.clear();
    s.orderAfter = order_;
    s.scriptsAfter = scripts_;
    s.facesAfter = faces_;
    s.reportsAfter = reports_;
    s.axesAfter = axes();
    save();
    if (locks) { undo_.clear(); redo_.clear(); }
    return s;
}
static bool nothing(const Delta& d) {
    if (!d.ops.empty() || !d.removed.empty() || d.order != d.orderWas || d.scripts != d.scriptsWas || !(d.faces == d.facesWas) || !(d.reports == d.reportsWas)) return false;
    for (auto& [id, p] : d.sheets) {
        if (!p.was || !sameLayout(*p.was, *p.now) || !(p.was->view == p.now->view)) return false;
        bool any = false;
        eachEdit(*p.was, *p.now, [&](auto&&...) { any = true; });
        Sheet::diffLogs(*p.was, *p.now, [&](int, const RowLog&) { any = true; });
        if (any) return false;
    }
    return true;
}
void Workbook::tell(const Step& s) { onChange(std::make_shared<Change>(Change{s})); }
Workbook::ChangePtr Workbook::replay(const Change& c, int* lost) {
    const Delta d = delta(c.step, false);
    begin();
    replaying_ = true;
    apply(d, How::Later, lost);
    Step s = finish();
    if (nothing(delta(s, false))) return nullptr;
    return std::make_shared<Change>(Change{std::move(s)});
}
int Workbook::takeBack(std::vector<Step>& from, std::vector<Step>& to) {
    Step t = std::move(from.back());
    from.pop_back();
    const Delta d = delta(t, true);
    begin();
    replaying_ = true;
    for (auto& [id, snap] : t.sheets) if (snap.after) step_.undone[id] = snap.after;
    apply(d, How::Undo, nullptr);
    Step s = finish();
    s.id = t.id;
    if (nothing(delta(s, false))) return 0;
    const int focus = s.focus && sheet(s.focus) ? s.focus : s.sheets.empty() && s.orderBefore == s.orderAfter ? 0 : order_.front();
    to.push_back(std::move(s));
    if (onChange) tell(to.back());
    return focus;
}

// ---- the workbook as it was agreed ----

Workbook::StatePtr Workbook::state() const {
    auto s = std::make_shared<State>();
    for (auto& [id, x] : sheets_) s->sheets[id] = std::make_shared<Sheet>(*x);
    s->order = order_; s->scripts = scripts_; s->faces = faces_; s->reports = reports_;
    return s;
}
Workbook::StatePtr Workbook::after(const State& s, const Change& c) {
    auto n = std::make_shared<State>(s);
    for (auto& [id, snap] : c.step.sheets) if (snap.after) n->sheets[id] = snap.after; else n->sheets.erase(id);
    n->order = c.step.orderAfter; n->scripts = c.step.scriptsAfter; n->faces = c.step.facesAfter; n->reports = c.step.reportsAfter;
    return n;
}
void Workbook::setState(const State& s) {
    std::unordered_map<int, std::shared_ptr<const Sheet>> before;
    for (auto& [id, x] : sheets_) before[id] = x;
    for (auto& [id, x] : s.sheets) before.try_emplace(id, nullptr);
    sheets_.clear();
    for (auto& [id, x] : s.sheets) sheets_[id] = std::make_shared<Sheet>(*x);
    const bool structure = sheetsDiffer(s.order, order_), scripts = scripts_ != s.scripts;
    order_ = s.order; scripts_ = s.scripts; faces_ = s.faces; reports_ = s.reports;
    if (scripts) reloadScripts();
    settle(before, structure);
}

// ---- to and from another computer ----

static std::string mark(const Picture& p) {
    uint64_t h = 1469598103934665603ull;
    for (unsigned char c : *p) h = (h ^ c) * 1099511628211ull;
    return "=" + std::to_string(p->size()) + ":" + std::to_string(h);
}
template <class F> static void eachPicture(Sheet& s, F fn) { for (auto& f : s.forms) { fn(f.cover); fn(f.logo); } }
template <class F> static void eachPicture(Interfaces& l, F fn) { for (auto& i : l) for (auto& p : i.pages) { fn(p.cover); fn(p.logo); } }

// A small workbook with the layouts of these sheets, and pages and reports. Pictures that the others have are left out.
std::shared_ptr<Workbook> Workbook::parts(const std::vector<int>& layouts, bool pages, int viewOf) const {
    auto p = std::make_shared<Workbook>();
    p->rowColumns = false;
    for (int id : layouts) {
        const Sheet* s = sheet(id);
        if (!s) continue;
        auto n = withoutCells(*s, id == viewOf);
        for (auto* m : {&n->rowStyle, &n->colStyle}) for (auto& [k, v] : *m) v = p->internStyle(style(v));
        p->sheets_[id] = n;
        p->order_.push_back(id);
    }
    if (p->order_.empty()) { auto s = std::make_shared<Sheet>(); s->id = 1; s->name = "none"; p->sheets_[1] = s; p->order_ = {1}; }
    if (pages) { p->faces_ = faces_; p->reports_ = reports_; p->scripts_ = scripts_; }
    return p;
}

std::string Workbook::encode(const Change& c) const {
    const Delta d = const_cast<Workbook*>(this)->delta(c.step, false);
    Workbook after;  // as it is then, without cells
    after.styles_ = styles_;
    std::vector<int> layouts;
    std::set<std::string> known;
    for (auto& [id, x] : c.step.sheets) if (x.before) for (auto& f : x.before->forms) for (auto& p : {f.cover, f.logo}) if (p) known.insert(mark(p));
    for (auto& f : d.facesWas) for (auto& p : f.pages) for (auto& x : {p.cover, p.logo}) if (x) known.insert(mark(x));
    bool any = !d.ops.empty() || !d.removed.empty() || d.order != d.orderWas;
    for (auto& [id, p] : d.sheets) if (!p.was || !sameLayout(*p.was, *p.now)) { layouts.push_back(id); after.sheets_[id] = withoutCells(*p.now, false); after.order_.push_back(id); }
    const bool pages = d.scripts != d.scriptsWas || !(d.faces == d.facesWas) || !(d.reports == d.reportsWas);
    any = any || pages || !layouts.empty();
    Pack o;
    o.byte(1);
    o.num(int64_t(d.ops.size()));
    for (auto& [x, ids] : d.ops) {
        o.byte(x.kind).num(x.sheet).byte(x.rows).num(x.at).num(x.count).num(x.to);
        if (x.kind != LineOp::Reorder) continue;
        o.num(x.c0).num(x.c1).byte(x.whole);
        int prev = 0;
        for (int f : x.from) { o.num(f - prev); prev = f; }
    }
    o.num(int64_t(d.removed.size()));
    for (int id : d.removed) o.num(id);
    o.num(int64_t(d.order.size()));
    for (int id : d.order) o.num(id);
    o.num(int64_t(layouts.size()));
    for (int id : layouts) o.num(id).byte(!d.sheets.at(id).was);
    o.byte(pages);
    if (pages || !layouts.empty()) {
        after.faces_ = d.faces; after.reports_ = d.reports; after.scripts_ = d.scripts;
        const auto p = after.parts(layouts, pages);
        const auto fix = [&](Picture& x) { if (x && known.count(mark(x))) x = std::make_shared<const std::string>(mark(x)); };
        for (auto& [id, s] : p->sheets_) eachPicture(*s, fix);
        eachPicture(p->faces_, fix);
        auto st = Storage::open(":memory:", true, nullptr);
        if (!st) return {};
        st->save(*p);
        o.str(st->bytes());
    }
    // Cells. Texts and looks that come again and again are sent once
    Pack body, looks, texts;
    std::map<int, int> lookAt;
    std::map<std::string, int> textAt;
    auto look = [&](int id) { const auto [i, fresh] = lookAt.try_emplace(id, int(lookAt.size())); if (fresh) looks.str(styleToJson(style(id))); return i->second; };
    auto text = [&](const std::string& s) { const auto [i, fresh] = textAt.try_emplace(s, int(textAt.size())); if (fresh) texts.str(s); return i->second; };
    int sheets = 0;
    static const Sheet none;
    for (auto& [id, p] : d.sheets) {
        Pack cells, logs;
        int n = 0, m = 0, r0 = 0, c0 = 0, l0 = 0;
        eachEdit(p.was ? *p.was : none, *p.now, [&](int r, int c, bool content, bool l, const Cell&, const Cell& x) {
            ++n;
            cells.num(c - c0).num(r - r0);
            r0 = r; c0 = c;
            const Value v = x.spilled ? Value() : x.value;
            cells.byte((content ? 1 : 0) | (l ? 2 : 0) | (content && x.formula ? 4 : 0) | (content && x.rich && !x.spilled ? 8 : 0));
            if (content) {
                cells.byte(int(v.type()));
                if (v.isNumber()) cells.real(v.num());
                else if (v.isText()) cells.num(text(v.str()));
                else if (v.isBool()) cells.byte(v.boolean());
                else if (v.isError()) { cells.byte(int(v.err())); cells.num(text(v.str())); }
                if (x.formula) cells.num(text(printFormula(x.formula, {}, true)));
                if (x.rich && !x.spilled) cells.num(text(*x.rich));
            }
            if (l) cells.num(look(x.style));
        });
        Sheet::diffLogs(p.was ? *p.was : none, *p.now, [&](int r, const RowLog& l) {
            ++m;
            logs.num(r - l0).num(l.made).num(l.changed).num(text(l.by ? *l.by : "")).num(text(l.changedBy ? *l.changedBy : ""));
            l0 = r;
        });
        if (!n && !m) continue;
        ++sheets;
        body.num(id).num(n).num(m);
        body.out += cells.out + logs.out;
    }
    if (!any && !sheets) return {};
    o.num(int64_t(textAt.size()));
    o.out += texts.out;
    o.num(int64_t(lookAt.size()));
    o.out += looks.out;
    o.num(sheets);
    o.out += body.out;
    return squeeze(o.out);
}

Workbook::Take Workbook::take(const std::string& message, std::string* why) {
    auto bad = [&](const char* m) { if (why) *why = m; return Take::Bad; };
    std::string raw;
    if (depth_ || !unsqueeze(message, raw, size_t(512) << 20)) return bad("The change couldn't be unpacked");
    Unpack u(raw);
    if (u.byte() != 1) return bad("The change comes from another version of Cells");
    Delta d;
    for (size_t n = u.count(100000); n-- > 0 && u.ok;) {
        LineOp x;
        x.kind = LineOp::Kind(std::min(u.byte(), 4));
        if (x.kind > LineOp::Reorder) return bad("The change isn't readable");
        x.sheet = u.num(1, 1000000);
        x.rows = u.byte();
        const int limit = x.rows ? kMaxRows : kMaxCols;
        x.at = u.num(0, limit - 1); x.count = u.num(1, limit); x.to = u.num(0, limit - 1);
        if (x.kind == LineOp::Move && (x.rows || x.to == x.at || x.to + x.count > limit)) return bad("The change isn't readable");
        if (x.kind != LineOp::Insert && x.at + x.count > limit) return bad("The change isn't readable");
        if (x.kind == LineOp::Reorder) {
            x.c0 = u.num(0, kMaxCols - 1); x.c1 = u.num(x.c0, kMaxCols - 1); x.whole = u.byte();
            std::vector<bool> seen(x.count);
            int64_t prev = 0;
            for (int k = 0; k < x.count && u.ok; ++k) {
                prev += u.num();
                if (prev < x.at || prev >= x.at + x.count || seen[size_t(prev - x.at)]) return bad("The change isn't readable");
                seen[size_t(prev - x.at)] = true;
                x.from.push_back(int(prev));
            }
        }
        d.ops.push_back({std::move(x), {}});
    }
    for (size_t n = u.count(1000000); n-- > 0 && u.ok;) d.removed.push_back(u.num(1, 1000000));
    for (size_t n = u.count(1000000); n-- > 0 && u.ok;) d.order.push_back(u.num(1, 1000000));
    std::map<int, bool> layouts;
    for (size_t n = u.count(1000000); n-- > 0 && u.ok;) { const int id = u.num(1, 1000000); layouts[id] = u.byte(); }
    const bool pages = u.byte();
    Workbook p;
    if (u.ok && (pages || !layouts.empty())) {
        const std::string b = u.str();
        std::vector<std::pair<CellKey, CellKey>> spilled;
        const auto st = u.ok ? Storage::fromBytes(b, why) : nullptr;
        if (!st || !st->load(p, spilled, why)) return Take::Bad;
        for (auto& [id, s] : p.sheets_) for (auto* m : {&s->rowStyle, &s->colStyle}) for (auto& [k, v] : *m) v = internStyle(p.style(v));
        // Pictures that were here already
        std::map<std::string, Picture> known;
        for (auto& [id, s] : sheets_) for (auto& f : s->forms) for (auto& x : {f.cover, f.logo}) if (x) known[mark(x)] = x;
        for (auto& f : faces_) for (auto& g : f.pages) for (auto& x : {g.cover, g.logo}) if (x) known[mark(x)] = x;
        const auto fix = [&](Picture& x) { if (x && !x->empty() && (*x)[0] == '=') { const auto i = known.find(*x); x = i == known.end() ? nullptr : i->second; } };
        for (auto& [id, s] : p.sheets_) eachPicture(*s, fix);
        eachPicture(p.faces_, fix);
    }
    std::vector<std::string> texts;
    for (size_t n = u.count(50000000); n-- > 0 && u.ok;) texts.push_back(u.str());
    std::vector<int> looks;
    for (size_t n = u.count(1000000); n-- > 0 && u.ok;) looks.push_back(internStyle(styleFromJson(u.str())));
    static const std::string empty;
    auto text = [&]() -> const std::string& { const int64_t i = u.num(); if (i < 0 || size_t(i) >= texts.size()) { u.ok = false; return empty; } return texts[size_t(i)]; };
    std::map<std::string, RowLog::Name> names;
    std::map<std::string, ExprPtr> formulas;
    auto who = [&]() -> RowLog::Name { const std::string& s = text(); if (s.empty()) return nullptr; auto& n = names[s]; if (!n) n = std::make_shared<const std::string>(s); return n; };
    for (size_t n = u.count(1000000); n-- > 0 && u.ok;) {
        const int id = u.num(1, 1000000);
        auto& part = d.sheets[id];
        const int64_t cells = u.num(), logs = u.num();
        int64_t r = 0, c = 0;
        for (int64_t k = 0; k < cells && u.ok; ++k) {
            c += u.num(); r += u.num();
            if (r < 0 || r >= kMaxRows || c < 0 || c >= kMaxCols) return bad("The change isn't readable");
            CellEdit e{int(r), int(c), false, false, {}};
            const int f = u.byte();
            e.content = f & 1; e.look = f & 2;
            if (e.content) {
                switch (u.byte()) {
                    case int(Value::Type::Blank): break;
                    case int(Value::Type::Number): e.cell.value = Value::number(u.real()); break;
                    case int(Value::Type::Text): e.cell.value = Value::text(text()); break;
                    case int(Value::Type::Bool): e.cell.value = Value::boolean(u.byte()); break;
                    case int(Value::Type::Error): { const int k2 = std::min(u.byte(), kErrCount - 1); e.cell.value = Value::error(Err(k2), text()); break; }
                    default: return bad("The change isn't readable");
                }
                if (f & 4) {
                    const std::string& t = text();
                    ExprPtr& x = formulas[t];
                    if (!x && u.ok) x = parseFormula(t, {}, true).expr;
                    if (!x) return bad("The change has a formula that isn't readable");
                    e.cell.formula = x;
                }
                if (f & 8) if (const std::string& t = text(); e.cell.value.isText() && richToPlain(t) == e.cell.value.str()) e.cell.rich = std::make_shared<const std::string>(t);
            }
            if (e.look) { const int64_t i = u.num(); if (i < 0 || size_t(i) >= looks.size()) return bad("The change isn't readable"); e.cell.style = looks[size_t(i)]; }
            part.cells.push_back(std::move(e));
        }
        r = 0;
        for (int64_t k = 0; k < logs && u.ok; ++k) {
            r += u.num();
            if (r < 0 || r >= kMaxRows) return bad("The change isn't readable");
            RowLog l;
            l.made = u.num(); l.changed = u.num(); l.by = who(); l.changedBy = who();
            part.logs.emplace_back(int(r), std::move(l));
        }
    }
    if (!u.done()) return bad("The change isn't complete");
    // Does it fit this workbook?
    std::set<int> there(order_.begin(), order_.end()), now(d.order.begin(), d.order.end());
    for (auto& o : d.ops) if (!there.count(o.op.sheet)) return bad("The change is about a sheet that isn't here");
    for (int id : d.removed) there.erase(id);
    for (auto& [id, fresh] : layouts) { if (fresh ? there.count(id) > 0 : !there.count(id)) return bad("The change is about a sheet that isn't here"); if (!p.sheet(id)) return bad("The change isn't readable"); there.insert(id); }
    for (auto& [id, part] : d.sheets) if (!there.count(id)) return bad("The change is about a sheet that isn't here");
    if (there != now || now.size() != d.order.size() || now.empty()) return bad("The change is about other sheets");

    begin();
    replaying_ = exact_ = true;
    d.orderWas = order_;
    for (auto& o : d.ops) runOp(o.op, nullptr);
    d.ops.clear();
    for (auto& [id, fresh] : layouts) d.sheets[id];
    for (auto& [id, part] : d.sheets) {
        const auto l = layouts.find(id);
        part.listed = true;
        part.layout = l != layouts.end();
        if (l == layouts.end() || !l->second) part.was = std::make_shared<Sheet>(*sheets_.at(id));
        part.now = part.layout ? std::shared_ptr<const Sheet>(withoutCells(*p.sheet(id), false)) : part.was;
    }
    d.facesWas = faces_; d.reportsWas = reports_; d.scriptsWas = scripts_;
    d.faces = pages ? p.faces_ : faces_; d.reports = pages ? p.reports_ : reports_; d.scripts = pages ? p.scripts_ : scripts_;
    const bool functions = d.scripts != scripts_ && !d.scripts.empty();
    if (functions) allowed_ = false;  // nothing from somebody else runs before it is checked
    apply(d, How::Exact, nullptr);
    finish();
    return functions ? Take::Functions : Take::Ok;
}

std::string Workbook::encodeView(int id) const {
    if (!sheet(id)) return {};
    const auto p = parts({id}, false, id);
    auto st = Storage::open(":memory:", true, nullptr);
    if (!st) return {};
    st->save(*p);
    return Pack().num(id).str(squeeze(st->bytes())).out;
}
bool Workbook::takeView(const std::string& message) {
    Unpack u(message);
    const int id = u.num(1, 1000000);
    std::string b, why;
    if (const std::string z = u.str(); !u.done() || !sheet(id) || !unsqueeze(z, b, kMaxChangeBytes)) return false;
    Workbook p;
    std::vector<std::pair<CellKey, CellKey>> spilled;
    const auto st = Storage::fromBytes(b, &why);
    if (!st || !st->load(p, spilled, &why) || !p.sheet(id)) return false;
    touch(id)->view = p.sheet(id)->view;
    step_ = {};
    save();
    return true;
}

std::string Workbook::snapshot(std::string* error) {
    save();
    if (!storage_ || !storage_->flush(error)) return {};
    return storage_->bytes();
}

uint64_t Workbook::digest() const {
    uint64_t h = 1469598103934665603ull;
    auto add = [&](const void* d, size_t n) { const auto* p = static_cast<const unsigned char*>(d); for (size_t i = 0; i < n; ++i) h = (h ^ p[i]) * 1099511628211ull; };
    auto num = [&](int64_t v) { const std::string s = Pack().num(v).out; add(s.data(), s.size()); };
    auto text = [&](const std::string& s) { num(int64_t(s.size())); add(s.data(), s.size()); };
    for (int id : order_) num(id);
    std::map<int, std::string> looks;
    for (int id : order_) {
        const Sheet& s = *sheets_.at(id);
        s.each({0, 0, kMaxRows - 1, kMaxCols - 1}, [&](int r, int c, const Cell& x) {
            if (s.filledCol(c)) return;
            const bool value = !x.spilled && (x.formula || !x.value.isBlank());
            if (!value && !x.style) return;
            num(r); num(c);
            if (x.formula) text(printFormula(x.formula, {}, true));
            else if (value) { num(int(x.value.type())); if (x.value.isNumber()) { const std::string b = Pack().real(x.value.num()).out; text(b); } else text(valueToText(x.value)); if (x.rich) text(*x.rich); }
            if (x.style) { auto& l = looks[x.style]; if (l.empty()) l = styleToJson(style(x.style)); text(l); }
        });
        Sheet::diffLogs(Sheet(), s, [&](int r, const RowLog& l) { num(r); num(l.made); num(l.changed); text(l.by ? *l.by : ""); text(l.changedBy ? *l.changedBy : ""); });
    }
    const auto p = parts(order_, true);
    if (auto st = Storage::open(":memory:", true, nullptr)) { st->save(*p); num(int64_t(st->hash())); }
    return h;
}

int Workbook::newSheetId() {
    while (!spareIds_.empty()) { const int id = spareIds_.front(); spareIds_.erase(spareIds_.begin()); if (!sheets_.count(id)) { nextSheet_ = std::max(nextSheet_, id + 1); return id; } }
    if (!leased_) return nextSheet_++;
    for (;;) if (const int id = nextSheet_ + newId(0) % 5000; !sheets_.count(id)) return id;  // the host's numbers ran out, which takes a lot of sheets at once
}
std::vector<int> Workbook::leaseSheetIds(int count) {
    std::vector<int> o;
    while (int(o.size()) < count) {
        if (!spareIds_.empty()) { o.push_back(spareIds_.back()); spareIds_.pop_back(); }
        else o.push_back(nextSheet_++);
    }
    return o;
}

// ---- the host ----

namespace {
std::string randomName() {
    static std::random_device rd;
    std::string o;
    for (int i = 0; i < 16; ++i) o += "0123456789abcdef"[rd() % 16];
    return o;
}
int shares = 0;
void shareIds(int by) { shares += by; sharedIds = shares > 0; }
void packPerson(Pack& o, const Person& p) { o.num(p.id).str(p.name).byte(p.edits).num(p.color).num(p.sheet).num(p.row).num(p.col); }
Person unpackPerson(Unpack& u) {
    Person p;
    p.id = u.num(0, INT32_MAX); p.name = u.str(); p.edits = u.byte(); p.color = u.num(0, 1000);
    p.sheet = u.num(0, 1000000); p.row = u.num(-1, kMaxRows - 1); p.col = u.num(-1, kMaxCols - 1);
    return p;
}
std::string shortName(const std::string& s) {
    std::string n = trim(s);
    std::erase_if(n, [](unsigned char c) { return c < 32; });
    if (n.size() > 100) { n.resize(100); while (!n.empty() && (n.back() & 0xC0) == 0x80) n.pop_back(); if (!n.empty() && (n.back() & 0x80)) n.pop_back(); }
    return n.empty() ? "Someone" : n;
}
constexpr int kProtocol = 3, kSheetIds = 20;
}  // namespace

ShareHost::ShareHost(Workbook& wb) : wb_(wb), session_(randomName()) {
    wb_.share();
    shareIds(1);
    wb_.onChange = [this](const Workbook::ChangePtr& c) { if (const std::string m = wb_.encode(*c); !m.empty()) accept(m, {}, 0, 0); };
}
ShareHost::~ShareHost() {
    wb_.onChange = nullptr;
    for (auto& [id, g] : guests_) wb_.returnSheetIds(g.ids);
    shareIds(-1);
}
void ShareHost::toAll(const std::string& message, int but) { for (auto& [id, g] : guests_) if (g.in && id != but) send(id, message); }
void ShareHost::accept(const std::string& change, const std::string& token, int64_t seq, int from) {
    ++version_;
    Pack o;
    o.byte('C').num(int64_t(version_)).str(change);
    past_.push_back({version_, token, seq, o.out});
    pastBytes_ += o.out.size();
    while (past_.size() > 1 && (past_.size() > 2000 || pastBytes_ > (size_t(32) << 20))) { pastBytes_ -= past_.front().message.size(); past_.pop_front(); }
    toAll(o.out, from ? from : -1);
}
void ShareHost::join(int person, bool edits) { guests_[person].who = {person, {}, edits}; }
void ShareHost::leave(int person) {
    const auto i = guests_.find(person);
    if (i == guests_.end()) return;
    wb_.returnSheetIds(i->second.ids);
    const bool in = i->second.in;
    guests_.erase(i);
    if (in) tellPeople();
}
std::vector<Person> ShareHost::everyone() const { std::vector<Person> o; for (auto& [id, g] : guests_) if (g.in) o.push_back(g.who); return o; }
void ShareHost::tellPeople() {
    Pack o;
    auto all = everyone();
    all.insert(all.begin(), me_);
    o.byte('P').num(int64_t(all.size()));
    for (auto& p : all) packPerson(o, p);
    toAll(o.out);
    if (people) people();
}
void ShareHost::setPlace(int sheet, int row, int col) {
    if (me_.sheet == sheet && me_.row == row && me_.col == col) return;
    me_.sheet = sheet; me_.row = row; me_.col = col;
    Pack o;
    o.byte('L');
    packPerson(o, me_);
    toAll(o.out);
}
void ShareHost::sendView(int sheet) { if (const std::string v = wb_.encodeView(sheet); !v.empty()) toAll(Pack().byte('V').str(v).out); }
void ShareHost::tick() {
    if (checked_ == version_ || everyone().empty()) return;
    checked_ = version_;
    size_t cells = 0;
    for (int id : wb_.order()) { const Range g = wb_.sheet(id)->used(); cells += size_t(g.r1 + 1) * size_t(g.c1 + 1); }
    if (cells > 300000) return;  // it would hold up the window
    toAll(Pack().byte('D').num(int64_t(version_)).num(int64_t(wb_.digest())).out);
}
void ShareHost::receive(int person, const std::string& message) {
    const auto i = guests_.find(person);
    if (i == guests_.end()) return;
    Guest& g = i->second;
    Unpack u(message);
    const auto no = [&](const char* why) { drop(person, why); };
    switch (u.byte()) {
        case 'H': {
            const int protocol = u.num(0, 1000000);
            g.who.name = shortName(u.str());
            g.token = u.str();
            const std::string session = u.str();
            const uint64_t version = uint64_t(u.num());
            if (!u.ok || g.in) return no("The message isn't readable");
            if (protocol != kProtocol) return no("This computer and the one that shares the workbook have different versions of Cells. Update both.");
            std::set<int> colors;
            for (auto& p : everyone()) colors.insert(p.color);
            g.who.color = 1;
            while (colors.count(g.who.color)) ++g.who.color;
            g.ids = wb_.leaseSheetIds(kSheetIds);
            Pack o;
            const bool rest = session == session_ && version <= version_ && (version == version_ || (!past_.empty() && past_.front().version <= version + 1));
            std::string file, why;
            if (!rest) { file = wb_.snapshot(&why); if (file.empty()) return no("The workbook couldn't be read on the computer that shares it"); }
            o.byte('W').num(person).str(session_).num(int64_t(version_)).byte(g.who.edits).num(int64_t(std::time(nullptr))).num(int64_t(g.ids.size()));
            for (int id : g.ids) o.num(id);
            if (rest) {
                o.byte(0);
                send(person, o.out);
                for (auto& p : past_) if (p.version > version) send(person, p.token == g.token && !p.token.empty() ? Pack().byte('O').num(int64_t(p.version)).num(0).out : p.message);
            } else send(person, o.byte(1).str(squeeze(file)).out);
            g.in = true;
            tellPeople();
            return;
        }
        case 'C': {
            const uint64_t base = uint64_t(u.num());
            const int64_t seq = u.num();
            const std::string change = u.str();
            if (!u.done() || !g.in) return no("The message isn't readable");
            if (!g.who.edits) return no("This invite is only for looking");
            if (base != version_) { send(person, Pack().byte('S').num(int64_t(version_)).out); return; }
            const std::set<int> had(wb_.order().begin(), wb_.order().end());
            const auto how = wb_.take(change);
            if (how == Workbook::Take::Bad) return no("A change from this computer couldn't be used");
            accept(change, g.token, seq, person);
            std::vector<int> more;
            for (int id : wb_.order()) if (!had.count(id) && std::erase(g.ids, id)) more.push_back(0);
            if (!more.empty()) { more = wb_.leaseSheetIds(int(more.size())); g.ids.insert(g.ids.end(), more.begin(), more.end()); }
            Pack o;
            o.byte('O').num(int64_t(version_)).num(int64_t(more.size()));
            for (int id : more) o.num(id);
            send(person, o.out);
            if (changed) changed(how == Workbook::Take::Functions);
            return;
        }
        case 'L': {
            g.who.sheet = u.num(0, 1000000); g.who.row = u.num(-1, kMaxRows - 1); g.who.col = u.num(-1, kMaxCols - 1);
            if (!u.done() || !g.in) return no("The message isn't readable");
            Pack o;
            o.byte('L');
            packPerson(o, g.who);
            toAll(o.out, person);
            if (people) people();
            return;
        }
        case 'V': {
            const std::string v = u.str();
            if (!u.done() || !g.in || !g.who.edits) return no("The message isn't readable");
            if (wb_.takeView(v)) { toAll(message, person); if (changed) changed(false); }
            return;
        }
        default: no("The message isn't readable");
    }
}

// ---- somebody who joined ----

ShareGuest::ShareGuest() : token_(randomName()) { shareIds(1); }
ShareGuest::~ShareGuest() { if (wb_) wb_->onChange = nullptr; shareIds(-1); }
void ShareGuest::connected() {
    flying_ = false;
    // With nothing to go on, or changes that the host may not know, it sends what was missed or everything
    send(Pack().byte('H').num(kProtocol).str(name_).str(token_).str(wb_ ? session_ : "").num(int64_t(version_)).out);
}
void ShareGuest::disconnected() { ready_ = false; flying_ = false; people_.clear(); if (people) people(); }
void ShareGuest::made(const Workbook::ChangePtr& c) {
    if (busy_) return;
    pending_.push_back(c);
    push();
}
void ShareGuest::push() {
    while (ready_ && !flying_ && !pending_.empty()) {
        const std::string m = wb_->encode(*pending_.front());
        if (m.empty()) { agreed_ = Workbook::after(*agreed_, *pending_.front()); pending_.pop_front(); continue; }  // only filters or groups
        if (!edits_) return;
        flying_ = true;
        send(Pack().byte('C').num(int64_t(version_)).num(++seq_).str(m).out);
    }
}
void ShareGuest::acked() {
    flying_ = false;
    if (pending_.empty()) return;
    agreed_ = Workbook::after(*agreed_, *pending_.front());
    pending_.pop_front();
}
void ShareGuest::take(const std::string& change) {
    busy_ = true;
    int gone = 0;
    std::string why;
    if (!pending_.empty()) wb_->setState(*agreed_);
    const auto how = wb_->take(change, &why);
    if (how == Workbook::Take::Bad) {
        busy_ = false;
        session_.clear();
        pending_.clear();
        ready_ = flying_ = false;
        problem("This copy no longer matched the shared workbook, so Cells is fetching it again.", false);
        return;
    }
    agreed_ = wb_->state();
    std::deque<Workbook::ChangePtr> again;
    for (auto& c : pending_) if (auto n = wb_->replay(*c, &gone)) again.push_back(std::move(n));
    pending_ = std::move(again);
    busy_ = false;
    if (changed) changed(how == Workbook::Take::Functions);
    if (gone && lost) lost(gone);
}
void ShareGuest::receive(const std::string& message) {
    Unpack u(message);
    const auto bad = [&] { problem("The computer that shares the workbook sent something that isn't readable.", true); };
    switch (u.byte()) {
        case 'W': {
            id_ = u.num(1, INT32_MAX);
            const std::string session = u.str();
            const uint64_t version = uint64_t(u.num());
            edits_ = u.byte();
            offset_ = u.num() - int64_t(std::time(nullptr));
            if (std::abs(offset_) < 5) offset_ = 0;
            std::vector<int> ids;
            for (size_t n = u.count(1000); n-- > 0 && u.ok;) ids.push_back(u.num(1, 1000000));
            const bool whole = u.byte();
            const std::string z = whole ? u.str() : std::string();
            if (!u.done()) return bad();
            if (whole) {
                std::string file;
                if (!unsqueeze(z, file, kMaxWorkbookBytes)) return bad();
                if (wb_) wb_->onChange = nullptr;
                pending_.clear();
                wb_ = open(file);
                if (!wb_) return;
                wb_->share();
                wb_->onChange = [this](const Workbook::ChangePtr& c) { made(c); };
                agreed_ = wb_->state();
                version_ = version;
            }
            session_ = session;
            wb_->useSheetIds(ids);
            wb_->clockOffset = offset_;
            ready_ = true;
            if (version_ == version) push();
            if (people) people();
            if (sheet_) send(Pack().byte('L').num(sheet_).num(row_).num(col_).out);
            return;
        }
        case 'C': {
            const uint64_t v = uint64_t(u.num());
            const std::string change = u.str();
            if (!u.done() || !wb_) return bad();
            if (v != version_ + 1) return;  // left over from before a break
            version_ = v;
            take(change);
            push();  // after a break, what was made before it
            return;
        }
        case 'O': {
            const uint64_t v = uint64_t(u.num());
            std::vector<int> ids;
            for (size_t n = u.count(1000); n-- > 0 && u.ok;) ids.push_back(u.num(1, 1000000));
            if (!u.done() || !wb_ || v != version_ + 1) return bad();
            version_ = v;
            acked();
            wb_->useSheetIds(ids);
            push();
            if (people) people();
            return;
        }
        case 'S': flying_ = false; push(); return;
        case 'P': {
            std::vector<Person> all;
            for (size_t n = u.count(10000); n-- > 0 && u.ok;) { Person p = unpackPerson(u); if (p.id != id_) all.push_back(std::move(p)); }
            if (!u.done()) return bad();
            people_ = std::move(all);
            if (people) people();
            return;
        }
        case 'L': {
            const Person p = unpackPerson(u);
            if (!u.done()) return bad();
            for (auto& x : people_) if (x.id == p.id) x = p;
            if (people) people();
            return;
        }
        case 'V': {
            const std::string v = u.str();
            if (!u.done() || !wb_) return bad();
            if (wb_->takeView(v)) { if (pending_.empty()) agreed_ = wb_->state(); if (changed) changed(false); }
            return;
        }
        case 'D': {
            const uint64_t v = uint64_t(u.num());
            const uint64_t h = uint64_t(u.num());
            if (!u.done() || !wb_) return bad();
            if (v != version_ || !pending_.empty() || wb_->digest() == h) return;
            session_.clear();  // that should never happen; the host's copy counts
            ready_ = false;
            problem("This copy no longer matched the shared workbook, so Cells is fetching it again.", false);
            return;
        }
        case 'X': problem(u.str(), true); return;
        default: bad();
    }
}
void ShareGuest::setPlace(int sheet, int row, int col) {
    if (sheet_ == sheet && row_ == row && col_ == col) return;
    sheet_ = sheet; row_ = row; col_ = col;
    if (ready_) send(Pack().byte('L').num(sheet).num(row).num(col).out);
}
void ShareGuest::sendView(int sheet) { if (ready_ && edits_) if (const std::string v = wb_->encodeView(sheet); !v.empty()) send(Pack().byte('V').str(v).out); }

}  // namespace cells
