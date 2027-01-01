#include "keys.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <set>
#include <unordered_map>

#include "arrange.h"
#include "eval.h"
#include "format.h"
#include "workbook.h"

namespace cells::keyed {

static bool isDay(const Value& v) { return v.isNumber() && v.num() >= 61 && v.num() < 2958466; }
static const ColumnType* typeOf(const Workbook& wb, const Sheet& s, int col) { return wb.lookType(s.id, col); }

static int startOf(int day, DateStep k) {
    const Ymd d = dateFromSerial(day);
    switch (k) {
        case DateStep::Week: return day - (weekdayOf(day) + 5) % 7;  // Monday
        case DateStep::Month: return int(serialFromDate(d.y, d.m, 1));
        case DateStep::Quarter: return int(serialFromDate(d.y, (d.m - 1) / 3 * 3 + 1, 1));
        case DateStep::Year: return int(serialFromDate(d.y, 1, 1));
        default: return day;
    }
}
static int nextStart(int day, DateStep k) {
    const Ymd d = dateFromSerial(day);
    switch (k) {
        case DateStep::Week: return day + 7;
        case DateStep::Month: return int(serialFromDate(d.y, d.m + 1, 1));
        case DateStep::Quarter: return int(serialFromDate(d.y, d.m + 3, 1));
        case DateStep::Year: return int(serialFromDate(d.y + 1, 1, 1));
        default: return day + 1;
    }
}
static double stepDays(DateStep k) { return k == DateStep::Year ? 365.25 : k == DateStep::Quarter ? 91.3 : k == DateStep::Month ? 30.4 : k == DateStep::Week ? 7 : 1; }
static Keys dateKeys(size_t count, const std::function<const Value&(size_t)>& at_, DateStep step) {
    Keys k;
    k.dates = true;
    int lo = 0, hi = 0;
    for (size_t i = 0; i < count; ++i) if (const Value& v = at_(i); isDay(v)) { const int d = int(std::floor(v.num())); lo = lo ? std::min(lo, d) : d; hi = std::max(hi, d); }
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
    for (size_t n = 0; n < count; ++n) {
        k.first.push_back(int(k.list.size()));
        const Value& v = at_(n);
        if (const auto i = isDay(v) ? at.find(startOf(int(std::floor(v.num())), step)) : at.end(); i != at.end()) k.list.push_back(i->second); else ++k.without;
    }
    k.first.push_back(int(k.list.size()));
    return k;
}
Keys keysOf(const Workbook& wb, const Sheet& s, const std::vector<int>& rows, int col, DateStep step) {
    if (columnKind(wb, s.id, col) == ColumnKind::Date) return dateKeys(rows.size(), [&](size_t i) -> const Value& { return s.at(rows[i], col).value; }, step);
    Keys k;
    const ColumnType* t = typeOf(wb, s, col);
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

Keys keysOf(const std::vector<Value>& values, ColumnKind kind, const std::string& format, DateStep step) {
    if (kind == ColumnKind::Date) return dateKeys(values.size(), [&](size_t i) -> const Value& { return values[i]; }, step);
    Keys k;
    std::unordered_map<std::string, int> at;
    for (const Value& v : values) {
        k.first.push_back(int(k.list.size()));
        const bool blank = v.isBlank() || (v.isText() && trim(v.str()).empty());
        const std::string label = blank ? "Empty" : v.isBool() ? (v.boolean() ? "Checked" : "Not checked") : v.isError() ? errText(v.err()) : oneLine(formatValue(v, format));
        const auto [i, fresh] = at.try_emplace(blank ? std::string() : lower(label), int(k.keys.size()));
        if (fresh) k.keys.push_back({label, label, blank ? Value() : v, -1, blank});
        k.list.push_back(i->second);
    }
    k.first.push_back(int(k.list.size()));
    return k;
}
Keys binKeys(const std::vector<double>& x, const std::string& format, double size) {
    Keys k;
    double lo = INFINITY, hi = -INFINITY;
    for (double v : x) if (!std::isnan(v)) { lo = std::min(lo, v); hi = std::max(hi, v); }
    if (lo > hi) { k.first.assign(x.size() + 1, 0); k.without = int(x.size()); return k; }
    if (!(size > 0) || (hi - lo) / size > 1000) { const auto t = axisTicks(lo, hi, 10); size = t.size() > 1 ? t[1] - t[0] : 1; }
    const double from = std::floor(lo / size + 1e-9);
    const int n = int(std::floor(hi / size + 1e-9) - from) + 1;
    k.ranges = true;
    for (int i = 0; i < n; ++i) {
        const double a = (from + i) * size, b = a + size, largest = std::max(std::abs(lo), std::abs(hi));
        Key q;
        q.tick = axisText(a, format, size, largest);
        q.label = q.tick + " to " + axisText(b, format, size, largest);
        q.order = Value::number(a);
        k.keys.push_back(std::move(q));
    }
    for (double v : x) {
        k.first.push_back(int(k.list.size()));
        if (std::isnan(v)) ++k.without; else k.list.push_back(std::clamp(int(std::floor(v / size + 1e-9) - from), 0, n - 1));
    }
    k.first.push_back(int(k.list.size()));
    return k;
}
bool before(const Key& a, const Key& b) {
    if (a.order.isBlank() || b.order.isBlank()) return !a.order.isBlank() && b.order.isBlank();
    return compareValues(a.order, b.order) < 0;
}

}  // namespace cells::keyed
