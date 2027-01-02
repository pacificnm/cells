#include "workbook.h"

#include "arrange.h"

#include <algorithm>
#include <ctime>
#include <filesystem>
#include <set>

#include "eval.h"
#include "format.h"
#include "storage.h"

namespace cells {

using K = Expr::Kind;

Workbook::Workbook() : engine_(std::make_unique<ScriptEngine>()) { styles_.emplace_back(); styleIds_["{}"] = 0; }
Workbook::~Workbook() = default;

// ---- columns that Cells fills in ----

static constexpr struct { Kind kind; const char* title; int width; } kRowColumns[] = {{Kind::Created, "Created", 160}, {Kind::CreatedBy, "Created By", 130}, {Kind::Modified, "Last Modified", 160}, {Kind::ModifiedBy, "Modified By", 130}};
static bool putRowColumns(const Workbook& wb, Sheet& s) {
    std::set<Kind> have;
    for (auto& [c, t] : s.colType) have.insert(t.kind);
    int at = std::max(4, s.used().c1 + 1);
    auto past = [&](const auto& m) { if (!m.empty()) at = std::max(at, m.rbegin()->first + 1); };
    past(s.colTitle); past(s.colAbout); past(s.colType);
    // They don't go where a formula adds something up
    bool across = false;
    for (int id : wb.order()) wb.sheet(id)->each({0, 0, kMaxRows - 1, kMaxCols - 1}, [&](int, int, const Cell& x) {
        if (x.formula) visit(x.formula, [&](const Expr& e) {
            if ((e.kind != K::Range && e.kind != K::Ref) || (e.sheet ? e.sheet : id) != s.id) return;
            if (e.range().c1 == kMaxCols - 1) across = true; else at = std::max(at, e.range().c1 + 1);
        });
    });
    if (across || at + 4 > kMaxCols) return false;
    for (auto& x : kRowColumns) if (!have.count(x.kind)) {
        ColumnType t;
        t.kind = x.kind;
        t.tidy();
        s.colType[at] = t;
        s.colTitle[at] = x.title;
        s.colSize[at++] = x.width;
    }
    return true;
}
int Workbook::rowColumnsAt(int id) const {
    const Sheet* s = sheet(id);
    if (!s || s->colType.empty() || !s->colType.rbegin()->second.stamped()) return -1;
    const int last = s->colType.rbegin()->first;
    if ((!s->colTitle.empty() && s->colTitle.rbegin()->first > last) || (!s->colAbout.empty() && s->colAbout.rbegin()->first > last)) return -1;
    bool after = false;
    if (s->colCount() > last + 1) s->each({0, last + 1, kMaxRows - 1, kMaxCols - 1}, [&](int, int, const Cell& x) { after = after || !x.value.isBlank() || x.formula; });
    if (after) return -1;
    int at = last;
    while (at > 0 && s->filledCol(at - 1) && !s->lookupCol(at - 1)) --at;
    return at;
}
void Workbook::makeRoom(int id, int col) {
    const int at = rowColumnsAt(id);
    if (at >= 0 && col >= at && sheet(id)->colType.rbegin()->first + col - at + 1 < kMaxCols) insertLines(id, false, at, col - at + 1);
}
int Workbook::openColumn(int id, int col) {
    const int at = rowColumnsAt(id), last = at < 0 ? 0 : sheet(id)->colType.rbegin()->first;
    if (at < 0 || col <= last || col >= kMaxCols) return col;
    insertLines(id, false, at, col - last);
    return at + col - last - 1;
}
void Workbook::addRowColumns(int id) {
    begin();
    if (Sheet* s = touch(id)) putRowColumns(*this, *s);
    commit();
}
Workbook::Quiet::Quiet(Workbook& w) : w(w) { w.noteRows(); }
Workbook::Quiet::~Quiet() { if (!w.replaying_) for (auto& [id, snap] : w.step_.sheets) if (const Sheet* now = w.sheet(id)) snap.base = std::make_shared<Sheet>(*now); }
void Workbook::noteRows() {
    if (replaying_) return;
    static const Sheet none;
    int64_t t = 0;
    for (auto& [id, snap] : step_.sheets) {
        const auto i = sheets_.find(id);
        if (i == sheets_.end()) continue;
        Sheet& now = *i->second;
        const Sheet& was = snap.base ? *snap.base : snap.before ? *snap.before : none;
        std::vector<bool> hit;
        int lastCol = -1;
        bool skip = false;
        Sheet::diff(was, now, [&](int r, int c, const Cell& a, const Cell& b) {
            if (c != lastCol) { lastCol = c; skip = was.filledCol(c) || now.filledCol(c); }
            if (skip || r < now.nameRows || (size_t(r) < hit.size() && hit[r])) return;
            static const Value blank;
            const Value &x = a.spilled ? blank : a.value, &y = b.spilled ? blank : b.value;
            if (a.formula == b.formula && (a.formula || (x == y && (a.rich == b.rich || (a.rich && b.rich && *a.rich == *b.rich))))) return;
            if (size_t(r) >= hit.size()) hit.resize(std::max<size_t>(r + 1, hit.size() * 2));
            hit[r] = true;
        });
        for (size_t r = 0; r < hit.size(); ++r) if (hit[r]) {
            if (!t) { t = (clock ? clock() : int64_t(std::time(nullptr))) + clockOffset; const std::string& who = signer ? *signer : person; if (who.empty()) person_ = nullptr; else if (!person_ || *person_ != who) person_ = std::make_shared<const std::string>(who); }
            RowLog l = now.logAt(int(r));
            if (!now.rowHeld(int(r))) l = {};
            else if (!was.rowHeld(int(r))) l = {t, t, person_, person_};
            else { l.changed = t; l.changedBy = person_; }
            now.setLog(int(r), std::move(l));
        }
        if (!hit.empty()) snap.base = std::make_shared<Sheet>(now);
    }
}
void Workbook::fillRowColumns() {
    for (auto& [id, snap] : step_.sheets) {
        const auto i = sheets_.find(id);
        if (i == sheets_.end()) continue;
        Sheet& s = *i->second;
        std::map<int, Kind> cols, had;
        for (auto& [c, t] : s.colType) if (t.stamped()) cols[c] = t.kind;
        if (cols.empty()) continue;
        if (snap.before) for (auto& [c, t] : snap.before->colType) if (t.stamped()) had[c] = t.kind;
        std::vector<bool> hit(std::max(s.rowBound(), s.logBound()), !snap.before || cols != had);
        if (snap.before && cols == had) {
            Sheet::diffLogs(*snap.before, s, [&](int r, const RowLog&) { if (size_t(r) < hit.size()) hit[r] = true; });
            Sheet::diff(*snap.before, s, [&](int r, int c, const Cell&, const Cell&) { if (size_t(r) < hit.size() && !hit[r]) hit[r] = cols.count(c); });
        }
        for (size_t k = s.nameRows; k < hit.size(); ++k) if (hit[k]) {
            const int r = int(k);
            if (!exact_ && !s.logAt(r).empty() && !s.rowHeld(r)) s.setLog(r, {});  // or else whoever made the change did that
            const RowLog l = s.logAt(r);
            for (auto [c, kind] : cols) {
                const bool made = kind == Kind::Created || kind == Kind::CreatedBy;
                const auto& who = made ? l.by : l.changedBy;
                const int64_t when = made ? l.made : l.changed;
                const Value v = kind == Kind::Created || kind == Kind::Modified ? (when ? Value::number(serialOf(when)) : Value()) : who ? Value::text(*who) : Value();
                if (const Cell& x = s.at(r, c); (x.spilled && v.isBlank()) || (!x.formula && !x.spilled && !x.rich && x.value == v)) continue;
                Cell& x = s.edit(r, c);
                x.value = v; x.formula = nullptr; x.rich = nullptr; x.spilled = false;
            }
        }
    }
}
bool Workbook::holdsRows(const Sheet& s, const Range& g) const {
    bool all = true;
    auto look = [&](int c0, int c1) { if (c0 <= c1) s.each({g.r0, c0, g.r1, c1}, [&](int, int c, const Cell& x) { all = all && ((x.value.isBlank() && !x.formula) || s.filledCol(c)); }); };
    look(0, g.c0 - 1);
    look(g.c1 + 1, kMaxCols - 1);
    return all;
}
// The last column that a copy needs, without what Cells fills in by itself
int Workbook::lastNeeded(const Sheet& from, const Range& g, int id, int at) const {
    if (from.id == id && at == g.c0) return -1;
    int last = -1;
    from.each(g, [&](int, int c, const Cell& x) { if (c - g.c0 + at > last && (!x.value.isBlank() || x.formula) && !from.filledCol(c)) last = c - g.c0 + at; });
    if (g.r0 == 0 && g.r1 == kMaxRows - 1) for (auto& [c, t] : from.colTitle) if (c >= g.c0 && c <= g.c1 && !from.filledCol(c)) last = std::max(last, c - g.c0 + at);
    return last;
}
// A formula that fills several cells isn't stopped by these columns. They go past its answers, as part of the same step
void Workbook::roomForSpills(const std::vector<int>& sheets) {
    for (int id : sheets) {
        const Sheet* s = sheet(id);
        const int at = s && !s->spills.empty() ? rowColumnsAt(id) : -1;
        if (at < 0) continue;
        int last = -1;
        for (auto& [p, sp] : s->spills) if (sp.blocked && p.second < at && p.second + sp.cols > at && p.first + sp.rows <= kMaxRows) {
            bool free = true;  // but for these columns
            s->each({p.first, p.second, p.first + sp.rows - 1, at - 1}, [&](int r, int c, const Cell& x) { free = free && (std::pair(r, c) == p || (x.value.isBlank() && !x.formula)); });
            if (free) last = std::max(last, p.second + sp.cols - 1);
        }
        if (last < 0 || s->colType.rbegin()->first + last - at + 1 >= kMaxCols) continue;
        begin();
        makeRoom(id, last);
        commit();
        joinLast();
    }
}

// ---- files ----

bool Workbook::create(const std::string& path, std::string* error) {
    std::error_code ec;
    if (std::filesystem::exists(toPath(path), ec)) { if (error) *error = "That file already exists."; return false; }
    storage_ = Storage::open(path, true, error);
    if (!storage_) return false;
    path_ = path;
    if (order_.empty()) addSheet("Sheet1");
    undo_.clear();
    save();
    return true;
}
bool Workbook::open(const std::string& path, std::string* error) {
    auto st = Storage::open(path, false, error);
    std::vector<std::pair<CellKey, CellKey>> spilled;
    if (!st || !st->load(*this, spilled, error)) return false;
    storage_ = std::move(st);
    path_ = path;
    rebuildLinks();
    reloadScripts();
    restoreSpills(spilled);
    // Files from before 0.20 get the columns now. They are written with the next change, so looking changes nothing
    if (noLogs_ && rowColumns) for (auto& [id, s] : sheets_) putRowColumns(*this, *s);
    if (!volatile_.empty()) recalcVolatile();
    return true;
}
bool Workbook::saveCopy(const std::string& path, std::string* error) { return storage_ && storage_->copyTo(path, error); }
bool Workbook::saveAs(const std::string& path, std::string* error) {
    save();
    if (!saveCopy(path, error)) return false;
    auto st = Storage::open(path, false, error);
    if (!st) return false;
    st->remember(*this);
    storage_ = std::move(st);
    path_ = path;
    return true;
}
bool Workbook::flush(std::string* error) { return !storage_ || storage_->flush(error); }
std::string Workbook::saveError() const { return storage_ ? storage_->error() : std::string(); }
bool Workbook::saving() const { return storage_ && storage_->busy(); }
void Workbook::save() { if (storage_) storage_->save(*this); }

// ---- sheets ----

const Sheet* Workbook::sheet(int id) const { const auto i = sheets_.find(id); return i == sheets_.end() ? nullptr : i->second.get(); }
int Workbook::sheetByName(const std::string& name) const {
    const std::string n = lower(name);
    for (int id : order_) if (lower(sheets_.at(id)->name) == n) return id;
    return 0;
}
std::string Workbook::sheetName(int id) const { const Sheet* s = sheet(id); return s ? s->name : std::string(); }
std::string Workbook::uniqueName(const std::string& base) const {
    for (int i = 1;; ++i) if (const std::string n = base + std::to_string(i); !sheetByName(n)) return n;
}
const Value& Workbook::valueAt(int s, int r, int c) const {
    static const Value blank;
    const Sheet* sh = sheet(s);
    return sh ? sh->at(r, c).value : blank;
}

// ---- changes ----

void Workbook::begin() {
    if (depth_++) return;
    step_ = {};
    step_.orderBefore = order_;
    step_.scriptsBefore = scripts_;
    step_.facesBefore = faces_;
    step_.reportsBefore = reports_;
    step_.axesBefore = axes();
}
Sheet* Workbook::touch(int id) {
    const auto i = sheets_.find(id);
    if (i == sheets_.end()) return nullptr;
    names_.clear();
    looks_.clear();
    if (!step_.sheets.count(id)) step_.sheets[id].before = std::make_shared<Sheet>(*i->second);
    return i->second.get();
}
// Whether sheets came or went. Only another order changes no links.
bool Workbook::sheetsDiffer(const std::vector<int>& a, const std::vector<int>& b) { return a != b && !std::is_permutation(a.begin(), a.end(), b.begin(), b.end()); }
void Workbook::commit() {
    if (depth_ == 1) { sealPlain(); fitTypes(); clearLookups(); noteRows(); followNames(); fillRowColumns(); }
    if (--depth_) return;
    Step s = std::move(step_);
    step_ = {};
    std::unordered_map<int, std::shared_ptr<const Sheet>> before;
    bool layout = false;
    for (auto& [id, snap] : s.sheets) before[id] = snap.before;
    const bool structure = order_ != s.orderBefore;
    const bool scripts = scripts_ != s.scriptsBefore, faces = !(faces_ == s.facesBefore) || !(reports_ == s.reportsBefore);
    bool renamed = false, cells = false;
    for (auto& [id, snap] : s.sheets) {
        const Sheet* now = sheet(id);
        if (!now || !snap.before) { cells = true; continue; }
        layout = layout || !now->sameLayout(*snap.before);
        renamed = renamed || now->name != snap.before->name;
        if (!cells) Sheet::diff(*snap.before, *now, [&](int, int, const Cell&, const Cell&) { cells = true; });
    }
    if (!structure && !scripts && !faces && !layout && !renamed && !cells) {
        for (auto& [id, snap] : s.sheets) if (const auto i = sheets_.find(id); i != sheets_.end() && snap.before) *i->second = *snap.before;  // such as rows that moved below everything
        return;
    }
    if (scripts) reloadScripts();
    settle(before, sheetsDiffer(s.orderBefore, order_));
    for (auto& [id, snap] : s.sheets) if (const Sheet* now = sheet(id)) snap.after = std::make_shared<Sheet>(*now);
    s.orderAfter = order_;
    s.scriptsAfter = scripts_;
    s.facesAfter = faces_;
    s.reportsAfter = reports_;
    for (auto& [id, snap] : s.sheets) if (!s.focus || sheet(id)) s.focus = id;
    s.axesAfter = axes();
    s.id = ++stepId_;
    if (readOnly && !onlyViews(s)) { apply(s, false); if (refused) refused(); return; }
    undo_.push_back(std::move(s));
    if (undo_.size() > 200) undo_.erase(undo_.begin());
    redo_.clear();
    save();
    if (onChange) tell(undo_.back());
    for (auto& [id, old] : before) if (const Sheet* now = sheet(id); old && now && now->newLocks(*old)) { undo_.clear(); redo_.clear(); break; }  // it has what was readable
    std::vector<int> touched;
    for (auto& [id, old] : before) touched.push_back(id);
    roomForSpills(touched);
}

int Workbook::apply(const Step& s, bool forward) {
    std::unordered_map<int, std::shared_ptr<const Sheet>> before;
    for (auto& [id, snap] : s.sheets) {
        const auto& to = forward ? snap.after : snap.before;
        const auto i = sheets_.find(id);
        before[id] = i == sheets_.end() ? nullptr : i->second;
        if (to) sheets_[id] = std::make_shared<Sheet>(*to);
        else sheets_.erase(id);
    }
    const bool structure = s.orderBefore != s.orderAfter;
    order_ = forward ? s.orderAfter : s.orderBefore;
    if (s.scriptsBefore != s.scriptsAfter) { scripts_ = forward ? s.scriptsAfter : s.scriptsBefore; reloadScripts(); }
    faces_ = forward ? s.facesAfter : s.facesBefore;
    reports_ = forward ? s.reportsAfter : s.reportsBefore;
    settle(before, sheetsDiffer(s.orderBefore, s.orderAfter));
    save();
    return s.focus && sheet(s.focus) ? s.focus : s.sheets.empty() && !structure ? 0 : order_.front();
}
bool Workbook::onlyViews(const Step& s) const {
    if (s.orderBefore != s.orderAfter || s.scriptsBefore != s.scriptsAfter || !(s.facesBefore == s.facesAfter) || !(s.reportsBefore == s.reportsAfter)) return false;
    for (auto& [id, snap] : s.sheets) {
        if (!snap.before || !snap.after) return false;
        Sheet was = *snap.before;
        was.view = snap.after->view;
        bool same = was.sameLayout(*snap.after) && was.name == snap.after->name;
        if (same) Sheet::diff(was, *snap.after, [&](int, int, const Cell&, const Cell&) { same = false; });
        if (!same) return false;
    }
    return true;
}
// Whether the next step to take back may not be
bool Workbook::refuse(std::vector<Step>& from) {
    if (!readOnly || onlyViews(from.back())) return false;
    if (refused) refused();
    return true;
}
int Workbook::undo() {
    if (undo_.empty() || refuse(undo_)) return 0;
    if (shared_) return takeBack(undo_, redo_);
    redo_.push_back(std::move(undo_.back()));
    undo_.pop_back();
    return apply(redo_.back(), false);
}
void Workbook::joinLast() {
    if (undo_.size() < 2) return;
    Step last = std::move(undo_.back());
    undo_.pop_back();
    Step& s = undo_.back();
    for (auto& [id, snap] : last.sheets) {
        const auto i = s.sheets.find(id);
        if (i == s.sheets.end()) s.sheets[id] = snap; else i->second.after = snap.after;
    }
    s.orderAfter = std::move(last.orderAfter);
    s.scriptsAfter = std::move(last.scriptsAfter);
    s.facesAfter = std::move(last.facesAfter);
    s.reportsAfter = std::move(last.reportsAfter);
    s.ops.insert(s.ops.end(), last.ops.begin(), last.ops.end());
    s.axesAfter = std::move(last.axesAfter);
    s.focus = last.focus;
    s.id = last.id;
}
int Workbook::redo() {
    if (redo_.empty() || refuse(redo_)) return 0;
    if (shared_) return takeBack(redo_, undo_);
    undo_.push_back(std::move(redo_.back()));
    redo_.pop_back();
    return apply(undo_.back(), true);
}

// Brings links and values up to date after sheets changed from `before`.
void Workbook::settle(const std::unordered_map<int, std::shared_ptr<const Sheet>>& before, bool structure) {
    static const Sheet none;
    std::vector<CellKey> seeds, gone;
    names_.clear();
    looks_.clear();
    lookups_ = anyLookups();
    lookAll_ = lookAll_ || structure;
    for (auto& [id, old] : before) {
        const Sheet* now = sheet(id);
        lookAll_ = lookAll_ || !old || !now || !old->sameLayout(*now);
        const auto* spills = now && !now->spills.empty() ? &now->spills : nullptr;
        Sheet::diff(old ? *old : none, now ? *now : none, [&, id = id](int r, int c, const Cell& a, const Cell& b) {
            if (lookups_ && (a.style != b.style || !(a.sameContent(b) && a.value == b.value))) { noteCol(id, c); if (now && now->lookupCol(c)) written_.insert({id, c}); }
            if (a.sameContent(b) && a.value == b.value && a.spilled == b.spilled) return;
            const CellKey k = key(id, r, c);
            if (spills) for (auto& [at, sp] : *spills) {
                if (at == std::pair(r, c)) { if (!b.formula) gone.push_back(k); }
                else if (r >= at.first && c >= at.second && r < at.first + sp.rows && c < at.second + sp.cols) seeds.push_back(key(id, at.first, at.second));
            }
            if (a.formula != b.formula) { if (a.formula) link(k, a.formula, false); if (b.formula) link(k, b.formula, true); }
            seeds.push_back(k);
        });
    }
    for (CellKey k : gone) {  // the formula went, so what it filled goes too
        const Value v = valueAt(keySheet(k), keyRow(k), keyCol(k));
        place(k, v, nullptr, seeds);
    }
    if (structure)  // formulas that point at a sheet that came or went
        for (auto& [id, sh] : sheets_)
            sh->each({0, 0, kMaxRows - 1, kMaxCols - 1}, [&, id = id](int r, int c, const Cell& x) {
                if (!x.formula) return;
                bool hit = false;
                visit(x.formula, [&](const Expr& e) { hit = hit || (e.sheet && (before.count(e.sheet) || !sheets_.count(e.sheet))); });
                if (hit) seeds.push_back(key(id, r, c));
            });
    seeds.insert(seeds.end(), volatile_.begin(), volatile_.end());
    recalc(std::move(seeds));
}

int Workbook::addSheet(const std::string& name) {
    begin();
    auto s = std::make_shared<Sheet>();
    s->id = newSheetId();
    s->name = name.empty() || sheetByName(name) ? uniqueName("Sheet") : name;
    step_.sheets[s->id];
    if (rowColumns) putRowColumns(*this, *s);
    sheets_[s->id] = s;
    order_.push_back(s->id);
    commit();
    return s->id;
}
int Workbook::duplicateSheet(int id) {
    const Sheet* src = sheet(id);
    if (!src) return 0;
    begin();
    auto s = std::make_shared<Sheet>(*src);
    s->id = newSheetId();
    s->name = src->name + " copy";
    s->sync = {};  // only one of them follows the file
    for (int i = 2; sheetByName(s->name); ++i) s->name = src->name + " copy " + std::to_string(i);
    for (auto& [c, t] : s->colType) if ((t.kind == Kind::Link || t.kind == Kind::Lookup) && t.target == id) t.target = s->id;  // rows that link to each other
    step_.sheets[s->id].base = std::make_shared<Sheet>(*s);  // its rows keep their history
    order_.insert(std::find(order_.begin(), order_.end(), id) + 1, s->id);
    sheets_[s->id] = s;
    commit();
    return s->id;
}
bool Workbook::removeSheet(int id) {
    if (order_.size() < 2 || !sheet(id)) return false;
    begin();
    touch(id);
    sheets_.erase(id);
    std::erase(order_, id);
    commit();
    return true;
}
bool Workbook::renameSheet(int id, const std::string& raw, std::string* why) {
    const std::string name = trim(raw);
    if (!validSheetName(name, why)) return false;
    if (const int o = sheetByName(name); o && o != id) { if (why) *why = "There's already a sheet called " + name + "."; return false; }
    begin();
    if (Sheet* s = touch(id)) s->name = name;
    commit();
    return true;
}
void Workbook::moveSheet(int id, int index) {
    if (!sheet(id)) return;
    begin();
    std::erase(order_, id);
    order_.insert(order_.begin() + std::clamp(index, 0, int(order_.size())), id);
    commit();
}

int Workbook::internStyle(const Style& s) {
    const auto [i, fresh] = styleIds_.try_emplace(styleToJson(s), int(styles_.size()));
    if (fresh) styles_.push_back(s);
    return i->second;
}
const Style& Workbook::styleAt(int s, int r, int c) const { const Sheet* sh = sheet(s); return style(sh ? sh->styleAt(r, c) : 0); }

std::optional<std::string> Workbook::setInput(int id, int r, int c, const std::string& text) {
    const Sheet* s = sheet(id);
    if (!s) return "That sheet is gone.";
    const int own = rowColumnsAt(id);
    const bool filled = s->filledCol(c) && r >= s->nameRows;
    if (filled && text.empty()) return {};
    if (filled && s->lookupCol(c)) {
        const std::string from = lookupText(id, c);
        return from.empty() ? "This column is a lookup, so nothing can be typed in it." : "This shows " + from + ". Change it there.";
    }
    if (!text.empty() && (filled || (own >= 0 && c >= own))) {
        if (filled && (own < 0 || c < own || (c > own && !s->at(r, c).value.isBlank()) || s->colType.rbegin()->first + c - own + 1 >= kMaxCols)) return "Cells fills in this column by itself.";
        if (s->colType.rbegin()->first + c - own + 1 < kMaxCols) {
            if (text.size() > 1 && text[0] == '=') if (auto p = parseFormula(std::string_view(text).substr(1), [this](const std::string& n) { return sheetByName(n); }); !p.expr) return p.error;
            begin();
            makeRoom(id, c);
            auto why = setInput(id, r, c, text);
            commit();
            return why;
        }
    }
    Cell x;
    x.style = s->at(r, c).style;
    const ColumnType* type = s->typeAt(r, c);
    const Value& now = s->at(r, c).value;
    if (!text.empty() && ((type && type->kind == Kind::Encrypted) || isSealed(now))) {  // kept as typed, also after an =
        if (text == kMask && isSealed(now)) return {};
        const std::string lock = type && type->kind == Kind::Encrypted ? type->format : lockNow();
        const auto sealed = vault_.seal(lock, text);
        if (!sealed) return kLocked;
        if (isSealed(now) && vault_.reveal(now.str()) == text) return {};
        x.value = Value::text(*sealed);
        begin();
        touch(id)->set(r, c, std::move(x));
        commit();
        return {};
    }
    const Style st = styleAt(id, r, c);
    std::string suggest;
    if (text.size() > 1 && text[0] == '=' && (st.format != "@" || type)) {
        auto p = parseFormula(std::string_view(text).substr(1), [this](const std::string& n) { return sheetByName(n); });
        if (!p.expr) return p.error;
        x.formula = p.expr;
        if (st.format.empty()) {  // =A1+30 looks like a date when A1 does
            const Expr* e = p.expr.get();
            if (e->kind == K::Call && (e->text == "NOW" || e->text == "TODAY")) suggest = e->text == "NOW" ? "m/d/yyyy h:mm" : "m/d/yyyy";
            else if (e->kind == K::Call && (e->text == "DATE" || e->text == "EDATE" || e->text == "EOMONTH" || e->text == "DATEVALUE" || e->text == "WORKDAY" || e->text == "WORKDAY.INTL")) suggest = "m/d/yyyy";
            else if (e->kind == K::Call && (e->text == "TIME" || e->text == "TIMEVALUE")) suggest = "h:mm AM/PM";
            else if (e->kind == K::Call && (e->text == "PMT" || e->text == "IPMT" || e->text == "PPMT" || e->text == "PV" || e->text == "FV" || e->text == "NPV")) suggest = "$#,##0.00";
            else {
                static const std::unordered_set<std::string> keep = {"SUM", "AVERAGE", "MIN", "MAX", "MEDIAN", "ROUND", "ROUNDUP", "ROUNDDOWN", "ABS", "SUMIF", "SUMIFS", "AVERAGEIF", "AVERAGEIFS", "LARGE", "SMALL"};
                bool ok = true;
                const Expr* first = nullptr;
                visit(p.expr, [&](const Expr& q) {
                    if (q.kind == K::Call) ok = ok && keep.count(q.text);
                    if (q.kind == K::Binary) ok = ok && (q.op == '+' || q.op == '-');
                    if (!first && (q.kind == K::Ref || q.kind == K::Range)) first = &q;
                });
                if (ok && first) {
                    const std::string f = styleAt(first->sheet ? first->sheet : id, first->a.row, first->a.col).format;
                    const bool diff = isDateFormat(f) && e->kind == K::Binary && e->op == '-';
                    if (!diff && f != "@") suggest = f;
                }
            }
        }
    } else if (type) x.value = type->read(text);
    else if (st.format == "@") x.value = text.empty() ? Value() : Value::text(text);
    else {
        Input in = parseInput(text);
        x.value = in.value;
        if (st.format.empty()) suggest = in.format;
    }
    if (!suggest.empty()) {
        Style n = st;
        n.format = suggest;
        x.style = internStyle(n);
    }
    begin();
    touch(id)->set(r, c, std::move(x));
    commit();
    return {};
}
void Workbook::setCell(int id, int r, int c, Cell v) {
    if (r < 0 || c < 0 || r >= kMaxRows || c >= kMaxCols) return;
    begin();
    if (Sheet* s = touch(id)) {
        const Cell& now = s->at(r, c);
        const bool same = now.sameContent(v), blank = v.value.isBlank() && !v.formula;
        if (!same && !blank) makeRoom(id, c);
        if (same || !s->filledCol(c) || r < s->nameRows) s->set(r, c, std::move(v));
        else if (v.style != now.style) s->edit(r, c).style = v.style;
    }
    commit();
}
void Workbook::clear(int id, const Range& g) {
    begin();
    if (Sheet* s = touch(id)) {
        std::vector<std::pair<int, int>> hit;
        s->each(g, [&](int r, int c, const Cell& x) { if (x.formula || (!x.value.isBlank() && !(s->lookupCol(c) && r >= s->nameRows))) hit.emplace_back(r, c); });
        for (auto [r, c] : hit) { Cell& x = s->edit(r, c); x.value = Value(); x.formula = nullptr; x.rich = nullptr; x.spilled = false; }
    }
    commit();
}

void Workbook::restyle(int id, const Range& g, const std::function<void(Style&)>& fn) {
    begin();
    if (Sheet* s = touch(id)) {
        std::unordered_map<int, int> done;
        auto conv = [&](int st) {
            const auto i = done.find(st);
            if (i != done.end()) return i->second;
            Style n = style(st);
            fn(n);
            return done[st] = internStyle(n);
        };
        const bool cols = g.r0 == 0 && g.r1 == kMaxRows - 1, rows = !cols && g.c0 == 0 && g.c1 == kMaxCols - 1;
        // A cell with style 0 looks like its row or column, so one that has to look plain there says so
        int plainId = 0;
        auto plain = [&] { if (!plainId) { Style p; p.plain = true; plainId = internStyle(p); } return plainId; };
        auto lineStyle = [&](int r, int c) { if (const auto i = s->rowStyle.find(r); i != s->rowStyle.end()) return i->second; const auto j = s->colStyle.find(c); return j == s->colStyle.end() ? 0 : j->second; };
        if (cols || rows) {
            // Whole columns or rows keep their style in one place, for cells that don't exist yet.
            std::vector<std::pair<int, int>> own;
            s->each(g, [&](int r, int c, const Cell& x) { if (x.style) own.emplace_back(r, c); });
            if (cols && g.c0 == 0 && g.c1 == kMaxCols - 1) {  // the whole sheet
                for (auto& [r, st] : s->rowStyle) if (!(st = conv(st))) st = plain();
            } else if (cols) {
                for (auto& [r, st] : s->rowStyle) for (int c = g.c0; c <= g.c1; ++c) if (!s->at(r, c).style) if (const int n = conv(st); n != st) s->edit(r, c).style = n ? n : plain();
            }
            if (cols) {
                for (int c = g.c0; c <= g.c1; ++c) { const int n = conv(s->colStyle.count(c) ? s->colStyle[c] : 0); if (n) s->colStyle[c] = n; else s->colStyle.erase(c); }
            } else {
                for (auto& [c, st] : s->colStyle) for (int r = g.r0; r <= g.r1; ++r) if (!s->at(r, c).style && !s->rowStyle.count(r)) { const int n = conv(st); s->edit(r, c).style = n ? n : plain(); }
                for (int r = g.r0; r <= g.r1; ++r) { const int n = conv(s->rowStyle.count(r) ? s->rowStyle[r] : 0); if (n) s->rowStyle[r] = n; else if (s->rowStyle.count(r) && !s->colStyle.empty()) s->rowStyle[r] = plain(); else s->rowStyle.erase(r); }
            }
            for (auto [r, c] : own) { const int n = conv(s->at(r, c).style); s->edit(r, c).style = n || !lineStyle(r, c) ? n : plain(); }
        } else {
            for (int c = g.c0; c <= g.c1; ++c) for (int r = g.r0; r <= g.r1; ++r) {
                const int o = s->styleAt(r, c);
                int n = conv(o);
                if (!n && lineStyle(r, c)) n = plain();
                if (n != o || s->at(r, c).style != n) if (n || !s->at(r, c).empty()) s->edit(r, c).style = n;
            }
        }
    }
    commit();
}
void Workbook::setBorders(int id, const std::vector<Range>& block, const BorderChange& ch) {
    if (!sheet(id) || block.empty() || ch.empty()) return;
    begin();
    auto put = [&](const Range& g, Side at, const Line& l) { if (g.r0 <= g.r1 && g.c0 <= g.c1) restyle(id, g, [&](Style& s) { s.borders.side[at] = l; }); };
    // The other cell on an outer edge lets go of its line, or it would still show
    auto letGo = [&](const Range& g, Side at) {
        if (g.r0 < 0 || g.c0 < 0 || g.r1 >= kMaxRows || g.c1 >= kMaxCols) return;
        if ((g.r0 == 0 && g.r1 == kMaxRows - 1) || (g.c0 == 0 && g.c1 == kMaxCols - 1)) return put(g, at, {});
        std::vector<Range> hit;
        const Sheet* s = sheet(id);
        for (int c = g.c0; c <= g.c1; ++c) for (int r = g.r0; r <= g.r1; ++r) {
            if (const int st = s->styleAt(r, c); !st || !style(st).borders.side[at]) continue;
            if (!hit.empty() && hit.back().c0 == c && hit.back().r1 == r - 1) hit.back().r1 = r; else hit.push_back({r, c, r, c});
        }
        for (auto& h : hit) put(h, at, {});
    };
    for (size_t i = 0; i < block.size(); ++i) {
        const Range g = block[i];
        const bool first = i == 0, last = i + 1 == block.size();
        const auto &top = first ? ch.top : ch.insideH, &bottom = last ? ch.bottom : ch.insideH;
        // Whole columns and rows keep one style for all their cells, so only their first cell can differ
        const bool cols = g.r0 == 0 && g.r1 == kMaxRows - 1, rows = !cols && g.c0 == 0 && g.c1 == kMaxCols - 1;
        if (cols) {
            std::vector<Line> was;
            for (int c = g.c0; c <= g.c1; ++c) was.push_back(styleAt(id, 0, c).borders.side[Top]);
            if (ch.insideH) restyle(id, g, [&](Style& s) { s.borders.side[Top] = s.borders.side[Bottom] = *ch.insideH; });
            if (ch.insideH || top) for (int c = g.c0; c <= g.c1; ++c) if (const Line l = top ? *top : was[c - g.c0]; !(styleAt(id, 0, c).borders.side[Top] == l)) put({0, c, 0, c}, Top, l);
        } else {
            if (ch.insideH) { put({g.r0 + 1, g.c0, g.r1, g.c1}, Top, *ch.insideH); put({g.r0, g.c0, g.r1 - 1, g.c1}, Bottom, *ch.insideH); }
            if (top) { put({g.r0, g.c0, g.r0, g.c1}, Top, *top); letGo({g.r0 - 1, g.c0, g.r0 - 1, g.c1}, Bottom); }
            if (bottom) { put({g.r1, g.c0, g.r1, g.c1}, Bottom, *bottom); letGo({g.r1 + 1, g.c0, g.r1 + 1, g.c1}, Top); }
        }
        if (rows) {
            std::vector<Line> was;
            for (int r = g.r0; r <= g.r1; ++r) was.push_back(styleAt(id, r, 0).borders.side[Left]);
            if (ch.insideV) restyle(id, g, [&](Style& s) { s.borders.side[Left] = s.borders.side[Right] = *ch.insideV; });
            if (ch.insideV || ch.left) for (int r = g.r0; r <= g.r1; ++r) if (const Line l = ch.left ? *ch.left : was[r - g.r0]; !(styleAt(id, r, 0).borders.side[Left] == l)) put({r, 0, r, 0}, Left, l);
        } else {
            if (ch.insideV) { put({g.r0, g.c0 + 1, g.r1, g.c1}, Left, *ch.insideV); put({g.r0, g.c0, g.r1, g.c1 - 1}, Right, *ch.insideV); }
            if (ch.left) { put({g.r0, g.c0, g.r1, g.c0}, Left, *ch.left); letGo({g.r0, g.c0 - 1, g.r1, g.c0 - 1}, Right); }
            if (ch.right) { put({g.r0, g.c1, g.r1, g.c1}, Right, *ch.right); letGo({g.r0, g.c1 + 1, g.r1, g.c1 + 1}, Left); }
        }
        if (ch.down || ch.up) restyle(id, g, [&](Style& s) {
            Borders& b = s.borders;
            if (ch.down) { b.down = bool(*ch.down); if (b.down) b.diagonal = *ch.down; }
            if (ch.up) { b.up = bool(*ch.up); if (b.up) b.diagonal = *ch.up; }
            if (!b.down && !b.up) b.diagonal = {};
        });
    }
    commit();
}
Line Workbook::lineAt(int id, int r, int c, Side side) const {
    const int r2 = r + (side == Bottom) - (side == Top), c2 = c + (side == Right) - (side == Left);
    const Line own = styleAt(id, r, c).borders.side[side];
    if (r2 < 0 || c2 < 0 || r2 >= kMaxRows || c2 >= kMaxCols) return own;
    return stronger(own, styleAt(id, r2, c2).borders.side[facing(side)]);
}
BorderChange Workbook::bordersOf(int id, const std::vector<Range>& block) const {
    BorderChange out;
    const Sheet* s = sheet(id);
    if (!s || block.empty()) return out;
    struct Seen { std::optional<Line> line; bool differ = false; void add(const Line& l) { if (!line) line = l; else if (!(*line == l)) differ = true; } };
    std::array<Seen, 8> e;  // in the order of BorderChange
    for (size_t i = 0; i < block.size(); ++i) {
        Range g = block[i];
        // Past the last cell every row and column looks the same, so one or two of them are enough
        const int r1 = std::min(g.r1, std::max(g.r0 + 1, s->rowBound() + 1)), c1 = std::min(g.c1, std::max(g.c0 + 1, std::max(s->colCount(), s->colStyle.empty() ? 0 : s->colStyle.rbegin()->first) + 1));
        for (int c = g.c0; c <= c1; ++c) for (int r = g.r0; r <= r1; ++r) {
            e[r == g.r0 && i == 0 ? 0 : 4].add(lineAt(id, r, c, Top));
            if (r == g.r1) e[i + 1 == block.size() ? 2 : 4].add(lineAt(id, r, c, Bottom));
            e[c == g.c0 ? 3 : 5].add(lineAt(id, r, c, Left));
            if (c == g.c1) e[1].add(lineAt(id, r, c, Right));
            const Borders& b = styleAt(id, r, c).borders;
            e[6].add(b.down ? b.diagonal : Line{});
            e[7].add(b.up ? b.diagonal : Line{});
        }
    }
    std::optional<Line>* to[] = {&out.top, &out.right, &out.bottom, &out.left, &out.insideH, &out.insideV, &out.down, &out.up};
    for (int i = 0; i < 8; ++i) if (!e[i].differ) *to[i] = e[i].line.value_or(Line{});
    return out;
}
void Workbook::setSize(int id, bool rows, int from, int to, int px) {
    begin();
    if (Sheet* s = touch(id)) {
        auto& m = rows ? s->rowSize : s->colSize;
        if (px < 0) m.erase(m.lower_bound(from), m.upper_bound(to));
        else for (int i = from; i <= std::min(to, from + 100000); ++i) m[i] = px;
    }
    commit();
}
void Workbook::setLineStyle(int id, bool rows, int from, int to, int style) {
    begin();
    if (Sheet* s = touch(id)) {
        auto& m = rows ? s->rowStyle : s->colStyle;
        for (int i = std::max(from, 0); i <= std::min(to, (rows ? kMaxRows : kMaxCols) - 1); ++i) if (style) m[i] = style; else m.erase(i);
    }
    commit();
}
void Workbook::setColumnTitle(int id, int col, const std::string& title) {
    std::u32string t = toU32(title);
    for (auto& c : t) if (c < 32) c = ' ';
    if (t.size() > 200) t.resize(200);
    const std::string s = trim(toU8(t));
    const Sheet* now = sheet(id);
    if (!now || col < 0 || col >= kMaxCols) return;
    const auto i = now->colTitle.find(col);
    if (s == (i == now->colTitle.end() ? std::string() : i->second)) return;
    begin();
    if (Sheet* e = touch(id)) { if (s.empty()) e->colTitle.erase(col); else e->colTitle[col] = s; }
    commit();
}
void Workbook::setColumnAbout(int id, int col, const std::string& about) {
    const std::string s = cleanAbout(about);
    const Sheet* now = sheet(id);
    if (!now || col < 0 || col >= kMaxCols) return;
    const auto i = now->colAbout.find(col);
    if (s == (i == now->colAbout.end() ? std::string() : i->second)) return;
    begin();
    if (Sheet* e = touch(id)) { if (s.empty()) e->colAbout.erase(col); else e->colAbout[col] = s; }
    commit();
}

// ---- column types ----

const std::string& Workbook::formatAt(const Sheet& s, int r, int c) const {
    const std::string& f = style(s.styleAt(r, c)).format;
    const ColumnType* t = s.typeAt(r, c);
    static const std::string general;
    if (!t) return f;
    if (t->kind == Kind::Link) return general;
    if (t->numeric()) return t->kind == Kind::Whole && !t->fits(s.at(r, c).value) ? general : t->format;  // shows what it really is
    return t->dated() && !isDateFormat(f) ? t->format : f;
}
// ---- encrypted columns ----

static bool encrypted(const Sheet& s, int c) { const auto i = s.colType.find(c); return i != s.colType.end() && i->second.kind == Kind::Encrypted; }
std::string Workbook::lockNow() const {
    std::string any;
    for (int id : order_) for (auto& [c, t] : sheets_.at(id)->colType) if (t.kind == Kind::Encrypted) { if (vault_.open(t.format)) return t.format; if (any.empty()) any = t.format; }
    return any;
}
bool Workbook::locked() const {
    for (auto& [id, s] : sheets_) for (auto& [c, t] : s->colType) if (t.kind == Kind::Encrypted && !vault_.open(t.format)) return true;
    return false;
}
bool Workbook::canOpen(int id, int col) const { const Sheet* s = sheet(id); return !s || !encrypted(*s, col) || vault_.open(s->colType.at(col).format); }
bool Workbook::unlock(const std::string& password) {
    std::set<std::string> all;  // several, if people who share the workbook each chose one at the same moment
    for (auto& [id, s] : sheets_) for (auto& [c, t] : s->colType) if (t.kind == Kind::Encrypted && !vault_.open(t.format)) all.insert(t.format);
    bool any = false;
    for (auto& l : all) any = vault_.unlock(l, password) || any;
    if (any && onLock) onLock();
    return any;
}
void Workbook::lock() { vault_.clear(); if (onLock) onLock(); }
bool Workbook::changePassword(const std::string& now, const std::string& next) {
    std::map<std::string, std::string> locks;
    for (auto& [id, s] : sheets_) for (auto& [c, t] : s->colType) if (t.kind == Kind::Encrypted) locks[t.format];
    for (auto& [old, fresh] : locks) {
        if (!vault_.unlock(old, now)) continue;
        fresh = vault_.relock(old, next);
        if (fresh.empty()) return false;
    }
    if (std::none_of(locks.begin(), locks.end(), [](auto& l) { return !l.second.empty(); })) return false;
    begin();
    for (int id : order_) for (int c : [&] { std::vector<int> l; for (auto& [c, t] : sheets_.at(id)->colType) if (t.kind == Kind::Encrypted && !locks[t.format].empty()) l.push_back(c); return l; }()) {
        ColumnType& t = touch(id)->colType[c];
        t.format = locks[t.format];
    }
    commit();
    if (onLock) onLock();
    return true;
}
std::string Workbook::whyNotEncrypt(int id, int col) const {
    const Sheet* s = sheet(id);
    if (!s) return "That sheet is gone.";
    if (s->primary == col) for (int o : order_) for (auto& [c, t] : sheets_.at(o)->colType) if (t.kind == Kind::Link && t.target == id)
        return "This is the primary column, and " + columnLabel(*this, o, c) + " in " + sheetName(o) + " links to it, so its texts are there too. Make another column the primary one first.";
    if (const auto n = s->sync.cols.find(col); n != s->sync.cols.end()) for (auto& k : s->sync.keys) if (lower(k) == lower(n->second))
        return "Syncing tells the rows apart by this column, so it has to stay readable.";
    return {};
}
std::string Workbook::reveal(int id, int r, int c, bool* red) const {
    const Value& v = valueAt(id, r, c);
    if (isSealed(v)) if (auto t = vault_.reveal(v.str())) { if (red) *red = false; return *t; }
    return display(id, r, c, red);
}
std::string Workbook::editable(int id, int r, int c) const {
    const Value& v = valueAt(id, r, c);
    if (isSealed(v)) if (auto t = vault_.reveal(v.str())) return *t;
    return inputText(id, r, c);
}
std::string Workbook::plainText(const Sheet& s, int r, int c) const {
    const Value& v = s.at(r, c).value;
    return v.isText() ? v.str() : editText(v, formatAt(s, r, c));
}
void Workbook::forget(int id, int col) {
    Sheet* s = touch(id);
    const auto drop = [col](int c) { return c == col ? -1 : c; };
    s->view.remap(drop);
    for (auto& f : s->forms) for (auto& q : f.items) { if (!q.section && q.col == col) { q.start.clear(); q.only.clear(); } q.when.remap(drop); }
    for (auto& f : faces_) for (auto& p : f.pages) {
        for (auto& x : p.items) if (x.type == PageItem::Plot && x.chart.sheet == id) x.chart.filter.remap(drop);
        for (auto& x : p.filters) std::erase_if(x.uses, [&](auto& u) { return u.sheet == id && u.col == col; });
        std::erase_if(p.filters, [](auto& x) { return x.uses.empty(); });
        if (p.sheet != id) continue;
        p.filter.remap(drop);
        for (auto& x : p.items) x.when.remap(drop);
    }
    for (auto& r : reports_.sheets) if (r.sheet == id) std::erase_if(r.filters, [&](auto& f) { return f.field.col == col; });
}
void Workbook::sealPlain() {
    static const Sheet none;
    for (auto& [id, snap] : step_.sheets) {
        const auto i = sheets_.find(id);
        if (i == sheets_.end()) continue;
        Sheet& s = *i->second;
        if (std::none_of(s.colType.begin(), s.colType.end(), [](auto& t) { return t.second.kind == Kind::Encrypted; })) continue;
        std::vector<std::tuple<int, int, Value>> hit;
        const bool still = std::none_of(step_.ops.begin(), step_.ops.end(), [&, id = id](auto& o) { return o.sheet == id; });  // no line moved
        Sheet::diff(snap.before ? *snap.before : none, s, [&](int r, int c, const Cell& a, const Cell& b) {
            if (b.spilled || (!b.formula && !b.rich && (b.value.isBlank() || b.value.isError() || isSealed(b.value))) || !encrypted(s, c) || r < s.nameRows) return;
            Value v = b.value;
            if (!v.isBlank() && !v.isError() && !isSealed(v)) {
                // What comes from another computer has to end up the same on all of them, so it isn't encrypted here
                const auto sealed = exact_ ? std::nullopt : vault_.seal(s.colType.at(c).format, plainText(s, r, c));
                v = sealed ? Value::text(*sealed) : still && isSealed(a.value) ? a.value : Value();
            }
            hit.emplace_back(r, c, std::move(v));
        });
        for (auto& [r, c, v] : hit) { Cell& x = s.edit(r, c); x.value = v; x.formula = nullptr; x.rich = nullptr; }
    }
}

void Workbook::fitTypes() {
    names_.clear();
    for (auto& [id, snap] : step_.sheets) {
        const auto i = sheets_.find(id);
        if (!snap.before || i == sheets_.end() || i->second->colType.empty()) continue;
        Sheet& s = *i->second;
        const auto types = s.colType;  // before any new options
        std::vector<std::tuple<int, int, Value>> hit;
        std::map<int, std::unordered_map<std::string, Value>> known;  // long columns repeat a few options
        std::map<int, std::unordered_set<std::string>> had;           // by column, options that were there before but aren't on the list
        Sheet::diff(*snap.before, s, [&](int r, int c, const Cell& a, const Cell& b) {
            if (b.formula || b.spilled || b.value.isBlank() || (a.value == b.value && !a.formula) || isSealed(b.value)) return;
            const ColumnType* t = s.typeAt(r, c);
            if (!t) return;
            const std::string shown = b.value.isText() ? b.value.str() : display(id, r, c);
            Value v;
            if (t->picks()) {
                const auto [k, fresh] = known[c].try_emplace(shown);
                if (fresh) k->second = t->convert(b.value, shown);
                v = k->second;
                const auto same = [&] { const auto x = snap.before->colType.find(c); return x != snap.before->colType.end() && x->second == types.at(c); };
                if (fresh && same()) for (auto& p : t->parts(valueToText(v))) if (t->option(p) < 0) {
                    // New here, so it becomes an option. One that was only taken off the list doesn't come back by itself
                    const auto [old, first] = had.try_emplace(c);
                    if (first) snap.before->each({0, c, kMaxRows - 1, c}, [&](int, int, const Cell& x) { if (x.value.isText()) for (auto& q : t->parts(x.value.str())) old->second.insert(lower(q)); });
                    if (!old->second.count(lower(p)) && t->options.size() < 1000 && p.size() <= 200) s.colType[c].add(p);
                }
            } else v = t->kind == Kind::Link ? linkValue(*t, b.value, shown) : t->convert(b.value, shown);
            const bool date = t->kind == Kind::Date && v.isNumber() && !isDateFormat(style(s.styleAt(r, c)).format);
            if (!(v == b.value) || date || (b.rich && t->kind != Kind::LongText)) hit.emplace_back(r, c, v);
        });
        for (auto& [r, c, v] : hit) {
            const ColumnType& t = *s.typeAt(r, c);
            Cell& x = s.edit(r, c);
            if (!(x.value == v) || t.kind != Kind::LongText) x.rich = nullptr;
            x.value = v;
            if (t.kind == Kind::Date && v.isNumber() && !isDateFormat(style(s.styleAt(r, c)).format)) { Style n = style(s.styleAt(r, c)); n.format = t.format; x.style = internStyle(n); }
        }
    }
}

// ---- lookups: columns of the rows that a link column links to ----

// They are worked out with the formulas: in recalc(), after each time round, until nothing changes any more.
bool Workbook::anyLookups() const {
    for (auto& [id, s] : sheets_) for (auto& [c, t] : s->colType) if (t.kind == Kind::Lookup) return true;
    return false;
}
static const ColumnType* linkOfLookup(const Workbook& wb, const Sheet& s, const ColumnType& t) {  // null if something is gone
    const auto i = s.colType.find(t.via);
    return i != s.colType.end() && i->second.kind == Kind::Link && i->second.target == t.target && wb.sheet(t.target) && t.show >= 0 ? &i->second : nullptr;
}
const ColumnType* Workbook::lookType(int id, int col) const {
    static const ColumnType any;
    const Sheet* s = sheet(id);
    if (!s) return nullptr;
    const auto i = s->colType.find(col);
    if (i == s->colType.end()) return nullptr;
    if (i->second.kind != Kind::Lookup) return &i->second;
    const auto [have, fresh] = looks_.try_emplace({id, col});  // stays Anything for lookups that go in a circle
    if (!fresh) return &have->second;
    const ColumnType* link = linkOfLookup(*this, *s, i->second);
    const ColumnType* to = link ? lookType(i->second.target, i->second.show) : nullptr;
    if (!to) return &any;
    ColumnType t = *to;
    t.rules = {};
    if (link->many) {  // one cell can have several
        if (t.kind == Kind::Select) t.kind = Kind::MultiSelect;
        else if (t.kind == Kind::Link) t.many = true;
        else if (!t.picks() && t.kind != Kind::Link && t.kind != Kind::Encrypted && t.kind != Kind::LongText && t.kind != Kind::Text) t = {};
    }
    return &(have->second = std::move(t));
}
std::string Workbook::lookupText(int id, int col) const {
    const Sheet* s = sheet(id);
    const auto i = s ? s->colType.find(col) : std::map<int, ColumnType>::const_iterator();
    if (!s || i == s->colType.end() || i->second.kind != Kind::Lookup || !linkOfLookup(*this, *s, i->second)) return {};
    const ColumnType& t = i->second;
    return columnLabel(*this, t.target, t.show) + " in " + sheetName(t.target) + ", through " + columnLabel(*this, id, t.via);
}
std::vector<int> Workbook::lookupsOf(int id, int link) const {
    std::vector<int> out;
    if (const Sheet* s = sheet(id)) for (auto& [c, t] : s->colType) if (t.kind == Kind::Lookup && t.via == link) out.push_back(c);
    return out;
}
std::vector<int> Workbook::addLookups(int id, int link, std::vector<int> shows) {
    const Sheet* s = sheet(id);
    const auto i = s ? s->colType.find(link) : std::map<int, ColumnType>::const_iterator();
    if (!s || i == s->colType.end() || i->second.kind != Kind::Link || !sheet(i->second.target)) return {};
    const int target = i->second.target, n = int(shows.size());
    int at = link + 1;
    while (s->lookupCol(at) && s->colType.at(at).via == link) ++at;  // after the ones that are there
    if (!n || std::max(columnsInUse(*this, id), at) + n > kMaxCols) return {};
    begin();
    insertLines(id, false, at, n);
    std::vector<int> out;
    for (int k = 0; k < n; ++k) {
        if (target == id && shows[k] >= at) shows[k] += n;
        ColumnType t;
        t.kind = Kind::Lookup;
        t.target = target;
        t.via = link;
        t.show = shows[k];
        setColumnType(id, at + k, t);
        // The same title, if it isn't taken here
        const std::string title = columnLabel(*this, target, shows[k]);
        bool taken = false;
        for (auto& [c, x] : sheet(id)->colTitle) taken = taken || lower(x) == lower(title);
        setColumnTitle(id, at + k, taken ? title + " (" + columnLabel(*this, id, link) + ")" : title);
        if (const auto w = sheet(target)->colSize.find(shows[k]); w != sheet(target)->colSize.end() && w->second) setSize(id, false, at + k, at + k, w->second);
        out.push_back(at + k);
    }
    commit();
    return out;
}
void Workbook::remapLookups(const std::function<int(int)>& fn, int target) {
    for (int id : order_) {
        std::vector<std::pair<int, int>> hit;
        for (auto& [c, t] : sheets_.at(id)->colType) if (t.kind == Kind::Lookup && t.target == target && t.show >= 0) if (const int n = fn(t.show); n != t.show) hit.emplace_back(c, n);
        if (hit.empty()) continue;
        Sheet* s = touch(id);
        for (auto [c, n] : hit) s->colType[c].show = n;
    }
}
void Workbook::clearLookups() {
    for (auto& [id, snap] : step_.sheets) {
        const auto i = sheets_.find(id);
        if (i == sheets_.end()) continue;
        Sheet& s = *i->second;
        for (auto& [c, t] : s.colType) if (t.kind == Kind::Lookup) {
            std::vector<int> hit;
            s.each({s.nameRows, c, kMaxRows - 1, c}, [&](int r, int, const Cell& x) { if (x.formula || x.rich) hit.push_back(r); });
            for (int r : hit) { Cell& x = s.edit(r, c); x.formula = nullptr; x.rich = nullptr; x.value = Value(); }
        }
    }
}
bool Workbook::fillLookups(std::vector<CellKey>& seeds, bool stuck) {
    const auto moved = std::move(moved_), written = std::move(written_);
    const bool all = lookAll_;
    moved_.clear();
    written_.clear();
    lastCol_ = {0, 0};
    lookAll_ = false;
    seeds.clear();
    if (!all && moved.empty() && written.empty()) return false;
    names_.clear();
    looks_.clear();
    for (int id : order_) {
        Sheet& s = *sheets_.at(id);
        for (auto& [col, t] : s.colType) {
            if (t.kind != Kind::Lookup) continue;
            const ColumnType* link = linkOfLookup(*this, s, t);
            const Sheet* to = link ? sheet(t.target) : nullptr;
            const auto has = [&](int sheet, int c) { return moved.count({sheet, c}) > 0; };
            if (!all && !written.count({id, col}) && link && !has(id, t.via) && !has(t.target, to->primary) && !has(t.target, t.show)) continue;
            struct Answer { Value value; std::string format; };
            std::unordered_map<std::string, Answer> known;  // many rows link to the same few
            const ColumnType* shown = link ? lookType(t.target, t.show) : nullptr;
            const bool box = shown && shown->kind == Kind::Checkbox && !to->lookupCol(t.show);
            auto answer = [&](const std::string& text) {
                Answer a;
                std::vector<std::string> texts;
                for (auto& p : linkParts(*link, text)) {
                    if (p.row < 0) continue;
                    Value v = to->at(p.row, t.show).value;
                    if (v.isBlank() && box) v = Value::boolean(false);
                    if (v.isBlank() || (v.isText() && v.str().empty())) continue;
                    if (v.isError()) return Answer{v, {}};
                    texts.push_back(v.isText() ? masked(v).str() : v.isBool() ? valueToText(v) : display(t.target, p.row, t.show));
                    a = {std::move(v), formatAt(*to, p.row, t.show)};
                }
                if (texts.size() > 1) a = {Value::text(ColumnType::join(texts)), {}};
                return a;
            };
            std::vector<std::pair<int, Answer>> hit;
            std::vector<bool> done(s.rowBound());
            auto want = [&](int r, const Answer& a) {
                done[r] = true;
                const Cell& x = s.at(r, col);
                if (x.spilled || x.formula) return;
                if (!(x.value == a.value) || (a.value.isNumber() && style(s.styleAt(r, col)).format != a.format)) hit.emplace_back(r, a);
            };
            if (link) s.each({s.nameRows, t.via, kMaxRows - 1, t.via}, [&](int r, int, const Cell& x) {
                if (x.value.isBlank()) return;
                if (x.value.isError()) { want(r, {x.value, {}}); return; }
                const std::string text = display(id, r, t.via);
                const auto [k, fresh] = known.try_emplace(text);
                if (fresh) k->second = answer(text);
                want(r, k->second);
            });
            else for (int r = s.nameRows, n = s.rowBound(); r < n; ++r) if (s.rowHeld(r))
                want(r, {Value::error(Err::Ref, "The link or the column that this showed is gone. Right-click the header and choose Column type to pick another"), {}});
            s.each({s.nameRows, col, kMaxRows - 1, col}, [&](int r, int, const Cell& x) { if (!done[r] && !x.value.isBlank()) want(r, {}); });
            for (auto& [r, a] : hit) {
                if (stuck) {
                    if (s.at(r, col).value.isError() && s.at(r, col).value.err() == Err::Circ) continue;
                    a = {Value::error(Err::Circ, "This lookup depends on its own answer"), {}};
                }
                Cell& x = s.edit(r, col);
                if (a.value.isNumber()) if (Style n = style(s.styleAt(r, col)); n.format != a.format) { n.format = a.format; x.style = internStyle(n); }
                x.value = std::move(a.value);
                seeds.push_back(key(id, r, col));
            }
            if (!hit.empty()) noteCol(id, col);
        }
    }
    return !seeds.empty();
}

// ---- links to rows of another sheet ----

std::string Workbook::nameAt(const Sheet& s, int r) const {
    std::string t = formatValue(s.at(r, s.primary).value, formatAt(s, r, s.primary));
    for (char& c : t) if (c == '\n' || c == '\r' || c == '\t') c = ' ';
    return trim(t);
}
std::shared_ptr<const Workbook::Names> Workbook::names(int id) const {
    auto& have = names_[id];
    if (have) return have;
    auto n = std::make_shared<Names>();
    if (const Sheet* s = sheet(id)) s->each({s->nameRows, s->primary, kMaxRows - 1, s->primary}, [&](int r, int, const Cell& x) {
        if (x.value.isBlank() || x.value.isError()) return;
        std::string t = nameAt(*s, r);
        if (!t.empty() && n->at.try_emplace(lower(t), r).second) n->list.emplace_back(std::move(t), r);
    });
    return have = n;
}
// Names can have commas in them, so the longest one that a row has comes first.
static std::vector<Workbook::LinkPart> splitLinks(const Workbook::Names& names, bool many, const std::string& text) {
    std::vector<Workbook::LinkPart> out;
    auto find = [&](const std::string& n) { const auto i = names.at.find(lower(n)); return i == names.at.end() ? -1 : i->second; };
    std::string t = text;
    for (char& c : t) if (c == '\n' || c == '\r') c = many ? ',' : ' ';
    t = trim(t);
    if (t.empty()) return out;
    if (!many) return {{t, find(t)}};
    std::vector<size_t> ends;
    for (size_t i = 0; i < t.size(); ++i) if (t[i] == ',') ends.push_back(i);
    ends.push_back(t.size());
    std::unordered_set<std::string> had;
    for (size_t k = 0, from = 0; k < ends.size(); from = ends[k] + 1, ++k) {
        size_t last = k;
        int row = -1;
        for (size_t e = std::min(ends.size(), k + 8); e-- > k && row < 0;) if ((row = find(trim(t.substr(from, ends[e] - from)))) >= 0) last = e;
        k = last;
        std::string n = trim(t.substr(from, ends[k] - from));
        if (!n.empty() && had.insert(lower(n)).second) out.push_back({std::move(n), row});
    }
    return out;
}
std::vector<Workbook::LinkPart> Workbook::linkParts(const ColumnType& t, const std::string& text) const { return splitLinks(*names(t.target), t.many, text); }
Value Workbook::linkValue(const ColumnType& t, const Value& v, const std::string& shown) const {
    if (v.isBlank() || v.isError()) return v;
    const auto parts = linkParts(t, v.isText() ? v.str() : shown);
    const Sheet* s = sheet(t.target);
    std::vector<std::string> all;
    bool found = false;
    for (auto& p : parts) { found = found || p.row >= 0; all.push_back(p.row >= 0 ? nameAt(*s, p.row) : p.name); }  // written the way that sheet does
    if (!found && !v.isText()) return v;
    if (all.empty()) return {};
    // A plain number stays one, so that lookups by it work
    if (all.size() == 1 && parts[0].row >= 0) if (const Value& n = s->at(parts[0].row, s->primary).value; n.isNumber() && numberToText(n.num()) == all[0]) return n;
    return Value::text(ColumnType::join(all));
}
bool Workbook::linkedTo(int id) const {
    for (auto& [i, s] : sheets_) for (auto& [c, t] : s->colType) if (t.kind == Kind::Link && t.target == id) return true;
    return false;
}
void Workbook::followNames() {
    std::map<int, std::vector<std::pair<int, int>>> users;  // the columns that link to a sheet
    for (auto& [id, s] : sheets_) for (auto& [c, t] : s->colType) if (t.kind == Kind::Link) users[t.target].emplace_back(id, c);
    if (users.empty()) return;
    std::vector<int> todo;
    for (auto& [id, snap] : step_.sheets) if (snap.before && users.count(id)) todo.push_back(id);
    for (size_t k = 0; k < todo.size() && k < 100; ++k) {
        const int id = todo[k];
        const Sheet* now = sheet(id);
        if (!now) continue;
        const Sheet& was = *step_.sheets[id].before;
        auto type = [](const Sheet& s) { const auto i = s.colType.find(s.primary); return i == s.colType.end() ? ColumnType() : i->second; };
        bool look = was.primary != now->primary || !(type(was) == type(*now));
        if (!look) Sheet::diff(was, *now, [&](int, int c, const Cell&, const Cell&) { look = look || c == now->primary; });
        if (!look) continue;
        Names old;
        std::unordered_set<std::string> here;
        was.each({was.nameRows, was.primary, kMaxRows - 1, was.primary}, [&](int r, int, const Cell& x) { if (std::string n = x.value.isError() ? "" : nameAt(was, r); !n.empty() && old.at.try_emplace(lower(n), r).second) old.list.emplace_back(n, r); });
        now->each({now->nameRows, now->primary, kMaxRows - 1, now->primary}, [&](int r, int, const Cell&) { here.insert(lower(nameAt(*now, r))); });
        // A row has a new name if the old one is gone and the new one wasn't there. Rows that only moved have neither.
        std::unordered_map<std::string, std::string> to;
        for (auto& [n, r] : old.list) {
            const Value& v = now->at(r, now->primary).value;
            if (v.isBlank() || v.isError()) continue;
            const std::string next = nameAt(*now, r), a = lower(n), b = lower(next);
            if (!next.empty() && next != n && (a == b || (!here.count(a) && !old.at.count(b)))) to[a] = next;
        }
        if (to.empty()) continue;
        names_.clear();
        for (auto [sid, col] : users[id]) {
            const Sheet& s = *sheets_.at(sid);
            const ColumnType t = s.colType.at(col);
            std::vector<std::pair<int, Value>> hit;
            s.each({s.nameRows, col, kMaxRows - 1, col}, [&, col = col, sid = sid](int r, int, const Cell& x) {
                if (x.formula || x.spilled || x.value.isBlank() || x.value.isError()) return;
                std::vector<std::string> all;
                bool any = false;
                for (auto& p : splitLinks(old, t.many, display(sid, r, col))) { const auto i = to.find(lower(p.name)); any = any || i != to.end(); all.push_back(i != to.end() ? i->second : p.name); }
                if (!any) return;
                const std::string text = ColumnType::join(all);
                if (Value v = linkValue(t, Value::text(text), text); !(v == x.value)) hit.emplace_back(r, v);
            });
            if (hit.empty()) continue;
            Sheet* e = touch(sid);
            for (auto& [r, v] : hit) e->edit(r, col).value = v;
            if (e->primary == col && users.count(sid) && sid != id) todo.push_back(sid);
        }
    }
    names_.clear();
}
int Workbook::addRow(int id, const std::string& name) {
    const Sheet* s = sheet(id);
    const int r = s ? std::max(s->used().r1 + 1, s->nameRows) : -1;
    if (r < 0 || r >= kMaxRows) return -1;
    setInput(id, r, s->primary, name[0] == '=' || name[0] == '\'' ? "'" + name : name);
    return r;
}
void Workbook::setPrimary(int id, int col) {
    const Sheet* s = sheet(id);
    if (!s || col < 0 || col >= kMaxCols || s->primary == col || (s->colType.count(col) && s->colType.at(col).kind == Kind::Encrypted)) return;
    begin();
    touch(id)->primary = col;
    commit();
}

ColumnType Workbook::suggestType(int id, int col, Kind kind) const {
    ColumnType t;
    t.kind = kind;
    if (kind == Kind::Phone) t.format = kPhoneFormats[0];
    if (const Sheet* s = sheet(id)) {
        if (kind == Kind::Date) s->each({s->nameRows, col, kMaxRows - 1, col}, [&](int r, int, const Cell& x) { if (t.format.empty() && x.value.isNumber() && isDateFormat(formatAt(*s, r, col))) t.format = formatAt(*s, r, col); });
        if (t.numeric()) {  // from how the first number looks now
            bool found = false;
            s->each({s->nameRows, col, kMaxRows - 1, col}, [&](int r, int, const Cell& x) { if (!found && x.value.isNumber()) { found = true; t.format = formatAt(*s, r, col); } });
            if (kind != Kind::Currency && t.format.find('%') == t.format.npos && kind == Kind::Percent) t.format.clear();
            if (kind == Kind::Currency && t.format.find_first_of("\"$[\xC2\xE2") == t.format.npos) t.format.clear();
            if (kind == Kind::Decimal && t.format.find('.') == t.format.npos) t.format = t.format.find("#,") == t.format.npos ? "" : "#,##0.00";
        }
        if (kind == Kind::Link) {  // the first other sheet, if possible one that holds something
            t.target = id;
            for (int o : order_) if (o != id && (t.target == id || (sheet(t.target)->used().r1 < 0 && sheet(o)->used().r1 >= 0))) t.target = o;
        }
        if (kind == Kind::Lookup) {  // through the nearest link before it, or else the first one
            for (auto& [c, x] : s->colType) if (x.kind == Kind::Link && sheet(x.target) && (t.via < 0 || c < col)) { t.via = c; t.target = x.target; }
            if (const Sheet* to = sheet(t.target)) {
                const int n = columnsInUse(*this, t.target);
                for (int c = 0; c < n && t.show < 0; ++c) if (c != to->primary && !to->filledCol(c) && !(t.target == id && (c == t.via || c == col)) && !columnTitle(*this, t.target, c).empty()) t.show = c;
                for (int c = 0; c < n && t.show < 0; ++c) if (c != to->primary && !to->filledCol(c) && !(t.target == id && (c == t.via || c == col))) t.show = c;
                if (t.show < 0) t.show = to->primary;
            }
        }
        std::unordered_set<std::string> seen;
        if (t.picks()) s->each({s->nameRows, col, kMaxRows - 1, col}, [&](int r, int, const Cell& x) {
            if (x.value.isBlank() || x.value.isError() || t.options.size() >= 200) return;
            const std::string shown = reveal(id, r, col);
            if (seen.insert(shown).second) for (auto& p : t.parts(shown)) if (p.size() <= 200 && t.option(p) < 0) t.add(p);
        });
    }
    t.tidy();
    return t;
}
int Workbook::misfits(int id, int col, const ColumnType& t) const {
    int n = 0;
    std::unordered_map<std::string, bool> known;
    if (const Sheet* s = sheet(id)) s->each({s->nameRows, col, kMaxRows - 1, col}, [&](int r, int, const Cell& x) {
        if (x.value.isBlank()) return;
        const std::string shown = reveal(id, r, col);
        const Value value = isSealed(x.value) ? Value::text(shown) : x.value;
        if (t.kind == Kind::Link) {
            const auto [k, fresh] = known.try_emplace(shown);
            if (fresh) { k->second = true; for (auto& p : linkParts(t, shown)) k->second = k->second && p.row >= 0; }
            n += !k->second;
            return;
        }
        if (!t.picks()) { n += !t.fits(x.formula ? x.value : t.convert(value, shown)); return; }
        const auto [k, fresh] = known.try_emplace(shown);
        if (fresh) k->second = t.fits(t.convert(value, shown));
        n += !k->second;
    });
    return n;
}
static int choices(const Workbook& wb, const ColumnType& t, const std::string& text) {
    return t.limits() != Limits::Choices || (t.rules.least.empty() && t.rules.most.empty()) ? 0 : int(t.kind == Kind::Link ? wb.linkParts(t, text).size() : t.parts(text).size());
}
int Workbook::ruleBreakers(int id, int col, const ColumnType& t) const {
    const Sheet* s = sheet(id);
    if (!s || t.rules.empty()) return 0;
    int n = 0;
    std::vector<bool> full(s->rowBound());
    s->each({s->nameRows, col, kMaxRows - 1, col}, [&](int r, int, const Cell& x) {
        if (x.value.isBlank()) return;
        full[r] = true;
        const std::string shown = reveal(id, r, col);
        const Value v = x.formula ? x.value : t.convert(isSealed(x.value) ? Value::text(shown) : x.value, shown);
        n += t.fits(v) && t.breaks(v, choices(*this, t, shown));
    });
    if (t.rules.required) s->each({s->nameRows, 0, kMaxRows - 1, kMaxCols - 1}, [&](int r, int, const Cell& x) {
        if (full[r] || (x.value.isBlank() && !x.formula)) return;
        full[r] = true;
        ++n;
    });
    return n;
}
std::optional<std::string> Workbook::wrong(const ColumnType& t, const Value& v, const std::string& text) const {
    if (!t.fits(v)) switch (t.kind) {
        case Kind::Email: return "This doesn't look like an email address.";
        case Kind::Url: return "This doesn't look like a web address.";
        case Kind::Phone: return "This doesn't look like a phone number.";
        case Kind::Date: return "This isn't a date.";
        case Kind::Checkbox: return "This has to be yes or no.";
        case Kind::Whole: return v.isNumber() ? "This has to be a whole number." : "This isn't a number.";
        case Kind::Select: case Kind::MultiSelect: return "This isn't one of the options.";
        case Kind::Text: case Kind::LongText: case Kind::Link: return "This is an error.";
        default: return "This isn't a number.";
    }
    if (t.kind == Kind::Link && sheet(t.target)) for (auto& p : linkParts(t, text)) if (p.row < 0) return "There is no " + p.name + " in " + sheetName(t.target) + ".";
    return t.breaks(v, choices(*this, t, text));
}
std::optional<std::string> Workbook::breaksAt(int id, int r, int c) const {
    const Sheet* s = sheet(id);
    const ColumnType* t = s ? s->rulesAt(r, c) : nullptr;
    if (!t) return {};
    const Value& v = s->at(r, c).value;
    if (v.isBlank() ? !t->rules.required || !s->rowUsed(r) : !t->fits(v)) return {};
    return t->breaks(v, v.isBlank() ? 0 : choices(*this, *t, display(id, r, c)));
}
std::optional<std::string> Workbook::wrongAt(int id, int r, int c) const {
    if (const ColumnType* t = typeAt(id, r, c); t && !valueAt(id, r, c).isBlank()) return wrong(*t, valueAt(id, r, c), display(id, r, c));
    return breaksAt(id, r, c);
}
int Workbook::setColumnType(int id, int col, ColumnType t, const std::map<std::string, std::string>& renamed) {
    if (!sheet(id) || col < 0 || col >= kMaxCols) return 0;
    {
        const auto now = sheet(id)->colType.find(col);
        const bool was = now != sheet(id)->colType.end() && now->second.kind == Kind::Encrypted;
        if (was && t.kind == Kind::Encrypted) t.format = now->second.format;
        else if (was && !vault_.open(now->second.format)) return -1;
        else if (t.kind == Kind::Encrypted) {
            if (encrypts()) t.format = lockNow();
            if (!vault_.open(t.format) || !whyNotEncrypt(id, col).empty()) return -1;
        }
    }
    t.tidy();
    begin();
    std::optional<Quiet> quiet(std::in_place, *this);  // a new type isn't a change to every row
    Sheet* s = touch(id);
    const auto was = s->colType.find(col);
    const ColumnType old = was == s->colType.end() ? ColumnType() : was->second;
    ColumnType reader = old;  // splits a cell into its options
    if (!old.picks()) { reader.kind = t.kind; for (auto& [a, b] : renamed) reader.options.push_back({a, 0}); }
    std::map<std::string, std::string> names;
    for (auto& [a, b] : renamed) names[lower(trim(a))] = trim(b);
    std::vector<std::pair<int, Value>> hit;
    std::unordered_map<std::string, Value> known;
    const bool opens = old.kind == Kind::Encrypted && t.kind != Kind::Encrypted;
    if (t.kind == Kind::Encrypted) {
        if (old.kind != Kind::Encrypted) {
            s->each({s->nameRows, col, kMaxRows - 1, col}, [&](int r, int, const Cell& x) {
                if (!x.spilled && !x.value.isBlank() && !x.value.isError() && !isSealed(x.value)) hit.emplace_back(r, Value::text(*vault_.seal(t.format, plainText(*s, r, col))));
                else if (x.formula || x.rich) hit.emplace_back(r, x.value);
            });
            forget(id, col);
            if (s->primary == col) for (int c = 0, n = columnsInUse(*this, id); c < n; ++c) if (c != col && !s->filledCol(c) && !(s->colType.count(c) && s->colType.at(c).kind == Kind::Encrypted)) { s->primary = c; break; }
        }
    } else if (t.kind != Kind::Any || opens) s->each({s->nameRows, col, kMaxRows - 1, col}, [&](int r, int, const Cell& cell) {
        if (cell.formula || cell.spilled || cell.value.isBlank()) return;
        Cell x = cell;
        std::string shown = display(id, r, col);
        if (isSealed(x.value)) {
            const auto plain = opens ? vault_.reveal(x.value.str()) : std::nullopt;
            if (!plain) return;  // it stays as it is
            shown = *plain;
            x.value = Value::text(shown);
            if (t.kind == Kind::Any) {  // a number again, if that loses nothing
                const Value n = parseInput(shown).value;
                hit.emplace_back(r, !n.isText() && !n.isError() && valueToText(n) == shown ? n : x.value);
                return;
            }
        }
        if (!t.picks()) { if (Value v = t.kind == Kind::Link ? linkValue(t, x.value, shown) : t.convert(x.value, shown); !(v == cell.value) || (x.rich && t.kind != Kind::LongText)) hit.emplace_back(r, v); return; }
        const auto [k, fresh] = known.try_emplace(shown);
        if (fresh) {
            Value v = x.value.isText() ? x.value : Value::text(shown);
            if (!names.empty()) {
                auto parts = reader.parts(shown);
                for (auto& p : parts) if (const auto n = names.find(lower(p)); n != names.end()) p = n->second;
                v = Value::text(ColumnType::join(parts));
            }
            k->second = x.value.isError() ? x.value : t.convert(v, valueToText(v));
        }
        if (!(k->second == cell.value) || x.rich) hit.emplace_back(r, k->second);
    });
    for (auto& [r, v] : hit) { Cell& x = s->edit(r, col); x.value = v; x.rich = nullptr; if (t.kind == Kind::Encrypted) x.formula = nullptr; }
    if (t == ColumnType()) s->colType.erase(col); else s->colType[col] = t;
    if (t.kind == Kind::Date || t.numeric()) restyle(id, {0, col, kMaxRows - 1, col}, [&](Style& x) { x.format = t.format; });
    if (!names.empty()) for (auto& c : s->view.colors) if (c.col == col) if (const auto n = names.find(c.value); n != names.end()) c.value = lower(n->second);
    if (!names.empty()) for (auto& f : s->forms) f.rename(col, names);
    if (!names.empty()) reports_.renameOptions(id, col, names);
    if (!names.empty()) for (auto& f : faces_) for (auto& p : f.pages) {
        if (p.sheet == id) { renameOptions(p.filter, col, names); for (auto& x : p.items) renameOptions(x.when, col, names); }
        for (auto& x : p.items) if (x.type == PageItem::Plot && x.chart.sheet == id) renameOptions(x.chart.filter, col, names);
        for (auto& x : p.filters) if (const auto* u = x.use(id); u && u->col == col) for (size_t i = 0, n = x.values.size(); i < n; ++i) if (const auto now = names.find(lower(x.values[i])); now != names.end()) {
            if (x.uses.size() == 1) x.values[i] = now->second; else x.values.push_back(now->second);  // other sheets may still have the old name
        }
    }
    quiet.reset();
    commit();
    return misfits(id, col, t) + ruleBreakers(id, col, t);
}
void Workbook::setFreeze(int id, int rows, int cols) {
    begin();
    if (Sheet* s = touch(id)) { s->freezeRows = std::clamp(rows, 0, 100); s->freezeCols = std::clamp(cols, 0, 100); }
    commit();
}

void Workbook::setForms(int id, std::vector<Form> forms) {
    if (forms.size() > size_t(kMaxForms)) forms.resize(kMaxForms);
    for (auto& f : forms) {
        std::erase_if(f.items, [](auto& q) { return !q.section && (q.col < 0 || q.col >= kMaxCols); });
        if (f.items.size() > size_t(kMaxFormItems)) f.items.resize(kMaxFormItems);
        if (f.name.empty()) f.name = "Form";
    }
    begin();
    if (Sheet* s = touch(id)) s->forms = std::move(forms);
    commit();
}
static void dropReports(Interfaces& all, const Reports& r) {
    for (auto& f : all) for (auto& p : f.pages) std::erase_if(p.items, [&](const PageItem& x) { return x.type == PageItem::Show && !r.find(x.report); });
    for (auto& f : all) for (auto& p : f.pages) if (!p.filters.empty()) {
        for (auto& x : p.filters) {
            std::erase_if(x.uses, [&](auto& u) { return u.field && !r.field(u.field); });
            std::erase_if(x.skips, [&](int id) { return !r.find(id); });
        }
        std::erase_if(p.filters, [](auto& x) { return x.uses.empty(); });
    }
}
void Workbook::setReports(Reports all) {
    all.tidy();
    begin();
    reports_ = std::move(all);
    dropReports(faces_, reports_);
    commit();
}
void Workbook::setInterfaces(Interfaces all) {
    dropReports(all, reports_);
    tidyInterfaces(all);
    begin();
    faces_ = std::move(all);
    commit();
}
void Workbook::remapPages(int id, const std::function<int(int)>& fn) { reports_.remap(id, fn); for (auto& f : faces_) for (auto& p : f.pages) p.remap(id, fn); }
void Workbook::setView(int id, View v) {
    auto fix = [](std::vector<Condition>& l) { std::erase_if(l, [](auto& c) { return c.col < 0 || c.col >= kMaxCols; }); };
    fix(v.conditions);
    for (auto& s : v.sets) fix(s.conditions);
    std::erase_if(v.groupBy, [](auto& g) { return g.col < 0 || g.col >= kMaxCols; });
    if (v.groupBy.size() > kMaxGroupBy) v.groupBy.resize(kMaxGroupBy);
    std::erase_if(v.sortBy, [](auto& s) { return s.col < 0 || s.col >= kMaxCols; });
    if (v.sortBy.size() > kMaxSortBy) v.sortBy.resize(kMaxSortBy);
    std::erase_if(v.colors, [](auto& c) { return c.col < 0 || c.col >= kMaxCols; });
    std::erase_if(v.summaries, [](auto& s) { return s.col < 0 || s.col >= kMaxCols || s.calc == Calc::None; });
    if (v.empty()) v.all = true;
    begin();
    if (Sheet* s = touch(id)) s->view = std::move(v);
    commit();
}

void Workbook::insertLines(int id, bool rows, int at, int count) { insertLines(id, rows, at, count, nullptr); }
void Workbook::insertLines(int id, bool rows, int at, int count, const std::vector<Axis::Run>* ids) {
    if (count == 0 || !sheet(id)) return;
    begin();
    {
    Quiet quiet(*this);
    unspill(id);
    LineOp op;
    op.kind = count > 0 ? LineOp::Insert : LineOp::Delete; op.sheet = id; op.rows = rows; op.at = at; op.count = std::abs(count);
    op.before = rows ? sheet(id)->rowIds : sheet(id)->colIds;
    touch(id)->shift(rows, at, count, ids);
    op.after = rows ? sheet(id)->rowIds : sheet(id)->colIds;
    step_.ops.push_back(std::move(op));
    if (!rows) remapLookups([&](int c) { return c < at ? c : count < 0 && c < at - count ? -1 : c + count < kMaxCols ? c + count : -1; }, id);
    if (!rows) remapPages(id, [&](int c) { return c < at ? c : count < 0 && c < at - count ? -1 : c + count < kMaxCols ? c + count : -1; });
    // Every formula that points past the change has to follow it.
    for (int sid : order_) {
        std::vector<std::tuple<int, int, ExprPtr>> hit;
        sheets_[sid]->each({0, 0, kMaxRows - 1, kMaxCols - 1}, [&](int r, int c, const Cell& x) {
            if (!x.formula) return;
            if (auto n = shiftRefs(x.formula, id, sid, rows, at, count); n != x.formula) hit.emplace_back(r, c, n);
        });
        if (hit.empty()) continue;
        Sheet* s = touch(sid);
        for (auto& [r, c, n] : hit) s->edit(r, c).formula = n;
    }
    }
    commit();
}
bool Workbook::moveColumns(int id, int from, int count, int to, int* changed) {
    if (changed) *changed = 0;
    if (!sheet(id) || count < 1 || from < 0 || to < 0 || from == to || from + count > kMaxCols || to + count > kMaxCols) return false;
    // Answers can only be compared after a whole step, so an open one that is still empty waits
    const bool open = depth_ == 1 && step_.sheets.empty() && order_ == step_.orderBefore && scripts_ == step_.scriptsBefore && faces_ == step_.facesBefore && reports_ == step_.reportsBefore;
    const bool compare = changed && (!depth_ || open);
    if (compare) depth_ = 0;
    struct Again { Workbook* w; ~Again() { if (w) w->begin(); } } again{compare && open ? this : nullptr};
    const auto at = [=](int c) { return movedCol(c, from, count, to); };
    struct Was { int sheet, row, col; Value value; };
    std::vector<Was> was;
    if (compare) {
        for (int sid : order_) sheet(sid)->each({0, 0, kMaxRows - 1, kMaxCols - 1}, [&](int r, int c, const Cell& x) {
            if (!x.formula) return;
            bool steady = true;
            visit(x.formula, [&](const Expr& e) { steady = steady && !(e.kind == K::Call && isUnsteady(e.text)); });
            if (steady) was.push_back({sid, r, c, x.value});
        });
        if (!volatile_.empty()) {  // what follows an answer that changes by itself can't tell either
            recalcVolatile();
            std::erase_if(was, [&](const Was& w) { return !(valueAt(w.sheet, w.row, w.col) == w.value); });
        }
    }
    begin();
    {
    Quiet quiet(*this);
    unspill(id);
    LineOp op;
    op.kind = LineOp::Move; op.sheet = id; op.rows = false; op.at = from; op.count = count; op.to = to;
    op.before = sheet(id)->colIds;
    touch(id)->moveCols(from, count, to);
    op.after = sheet(id)->colIds;
    step_.ops.push_back(std::move(op));
    remapLookups(at, id);
    remapPages(id, at);
    for (int sid : order_) {
        std::vector<std::tuple<int, int, ExprPtr>> hit;
        sheets_[sid]->each({0, 0, kMaxRows - 1, kMaxCols - 1}, [&](int r, int c, const Cell& x) {
            if (!x.formula) return;
            if (auto n = moveRefs(x.formula, id, sid, from, count, to); n != x.formula) hit.emplace_back(r, c, n);
        });
        if (hit.empty()) continue;
        Sheet* s = touch(sid);
        for (auto& [r, c, n] : hit) s->edit(r, c).formula = n;
    }
    }
    commit();
    for (auto& w : was) *changed += !(valueAt(w.sheet, w.row, w.sheet == id ? at(w.col) : w.col) == w.value);
    return true;
}
void Workbook::setNameRows(int id, int rows) {
    begin();
    if (Sheet* s = touch(id)) s->nameRows = std::clamp(rows, 0, 100);
    commit();
}
bool Workbook::rowToTitles(int id, int row, std::string* why, int* kept) {
    auto no = [&](const std::string& m) { if (why) *why = m; return false; };
    const Sheet* s = sheet(id);
    const bool open = depth_ == 1 && step_.sheets.empty() && order_ == step_.orderBefore && scripts_ == step_.scriptsBefore;
    if (!s || row < 0 || row >= kMaxRows || (depth_ && !open)) return no("That row can't become titles now.");
    // Checking the answers takes whole steps, so an open one that is still empty waits
    if (open) depth_ = 0;
    struct Again { Workbook* w; ~Again() { if (w) w->begin(); } } again{open ? this : nullptr};
    const std::string name = "Row " + std::to_string(row + 1);
    std::map<int, std::string> titles;
    int other = 0, from = row;
    std::string bad;
    s->each({row, 0, row, kMaxCols - 1}, [&](int r, int c, const Cell& x) {
        if ((x.value.isBlank() && !x.formula) || s->filledCol(c)) return;
        const std::string t = trim(display(id, r, c));
        if (bad.empty() && (x.formula || x.spilled)) bad = cellName(r, c) + " holds a formula, and a title can't. Type the name itself there first.";
        else if (bad.empty() && toU32(t).size() > 200) bad = "The text in " + cellName(r, c) + " is too long for a title.";
        if (t.empty()) return;
        if (const auto had = s->colTitle.find(c); had == s->colTitle.end()) titles[c] = t; else other += lower(had->second) != lower(t);
    });
    if (!bad.empty()) return no(bad);
    if (titles.empty() && !other && row >= s->nameRows) return no(name + " is empty.");
    // Empty rows above the names go too
    bool above = false;
    s->each({0, 0, row - 1, kMaxCols - 1}, [&](int, int, const Cell& x) { above = above || !x.value.isBlank() || x.formula; });
    if (!above) from = 0;
    const int count = row - from + 1;

    // Formulas have to give the same answers without the row. Those that change by themselves can't tell
    struct Was { int sheet, row, col; Value value; };
    auto place = [&](int sid, int r, int c) { return (sid == id ? "" : quoteSheet(sheetName(sid)) + "!") + cellName(r, c); };
    std::vector<Was> all;
    for (int sid : order_) sheet(sid)->each({0, 0, kMaxRows - 1, kMaxCols - 1}, [&](int r, int c, const Cell& x) {
        if (!x.formula || !bad.empty()) return;
        bool steady = true;
        visit(x.formula, [&](const Expr& e) {
            steady = steady && !(e.kind == K::Call && isUnsteady(e.text));
            if ((e.kind != K::Ref && e.kind != K::Range) || e.wholeCols || (e.sheet ? e.sheet : sid) != id) return;
            const Range g = e.range();
            if (g.r0 >= from && g.r1 <= row) bad = place(sid, r, c);
        });
        if (steady) all.push_back({sid, r, c, x.value});
    });
    if (!bad.empty()) return no(name + " has to stay, because the formula in " + bad + " uses it.");
    if (!volatile_.empty()) {
        recalcVolatile();
        std::erase_if(all, [&](const Was& w) { return !(valueAt(w.sheet, w.row, w.col) == w.value); });
    }

    auto redo = redo_;
    begin();
    deleteLines(id, true, from, count);
    Sheet* e = touch(id);
    for (auto& [c, t] : titles) setColumnTitle(id, c, t);
    e->nameRows = 0;
    if (e->freezeRows > from) e->freezeRows = std::max(from, e->freezeRows - count);  // titles always stay in view
    commit();
    for (auto& w : all) {
        const int r = w.sheet == id && w.row > row ? w.row - count : w.row;
        if (valueAt(w.sheet, r, w.col) == w.value) continue;
        undo();
        redo_ = std::move(redo);
        return no(name + " has to stay, because the formula in " + place(w.sheet, w.row, w.col) + " would give another answer without it.");
    }
    if (kept) *kept = other;
    return true;
}
void Workbook::deleteRows(int id, const std::vector<std::pair<int, int>>& blocks) {
    if (blocks.empty() || !sheet(id)) return;
    begin();
    {
    Quiet quiet(*this);
    unspill(id);
    AxisPtr axis = sheet(id)->rowIds;
    for (auto b = blocks.rbegin(); b != blocks.rend(); ++b) {
        LineOp op;
        op.kind = LineOp::Delete; op.sheet = id; op.rows = true; op.at = b->first; op.count = b->second;
        op.before = axis;
        auto a = std::make_shared<Axis>(*axis);
        a->erase(b->first, b->second);
        op.after = axis = std::move(a);
        step_.ops.push_back(std::move(op));
    }
    touch(id)->dropRows(blocks);
    sheets_[id]->rowIds = axis;
    for (int sid : order_) {
        std::vector<std::tuple<int, int, ExprPtr>> hit;
        sheets_[sid]->each({0, 0, kMaxRows - 1, kMaxCols - 1}, [&](int r, int c, const Cell& x) {
            if (!x.formula) return;
            ExprPtr n = x.formula;
            for (auto b = blocks.rbegin(); b != blocks.rend(); ++b) n = shiftRefs(n, id, sid, true, b->first, -b->second);
            if (n != x.formula) hit.emplace_back(r, c, n);
        });
        if (hit.empty()) continue;
        Sheet* s = touch(sid);
        for (auto& [r, c, n] : hit) s->edit(r, c).formula = n;
    }
    }
    commit();
}
void Workbook::deleteLines(int id, bool rows, int at, int count) { insertLines(id, rows, at, -count); }

void Workbook::sortRange(int id, const Range& g0, int byCol, bool asc) {
    Sheet* cur = sheets_.count(id) ? sheets_[id].get() : nullptr;
    if (!cur) return;
    begin();
    unspill(id);
    Range g = g0;
    g.r1 = std::min(g.r1, std::max(g.r0, cur->rowBound() - 1));
    g.c1 = std::min(g.c1, std::max(g.c0, cur->colCount() - 1));
    std::vector<int> rows;
    std::vector<Value> by;
    std::unordered_map<std::string, Value> known;
    for (int r = g.r0; r <= g.r1; ++r) {
        rows.push_back(r);
        const Value& v = masked(cur->at(r, byCol).value);
        const ColumnType* t = cur->typeAt(r, byCol);
        if (t && t->picks() && v.isText()) { const auto [k, fresh] = known.try_emplace(v.str()); if (fresh) k->second = t->order(v); by.push_back(k->second); }
        else if (t && t->kind == Kind::Checkbox && v.isBlank()) {  // not checked, unless the whole row is empty
            bool any = false;
            for (int c = g.c0; c <= g.c1 && !any; ++c) any = !cur->at(r, c).value.isBlank();
            by.push_back(any ? t->order(v) : v);
        } else by.push_back(v);
    }
    std::stable_sort(rows.begin(), rows.end(), [&](int a, int b) {
        const Value &x = by[a - g.r0], &y = by[b - g.r0];
        if (x.isBlank() || y.isBlank()) return !x.isBlank() && y.isBlank();  // blanks last, either way
        const int c = compareValues(x, y);
        return asc ? c < 0 : c > 0;
    });
    reorder(id, g, rows, holdsRows(*cur, g));
    commit();
}
// Puts the rows `rows` in the block, from its top down
void Workbook::reorder(int id, const Range& g, const std::vector<int>& rows, bool whole) {
    std::optional<Quiet> quiet;
    if (whole) quiet.emplace(*this);  // whole rows: each keeps its history
    Sheet* s = touch(id);
    const Sheet old = *s;
    LineOp op;
    op.kind = LineOp::Reorder; op.sheet = id; op.at = g.r0; op.count = int(rows.size()); op.from = rows; op.c0 = g.c0; op.c1 = g.c1; op.whole = whole;
    op.before = s->rowIds;
    if (whole && !rows.empty()) { auto a = std::make_shared<Axis>(*s->rowIds); a->reorder(g.r0, rows); s->rowIds = std::move(a); }
    op.after = s->rowIds;
    step_.ops.push_back(std::move(op));
    // Borders stay where they are, as in Excel, so a line under the header or around a table isn't scattered
    std::map<std::pair<int, int>, int> mixed;
    auto withLines = [&](int look, int lines) {
        if (style(look).borders == style(lines).borders) return look;
        const auto [k, fresh] = mixed.try_emplace({look, lines});
        if (fresh) { Style n = style(look); n.borders = style(lines).borders; k->second = internStyle(n); }
        return k->second;
    };
    for (int i = 0; i < int(rows.size()); ++i) {
        const int to = g.r0 + i, from = rows[i];
        if (to == from) continue;
        for (int c = g.c0; c <= g.c1; ++c) {
            Cell x = old.at(from, c);
            if (x.formula) x.formula = offsetRefs(x.formula, to - from, 0);
            if (const int look = old.styleAt(from, c), n = withLines(look, old.styleAt(to, c)); n != look) x.style = n;
            s->set(to, c, std::move(x));
        }
        if (quiet) s->setLog(to, old.logAt(from));
    }
}

void Workbook::copyCells(int from, const Range& g, int to, int r0, int c0) {
    const Sheet* src = sheet(from);
    if (!src || !sheet(to)) return;
    const Sheet old = *src;
    begin();
    makeRoom(to, lastNeeded(old, g, to, c0));
    Sheet* s = touch(to);
    // Clear what the copy covers, then write only the cells that hold something.
    std::vector<std::pair<int, int>> gone;
    s->each({r0, c0, std::min(r0 + g.r1 - g.r0, kMaxRows - 1), std::min(c0 + g.c1 - g.c0, kMaxCols - 1)}, [&](int r, int c, const Cell&) { gone.emplace_back(r, c); });
    for (auto [r, c] : gone) s->edit(r, c) = {};
    old.each(g, [&](int r, int c, const Cell& x) {
        const int nr = r - g.r0 + r0, nc = c - g.c0 + c0;
        if (nr >= kMaxRows || nc >= kMaxCols) return;
        Cell n = x;
        if (x.spilled) {  // comes along with its formula; without it, only the value does
            const auto k = filledBy(from, r, c);
            n.spilled = false;
            if (k && g.contains(keyRow(*k), keyCol(*k))) n.value = Value();
        }
        if (n.formula) n.formula = offsetRefs(n.formula, nr - r, nc - c);
        s->set(nr, nc, std::move(n));
    });
    commit();
}

void Workbook::copyRows(int from, const std::vector<int>& rows, int c0, int c1, int to, const std::vector<int>& dest, int at, bool valuesOnly) {
    const Sheet* src = sheet(from);
    if (!src || !sheet(to) || rows.size() != dest.size()) return;
    const Sheet old = *src;
    const std::unordered_set<int> taken(rows.begin(), rows.end());
    c1 = std::min(c1, kMaxCols - 1 - at + c0);
    begin();
    if (!rows.empty()) makeRoom(to, lastNeeded(old, {*std::min_element(rows.begin(), rows.end()), c0, *std::max_element(rows.begin(), rows.end()), c1}, to, at));
    Sheet* s = touch(to);
    for (size_t i = 0; i < rows.size(); ++i) {
        const int r = rows[i], nr = dest[i];
        if (nr < 0 || nr >= kMaxRows) continue;
        for (int c = c0; c <= c1 && (c < old.colCount() || c - c0 + at < s->colCount()); ++c) {
            const int nc = c - c0 + at;
            Cell n = old.at(r, c);
            if (n.spilled) {  // as in copyCells
                const auto k = valuesOnly ? std::nullopt : filledBy(from, r, c);
                n.spilled = false;
                if (k && taken.count(keyRow(*k)) && keyCol(*k) >= c0 && keyCol(*k) <= c1) n.value = Value();
            }
            if (valuesOnly) { n.formula = nullptr; n.style = s->at(nr, nc).style; }
            if (n.formula) n.formula = offsetRefs(n.formula, nr - r, nc - c);
            s->set(nr, nc, std::move(n));
        }
    }
    commit();
}

void Workbook::moveCells(int from, const Range& g0, int to, int r0, int c0) {
    Range g = g0;
    if (!sheet(from) || !sheet(to) || (from == to && g.r0 == r0 && g.c0 == c0)) return;
    if (r0 + g.r1 - g.r0 >= kMaxRows || c0 + g.c1 - g.c0 >= kMaxCols) return;
    begin();
    if (const int own = rowColumnsAt(to), last = lastNeeded(*sheet(from), g, to, c0); own >= 0 && last >= own) {
        if (from == to && g.c1 >= own) g.c1 = own - 1;  // what Cells fills in stays
        makeRoom(to, last);
    }
    const int dr = r0 - g.r0, dc = c0 - g.c0;
    const Range dest{r0, c0, r0 + g.r1 - g.r0, c0 + g.c1 - g.c0};
    const bool wholeCols = g.r0 == 0 && g.r1 == kMaxRows - 1;
    const bool wholeRows = !wholeCols && holdsRows(*sheet(from), g) && holdsRows(*sheet(to), dest);
    std::optional<Quiet> quiet;
    if (wholeRows || (wholeCols && from == to)) quiet.emplace(*this);
    unspill(from);
    if (to != from) unspill(to);
    std::vector<std::tuple<int, int, Cell>> moved;
    sheets_[from]->each(g, [&](int r, int c, const Cell& x) { moved.emplace_back(r, c, x); });
    Sheet* a = touch(from);
    for (auto& [r, c, x] : moved) a->edit(r, c) = {};
    Sheet* b = touch(to);
    std::vector<std::pair<int, int>> gone;
    b->each(dest, [&](int r, int c, const Cell&) { gone.emplace_back(r, c); });
    for (auto [r, c] : gone) b->edit(r, c) = {};
    for (auto& [r, c, x] : moved) {
        if (x.formula && from != to)  // references to its old sheet now need that sheet's name
            x.formula = mapRefs(x.formula, [&](const ExprPtr& e) -> ExprPtr {
                if (e->sheet) return e;
                auto n = std::make_shared<Expr>(*e);
                n->sheet = from;
                return n;
            });
        b->set(r + dr, c + dc, x);
    }
    if (wholeRows) {  // rows take their history along
        std::vector<RowLog> logs;
        for (int r = g.r0; r <= g.r1; ++r) { logs.push_back(a->logAt(r)); a->setLog(r, {}); }
        for (int r = g.r0; r <= g.r1; ++r) b->setLog(r + dr, logs[r - g.r0]);
    }
    if (!quiet) quiet.emplace(*this);  // formulas that follow the cells aren't a change to their rows
    if (wholeCols) {  // whole columns take their titles and descriptions along
        std::map<int, std::string> titles, abouts;
        for (int c = g.c0; c <= g.c1; ++c) if (auto t = a->colTitle.extract(c)) titles[c + dc] = t.mapped();
        for (int c = dest.c0; c <= dest.c1; ++c) b->colTitle.erase(c);
        for (auto& [c, t] : titles) b->colTitle[c] = t;
        for (int c = g.c0; c <= g.c1; ++c) if (auto t = a->colAbout.extract(c)) abouts[c + dc] = t.mapped();
        for (int c = dest.c0; c <= dest.c1; ++c) b->colAbout.erase(c);
        for (auto& [c, t] : abouts) b->colAbout[c] = t;
        const bool inside = a->primary >= g.c0 && a->primary <= g.c1;
        if (inside) { const int p = a->primary; if (a == b) a->primary = p + dc; else a->primary = 0; }
        std::map<int, ColumnType> types;
        for (int c = g.c0; c <= g.c1; ++c) if (auto t = a->colType.extract(c)) types[c + dc] = t.mapped();
        for (int c = dest.c0; c <= dest.c1; ++c) b->colType.erase(c);
        for (auto& [c, t] : types) b->colType[c] = t;
        remapLookups([&](int c) { return c >= g.c0 && c <= g.c1 ? (a == b ? c + dc : -1) : a == b && c >= dest.c0 && c <= dest.c1 ? -1 : c; }, from);
        for (auto& [c, t] : b->colType) if (t.kind == Kind::Lookup && t.via >= 0) {
            const bool came = c >= dest.c0 && c <= dest.c1;  // from the other sheet, if there are two
            if (a == b || came) t.via = t.via >= g.c0 && t.via <= g.c1 ? t.via + dc : a != b || (t.via >= dest.c0 && t.via <= dest.c1) ? -1 : t.via;
            else if (t.via >= dest.c0 && t.via <= dest.c1) t.via = -1;
        }
        if (a != b) for (auto& [c, t] : a->colType) if (t.kind == Kind::Lookup && t.via >= g.c0 && t.via <= g.c1) t.via = -1;
        const auto to = [&](int c) { return c >= g.c0 && c <= g.c1 ? (a == b ? c + dc : -1) : a == b && c >= dest.c0 && c <= dest.c1 ? -1 : c; };
        if (a == b) { const auto cut = a->sync.skipped; a->sync.remap(to); a->sync.skipped = cut; } else a->sync.remap(to);
        a->view.remap(to);
        remapForms(a->forms, to);
        remapPages(from, to);
    }
    // References to cells that moved follow them.
    for (int sid : order_) {
        std::vector<std::tuple<int, int, ExprPtr>> hit;
        sheets_[sid]->each({0, 0, kMaxRows - 1, kMaxCols - 1}, [&](int r, int c, const Cell& x) {
            if (!x.formula) return;
            auto n = mapRefs(x.formula, [&](const ExprPtr& e) -> ExprPtr {
                if ((e->sheet ? e->sheet : sid) != from || !g.contains(e->range())) return e;
                auto m = std::make_shared<Expr>(*e);
                m->a.row += dr; m->a.col += dc; m->b.row += dr; m->b.col += dc;
                m->sheet = to == sid ? 0 : to;
                return m;
            });
            if (n != x.formula) hit.emplace_back(r, c, n);
        });
        if (hit.empty()) continue;
        Sheet* s = touch(sid);
        for (auto& [r, c, n] : hit) s->edit(r, c).formula = n;
    }
    quiet.reset();
    commit();
}

void Workbook::fill(int id, const Range& from, const Range& to, const std::vector<int>& rows) {
    if (!sheet(id) || (!rows.empty() && (std::min(from.r0, to.r0) < 0 || std::max(from.r1, to.r1) >= int(rows.size())))) return;
    auto row = [&](int i) { return rows.empty() ? i : rows[i]; };
    begin();
    if (to.c1 > from.c1 && !sheet(id)->filledCol(from.c1)) makeRoom(id, to.c1);
    Sheet* s = touch(id);
    const Sheet old = *s;
    const bool down = to.r1 > from.r1 || to.r0 < from.r0;
    const int n = down ? from.r1 - from.r0 + 1 : from.c1 - from.c0 + 1;
    const int lines = down ? from.c1 - from.c0 + 1 : from.r1 - from.r0 + 1;
    for (int l = 0; l < lines; ++l) {
        auto src = [&](int i) -> const Cell& { return down ? old.at(row(from.r0 + i), from.c0 + l) : old.at(row(from.r0 + l), from.c0 + i); };
        // Two or more numbers in even steps carry on; so does a single date.
        bool series = true;
        double step = 0;
        for (int i = 0; i < n; ++i) series = series && src(i).value.isNumber() && !src(i).formula;
        if (series && n > 1) {
            step = src(1).value.num() - src(0).value.num();
            for (int i = 2; i < n; ++i) series = series && std::abs(src(i).value.num() - src(i - 1).value.num() - step) < 1e-9 * std::max(1.0, std::abs(step));
        } else if (series) {
            const int st = down ? old.styleAt(row(from.r0), from.c0 + l) : old.styleAt(row(from.r0 + l), from.c0);
            step = isDateFormat(style(st).format) && src(0).value.num() >= 1 ? 1 : 0;
        }
        const int lo = down ? to.r0 - from.r0 : to.c0 - from.c0, hi = down ? to.r1 - from.r0 : to.c1 - from.c0;
        for (int i = lo; i <= hi; ++i) {
            if (i >= 0 && i < n) continue;
            const int k = ((i % n) + n) % n;
            Cell x = src(k);
            x.spilled = false;
            if (x.formula) x.formula = down ? offsetRefs(x.formula, row(from.r0 + i) - row(from.r0 + k), 0) : offsetRefs(x.formula, 0, i - k);
            else if (series && step != 0) x.value = Value::number(src(0).value.num() + step * i);
            if (down) s->set(row(from.r0 + i), from.c0 + l, std::move(x)); else s->set(row(from.r0 + l), from.c0 + i, std::move(x));
        }
    }
    commit();
}

// ---- reading ----

std::string Workbook::inputText(int id, int r, int c) const {
    const Sheet* s = sheet(id);
    if (!s) return {};
    const Cell& x = s->at(r, c);
    if (isSealed(x.value)) return kMask;
    if (x.formula) return "=" + printFormula(x.formula, [this](int i) { return sheetName(i); });
    if (const ColumnType* t = s->typeAt(r, c); t && t->textual() && x.value.isText()) return x.value.str()[0] == '=' || x.value.str()[0] == '\'' ? "'" + x.value.str() : x.value.str();
    return editText(x.value, formatAt(*s, r, c));
}
std::string Workbook::display(int id, int r, int c, bool* red) const {
    const Sheet* s = sheet(id);
    return s ? formatValue(s->at(r, c).value, formatAt(*s, r, c), red) : std::string();
}

static bool matches(const std::string& hay, const std::string& needle, bool whole) { return whole ? hay == needle : hay.find(needle) != hay.npos; }
std::vector<CellKey> Workbook::find(int id, const std::string& text, bool matchCase, bool whole) const {
    std::vector<CellKey> out;
    const Sheet* s = sheet(id);
    if (!s || text.empty()) return out;
    const std::string t = matchCase ? text : lower(text);
    s->each({0, 0, kMaxRows - 1, kMaxCols - 1}, [&](int r, int c, const Cell& x) {
        if ((x.value.isBlank() && !x.formula) || isSealed(x.value)) return;
        std::string a = display(id, r, c), b = x.formula ? inputText(id, r, c) : std::string();
        if (!matchCase) { a = lower(a); b = lower(b); }
        if (matches(a, t, whole) || (x.formula && matches(b, t, whole))) out.push_back(key(id, r, c));
    });
    std::sort(out.begin(), out.end());
    return out;
}
int Workbook::replaceAll(int id, const std::string& text, const std::string& with, bool matchCase, bool whole) {
    int n = 0;
    begin();
    const std::string t = matchCase ? text : lower(text);
    for (CellKey k : find(id, text, matchCase, whole)) {
        if (sheet(id)->at(keyRow(k), keyCol(k)).spilled || sheet(id)->filledCol(keyCol(k))) continue;
        const std::string in = inputText(id, keyRow(k), keyCol(k));
        const std::string hay = matchCase ? in : lower(in);
        std::string o;
        if (hay.size() != in.size()) continue;  // letters whose small form is a different length
        if (whole) { if (hay != t) continue; o = with; }
        else {
            size_t p = 0;
            for (size_t q; (q = hay.find(t, p)) != hay.npos; p = q + t.size()) o += in.substr(p, q - p) + with;
            if (!p) continue;
            o += in.substr(p);
        }
        const auto rich = sheet(id)->at(keyRow(k), keyCol(k)).rich;
        if (setInput(id, keyRow(k), keyCol(k), o)) continue;
        ++n;
        if (rich && !whole) if (std::string f = richReplace(*rich, text, with, matchCase); !f.empty()) {  // keeps its formatting
            Cell x = sheet(id)->at(keyRow(k), keyCol(k));
            if (x.value.isText() && richToPlain(f) == x.value.str()) { x.rich = std::make_shared<const std::string>(std::move(f)); setCell(id, keyRow(k), keyCol(k), x); }
        }
    }
    commit();
    return n;
}

// ---- links between cells ----

size_t Workbook::RangeHash::operator()(const RangeKey& k) const {
    uint64_t h = uint64_t(k.sheet) * 0x9E3779B97F4A7C15ull;
    for (int v : {k.r.r0, k.r.c0, k.r.r1, k.r.c1}) h = (h ^ uint64_t(v)) * 0x100000001B3ull + (h >> 29);
    return size_t(h);
}
static uint64_t tile(int sheet, int r, int c) { return key(sheet, r >> 7, c); }

void Workbook::link(CellKey k, const ExprPtr& e, bool on) {
    const int own = keySheet(k);
    bool vol = false, cust = false, rove = false, unsteady = false;
    visit(e, [&](const Expr& x) {
        if (x.kind == K::Call) { vol = vol || isVolatile(x.text); cust = cust || !findBuiltin(x.text); rove = rove || isRoving(x.text); unsteady = unsteady || isUnsteady(x.text); return; }
        if (x.kind != K::Ref && x.kind != K::Range) return;
        const int s = x.sheet ? x.sheet : own;
        if (x.kind == K::Ref) {
            const CellKey t = key(s, x.a.row, x.a.col);
            if (on) cellUsers_[t].insert(k);
            else if (auto i = cellUsers_.find(t); i != cellUsers_.end()) { i->second.erase(k); if (i->second.empty()) cellUsers_.erase(i); }
            return;
        }
        const RangeKey rk{s, x.range()};
        auto i = ranges_.find(rk);
        const int t0 = rk.r.r0 >> 7, t1 = rk.r.r1 >> 7;
        const bool wide = double(t1 - t0 + 1) * (rk.r.c1 - rk.r.c0 + 1) > 256;
        auto lists = [&](auto fn) {
            if (wide) fn(wide_[s]);
            else for (int c = rk.r.c0; c <= rk.r.c1; ++c) for (int t = t0; t <= t1; ++t) fn(tiles_[key(s, t, c)]);
        };
        if (on) {
            if (i == ranges_.end()) {
                auto n = std::make_shared<RangeNode>();
                n->key = rk;
                i = ranges_.emplace(rk, n).first;
                lists([&](std::vector<RangeNode*>& v) { v.push_back(n.get()); });
            }
            i->second->users.insert(k);
        } else if (i != ranges_.end()) {
            i->second->users.erase(k);
            if (i->second->users.empty()) {
                RangeNode* n = i->second.get();
                lists([&](std::vector<RangeNode*>& v) { std::erase(v, n); });
                ranges_.erase(i);
            }
        }
    });
    if (vol) { if (on) volatile_.insert(k); else volatile_.erase(k); }
    if (rove && !unsteady) { if (on) roving_.insert(k); else roving_.erase(k); }
    if (cust) { if (on) custom_.insert(k); else custom_.erase(k); }
}

template <class F> void Workbook::eachUser(CellKey k, F fn) const {
    if (auto i = cellUsers_.find(k); i != cellUsers_.end()) for (CellKey u : i->second) fn(u);
    const int s = keySheet(k), r = keyRow(k), c = keyCol(k);
    auto scan = [&](const std::vector<RangeNode*>& v) { for (auto* n : v) if (n->key.r.contains(r, c)) for (CellKey u : n->users) fn(u); };
    if (auto i = tiles_.find(tile(s, r, c)); i != tiles_.end()) scan(i->second);
    if (auto i = wide_.find(s); i != wide_.end()) scan(i->second);
}

void Workbook::rebuildLinks() {
    for (auto& [id, sh] : sheets_)
        sh->each({0, 0, kMaxRows - 1, kMaxCols - 1}, [&, id = id](int r, int c, const Cell& x) { if (x.formula) link(key(id, r, c), x.formula, true); });
}

std::optional<CellKey> Workbook::filledBy(int id, int r, int c) const {
    const Sheet* s = sheet(id);
    if (!s || !s->at(r, c).spilled) return {};
    for (auto& [at, sp] : s->spills)
        if (!sp.blocked && r >= at.first && c >= at.second && r < at.first + sp.rows && c < at.second + sp.cols) return key(id, at.first, at.second);
    return {};
}
void Workbook::place(CellKey k, Value v, const std::shared_ptr<Matrix>& many, std::vector<CellKey>& filled) {
    const auto i = sheets_.find(keySheet(k));
    if (i == sheets_.end()) return;
    Sheet& s = *i->second;
    const int r0 = keyRow(k), c0 = keyCol(k);
    const auto old = s.spills.empty() ? s.spills.end() : s.spills.find({r0, c0});
    if (many || old != s.spills.end()) {
        const Spill was = old != s.spills.end() ? old->second : Spill{};
        Spill now;
        if (many) {
            now.rows = many->rows; now.cols = many->cols;
            now.blocked = r0 + now.rows > kMaxRows || c0 + now.cols > kMaxCols;
            if (!now.blocked) s.each({r0, c0, r0 + now.rows - 1, c0 + now.cols - 1}, [&](int r, int c, const Cell& x) {
                if (now.blocked || (r == r0 && c == c0) || (!x.formula && x.value.isBlank())) return;
                now.blocked = x.formula || !x.spilled || was.blocked || r >= r0 + was.rows || c >= c0 + was.cols;
            });
            if (lookups_) for (int c = c0 + 1; c < c0 + now.cols; ++c) now.blocked = now.blocked || s.lookupCol(c);
        }
        const int rows = now.blocked ? 1 : now.rows, cols = now.blocked ? 1 : now.cols;
        if (!was.blocked)
            for (int r = r0; r < r0 + was.rows; ++r) for (int c = c0; c < c0 + was.cols; ++c) {
                if ((r < r0 + rows && c < c0 + cols) || !s.at(r, c).spilled) continue;
                Cell& x = s.edit(r, c);
                x.value = Value();
                x.spilled = false;
                filled.push_back(key(s.id, r, c));
            }
        for (int r = 0; r < rows; ++r) for (int c = 0; c < cols; ++c) {
            if (!r && !c) continue;
            const Value& n = many->at(r, c);
            const Cell& x = s.at(r0 + r, c0 + c);
            if (x.spilled && x.value == n) continue;
            Cell& e = s.edit(r0 + r, c0 + c);
            e.value = n;
            e.spilled = true;
            filled.push_back(key(s.id, r0 + r, c0 + c));
        }
        if (many) s.spills[{r0, c0}] = now; else s.spills.erase({r0, c0});
        if (now.blocked) v = Value::error(Err::Spill, "Other cells are in the way of this formula's answers. Clear them to make room");
    }
    if (!(s.at(r0, c0).value == v)) s.edit(r0, c0).value = std::move(v);
}
void Workbook::unspill(int id) {
    const Sheet* s = sheet(id);
    if (!s || s->spills.empty()) return;
    Sheet* e = touch(id);
    for (auto& [at, sp] : e->spills) {
        if (!sp.blocked) for (int r = at.first; r < at.first + sp.rows; ++r) for (int c = at.second; c < at.second + sp.cols; ++c)
            if (e->at(r, c).spilled) { Cell& x = e->edit(r, c); x.value = Value(); x.spilled = false; }
        if (e->at(at.first, at.second).formula) e->edit(at.first, at.second).value = Value();  // a change that commit() notices, wherever it moves
    }
    e->spills.clear();
}
void Workbook::restoreSpills(const std::vector<std::pair<CellKey, CellKey>>& cells) {
    std::vector<CellKey> seeds;
    for (auto [k, by] : cells) {
        const auto i = sheets_.find(keySheet(k));
        const int r = keyRow(k), c = keyCol(k), r0 = keyRow(by), c0 = keyCol(by);
        if (i == sheets_.end()) continue;
        if (r < r0 || c < c0 || !i->second->at(r0, c0).formula) { Cell& x = i->second->edit(r, c); x.spilled = false; continue; }
        const auto [at, fresh] = i->second->spills.try_emplace({r0, c0});
        if (fresh) seeds.push_back(by);
        at->second.rows = std::max(at->second.rows, r - r0 + 1);
        at->second.cols = std::max(at->second.cols, c - c0 + 1);
    }
    for (auto& [id, s] : sheets_) s->each({0, 0, kMaxRows - 1, kMaxCols - 1}, [&, id = id](int r, int c, const Cell& x) {
        if (x.formula && x.value.isError() && x.value.err() == Err::Spill) seeds.push_back(key(id, r, c));
    });
    if (!seeds.empty()) recalc(std::move(seeds));
}

// Works out every formula that depends on `seeds`. Formulas that fill other cells, or that pick the
// cells they read as they go, can't be put in order beforehand, so this goes round until nothing changes.
void Workbook::recalc(std::vector<CellKey> seeds) {
    engine_->newRound();
    lookups_ = anyLookups();
    for (int pass = 0; pass < 60; ++pass) {
        for (int round = 0; round < 50 && !seeds.empty(); ++round) {
            std::vector<CellKey> filled;
            recalcOnce(seeds, filled);
            seeds = std::move(filled);
            for (CellKey k : roving_) {
                const Sheet* s = sheet(keySheet(k));
                if (!s) continue;
                const Cell& x = s->at(keyRow(k), keyCol(k));
                if (!x.formula || (x.value.isError() && (x.value.err() == Err::Circ || x.value.err() == Err::Spill))) continue;
                std::shared_ptr<Matrix> m;
                bool stale = !(evaluate(*this, keySheet(k), keyRow(k), keyCol(k), x.formula, &m) == x.value);
                if (m) for (int r = 0; r < m->rows && !stale; ++r) for (int c = 0; c < m->cols && !stale; ++c) stale = !(m->at(r, c) == s->at(keyRow(k) + r, keyCol(k) + c).value);
                if (stale) seeds.push_back(k);
            }
        }
        if (!lookups_ || !fillLookups(seeds, pass >= 40)) break;
    }
    moved_.clear();
    written_.clear();
    lookAll_ = false;
    lastCol_ = {0, 0};
    looks_.clear();
    names_.clear();
}
// One time round, with each formula after the cells it uses.
void Workbook::recalcOnce(const std::vector<CellKey>& seeds, std::vector<CellKey>& filled) {
    std::unordered_map<CellKey, int> waiting;  // formula -> how many of its inputs aren't ready
    std::vector<CellKey> todo;
    auto add = [&](CellKey k) { if (waiting.try_emplace(k, 0).second) todo.push_back(k); };
    for (CellKey k : seeds) {
        const Sheet* s = sheet(keySheet(k));
        if (s && s->at(keyRow(k), keyCol(k)).formula) add(k);
        eachUser(k, add);
    }
    for (size_t i = 0; i < todo.size(); ++i) eachUser(todo[i], add);
    for (CellKey k : todo) eachUser(k, [&](CellKey u) { ++waiting[u]; });
    std::vector<CellKey> ready;
    for (CellKey k : todo) if (!waiting[k]) ready.push_back(k);
    for (size_t i = 0; i < ready.size(); ++i) {
        const CellKey k = ready[i];
        waiting[k] = -1;
        if (const Sheet* s = sheet(keySheet(k))) {
            const ExprPtr e = s->at(keyRow(k), keyCol(k)).formula;
            bool blocked = false;
            if (e && !allowed_ && custom_.count(k)) visit(e, [&](const Expr& x) { blocked = blocked || (x.kind == K::Call && isCustomBlocked(x.text)); });
            // While a file's functions are off, their cells keep the last value.
            if (e && !blocked) {
                std::shared_ptr<Matrix> many;
                Value v = evaluate(*this, keySheet(k), keyRow(k), keyCol(k), e, &many);
                noteCol(keySheet(k), keyCol(k));
                const size_t before = filled.size();
                place(k, std::move(v), many, filled);
                for (size_t n = before; n < filled.size(); ++n) noteCol(keySheet(filled[n]), keyCol(filled[n]));
            }
        }
        eachUser(k, [&](CellKey u) { if (--waiting[u] == 0) ready.push_back(u); });
    }
    if (ready.size() < todo.size())
        for (CellKey k : todo) if (waiting[k] >= 0) place(k, Value::error(Err::Circ, "This formula depends on its own answer"), nullptr, filled);
}
void Workbook::recalcAll() {
    std::vector<CellKey> all;
    for (auto& [id, sh] : sheets_)
        sh->each({0, 0, kMaxRows - 1, kMaxCols - 1}, [&, id = id](int r, int c, const Cell& x) { if (x.formula) all.push_back(key(id, r, c)); });
    recalc(all);
    save();
}
void Workbook::recalcVolatile() {
    recalc({volatile_.begin(), volatile_.end()});
    save();
}

// ---- custom functions ----

bool Workbook::isCustomBlocked(const std::string& fn) const { return !allowed_ && !scripts_.empty() && !findBuiltin(fn) && !engine_->find(fn); }

void Workbook::reloadScripts() {
    engine_->reset();
    for (auto& s : library_) engine_->load(s.name, s.source, true);
    if (allowed_) for (auto& s : scripts_) engine_->load(s.name, s.source, false);
    recalc({custom_.begin(), custom_.end()});
}
void Workbook::setScripts(std::vector<Script> s) {
    begin();
    for (auto& x : s) if (!x.id) x.id = shared_ ? newId(0) : nextScript_++;
    scripts_ = std::move(s);
    commit();
}
void Workbook::setLibrary(std::vector<Script> s) { library_ = std::move(s); reloadScripts(); save(); }
void Workbook::setScriptsAllowed(bool on) {
    if (allowed_ == on) return;
    allowed_ = on;
    reloadScripts();
    save();
}

}  // namespace cells
