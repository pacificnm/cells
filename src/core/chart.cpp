#include "chart.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <map>
#include <numeric>
#include <set>
#include <unordered_map>

#include "arrange.h"
#include "eval.h"
#include "format.h"
#include "workbook.h"

namespace cells {

static const char* const kKinds[kChartKinds] = {"number", "column", "bar", "line", "area", "pie", "donut", "scatter"};
const char* chartKindName(ChartKind k) { return kKinds[int(k)]; }
bool chartKindFromName(const std::string& s, ChartKind& out) {
    for (int i = 0; i < kChartKinds; ++i) if (s == kKinds[i]) { out = ChartKind(i); return true; }
    return false;
}
std::string measuresText(const std::vector<Measure>& l) {
    std::string o;
    for (auto& m : l) o += (o.empty() ? "" : " ") + std::string(calcName(m.calc)) + ":" + std::to_string(m.col);
    return o;
}
std::vector<Measure> measuresFrom(const std::string& s) {
    std::vector<Measure> out;
    for (size_t p = 0; p < s.size();) {
        const size_t e = std::min(s.find(' ', p), s.size()), colon = s.find(':', p);
        Measure m;
        if (colon < e && calcFromName(s.substr(p, colon - p), m.calc)) { m.col = std::atoi(s.substr(colon + 1, e - colon - 1).c_str()); out.push_back(m); }
        p = e + 1;
    }
    return out;
}
void Chart::tidy() {
    auto col = [](int& c) { if (c < -1 || c >= kMaxCols) c = -1; };
    col(by); col(split);
    std::erase_if(measures, [](auto& m) { return m.col >= kMaxCols || (m.calc != Calc::None && m.col < 0); });
    for (auto& m : measures) { if (m.col < 0) m.col = -1; }
    if (measures.size() > size_t(kMaxMeasures)) measures.resize(kMaxMeasures);
    if (measures.empty()) measures.push_back({});
    most = std::clamp(most, 0, kMaxCategories);
    color = std::clamp(color, 0, kSeriesColors - 1);
    wide = std::clamp(wide, 3, 12);
    tall = std::clamp(tall, 0, 2);
    filter.groupBy.clear(); filter.colors.clear(); filter.summaries.clear();
    if (filter.empty()) filter.all = true;
}
void Chart::remap(const std::function<int(int)>& fn) {
    filter.remap(fn);
    if (by >= 0) by = fn(by);
    if (split >= 0) split = fn(split);
    std::erase_if(measures, [&](Measure& m) { return m.col >= 0 && (m.col = fn(m.col)) < 0; });
    if (measures.empty()) measures.push_back({});
}

// ---- the values of a column, each once ----

namespace {
constexpr double kNone = std::numeric_limits<double>::quiet_NaN();
bool isDay(const Value& v) { return v.isNumber() && v.num() >= 61 && v.num() < 2958466; }
const ColumnType* typeOf(const Sheet& s, int col) { const auto t = s.colType.find(col); return t == s.colType.end() ? nullptr : &t->second; }

struct Key { std::string label, tick; Value order; int rgb = -1; bool blank = false; };
struct Keys {
    std::vector<Key> keys;
    std::vector<int> first, list;  // the keys of the nth row are list[first[n]] up to list[first[n + 1]]
    int without = 0;               // rows that have none
    bool dates = false, coarser = false;
};
int startOf(int day, DateStep k) {
    const Ymd d = dateFromSerial(day);
    switch (k) {
        case DateStep::Week: return day - (weekdayOf(day) + 5) % 7;  // Monday
        case DateStep::Month: return int(serialFromDate(d.y, d.m, 1));
        case DateStep::Quarter: return int(serialFromDate(d.y, (d.m - 1) / 3 * 3 + 1, 1));
        case DateStep::Year: return int(serialFromDate(d.y, 1, 1));
        default: return day;
    }
}
int nextStart(int day, DateStep k) {
    const Ymd d = dateFromSerial(day);
    switch (k) {
        case DateStep::Week: return day + 7;
        case DateStep::Month: return int(serialFromDate(d.y, d.m + 1, 1));
        case DateStep::Quarter: return int(serialFromDate(d.y, d.m + 3, 1));
        case DateStep::Year: return int(serialFromDate(d.y + 1, 1, 1));
        default: return day + 1;
    }
}
double stepDays(DateStep k) { return k == DateStep::Year ? 365.25 : k == DateStep::Quarter ? 91.3 : k == DateStep::Month ? 30.4 : k == DateStep::Week ? 7 : 1; }
Keys dateKeys(const Sheet& s, const std::vector<int>& rows, int col, DateStep step) {
    Keys k;
    k.dates = true;
    int lo = 0, hi = 0;
    for (int r : rows) if (const Value& v = s.at(r, col).value; isDay(v)) { const int d = int(std::floor(v.num())); lo = lo ? std::min(lo, d) : d; hi = std::max(hi, d); }
    if (step == DateStep::Auto) { const int n = hi - lo; step = n <= 45 ? DateStep::Day : n <= 183 ? DateStep::Week : n <= 1100 ? DateStep::Month : n <= 4400 ? DateStep::Quarter : DateStep::Year; }
    while (step < DateStep::Year && (hi - lo) / stepDays(step) >= kMaxSteps) { step = DateStep(int(step) + 1); k.coarser = true; }
    std::unordered_map<int, int> at;
    if (lo) for (int d = std::max(61, startOf(lo, step)); d <= hi && d < 2958466; d = nextStart(startOf(d, step), step)) {  // also those without rows
        at[startOf(d, step)] = int(k.keys.size());
        const bool years = dateFromSerial(lo).y != dateFromSerial(hi).y;
        const Value v = Value::number(d);
        const int q = (dateFromSerial(d).m - 1) / 3 + 1, y = dateFromSerial(d).y;
        Key x;
        x.order = v;
        switch (step) {
            case DateStep::Week: x.label = "Week of " + formatValue(v, "mmm d, yyyy"); x.tick = formatValue(v, years ? "mmm d, yyyy" : "mmm d"); break;
            case DateStep::Month: x.label = formatValue(v, "mmmm yyyy"); x.tick = formatValue(v, years ? "mmm yyyy" : "mmm"); break;
            case DateStep::Quarter: x.label = x.tick = "Q" + std::to_string(q) + " " + std::to_string(y); break;
            case DateStep::Year: x.label = x.tick = std::to_string(y); break;
            default: x.label = formatValue(v, "ddd, mmm d, yyyy"); x.tick = formatValue(v, years ? "mmm d, yyyy" : "mmm d");
        }
        k.keys.push_back(std::move(x));
    }
    for (int r : rows) {
        k.first.push_back(int(k.list.size()));
        const Value& v = s.at(r, col).value;
        if (const auto i = isDay(v) ? at.find(startOf(int(std::floor(v.num())), step)) : at.end(); i != at.end()) k.list.push_back(i->second); else ++k.without;
    }
    k.first.push_back(int(k.list.size()));
    return k;
}
Keys keysOf(const Workbook& wb, const Sheet& s, const std::vector<int>& rows, int col, DateStep step) {
    if (columnKind(wb, s.id, col) == ColumnKind::Date) return dateKeys(s, rows, col, step);
    Keys k;
    const ColumnType* t = typeOf(s, col);
    std::unordered_map<std::string, int> at;
    auto add = [&](const std::string& label, const Value& order, int rgb, bool blank = false) {
        const auto [i, fresh] = at.try_emplace(blank ? std::string() : lower(label), int(k.keys.size()));
        if (fresh) k.keys.push_back({label, label, order, rgb, blank});
        const auto from = k.list.begin() + k.first.back();
        if (std::find(from, k.list.end(), i->second) == k.list.end()) k.list.push_back(i->second);
    };
    for (int r : rows) {
        k.first.push_back(int(k.list.size()));
        const Value& v = heldAt(s, r, col);
        if (v.isBool()) { add(v.boolean() ? "Checked" : "Not checked", v, -1); continue; }
        const std::string text = oneLine(wb.display(s.id, r, col));
        if (text.empty()) { add("Empty", {}, -1, true); continue; }
        if (t && t->picks()) {
            for (auto& p : t->parts(text)) { const int i = t->option(p); add(p, i < 0 ? Value::text(p) : Value::number(i), i < 0 ? -1 : t->options[i].color); }
        } else if (t && t->kind == Kind::Link) for (auto& p : wb.linkParts(*t, text)) add(p.name, Value::text(p.name), -1);
        else add(text, v, -1);
        if (k.first.back() == int(k.list.size())) add("Empty", {}, -1, true);
    }
    k.first.push_back(int(k.list.size()));
    return k;
}
// A value keeps its color when a filter takes others away, so its place among all the values of the column counts.
std::vector<ChartData::Color> colorsFor(const Workbook& wb, int sheet, int col, const std::vector<const Key*>& keys, bool dates) {
    std::vector<ChartData::Color> out(keys.size());
    std::unordered_map<std::string, int> place;
    if (!dates) for (auto& x : columnChoices(wb, sheet, col, 2000)) place.try_emplace(lower(x), int(place.size()));
    std::set<int> used;
    std::vector<size_t> later;
    for (size_t i = 0; i < keys.size(); ++i) {
        const Key* k = keys[i];
        if (!k || k->blank) continue;  // gray
        if (k->rgb >= 0) { out[i].rgb = k->rgb; continue; }
        int want = int(i);
        if (k->order.isBool()) want = k->order.boolean() ? 0 : 1;
        else if (!dates) { const auto p = place.find(lower(k->label)); want = p == place.end() ? kSeriesColors : p->second; }
        if (want < kSeriesColors && used.insert(want).second) out[i].slot = want; else later.push_back(i);
    }
    for (size_t i : later) for (int n = 0; n < kSeriesColors; ++n) if (used.insert(n).second) { out[i].slot = n; break; }
    return out;
}
std::string many(int n, const char* one, const char* more) { return formatValue(Value::number(n), "#,##0") + " " + (n == 1 ? one : more); }
}  // namespace

// ---- the numbers of a chart ----

ChartData chartData(const Workbook& wb, const Chart& chart) {
    ChartData out;
    Chart c = chart;
    c.tidy();
    const Sheet* s = wb.sheet(c.sheet);
    if (!s) { out.problem = "The sheet this showed was deleted. Undo brings it back."; return out; }
    std::vector<int> rows = matchingRows(wb, c.sheet, c.filter);
    if (std::string t = trim(c.target); !t.empty()) out.target = textToNumber(t);
    bool mistakes = false;
    auto work = [&](const std::vector<int>& l, const Measure& m, std::string* format) -> double {
        const bool counts = m.calc == Calc::None || m.calc == Calc::Sum || m.calc == Calc::Filled || m.calc == Calc::Blank || m.calc == Calc::Unique || m.calc == Calc::Checked || m.calc == Calc::Unchecked;
        if (m.calc == Calc::None) { if (format) *format = "#,##0"; return double(l.size()); }
        const CalcResult r = calculate(wb, c.sheet, l.data(), int(l.size()), m.col, m.calc);
        if (!r.error.empty()) { mistakes = true; return kNone; }
        if (r.value && format && (format->empty() || r.format.size() > format->size())) *format = r.format;
        return r.value ? *r.value : counts ? 0 : kNone;
    };
    const std::string nothing = c.filter.filters() ? "No rows match this filter." : "There are no rows yet.";
    if (c.kind == ChartKind::Number) {
        const Measure& m = c.measures[0];
        ChartSeries x;
        x.name = measureName(wb, c.sheet, m);
        if (m.calc != Calc::None) if (const CalcResult r = calculate(wb, c.sheet, rows.data(), int(rows.size()), m.col, m.calc); !r.error.empty()) { out.value = r.error; out.notes.push_back("A cell in this column has a mistake."); return out; }
        const double v = work(rows, m, &x.format);
        out.value = std::isnan(v) ? "\u2013" : formatValue(Value::number(v), !x.format.empty() || std::abs(v) < 1000 ? x.format : v == std::round(v) ? "#,##0" : "#,##0.00");
        x.y = {v};
        x.rows = {std::move(rows)};
        out.series.push_back(std::move(x));
        return out;
    }
    if (c.by < 0) { out.problem = c.kind == ChartKind::Scatter ? "Choose a column with numbers for each direction." : "Choose a column to group by."; return out; }
    if (c.kind == ChartKind::Scatter && c.measures[0].col < 0) { out.problem = "Choose a column with numbers for each direction."; return out; }
    if (rows.empty()) { out.problem = nothing; return out; }

    // The values of the column to split by; the smallest of too many go together
    Keys parts;
    std::vector<const Key*> shown;      // null is "Other"
    std::vector<int> seriesOf;          // by key
    const bool split = c.split >= 0 && !c.pie();
    auto before = [](const Key& a, const Key& b) { if (a.order.isBlank() || b.order.isBlank()) return !a.order.isBlank() && b.order.isBlank(); return compareValues(a.order, b.order) < 0; };
    // Which keys stay, in order; the others become one. Returns the new place of each key.
    auto choose = [&](const Keys& k, const std::vector<double>& size, int most, std::vector<const Key*>& keep) {
        const int n = int(k.keys.size());
        std::vector<int> order(n), place(n, 0);
        std::iota(order.begin(), order.end(), 0);
        if (n > most) {
            auto weight = [&](int i) { return std::isnan(size[i]) ? -1 : std::abs(size[i]); };
            std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return weight(a) > weight(b); });
            order.resize(most);
        }
        if (k.dates) std::sort(order.begin(), order.end()); else std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return before(k.keys[a], k.keys[b]); });
        std::fill(place.begin(), place.end(), int(order.size()));
        for (size_t i = 0; i < order.size(); ++i) { place[order[i]] = int(i); keep.push_back(&k.keys[order[i]]); }
        if (n > most) keep.push_back(nullptr);
        return place;
    };
    auto rowsBy = [&](const Keys& k) { std::vector<std::vector<int>> l(k.keys.size()); for (size_t i = 0; i < rows.size(); ++i) for (int j = k.first[i]; j < k.first[i + 1]; ++j) l[k.list[j]].push_back(rows[i]); return l; };
    std::vector<ChartData::Color> tones;
    if (split) {
        parts = keysOf(wb, *s, rows, c.split, DateStep::Year);
        std::vector<double> size;
        for (auto& l : rowsBy(parts)) size.push_back(c.kind == ChartKind::Scatter ? double(l.size()) : work(l, c.measures[0], nullptr));
        // With dots anywhere, only three colors can be told apart by everyone
        const int most = c.kind == ChartKind::Scatter && !(typeOf(*s, c.split) && typeOf(*s, c.split)->picks()) ? 3 : kSeriesColors;
        seriesOf = choose(parts, size, int(parts.keys.size()) > most ? most - 1 : most, shown);
        tones = colorsFor(wb, c.sheet, c.split, shown, parts.dates);
        if (parts.without) out.notes.push_back(many(parts.without, "row has", "rows have") + " no date in " + columnLabel(wb, c.sheet, c.split) + ".");
    }
    auto nameSeries = [&](ChartSeries& x, size_t i) { x.name = shown[i] ? shown[i]->label : "Other"; x.slot = tones[i].slot; x.rgb = tones[i].rgb; };

    if (c.kind == ChartKind::Scatter) {
        const int up = c.measures[0].col;
        out.target.reset();
        out.across = columnLabel(wb, c.sheet, c.by);
        out.up = columnLabel(wb, c.sheet, up);
        out.series.resize(split ? shown.size() : 1);
        if (split) for (size_t i = 0; i < shown.size(); ++i) nameSeries(out.series[i], i);
        else { out.series[0].name = out.up; out.series[0].slot = c.color; }
        int n = 0, without = 0;
        std::string format;
        for (size_t i = 0; i < rows.size(); ++i) {
            const Value &x = s->at(rows[i], c.by).value, &y = s->at(rows[i], up).value;
            if (!x.isNumber() || !y.isNumber()) { ++without; continue; }
            if (split && parts.first[i] == parts.first[i + 1]) continue;
            if (++n > kMaxPoints) continue;
            if (n == 1) { out.acrossFormat = wb.formatAt(*s, rows[i], c.by); format = wb.formatAt(*s, rows[i], up); }
            out.series[split ? seriesOf[parts.list[parts.first[i]]] : 0].points.push_back({x.num(), y.num(), rows[i]});
        }
        for (auto& x : out.series) x.format = format;
        std::erase_if(out.series, [](auto& x) { return x.points.empty(); });
        if (without) out.notes.push_back(many(without, "row doesn't", "rows don't") + " have both numbers.");
        if (n > kMaxPoints) out.notes.push_back("Only the first " + many(kMaxPoints, "row", "rows") + " are shown.");
        if (out.series.empty()) out.problem = "No row has a number in both columns.";
        return out;
    }

    const Keys keys = keysOf(wb, *s, rows, c.by, c.step);
    out.dates = keys.dates;
    if (keys.without) out.notes.push_back(many(keys.without, "row has", "rows have") + " no date in " + columnLabel(wb, c.sheet, c.by) + ".");
    if (keys.coarser) out.notes.push_back("The dates are too far apart to show every step.");
    if (keys.keys.empty()) { out.problem = "No row has a date in " + columnLabel(wb, c.sheet, c.by) + "."; return out; }
    std::vector<const Key*> cats;
    std::vector<int> place;
    {
        std::vector<double> size;
        const bool ranks = c.pie() || !keys.dates;
        const int most = !ranks ? int(keys.keys.size()) : c.pie() ? std::min(c.most ? c.most : kSeriesColors, kSeriesColors) : c.most ? c.most : kMaxCategories;
        if (int(keys.keys.size()) > most) for (auto& l : rowsBy(keys)) size.push_back(work(l, c.measures[0], nullptr));
        place = choose(keys, size, c.pie() && int(keys.keys.size()) > most && most == kSeriesColors ? most - 1 : most, cats);
    }
    const size_t n = cats.size(), m = split ? shown.size() : c.pie() ? 1 : c.measures.size();
    std::vector<std::vector<std::vector<int>>> in(split ? m : 1, std::vector<std::vector<int>>(n));
    auto put = [](std::vector<int>& l, int r) { if (l.empty() || l.back() != r) l.push_back(r); };  // rows come in order, so no row is there twice
    for (size_t i = 0; i < rows.size(); ++i) for (int j = keys.first[i]; j < keys.first[i + 1]; ++j) {
        const int k = place[keys.list[j]];
        if (!split) { put(in[0][k], rows[i]); continue; }
        for (int q = parts.first[i]; q < parts.first[i + 1]; ++q) put(in[seriesOf[parts.list[q]]][k], rows[i]);
    }
    out.series.resize(m);
    for (size_t i = 0; i < m; ++i) {
        ChartSeries& x = out.series[i];
        const Measure& what = split ? c.measures[0] : c.measures[i];
        if (split) nameSeries(x, i); else { x.name = measureName(wb, c.sheet, what); x.slot = (c.color + int(i)) % kSeriesColors; }
        x.rows = split ? std::move(in[i]) : in[0];
        for (auto& l : x.rows) x.y.push_back(l.empty() && split ? kNone : work(l, what, &x.format));
        if (split && (c.lines() || c.stack != Stack::Beside) && (what.calc == Calc::None || what.calc == Calc::Sum || what.calc >= Calc::Filled)) for (double& y : x.y) if (std::isnan(y)) y = 0;
        if (x.format.empty()) x.format = what.calc == Calc::None || what.calc >= Calc::Filled ? "#,##0" : "";
    }
    // Largest or smallest first, by the whole bar
    std::vector<size_t> order(n);
    std::iota(order.begin(), order.end(), size_t(0));
    if (c.order != ChartOrder::Label || (c.pie() && !keys.dates)) {
        std::vector<double> total(n, 0);
        for (size_t k = 0; k < n; ++k) {
            if (split) { std::vector<int> all; for (auto& x : out.series) all.insert(all.end(), x.rows[k].begin(), x.rows[k].end()); std::sort(all.begin(), all.end()); all.erase(std::unique(all.begin(), all.end()), all.end()); total[k] = work(all, c.measures[0], nullptr); }
            else total[k] = out.series[0].y[k];
        }
        const size_t last = n && !cats.back() ? n - 1 : n;  // "Other" stays at the end
        const ChartOrder how = c.pie() && c.order == ChartOrder::Label && !typeOf(*s, c.by) ? ChartOrder::ValueDown : c.order;
        if (how == ChartOrder::LabelDown) std::reverse(order.begin(), order.begin() + last);
        else if (how != ChartOrder::Label) std::stable_sort(order.begin(), order.begin() + last, [&](size_t a, size_t b) {
            if (std::isnan(total[a]) || std::isnan(total[b])) return !std::isnan(total[a]) && std::isnan(total[b]);
            return how == ChartOrder::Value ? total[a] < total[b] : total[a] > total[b];
        });
    }
    std::vector<ChartData::Color> colors;
    const ColumnType* t = typeOf(*s, c.by);
    if (c.pie() || (c.tint && c.bars() && !split && m == 1 && t && t->picks())) colors = colorsFor(wb, c.sheet, c.by, cats, keys.dates);
    int negative = 0;
    std::vector<size_t> keep;
    for (size_t k : order) {
        if (c.pie()) { const double y = out.series[0].y[k]; if (y < 0) ++negative; if (!(y > 0)) continue; }
        keep.push_back(k);
    }
    for (size_t k : keep) {
        out.labels.push_back(cats[k] ? cats[k]->label : "Other");
        out.ticks.push_back(cats[k] ? cats[k]->tick : "Other");
        if (!colors.empty()) out.colors.push_back(colors[k]);
    }
    for (auto& x : out.series) {
        std::vector<double> y;
        std::vector<std::vector<int>> r;
        for (size_t k : keep) { y.push_back(x.y[k]); r.push_back(std::move(x.rows[k])); }
        x.y = std::move(y);
        x.rows = std::move(r);
    }
    if (c.pie() || (split && !c.lines() && c.stack == Stack::Share)) out.target.reset();
    if (negative) out.notes.push_back(many(negative, "slice is", "slices are") + " left out, because a pie can't show less than nothing.");
    if (mistakes) out.notes.push_back("Cells with mistakes leave holes in this chart.");
    bool any = false;
    for (auto& x : out.series) for (double y : x.y) any = any || !std::isnan(y);
    if (!any) { out.problem = c.pie() ? "There is nothing above zero to show." : "There are no numbers to show."; out.labels.clear(); out.ticks.clear(); out.series.clear(); out.colors.clear(); }
    return out;
}

// ---- names ----

std::string measureName(const Workbook& wb, int sheet, const Measure& m) {
    if (m.calc == Calc::None || m.col < 0) return "Rows";
    const std::string n = columnLabel(wb, sheet, m.col);
    const bool date = columnKind(wb, sheet, m.col) == ColumnKind::Date;
    switch (m.calc) {
        case Calc::Sum: return "Sum of " + n;
        case Calc::Average: return "Average " + n;
        case Calc::Median: return "Median " + n;
        case Calc::Min: return (date ? "Earliest " : "Smallest ") + n;
        case Calc::Max: return (date ? "Latest " : "Largest ") + n;
        case Calc::Spread: return (date ? "Days between, " : "Range of ") + n;
        case Calc::Deviation: return "Standard deviation of " + n;
        case Calc::Filled: return n + ", filled in";
        case Calc::Blank: return n + ", empty";
        case Calc::Unique: return n + ", different values";
        case Calc::PercentFilled: return n + ", percent filled in";
        case Calc::PercentBlank: return n + ", percent empty";
        case Calc::Checked: return n + ", checked";
        case Calc::Unchecked: return n + ", not checked";
        default: return n + ", percent checked";
    }
}
std::string chartTitle(const Workbook& wb, const Chart& c) {
    if (!wb.sheet(c.sheet)) return "Chart";
    const Measure m = c.measures.empty() ? Measure() : c.measures[0];
    const std::string sheet = wb.sheetName(c.sheet);
    if (c.kind == ChartKind::Scatter) return c.by < 0 || m.col < 0 ? "Scatter" : columnLabel(wb, c.sheet, m.col) + " and " + columnLabel(wb, c.sheet, c.by);
    std::string o = m.calc == Calc::None ? sheet : measureName(wb, c.sheet, m);
    if (c.kind == ChartKind::Number) return o;
    if (c.split < 0 && !c.pie()) for (size_t i = 1; i < c.measures.size(); ++i) o += (i + 1 == c.measures.size() ? " and " : ", ") + (c.measures[i].calc == Calc::None ? sheet : measureName(wb, c.sheet, c.measures[i]));
    if (c.by < 0) return o;
    static const char* const steps[] = {"", "day", "week", "month", "quarter", "year"};
    o += " by " + (c.step != DateStep::Auto && columnKind(wb, c.sheet, c.by) == ColumnKind::Date ? steps[int(c.step)] : columnLabel(wb, c.sheet, c.by));
    if (c.split >= 0 && !c.pie()) o += " and " + columnLabel(wb, c.sheet, c.split);
    return o;
}

// ---- charts to start with ----

std::vector<Calc> chartCalcs(const Workbook& wb, int sheet, int col, ChartKind k) {
    const ColumnKind what = columnKind(wb, sheet, col);
    std::vector<Calc> l = calcsFor(what);
    if (what == ColumnKind::Date && k != ChartKind::Number) std::erase_if(l, [](Calc c) { return c == Calc::Min || c == Calc::Max; });  // a day has no height
    return l;
}
namespace {
struct Columns { std::vector<int> numbers, dates, groups, checks; };
Columns sorted(const Workbook& wb, int id) {
    Columns out;
    const Sheet* s = wb.sheet(id);
    if (!s) return out;
    std::vector<int> all = pageColumns(wb, id), picks, links, words;
    all.insert(all.begin(), s->primary);
    const int rows = int(matchingRows(wb, id, {}).size());
    for (int c : all) {
        const ColumnType* t = typeOf(*s, c);
        if (t && t->filled()) continue;  // there to choose, but not what a sheet is about
        switch (columnKind(wb, id, c)) {
            case ColumnKind::Number: out.numbers.push_back(c); continue;
            case ColumnKind::Date: out.dates.push_back(c); continue;
            case ColumnKind::Bool: out.checks.push_back(c); continue;
            default: break;
        }
        if (t && t->picks()) picks.push_back(c);
        else if (t && t->kind == Kind::Link) links.push_back(c);
        else if (!t || t->kind == Kind::Any || t->kind == Kind::Text) { const int n = int(columnChoices(wb, id, c, 60).size()); if (n > 1 && n <= 50 && n * 2 <= rows) words.push_back(c); }  // values that come back
    }
    std::stable_sort(out.numbers.begin(), out.numbers.end(), [&](int a, int b) { auto money = [&](int c) { const ColumnType* t = typeOf(*s, c); return t && t->kind == Kind::Currency; }; return money(a) && !money(b); });
    for (auto* l : {&picks, &links, &words}) out.groups.insert(out.groups.end(), l->begin(), l->end());
    return out;
}
Measure amount(const Workbook& wb, int id, int col) {
    const ColumnType* t = typeOf(*wb.sheet(id), col);
    return {t && t->kind == Kind::Percent ? Calc::Average : Calc::Sum, col};
}
Chart make(const Workbook& wb, int sheet, ChartKind k, const Columns& l) {
    Chart c;
    c.kind = k;
    c.sheet = sheet;
    const Sheet* s = wb.sheet(sheet);
    if (!s) return c;
    if (k == ChartKind::Number) { c.wide = 3; c.tall = 0; return c; }
    if (k == ChartKind::Scatter) {
        if (!l.numbers.empty()) c.by = l.numbers[0];
        if (l.numbers.size() > 1) c.measures = {{Calc::None, l.numbers[1]}};
        return c;
    }
    const bool time = c.lines() && !l.dates.empty();
    c.by = time ? l.dates[0] : !l.groups.empty() ? l.groups[0] : !l.checks.empty() ? l.checks[0] : !l.dates.empty() ? l.dates[0] : s->primary;
    if (!l.numbers.empty() && !c.pie()) c.measures = {amount(wb, sheet, l.numbers[0])};
    if (k == ChartKind::Bar) c.order = ChartOrder::ValueDown;
    return c;
}
}  // namespace
Chart newChart(const Workbook& wb, int sheet, ChartKind k) { return make(wb, sheet, k, sorted(wb, sheet)); }
std::vector<Chart> starterCharts(const Workbook& wb, int sheet) {
    std::vector<Chart> out;
    if (!wb.sheet(sheet)) return out;
    const Columns l = sorted(wb, sheet);
    Chart n = make(wb, sheet, ChartKind::Number, l);
    out.push_back(n);
    for (size_t i = 0; i < l.numbers.size() && i < 2; ++i) { n.measures = {amount(wb, sheet, l.numbers[i])}; n.color = int(out.size()); out.push_back(n); }
    if (!l.checks.empty()) { n.measures = {{Calc::PercentChecked, l.checks[0]}}; n.target = "100%"; out.push_back(n); }
    for (auto& c : out) { c.wide = std::max(3, 12 / int(out.size())); c.color = 0; }
    std::vector<Chart> big;
    if (!l.dates.empty()) big.push_back(make(wb, sheet, ChartKind::Line, l));
    if (!l.groups.empty()) {
        big.push_back(make(wb, sheet, ChartKind::Donut, l));
        big.push_back(make(wb, sheet, ChartKind::Column, l));
        if (l.groups.size() > 1) { Chart c = make(wb, sheet, ChartKind::Bar, l); c.by = l.groups[1]; big.push_back(c); }
    }
    if (big.size() == 1) big[0].wide = 12;
    if (big.size() > 2) { big[0].wide = l.dates.empty() ? 4 : 8; big[1].wide = l.dates.empty() ? 8 : 4; }
    if (big.size() == 3) big[2].wide = 12;
    out.insert(out.end(), big.begin(), big.end());
    return out;
}

// ---- axes ----

std::vector<double> axisTicks(double low, double high, int count, bool whole) {
    if (!std::isfinite(low) || !std::isfinite(high)) return {0, 1};
    if (high < low) std::swap(low, high);
    if (high - low < 1e-12 * std::max({1.0, std::abs(low), std::abs(high)})) { const double by = low ? std::abs(low) * 0.5 : 1; if (low > 0) low = std::max(0.0, low - by); else low -= low ? by : 0; high += high < 0 ? 0 : by; if (high <= low) high = low + 1; }
    const double rough = (high - low) / std::max(1, count), ten = std::pow(10, std::floor(std::log10(rough))), part = rough / ten;
    double step = ten * (part <= 1 ? 1 : part <= 2 ? 2 : part <= 2.5 && ten >= 10 ? 2.5 : part <= 5 ? 5 : 10);
    if (whole) step = std::max(1.0, std::round(step));
    std::vector<double> out;
    const double a = std::floor(low / step + 1e-9), b = std::ceil(high / step - 1e-9);
    for (double i = a; i <= b && out.size() < 100; ++i) out.push_back(i * step + 0.0);
    return out;
}
std::string axisText(double v, const std::string& format, double step, double largest) {
    if (isDateFormat(format)) return formatValue(Value::number(v), format);
    if (std::abs(v) < 1e-12) v = 0;
    auto places = [](double x) { int d = 0; x = std::abs(x); while (d < 8 && std::abs(x - std::round(x)) > 1e-6) { x *= 10; ++d; } return d; };
    auto number = [](double x, int d) { return formatValue(Value::number(x), d ? "#,##0." + std::string(d, '0') : "#,##0"); };
    if (format.find('%') != format.npos) return number(v * 100, v ? places(step * 100) : 0) + "%";
    ColumnType t;
    t.kind = Kind::Currency;
    t.format = format;
    const bool money = format.find('"') != format.npos || format.find("[$") != format.npos || format.find('$') != format.npos;
    std::string sign = money ? t.look().symbol : std::string();
    if (sign.size() > 1 && std::isalpha(static_cast<unsigned char>(sign.back()))) sign += " ";
    static const std::pair<double, const char*> sizes[] = {{1e12, "T"}, {1e9, "B"}, {1e6, "M"}, {1e3, "K"}};
    double by = 1;
    const char* unit = "";
    if (largest >= 10000) for (auto& [n, u] : sizes) if (largest >= n) { by = n; unit = u; break; }
    const std::string n = number(std::abs(v) / by, v ? places(step / by) : 0);
    return (v < 0 ? "-" : "") + sign + n + (v ? unit : "");
}

}  // namespace cells
