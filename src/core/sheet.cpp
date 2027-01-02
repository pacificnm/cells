#include "sheet.h"

#include <algorithm>
#include <atomic>

#include "json.h"

namespace cells {

static const Cell kEmpty;

const AxisPtr& Sheet::firstAxis() { static const AxisPtr a = std::make_shared<Axis>(); return a; }
int64_t Axis::idAt(int pos) const {
    int64_t at = 0;
    for (auto& r : runs) { if (pos < at + r.count) return r.id + (pos - at); at += r.count; }
    return -1;
}
// Makes a run start at `at`, and gives its place
void Axis::split(int at, size_t& i) {
    int64_t p = 0;
    for (i = 0; i < runs.size() && p + runs[i].count <= at; ++i) p += runs[i].count;
    if (i == runs.size() || p == at) return;
    const int64_t n = at - p;
    runs.insert(runs.begin() + i + 1, {runs[i].id + n, runs[i].count - n});
    runs[i++].count = n;
}
void Axis::join() {
    size_t n = 0;
    for (size_t i = 0; i < runs.size(); ++i) {
        if (n && runs[n - 1].id + runs[n - 1].count == runs[i].id) runs[n - 1].count += runs[i].count;
        else if (runs[i].count) runs[n++] = runs[i];
    }
    runs.resize(n);
}
std::vector<Axis::Run> Axis::cut(int at, int count) const {
    Axis a = *this;
    size_t i, j;
    a.split(at, i);
    a.split(at + count, j);
    a.split(at, i);
    return {a.runs.begin() + i, a.runs.begin() + j};
}
void Axis::insert(int at, const std::vector<Run>& add) {
    size_t i;
    split(at, i);
    runs.insert(runs.begin() + i, add.begin(), add.end());
    join();
}
void Axis::erase(int at, int count) {
    size_t i, j;
    split(at, i);
    split(at + count, j);
    runs.erase(runs.begin() + i, runs.begin() + j);
    join();
}
void Axis::move(int from, int count, int to) {
    const auto moved = cut(from, count);
    erase(from, count);
    insert(to, moved);
}
void Axis::reorder(int at, const std::vector<int>& from) {
    if (from.empty()) return;
    const int count = int(from.size());
    std::vector<int64_t> ids;
    for (auto& r : cut(at, count)) for (int64_t k = 0; k < r.count; ++k) ids.push_back(r.id + k);
    std::vector<Run> now;
    for (int f : from) {
        const int64_t id = ids[f - at];
        if (!now.empty() && now.back().id + now.back().count == id) ++now.back().count; else now.push_back({id, 1});
    }
    erase(at, count);
    insert(at, now);
}
std::vector<Axis::Run> Axis::fresh(int count) {
    static std::atomic<int64_t> next{int64_t(1) << 41};
    return {{next.fetch_add(count + 1), count}};  // a gap, so that two that come after each other don't become one
}

const Cell& Sheet::at(int r, int c) const {
    if (c < 0 || r < 0 || c >= colCount()) return kEmpty;
    const auto& col = cols_[c];
    const size_t b = r / kBlock;
    return b < col.size() && col[b] ? (*col[b])[r % kBlock] : kEmpty;
}
Cell& Sheet::edit(int r, int c) {
    if (c >= colCount()) cols_.resize(c + 1);
    auto& col = cols_[c];
    const size_t b = r / kBlock;
    if (b >= col.size()) col.resize(b + 1);
    if (!col[b]) col[b] = std::make_shared<Block>();
    else if (col[b].use_count() > 1) col[b] = std::make_shared<Block>(*col[b]);
    return (*col[b])[r % kBlock];
}
void Sheet::set(int r, int c, Cell v) {
    if (v.empty() && at(r, c).empty()) return;
    edit(r, c) = std::move(v);
}
int Sheet::rowBound() const {
    size_t n = 0;
    for (auto& c : cols_) n = std::max(n, c.size());
    return int(n) * kBlock;
}
Range Sheet::used() const {
    Range g{kMaxRows, kMaxCols, -1, -1};
    each({0, 0, kMaxRows - 1, kMaxCols - 1}, [&](int r, int c, const Cell& x) {
        if (x.value.isBlank() && !x.formula) return;
        g.r0 = std::min(g.r0, r); g.c0 = std::min(g.c0, c);
        g.r1 = std::max(g.r1, r); g.c1 = std::max(g.c1, c);
    });
    return g;
}
const ColumnType* Sheet::typeAt(int r, int c) const {
    if (colType.empty()) return nullptr;
    const auto i = colType.find(c);
    return i != colType.end() && r >= nameRows && i->second.kind != Kind::Any ? &i->second : nullptr;
}
const ColumnType* Sheet::rulesAt(int r, int c) const {
    if (colType.empty()) return nullptr;
    const auto i = colType.find(c);
    return i != colType.end() && r >= nameRows && !i->second.rules.empty() ? &i->second : nullptr;
}
bool Sheet::rowUsed(int r) const {
    for (int c = 0, n = colCount(); c < n; ++c) if (const Cell& x = at(r, c); !x.value.isBlank() || x.formula) return true;
    return false;
}
bool Sheet::rowHeld(int r) const {
    for (int c = 0, n = colCount(); c < n; ++c) if (const Cell& x = at(r, c); ((!x.value.isBlank() && !x.spilled) || x.formula) && !filledCol(c)) return true;
    return false;
}
static const RowLog kNoLog;
const RowLog& Sheet::logAt(int r) const {
    const size_t b = r / kBlock;
    return r >= 0 && b < logs_.size() && logs_[b] ? (*logs_[b])[r % kBlock] : kNoLog;
}
void Sheet::setLog(int r, RowLog l) {
    if (logAt(r) == l) return;
    const size_t b = r / kBlock;
    if (b >= logs_.size()) logs_.resize(b + 1);
    if (!logs_[b]) logs_[b] = std::make_shared<Logs>();
    else if (logs_[b].use_count() > 1) logs_[b] = std::make_shared<Logs>(*logs_[b]);
    (*logs_[b])[r % kBlock] = std::move(l);
}
void Sheet::diffLogs(const Sheet& a, const Sheet& b, const std::function<void(int, const RowLog&)>& fn) {
    for (size_t k = 0; k < std::max(a.logs_.size(), b.logs_.size()); ++k) {
        const Logs *x = k < a.logs_.size() ? a.logs_[k].get() : nullptr, *y = k < b.logs_.size() ? b.logs_[k].get() : nullptr;
        if (x != y) for (int i = 0; i < kBlock; ++i) if (const RowLog &p = x ? (*x)[i] : kNoLog, &q = y ? (*y)[i] : kNoLog; !(p == q)) fn(int(k) * kBlock + i, q);
    }
}
int Sheet::styleAt(int r, int c) const {
    if (int s = at(r, c).style) return s;
    if (auto i = rowStyle.find(r); i != rowStyle.end()) return i->second;
    if (auto i = colStyle.find(c); i != colStyle.end()) return i->second;
    return 0;
}
void Sheet::diff(const Sheet& a, const Sheet& b, const std::function<void(int, int, const Cell&, const Cell&)>& fn) {
    const int n = std::max(a.colCount(), b.colCount());
    for (int c = 0; c < n; ++c) {
        const size_t na = c < a.colCount() ? a.cols_[c].size() : 0, nb = c < b.colCount() ? b.cols_[c].size() : 0;
        for (size_t k = 0; k < std::max(na, nb); ++k) {
            const Block* x = k < na ? a.cols_[c][k].get() : nullptr;
            const Block* y = k < nb ? b.cols_[c][k].get() : nullptr;
            if (x == y) continue;
            for (int i = 0; i < kBlock; ++i) {
                const Cell &p = x ? (*x)[i] : kEmpty, &q = y ? (*y)[i] : kEmpty;
                if (!(p == q)) fn(int(k) * kBlock + i, c, p, q);
            }
        }
    }
}
bool Sheet::newLocks(const Sheet& before) const {
    std::map<std::string, int> n;
    for (auto& [c, t] : colType) if (t.kind == Kind::Encrypted) ++n[t.format];
    if (n.empty()) return false;
    for (auto& [c, t] : before.colType) if (t.kind == Kind::Encrypted) --n[t.format];
    return std::any_of(n.begin(), n.end(), [](auto& x) { return x.second > 0; });
}
bool Sheet::sameLayout(const Sheet& o) const {
    return rowSize == o.rowSize && colSize == o.colSize && rowStyle == o.rowStyle && colStyle == o.colStyle && colTitle == o.colTitle && colAbout == o.colAbout && colType == o.colType && primary == o.primary &&
           freezeRows == o.freezeRows && freezeCols == o.freezeCols && nameRows == o.nameRows && view == o.view && forms == o.forms && sync == o.sync;
}
template <class V> static void shiftMap(std::map<int, V>& m, int at, int count, int limit) {
    std::map<int, V> n;
    for (auto& [k, v] : m) {
        if (k < at) n[k] = v;
        else if (count < 0 && k < at - count) continue;
        else if (k + count < limit) n[k + count] = v;
    }
    m = std::move(n);
}
void Sheet::shift(bool rows, int at, int count, const std::vector<Axis::Run>* ids) {
    {
        AxisPtr& axis = rows ? rowIds : colIds;
        auto a = std::make_shared<Axis>(*axis);
        if (count < 0) a->erase(at, -count); else a->insert(at, ids ? *ids : Axis::fresh(count));
        axis = std::move(a);
    }
    if (rows) {
        shiftMap(rowSize, at, count, kMaxRows);
        shiftMap(rowStyle, at, count, kMaxRows);
        if (at < logBound()) {
            const Sheet old = *this;
            for (int r = at; r < old.logBound(); ++r) setLog(r, {});
            for (int r = count < 0 ? at - count : at; r < old.logBound() && r + count < kMaxRows; ++r) if (!old.logAt(r).empty()) setLog(r + count, old.logAt(r));
        }
        if (at < nameRows) nameRows = count > 0 ? std::min(nameRows + count, 100) : std::max(at, nameRows + count);
        for (auto& col : cols_) {
            const size_t first = at / kBlock;
            if (first >= col.size()) continue;
            std::vector<std::shared_ptr<Block>> old(col.begin() + first, col.end());
            col.resize(first);
            auto put = [&](int r, const Cell& x) {
                if (x.empty() || r >= kMaxRows) return;
                const size_t b = r / kBlock;
                if (b >= col.size()) col.resize(b + 1);
                if (!col[b]) col[b] = std::make_shared<Block>();
                (*col[b])[r % kBlock] = x;
            };
            for (size_t b = 0; b < old.size(); ++b) {
                if (!old[b]) continue;
                for (int i = 0; i < kBlock; ++i) {
                    const int r = int(first + b) * kBlock + i;
                    if (r < at) put(r, (*old[b])[i]);
                    else if (count > 0 || r >= at - count) put(r + count, (*old[b])[i]);
                }
            }
        }
    } else {
        if (count > 0 && at <= primary) {  // an empty first column stays the primary one
            bool used = primary > 0 || colTitle.count(0) || colAbout.count(0) || colType.count(0);
            if (!used) each({0, 0, kMaxRows - 1, 0}, [&](int, int, const Cell& x) { used = used || !x.value.isBlank() || x.formula; });
            if (used) primary = std::min(primary + count, kMaxCols - 1);
        } else if (count < 0 && at <= primary) primary = primary < at - count ? 0 : primary + count;
        shiftMap(colSize, at, count, kMaxCols);
        shiftMap(colStyle, at, count, kMaxCols);
        shiftMap(colTitle, at, count, kMaxCols);
        shiftMap(colAbout, at, count, kMaxCols);
        shiftMap(colType, at, count, kMaxCols);
        const auto to = [&](int c) { return c < at ? c : count < 0 && c < at - count ? -1 : c + count < kMaxCols ? c + count : -1; };
        for (auto& [c, t] : colType) if (t.kind == Kind::Lookup && t.via >= 0) t.via = to(t.via);
        view.remap(to);
        sync.remap(to);
        remapForms(forms, to);
        if (at >= colCount()) return;
        if (count > 0) {
            cols_.insert(cols_.begin() + at, count, {});
            if (colCount() > kMaxCols) cols_.resize(kMaxCols);
        } else cols_.erase(cols_.begin() + at, cols_.begin() + std::min(colCount(), at - count));
    }
}
void Sheet::dropRows(const std::vector<std::pair<int, int>>& blocks) {
    if (blocks.empty()) return;
    auto a = std::make_shared<Axis>(*rowIds);
    for (auto b = blocks.rbegin(); b != blocks.rend(); ++b) {
        a->erase(b->first, b->second);
        shiftMap(rowSize, b->first, -b->second, kMaxRows);
        shiftMap(rowStyle, b->first, -b->second, kMaxRows);
        if (b->first < nameRows) nameRows = std::max(b->first, nameRows - b->second);
    }
    rowIds = std::move(a);
    const Sheet old = *this;
    const int first = blocks[0].first;
    // Calls fn(from, to) for the rows that stay, up to `end`
    auto stay = [&](int end, auto fn) {
        int to = first;
        size_t k = 0;
        for (int r = first; r < end; ++r) {
            if (k < blocks.size() && r == blocks[k].first) { r += blocks[k++].second - 1; continue; }
            fn(r, to++);
        }
    };
    logs_.resize(std::min<size_t>(logs_.size(), first / kBlock));
    for (int r = first / kBlock * kBlock; r < first && r < old.logBound(); ++r) if (!old.logAt(r).empty()) setLog(r, old.logAt(r));
    stay(old.logBound(), [&](int r, int to) { if (!old.logAt(r).empty()) setLog(to, old.logAt(r)); });
    for (size_t c = 0; c < cols_.size(); ++c) {
        auto& col = cols_[c];
        const auto& was = old.cols_[c];
        if (size_t(first / kBlock) >= col.size()) continue;
        col.resize(first / kBlock);
        auto put = [&](int r, int to) {
            const auto& b = was[r / kBlock];
            if (!b || (*b)[r % kBlock].empty()) return;
            const size_t n = to / kBlock;
            if (n >= col.size()) col.resize(n + 1);
            if (!col[n]) col[n] = std::make_shared<Block>();
            (*col[n])[to % kBlock] = (*b)[r % kBlock];
        };
        for (int r = first / kBlock * kBlock; r < first; ++r) put(r, r);
        stay(int(was.size()) * kBlock, put);
    }
}
void Sheet::moveCols(int from, int count, int to) {
    const auto at = [=](int c) { return movedCol(c, from, count, to); };
    const int end = std::max(from, to) + count;
    { auto a = std::make_shared<Axis>(*colIds); a->move(from, count, to); colIds = std::move(a); }
    if (primary > 0 || colTitle.count(0) || colAbout.count(0) || colType.count(0) || [&] {  // an empty first column stays the primary one
            bool used = false;
            each({0, 0, kMaxRows - 1, 0}, [&](int, int, const Cell& x) { used = used || !x.value.isBlank() || x.formula; });
            return used;
        }()) primary = at(primary);
    auto keys = [&](auto& m) { std::decay_t<decltype(m)> n; for (auto& [c, v] : m) n.emplace(at(c), std::move(v)); m = std::move(n); };
    keys(colSize); keys(colStyle); keys(colTitle); keys(colAbout); keys(colType);
    for (auto& [c, t] : colType) if (t.kind == Kind::Lookup && t.via >= 0) t.via = at(t.via);
    view.remap(at);
    sync.remap(at);
    remapForms(forms, at);
    if (std::min(from, to) >= colCount()) return;
    if (colCount() < end) cols_.resize(end);
    const auto b = cols_.begin();
    if (to > from) std::rotate(b + from, b + from + count, b + end); else std::rotate(b + to, b + from, b + end);
    while (!cols_.empty() && cols_.back().empty()) cols_.pop_back();
}

// "kind,color" for the top, right, bottom, left and diagonal lines, then 1 for a diagonal down plus 2 for one up
std::string bordersToText(const Borders& b) {
    std::string o;
    auto add = [&](const Line& l) { o += std::to_string(int(l.kind)) + "," + std::to_string(l ? l.color : -1) + ";"; };
    for (auto& l : b.side) add(l);
    add(b.crossed() ? b.diagonal : Line{});
    return o + std::to_string(b.crossed() ? b.down + 2 * b.up : 0);
}
bool bordersFromText(const std::string& s, Borders& b) {
    Borders n;
    const char* p = s.c_str();
    char* e = nullptr;
    for (int i = 0; i < 5; ++i) {
        const long k = std::strtol(p, &e, 10);
        if (e == p || *e != ',' || k < 0 || k >= kLineKinds) return false;
        p = e + 1;
        const long c = std::strtol(p, &e, 10);
        if (e == p || *e != ';' || c < -1 || c > 0xFFFFFF) return false;
        p = e + 1;
        (i < 4 ? n.side[i] : n.diagonal) = {LineKind(k), int(c)};
    }
    const long d = std::strtol(p, &e, 10);
    if (e == p || *e || d < 0 || d > 3) return false;
    n.down = d & 1; n.up = d & 2;
    b = n;
    return true;
}
std::string styleToJson(const Style& s) {
    std::string o = "{";
    auto add = [&](const char* k, const std::string& v) { if (o.size() > 1) o += ','; o += jsonString(k) + ":" + v; };
    if (!s.font.empty()) add("font", jsonString(s.font));
    if (s.size) add("size", std::to_string(s.size));
    if (s.bold) add("bold", "true");
    if (s.italic) add("italic", "true");
    if (s.underline) add("underline", "true");
    if (s.strike) add("strike", "true");
    if (s.wrap) add("wrap", "true");
    if (s.color >= 0) add("color", std::to_string(s.color));
    if (s.fill >= 0) add("fill", std::to_string(s.fill));
    if (s.borders.any()) {
        // Plain lines are kept the way versions before 0.9 did, which also show other lines as plain ones
        const int m = s.borders.mask();
        if (m) add("borders", std::to_string(m));
        bool plain = !s.borders.crossed();
        for (auto& l : s.borders.side) plain = plain && (!l || l == Line{LineKind::Thin});
        if (!plain) add("lines", jsonString(bordersToText(s.borders)));
    }
    if (s.align) add("align", std::to_string(s.align));
    if (s.valign) add("valign", std::to_string(s.valign));
    if (!s.format.empty()) add("format", jsonString(s.format));
    if (s.plain) add("plain", "true");
    return o + "}";
}
Style styleFromJson(const std::string& json) {
    Style s;
    auto m = parseFlatJson(json);
    auto num = [&](const char* k, int def, int lo, int hi) {
        auto i = m.find(k);
        if (i == m.end()) return def;
        const double v = std::strtod(i->second.c_str(), nullptr);
        return v >= lo && v <= hi ? int(v) : def;
    };
    auto flag = [&](const char* k) { auto i = m.find(k); return i != m.end() && i->second == "true"; };
    s.font = m["font"]; s.format = m["format"];
    if (s.format.size() > 255) s.format.clear();
    s.size = num("size", 0, 1, 400);
    s.bold = flag("bold"); s.italic = flag("italic"); s.underline = flag("underline"); s.strike = flag("strike"); s.wrap = flag("wrap"); s.plain = flag("plain");
    s.color = num("color", -1, 0, 0xFFFFFF); s.fill = num("fill", -1, 0, 0xFFFFFF);
    if (!bordersFromText(m["lines"], s.borders)) for (int i = 0, b = num("borders", 0, 0, 15); i < 4; ++i) if (b >> i & 1) s.borders.side[i] = {LineKind::Thin};
    s.align = num("align", 0, 0, 3); s.valign = num("valign", 0, 0, 2);
    return s;
}

}  // namespace cells
