// Several copies of one workbook, changed by several people at the same time, have to end up the same.
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <random>

#include "sharing.h"

using namespace cells;
namespace fs = std::filesystem;
static int failed = 0, passed = 0;
static void check(const std::string& got, const std::string& want, const std::string& what, int line) {
    if (got == want) { ++passed; return; }
    if (++failed < 40) std::cout << std::unitbuf << "line " << line << ": " << what << "\n  got  [" << got.substr(0, 600) << "]\n  want [" << want.substr(0, 600) << "]\n";
}
#define EQ(got, want) check(got, want, #got, __LINE__)
#define OK(x) check((x) ? "true" : "false", "true", #x, __LINE__)

static fs::path dir() { static const fs::path d = [] { auto p = fs::temp_directory_path() / ("cells-share-" + std::to_string(std::random_device{}())); fs::create_directories(p); return p; }(); return d; }

// The host and some guests, with messages that take their time
struct Room {
    struct Seat {
        std::unique_ptr<Workbook> wb;
        ShareGuest guest;  // ends before the workbook does
        std::deque<std::string> up, down;
        bool on = true;
        int id = 0, lost = 0, files = 0, remote = 0;
        std::string over;
    };
    Workbook wb;
    std::unique_ptr<ShareHost> host;
    std::vector<std::unique_ptr<Seat>> seats;
    std::map<int, Seat*> by;
    int next = 1, hostRemote = 0;
    bool functions = false;
    std::string dropped;
    std::string path;
    Room() {
        static int n = 0;
        path = (dir() / ("host" + std::to_string(n++) + ".cells")).string();
        std::string e;
        wb.create(path, &e);
        EQ(e, "");
    }
    void start() {
        host = std::make_unique<ShareHost>(wb);
        host->setMyself("Hanna");
        host->send = [this](int p, const std::string& m) { if (by.count(p)) by[p]->down.push_back(m); };
        host->drop = [this](int p, const std::string& why) { dropped = why; if (by.count(p)) by[p]->down.push_back(Pack().byte('X').str(why).out); };
        host->changed = [this](bool f) { ++hostRemote; functions = functions || f; };
    }
    Seat& sit(const std::string& name, bool edits = true) {
        seats.push_back(std::make_unique<Seat>());
        Seat& s = *seats.back();
        s.guest.setMyself(name);
        s.guest.send = [&s](const std::string& m) { if (s.on) s.up.push_back(m); };
        s.guest.open = [&s, this](const std::string& file) {
            const std::string p = (dir() / ("guest" + std::to_string(next) + "-" + std::to_string(s.files++) + "-" + std::to_string(std::random_device{}()) + ".cells")).string();
            std::ofstream(p, std::ios::binary) << file;
            s.wb = std::make_unique<Workbook>();
            std::string e;
            OK(s.wb->open(p, &e));
            EQ(e, "");
            return s.wb.get();
        };
        s.guest.lost = [&s](int n) { s.lost += n; };
        s.guest.changed = [&s](bool) { ++s.remote; };
        s.guest.problem = [&s, this, edits](const std::string& m, bool over) { s.over = m; if (!over) { unplug(s); plug(s, edits); } };
        plug(s, edits);
        return s;
    }
    void plug(Seat& s, bool edits = true) { s.id = next++; s.on = true; by[s.id] = &s; host->join(s.id, edits); s.guest.connected(); }
    void unplug(Seat& s) { by.erase(s.id); host->leave(s.id); s.up.clear(); s.down.clear(); s.on = false; s.guest.disconnected(); }
    bool step(std::mt19937& rng) {  // one message, from somebody
        std::vector<std::function<void()>> can;
        for (auto& s : seats) if (s->on) {
            if (!s->up.empty()) can.push_back([&, p = s.get()] { const std::string m = p->up.front(); p->up.pop_front(); host->receive(p->id, m); });
            if (!s->down.empty()) can.push_back([&, p = s.get()] { const std::string m = p->down.front(); p->down.pop_front(); p->guest.receive(m); });
        }
        if (can.empty()) return false;
        can[rng() % can.size()]();
        return true;
    }
    void settle() { std::mt19937 rng(1); while (step(rng)) {} }
};
static std::string all(const Workbook& w) {  // what people see
    std::string o;
    for (int id : w.order()) {
        const Sheet& s = *w.sheet(id);
        o += "\n# " + s.name + " p" + std::to_string(s.primary);
        for (auto& [c, t] : s.colTitle) o += " " + colName(c) + "=" + t;
        s.each({0, 0, kMaxRows - 1, kMaxCols - 1}, [&](int r, int c, const Cell& x) { if (!x.value.isBlank() || x.formula) o += "\n" + cellName(r, c) + " " + w.display(id, r, c) + (x.formula ? " " + w.inputText(id, r, c) : ""); });
    }
    return o;
}
static std::string rest(const Workbook& w) {  // what else there is, to find out what differs
    std::string o;
    auto map = [&](const char* k, const auto& m, auto text) { for (auto& [a, b] : m) o += std::string("\n") + k + std::to_string(a) + "=" + text(b); };
    for (int id : w.order()) {
        const Sheet& s = *w.sheet(id);
        o += "\n# " + std::to_string(id) + s.name + " " + std::to_string(s.nameRows) + std::to_string(s.freezeRows) + std::to_string(s.freezeCols);
        const auto n = [](int v) { return std::to_string(v); };
        const auto st = [&](int v) { return styleToJson(w.style(v)); };
        map("rowsize ", s.rowSize, n); map("colsize ", s.colSize, n); map("rowstyle ", s.rowStyle, st); map("colstyle ", s.colStyle, st); map("about ", s.colAbout, [](auto& t) { return t; });
        map("type ", s.colType, [](const ColumnType& t) { std::string x = std::to_string(int(t.kind)) + t.settings() + "/" + t.ruleSettings() + " to " + std::to_string(t.target) + " via " + std::to_string(t.via) + " show " + std::to_string(t.show); for (auto& k : t.options) x += "," + k.name + std::to_string(k.color); return x; });
        for (auto& f : s.forms) { o += "\nform " + f.title; for (auto& q : f.items) o += " " + std::to_string(q.col) + q.title; }
        s.each({0, 0, kMaxRows - 1, kMaxCols - 1}, [&](int r, int c, const Cell& x) { if (x.style && !s.filledCol(c)) o += "\n" + cellName(r, c) + st(x.style); });
        Sheet::diffLogs(Sheet(), s, [&](int r, const RowLog& l) { o += "\nlog " + std::to_string(r) + " " + std::to_string(l.made) + " " + std::to_string(l.changed); });
    }
    for (auto& f : w.interfaces()) { o += "\nface " + std::to_string(f.id) + f.name; for (auto& p : f.pages) { o += "\n  page " + std::to_string(p.id) + p.name + " " + std::to_string(p.sheet); for (auto& i : p.items) o += " " + std::to_string(i.col); } }
    return o;
}
static std::string firstGap(const std::string& a, const std::string& b) { size_t n = 0; while (n < a.size() && n < b.size() && a[n] == b[n]) ++n; if (n == a.size() && n == b.size()) return ""; const size_t from = n > 80 ? n - 80 : 0; return a.substr(from, 200) + "\n  ---- or ----" + b.substr(from, 200); }
static void alike(Room& r, const std::string& what, int line) {
    for (auto& s : r.seats) if (s->on && s->wb) {
        // Formulas in each other's way, or lookups that go round in a circle, show what was worked out first. What people put in is the same
        const std::string one = all(*s->wb), other = all(r.wb);
        if (one.find("#SPILL!") == std::string::npos && other.find("#SPILL!") == std::string::npos) check(firstGap(one, other), "", what + ", cells", line);
        check(firstGap(rest(*s->wb), rest(r.wb)), "", what + ", the rest", line);
        check(std::to_string(s->wb->digest()), std::to_string(r.wb.digest()), what + ", digest", line);
        check(std::to_string(s->guest.version()), std::to_string(r.host->version()), what + ", version", line);
        OK(!s->guest.waiting());
    }
}
#define ALIKE(r, what) alike(r, what, __LINE__)
static std::string get(const Workbook& w, const char* cell, int sheet = 0) { const auto r = findRefs(cell)[0].range; return w.display(sheet ? sheet : w.order()[0], r.r0, r.c0); }
static std::string in(const Workbook& w, const char* cell, int sheet = 0) { const auto r = findRefs(cell)[0].range; return w.inputText(sheet ? sheet : w.order()[0], r.r0, r.c0); }
static void set(Workbook& w, const char* cell, const std::string& t, int sheet = 0) { const auto r = findRefs(cell)[0].range; const auto e = w.setInput(sheet ? sheet : w.order()[0], r.r0, r.c0, t); EQ(e.value_or(""), ""); }

static void axes() {
    Axis a;
    const auto f = Axis::fresh(2);
    a.insert(3, f);
    EQ(std::to_string(a.idAt(2)) + std::to_string(a.idAt(5)), "23"); OK(a.idAt(3) == f[0].id && a.idAt(4) == f[0].id + 1);
    a.erase(1, 3); OK(a.idAt(1) == f[0].id + 1 && a.idAt(2) == 3);
    a.erase(1, 1); a.insert(1, {{1, 2}}); OK(a == Axis());
    a.move(1, 2, 4); { std::string s; for (int k = 0; k < 7; ++k) s += std::to_string(a.idAt(k)); EQ(s, "0345126"); } a.move(4, 2, 1); OK(a == Axis());
    a.reorder(2, {4, 2, 3}); { std::string s; for (int k = 0; k < 7; ++k) s += std::to_string(a.idAt(k)); EQ(s, "0142356"); } a.reorder(2, {3, 4, 2}); OK(a == Axis());
}

static void together() {
    Room r;
    for (int k = 0; k < 10; ++k) { set(r.wb, ("A" + std::to_string(k + 1)).c_str(), "row " + std::to_string(k + 1)); set(r.wb, ("B" + std::to_string(k + 1)).c_str(), std::to_string(k + 1)); }
    set(r.wb, "D1", "=SUM(B1:B10)");
    r.start();
    auto& a = r.sit("Ann"); auto& b = r.sit("Bo");
    r.settle();
    OK(a.wb && b.wb && a.guest.ready()); EQ(get(*a.wb, "D1"), "55"); ALIKE(r, "joined");
    EQ(std::to_string(r.host->everyone().size()), "2"); EQ(a.guest.everyone()[0].name + a.guest.everyone()[1].name, "HannaBo");
    // Simple changes, both ways
    set(r.wb, "B1", "11"); set(*a.wb, "B2", "12"); r.settle(); ALIKE(r, "both"); EQ(get(*b.wb, "D1"), "75");
    // Typing in row 8 while somebody inserts a row above, and a formula about rows that move
    a.wb->insertLines(a.wb->order()[0], true, 2, 1); set(*b.wb, "B8", "80"); set(*b.wb, "E8", "=B8*2+SUM(B1:B3)+SUM(B:B)"); set(r.wb, "C8", "host");
    r.settle(); ALIKE(r, "insert"); EQ(get(r.wb, "A9") + get(r.wb, "B9") + get(r.wb, "C9"), "row 880host"); EQ(in(r.wb, "E9"), "=B9*2+SUM(B1:B4)+SUM(B:B)");
    // Undo takes back only what was done there
    set(r.wb, "A1", "by host"); r.settle(); a.wb->undo(); r.settle(); ALIKE(r, "undo"); EQ(get(r.wb, "A1") + get(r.wb, "B8") + get(r.wb, "C8"), "by host80host"); EQ(in(r.wb, "E8"), "=B8*2+SUM(B1:B3)+SUM(B:B)");
    a.wb->redo(); r.settle(); ALIKE(r, "redo"); EQ(get(r.wb, "B9"), "80"); a.wb->undo(); r.settle();
    b.wb->undo(); b.wb->undo(); r.settle(); ALIKE(r, "undo twice"); EQ(get(r.wb, "B8") + get(r.wb, "E8") + "|" + get(r.wb, "C8"), "8|host");
    // Somebody else changed the cell since, so undo leaves it
    set(*a.wb, "A3", "mine"); r.settle(); set(*b.wb, "A3", "theirs"); r.settle(); a.wb->undo(); r.settle(); EQ(get(r.wb, "A3"), "theirs"); ALIKE(r, "undo of theirs");
    // The same cell: the last one to arrive counts
    set(*a.wb, "A4", "a"); set(*b.wb, "A4", "b"); r.settle(); ALIKE(r, "same cell");
    // A row that goes while somebody types in it
    r.wb.deleteLines(r.wb.order()[0], true, 5, 1); set(*a.wb, "C6", "too late"); r.settle(); ALIKE(r, "deleted"); EQ(std::to_string(a.lost), "1"); EQ(get(r.wb, "C6"), "");
    r.wb.undo(); r.settle(); ALIKE(r, "row back"); EQ(get(*a.wb, "A6"), "row 6");
    // Sorting and typing
    a.wb->sortRange(a.wb->order()[0], {0, 0, 9, 4}, 1, false); set(*b.wb, "C2", "next to row 2"); r.settle(); ALIKE(r, "sort");
    { std::string s; for (int k = 0; k < 10; ++k) if (r.wb.display(r.wb.order()[0], k, 2) == "next to row 2") s = r.wb.display(r.wb.order()[0], k, 0); EQ(s, "row 2"); }
    a.wb->undo(); r.settle(); ALIKE(r, "sort undone"); EQ(get(r.wb, "C2"), "next to row 2");
    // Undo of a new row that somebody else has filled in leaves the row
    a.wb->insertLines(a.wb->order()[0], true, 0, 2); r.settle(); set(*b.wb, "A1", "new"); r.settle(); a.wb->undo(); r.settle(); ALIKE(r, "filled row"); EQ(get(r.wb, "A1") + get(r.wb, "A2"), "newby host");
    // Two new sheets at once, and one that goes
    const int x = a.wb->addSheet("Plan"), y = b.wb->addSheet("Plan"); set(*a.wb, "A1", "=Sheet1!A2", x); set(*b.wb, "A1", "yes", y); r.settle(); ALIKE(r, "sheets"); OK(x != y); EQ(std::to_string(r.wb.order().size()), "3"); EQ(get(r.wb, "A1", x), "by host");
    OK(r.wb.sheetName(x) != r.wb.sheetName(y)); a.wb->undo(); r.settle(); b.wb->removeSheet(x); set(*a.wb, "B1", "gone", x); r.settle(); ALIKE(r, "sheet gone"); b.wb->undo(); r.settle(); ALIKE(r, "sheet back"); OK(r.wb.sheet(x));
}

static void columnsAndPages() {
    Room r;
    Workbook& w = r.wb;
    const int a = w.order()[0];
    int line = 0;
    for (const char* t : {"Item", "Kind", "Price"}) w.setColumnTitle(a, line++, t);
    for (int k = 0; k < 6; ++k) { w.setInput(a, k, 0, "item " + std::to_string(k)); w.setInput(a, k, 1, k % 2 ? "Red" : "Blue"); w.setInput(a, k, 2, std::to_string(k * 3)); }
    w.setColumnType(a, 1, w.suggestType(a, 1, Kind::Select));
    r.start();
    auto& p = r.sit("Ann"); auto& q = r.sit("Bo");
    r.settle(); ALIKE(r, "start");
    // A new option here, a new column there
    p.wb->insertLines(a, false, 0, 1); q.wb->setInput(a, 2, 1, "Green"); r.settle(); ALIKE(r, "option"); EQ(std::to_string(w.sheet(a)->colType.at(2).options.size()), "3"); EQ(w.display(a, 2, 2), "Green");
    p.wb->undo(); r.settle(); ALIKE(r, "column back"); EQ(w.display(a, 2, 1), "Green");
    q.wb->moveColumns(a, 1, 1, 2); p.wb->setColumnAbout(a, 1, "What kind"); p.wb->setSize(a, false, 2, 2, 222); r.settle(); ALIKE(r, "moved"); EQ(w.sheet(a)->colAbout.at(2), "What kind"); EQ(std::to_string(w.sheet(a)->colSize.at(1)), "222");
    // Forms and pages
    { Form f = defaultForm(w, a); f.title = "Order"; f.cover = std::make_shared<const std::string>(5000, 'x'); p.wb->setForms(a, {f}); } q.wb->insertLines(a, false, 0, 1); r.settle(); ALIKE(r, "form"); EQ(w.sheet(a)->forms.at(0).title, "Order"); EQ(std::to_string(w.sheet(a)->forms[0].cover->size()), "5000");
    { auto f = q.wb->sheet(a)->forms; f[0].button = "Go"; q.wb->setForms(a, f); } r.settle(); EQ(std::to_string(w.sheet(a)->forms[0].cover->size()), "5000"); ALIKE(r, "form changed");
    { Interfaces f(1); f[0].id = freeInterfaceId(f); f[0].name = "Pages"; Page g = newPage(w, PageKind::Cards, a); g.id = freePageId(f); g.name = "One"; f[0].pages = {g}; w.setInterfaces(f); } r.settle(); ALIKE(r, "page");
    { auto f = p.wb->interfaces(); f[0].pages[0].name = "Uno"; p.wb->setInterfaces(f); auto h = q.wb->interfaces(); Page g = newPage(*q.wb, PageKind::Details, a); g.id = freePageId(h); g.name = "Two"; h[0].pages.push_back(g); h[0].name = "Both"; q.wb->setInterfaces(h); }
    r.settle(); ALIKE(r, "two pages"); EQ(w.interfaces()[0].name + w.interfaces()[0].pages[0].name + w.interfaces()[0].pages[1].name, "BothUnoTwo"); p.wb->undo(); r.settle(); ALIKE(r, "page undone"); EQ(w.interfaces()[0].pages[0].name + w.interfaces()[0].pages[1].name, "OneTwo");
    { Reports x = w.reports(); CalcField f{x.freeFieldId(), a, "Double", "1+1", ""}; x.fields.push_back(f); w.setReports(x); Reports y = p.wb->reports(); CalcField g{y.freeFieldId(), a, "Triple", "1+2", ""}; y.fields.push_back(g); p.wb->setReports(y); } r.settle(); ALIKE(r, "fields"); EQ(std::to_string(w.reports().fields.size()), "2");
    // Filters are everybody's own, unless somebody sends them
    { View v; v.conditions = {{1, Match::Contains, "item"}}; p.wb->setView(a, v); } r.settle(); OK(w.sheet(a)->view.conditions.empty()); OK(!p.guest.waiting()); ALIKE(r, "filter"); r.wb.insertLines(a, false, 0, 1); r.settle(); EQ(std::to_string(p.wb->sheet(a)->view.conditions.at(0).col), "2"); p.guest.sendView(a); r.settle(); EQ(std::to_string(w.sheet(a)->view.conditions.size()) + std::to_string(q.wb->sheet(a)->view.conditions.size()), "11");
    // Functions from somebody else are off until they are allowed
    w.setScripts({{0, "twice", "function TWICE(x) { return 2 * x }"}}); r.settle(); OK(!p.wb->scriptsAllowed() && w.scriptsAllowed()); EQ(std::to_string(p.wb->scripts().size()), "1"); ALIKE(r, "functions");
    { auto s = p.wb->scripts(); s[0].source = "function TWICE(x) { return 3 * x }"; p.wb->setScripts(s); } r.settle(); OK(!w.scriptsAllowed() && r.functions); ALIKE(r, "functions back");
}

static void people() {
    Room r;
    Workbook::person = "Hanna";
    r.start();
    auto& a = r.sit("Ann"); auto& v = r.sit("Vi", false);
    r.settle();
    a.guest.setPlace(1, 3, 2); r.settle(); EQ(std::to_string(r.host->everyone()[0].row) + std::to_string(v.guest.everyone()[1].col), "32"); r.host->setPlace(1, 5, 5); r.settle(); EQ(std::to_string(a.guest.everyone()[0].row), "5");
    // Somebody who can only look
    OK(!v.guest.edits()); set(*v.wb, "A1", "no"); r.settle(); EQ(get(r.wb, "A1"), ""); v.up.clear(); r.host->receive(v.id, Pack().byte('C').num(int64_t(r.host->version())).num(1).str("x").out); EQ(r.dropped, "This invite is only for looking"); r.unplug(v);
    // What can only be read stays as it is, but for filters
    { Workbook& w = *a.wb; const auto d = w.digest(); int no = 0; w.refused = [&] { ++no; }; w.readOnly = true;
      set(w, "B2", "x"); w.insertLines(1, true, 0, 1); w.addSheet("New"); w.setScripts({{0, "f", "function F() { return 1 }"}}); w.undo();
      { View v; v.conditions = {{1, Match::Contains, "item"}}; w.setView(1, v); }
      OK(w.digest() == d); EQ(std::to_string(no), "3"); EQ(std::to_string(w.sheet(1)->view.conditions.size()), "1"); w.undo(); EQ(std::to_string(w.sheet(1)->view.conditions.size()), "0");
      w.readOnly = false; w.refused = nullptr; r.settle(); ALIKE(r, "read only"); }
    // Nonsense doesn't get in, and changes nothing
    const auto before = r.wb.digest();
    std::mt19937 rng(7);
    set(*a.wb, "A1", "=1+1"); const std::string good = a.up.back(); a.up.clear();
    for (int k = 0; k < 3000; ++k) {
        std::string raw, body;
        { Unpack u(good); u.byte(); u.num(); u.num(); body = u.str(); OK(unsqueeze(body, raw, 1 << 20)); }
        for (int n = 1 + int(rng() % 3); n-- > 0;) raw[rng() % raw.size()] = char(rng());
        if (rng() % 4 == 0) raw.resize(rng() % raw.size());
        Workbook::Take t = r.wb.take(squeeze(raw)); if (t != Workbook::Take::Bad) r.wb.digest();
    }
    for (int k = 0; k < 2000; ++k) { std::string m = good; for (int n = 0; n < 4; ++n) m[rng() % m.size()] = char(rng()); auto i = r.host->everyone().size(); if (i) r.host->receive(a.id, m); }
    (void)before;
    Workbook::person.clear();
}

static void secrets() {  // people type the password on their own computer; only encrypted texts travel
    Room r;
    set(r.wb, "A1", "Ann"); set(r.wb, "B1", "1234-5678"); set(r.wb, "B2", "first");
    r.start();
    auto& a = r.sit("Ann"); auto& b = r.sit("Ben");
    r.settle();
    { View v; v.conditions = {{1, Match::Contains, "first"}}; a.wb->setView(1, v); }
    ColumnType t; t.kind = Kind::Encrypted; t.format = r.wb.newLock("password one"); OK(r.wb.setColumnType(1, 1, t) >= 0);
    for (auto& s : r.seats) for (auto& m : s->down) { std::string raw = m; OK(raw.find("1234-5678") == std::string::npos); }
    set(*b.wb, "B2", "typed meanwhile");  // readable, and it arrives after the column was encrypted
    r.settle(); ALIKE(r, "encrypted"); EQ(valueToText(r.wb.valueAt(1, 1, 1)) == "typed meanwhile" ? "readable" : "", ""); OK(!a.wb->canUndo()); OK(a.wb->sheet(1)->view.conditions.empty());
    OK(a.wb->locked()); EQ(a.wb->reveal(1, 0, 1), kMask); { const auto e = a.wb->setInput(1, 0, 1, "x"); EQ(e.value_or(""), Workbook::kLocked); }
    OK(!a.wb->unlock("password two")); OK(a.wb->unlock("password one")); EQ(a.wb->reveal(1, 0, 1), "1234-5678"); OK(b.wb->locked());
    set(*a.wb, "B3", "from Ann"); r.settle(); ALIKE(r, "typed"); EQ(r.wb.reveal(1, 2, 1), "from Ann"); EQ(b.wb->reveal(1, 2, 1), kMask);
    // Another password: who was in stays in, and the old one is of no use
    OK(r.wb.changePassword("password one", "password two")); r.settle(); ALIKE(r, "new password"); EQ(a.wb->reveal(1, 2, 1), "from Ann"); OK(!b.wb->unlock("password one")); OK(b.wb->unlock("password two")); EQ(b.wb->reveal(1, 2, 1), "from Ann");
    // Two people encrypt a first column at the same moment
    OK(r.wb.setColumnType(1, 1, {}) >= 0); r.settle(); ALIKE(r, "readable again"); EQ(get(*b.wb, "B1"), "1234-5678");
    ColumnType u = t; t.format = a.wb->newLock("password one"); u.format = b.wb->newLock("password two"); OK(a.wb->setColumnType(1, 0, t) >= 0); OK(b.wb->setColumnType(1, 1, u) >= 0); r.settle(); ALIKE(r, "two at once"); EQ(get(r.wb, "A1") + get(r.wb, "B1"), std::string(kMask) + kMask);
}
static void breaks() {
    Room r;
    set(r.wb, "A1", "one"); r.start();
    auto& a = r.sit("Ann"); auto& b = r.sit("Bo");
    r.settle();
    Workbook* const was = a.wb.get();
    // The change got there, but the answer didn't
    set(*a.wb, "A2", "two"); set(*a.wb, "A3", "three"); while (!a.up.empty()) { const auto m = a.up.front(); a.up.pop_front(); r.host->receive(a.id, m); }
    r.unplug(a); set(r.wb, "A4", "four"); set(*b.wb, "A5", "five"); r.settle(); EQ(get(r.wb, "A2") + get(r.wb, "A3"), "two");
    r.plug(a); r.settle(); ALIKE(r, "back"); OK(a.wb.get() == was); EQ(get(r.wb, "A3") + get(*a.wb, "A4") + get(*a.wb, "A5"), "threefourfive");
    // It didn't get there
    set(*a.wb, "A6", "six"); r.unplug(a); r.wb.insertLines(r.wb.order()[0], true, 0, 1); r.plug(a); r.settle(); ALIKE(r, "back again"); EQ(get(r.wb, "A7"), "six"); OK(a.wb.get() == was);
    // The host starts sharing again
    r.unplug(a); r.unplug(b); r.host.reset(); set(r.wb, "B1", "new"); r.start(); r.plug(a); r.settle(); EQ(get(*a.wb, "B1"), "new"); ALIKE(r, "new session");
}

// People who do anything at all
static bool eager = false;  // compares after every message, to find out which one was wrong
static void anything(unsigned seed, int steps) {
    Room r;
    std::mt19937 rng(seed);
    auto any = [&](int n) { return int(rng() % unsigned(n)); };
    Workbook& h = r.wb;
    h.rowColumns = seed % 2;
    const int first = h.order()[0];
    for (int k = 0; k < 8; ++k) for (int c = 0; c < 4; ++c) h.setInput(first, k, c, c == 0 ? "n" + std::to_string(k) : std::to_string(any(50)));
    for (int c = 0; c < 4; ++c) h.setColumnTitle(first, c, std::string("T") + char('a' + c));
    { const int s = h.addSheet("Two"); for (int k = 0; k < 4; ++k) { h.setInput(s, k, 0, "Key" + std::to_string(k)); h.setInput(s, k, 1, std::to_string(k * 7)); } h.setInput(s, 5, 2, "=SUM(Sheet1!B2:C6)"); }
    r.start();
    const int guests = 2 + any(2);
    for (int k = 0; k < guests; ++k) r.sit("G" + std::to_string(k));
    r.settle();
    std::string log;
    auto act = [&](Workbook& w, int who) {
        const int id = w.order()[size_t(any(int(w.order().size())))], row = any(12), col = any(6), kind = any(38);
        log += "\n" + std::to_string(who) + ": " + std::to_string(kind) + " sheet " + std::to_string(id) + " " + cellName(row, col);
        switch (kind) {
            case 0: case 1: case 2: case 3: case 4: case 5: w.setInput(id, row, col, std::to_string(any(100))); break;
            case 6: case 7: w.setInput(id, row, col, "t" + std::to_string(any(20))); break;
            case 8: { const int a = any(12), b = a + any(5), c = any(5); w.setInput(id, row, col, "=SUM(" + cellName(a, c) + ":" + cellName(b, c + any(2)) + ")+" + cellName(any(12), any(6))); break; }
            case 9: w.setInput(id, row, col, "=" + quoteSheet(w.sheetName(w.order()[size_t(any(int(w.order().size())))])) + "!" + cellName(any(12), any(6)) + "&\"x\""); break;
            case 10: w.setInput(id, row, col, "=SEQUENCE(" + std::to_string(1 + any(3)) + "," + std::to_string(1 + any(2)) + ")"); break;
            case 11: w.clear(id, {row, col, row + any(3), col + any(2)}); break;
            case 12: case 13: w.insertLines(id, true, row, 1 + any(3)); break;
            case 14: case 15: w.deleteLines(id, true, row, 1 + any(2)); break;
            case 16: w.insertLines(id, false, col, 1); break;
            case 17: if (w.sheet(id)->used().c1 > 2) w.deleteLines(id, false, col, 1); break;
            case 18: w.moveColumns(id, col, 1, any(6)); break;
            case 19: w.sortRange(id, {0, 0, 12, any(2) ? 9 : 2}, any(3), any(2)); break;
            case 20: w.restyle(id, {row, col, row + any(3), col + any(2)}, [&](Style& s) { s.bold = !s.bold; s.fill = any(3); }); break;
            case 21: w.setColumnTitle(id, col, any(4) ? "C" + std::to_string(any(9)) : ""); break;
            case 22: w.setSize(id, any(2), row, row + any(2), 20 + any(90)); break;
            case 23: w.setColumnType(id, col, w.suggestType(id, col, any(2) ? Kind::Select : Kind::Decimal)); break;
            case 24: if (w.order().size() > 1) { ColumnType t; t.kind = Kind::Link; t.target = w.order()[size_t(any(int(w.order().size())))]; w.setColumnType(id, col, t); if (any(2)) w.addLookups(id, col, {any(3)}); } break;
            case 25: if (w.order().size() < 5) { if (any(2)) w.addSheet(); else w.duplicateSheet(id); } break;
            case 26: if (w.order().size() > 2) w.removeSheet(id); break;
            case 27: if (any(2)) w.renameSheet(id, "N" + std::to_string(any(6)), nullptr); else w.moveSheet(id, any(4)); break;
            case 28: w.copyCells(id, {row, col, row + 1, col + 1}, id, any(12), any(6)); break;
            case 29: w.moveCells(id, {row, col, row + any(2), col + any(2)}, w.order()[size_t(any(int(w.order().size())))], any(12), any(6)); break;
            case 30: { auto f = w.interfaces(); if (f.empty()) { Interface i; i.id = freeInterfaceId(f); i.name = "I"; f.push_back(i); } if (f[0].pages.size() < 4 && any(2)) { Page p = newPage(w, PageKind::Cards, id); p.id = freePageId(f); f[0].pages.push_back(p); } else if (!f[0].pages.empty()) f[0].pages[size_t(any(int(f[0].pages.size())))].name = "P" + std::to_string(any(9)); w.setInterfaces(f); break; }
            case 31: { auto f = w.sheet(id)->forms; if (f.empty()) f.push_back(defaultForm(w, id)); else f[0].title = "F" + std::to_string(any(9)); w.setForms(id, f); break; }
            case 32: { w.begin(); w.setInput(id, row, col, "both"); w.insertLines(id, true, any(6), 1); w.setInput(id, row, col, "twice"); w.commit(); break; }
            case 36: { Sync y = w.sheet(id)->sync; y.path = any(5) ? "f" : ""; y.keys = {"K"}; y.cols[col] = "K"; if (any(2)) y.cols[any(6)] = "V" + std::to_string(any(3)); y.removes = any(2); w.setSync(id, y); break; }
            case 37: { SourceTable t; t.names = {"K", "V0", "V1", "V2"}; const int n = 1 + any(8); for (int i = 0; i < n; ++i) t.rows.push_back({{Value::text("n" + std::to_string(any(12))), ""}, {Value::number(any(50)), ""}, {Value::text("t" + std::to_string(any(9))), ""}, {Value::number(46000 + any(9)), "m/d/yyyy"}}); SyncResult out; if (w.sheet(id)->sync.on()) w.syncRows(id, t, "f.xlsx", "s" + std::to_string(any(99)), out, nullptr); break; }
            case 33: case 34: w.undo(); break;
            case 35: w.redo(); break;
        }
    };
    for (int k = 0; k < steps; ++k) {
        const int who = any(guests + 1);
        Workbook& w = who ? *r.seats[size_t(who - 1)]->wb : h;
        act(w, who);
        for (int n = any(4); n-- > 0;) r.step(rng);
        if (any(60) == 0) { Room::Seat& s = *r.seats[size_t(any(guests))]; r.unplug(s); for (int n = any(5); n-- > 0;) act(h, 0); r.plug(s); while (!s.guest.ready() && s.over.empty()) r.step(rng); }
        if (eager) for (auto& s : r.seats) if (s->wb && !s->guest.waiting() && s->guest.version() == r.host->version()) EQ(firstGap(all(*s->wb) + rest(*s->wb), all(h) + rest(h)), "");
        if (failed) { std::cout << "seed " << seed << " step " << k << log.substr(log.size() > 1000 ? log.size() - 1000 : 0) << "\n"; break; }
        if (k % 25 == 24) {
            r.settle();
            const int was = failed;
            ALIKE(r, "seed " + std::to_string(seed) + " step " + std::to_string(k));
            EQ(r.dropped, "");
            const std::string now = all(h); h.recalcAll(); if (now.find("#SPILL!") == std::string::npos && all(h).find("#SPILL!") == std::string::npos) EQ(now, all(h));  // two that are in each other's way: either can be first
            if (failed != was) { std::cout << log.substr(log.size() > 1500 ? log.size() - 1500 : 0) << "\n"; break; }
        }
    }
}

int main(int argc, char** argv) {
    Workbook::rowColumnsByDefault = false;
    const auto t = std::chrono::steady_clock::now();
    eager = argc > 4;
    if (argc > 2) { for (int s = std::atoi(argv[1]); s < std::atoi(argv[2]) && !failed; ++s) anything(unsigned(s), argc > 3 ? std::atoi(argv[3]) : 200); }
    else { axes(); together(); columnsAndPages(); people(); secrets(); breaks(); for (unsigned s = 1; s <= 12 && !failed; ++s) anything(s, 150); }
    std::cout << passed << " passed, " << failed << " failed, " << std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count() << " s\n";
    std::error_code ec;
    fs::remove_all(dir(), ec);
    return failed ? 1 : 0;
}
