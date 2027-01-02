// Several copies of one workbook that stay the same while people change them, without anything about networks.
//
// One copy is the host's. It puts all changes in one order and gives each a number. Everybody else changes their own copy
// right away and sends the host one change at a time. The host takes it only if it was made on the newest version; if not,
// that computer first gets what it missed, does its own changes again on top of that, and sends them again. So every copy
// goes through the same versions, and nobody has to work out how two changes fit together but the one who came later.
#pragma once
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "workbook.h"

namespace cells {

// What goes over the wire. Messages can come from anyone, so reading checks everything and never throws.
class Pack {
public:
    std::string out;
    Pack& byte(int v) { out += char(v); return *this; }
    Pack& num(int64_t v);
    Pack& real(double v);
    Pack& str(const std::string& s) { num(int64_t(s.size())); out += s; return *this; }
};
class Unpack {
public:
    explicit Unpack(const std::string& s, size_t from = 0) : s_(s), p_(from) {}
    bool ok = true;
    int byte();
    int64_t num();
    int num(int64_t lo, int64_t hi) { const int64_t v = num(); if (v < lo || v > hi) { ok = false; return int(lo); } return int(v); }
    double real();
    std::string str();
    size_t count(int64_t most) { const int64_t n = num(); if (n < 0 || n > most || uint64_t(n) > s_.size() - p_) { ok = false; return 0; } return size_t(n); }
    bool done() const { return ok && p_ == s_.size(); }
private:
    const std::string& s_;
    size_t p_;
};
std::string squeeze(const std::string& s);
bool unsqueeze(const std::string& s, std::string& out, size_t most);

// How long a message can be. The whole workbook comes from the host only.
constexpr size_t kMaxChangeBytes = size_t(64) << 20, kMaxWorkbookBytes = size_t(1) << 30;

struct Person {
    int id = 0;  // 0: the host
    std::string name;
    bool edits = true;
    int color = 0;               // which of the colors for people
    int sheet = 0, row = -1, col = -1;  // the cell they are in, if any
    bool operator==(const Person&) const = default;
};

class ShareHost {
public:
    explicit ShareHost(Workbook& wb);
    ~ShareHost();
    // For the network to do
    std::function<void(int person, const std::string& message)> send;
    std::function<void(int person, const std::string& why)> drop;
    // For the window
    std::function<void(bool functions)> changed;  // somebody changed the workbook. functions: they are off until allowed
    std::function<void()> people;                 // who is there, or where

    void join(int person, bool edits);  // somebody with a good invite; they say who they are in their first message
    void leave(int person);
    void receive(int person, const std::string& message);
    void setMyself(const std::string& name) { me_.name = name; }
    void setPlace(int sheet, int row, int col);
    void sendView(int sheet);  // the filters and groups of a sheet, for everyone
    void tick();               // now and then: lets everyone check that they have the same workbook
    std::vector<Person> everyone() const;  // those who are fully in, without the host
    uint64_t version() const { return version_; }

private:
    struct Guest { Person who; bool in = false; std::string token; std::vector<int> ids; };
    struct Past { uint64_t version; std::string token; int64_t seq; std::string message; };
    void accept(const std::string& change, const std::string& token, int64_t seq, int from);
    void toAll(const std::string& message, int but = -1);
    void tellPeople();
    Workbook& wb_;
    Person me_;
    std::string session_;
    uint64_t version_ = 1, checked_ = 0;
    std::map<int, Guest> guests_;
    std::deque<Past> past_;  // for somebody who was away for a moment
    size_t pastBytes_ = 0;
};

class ShareGuest {
public:
    ShareGuest();
    ~ShareGuest();
    std::function<void(const std::string& message)> send;
    // The whole workbook came. Opens it and gives it back, or null. It has to live until the next one or the end.
    std::function<Workbook*(const std::string& file)> open;
    std::function<void(bool functions)> changed;
    std::function<void()> people;
    std::function<void(const std::string& message, bool over)> problem;  // over: no use trying again. If not, it needs a new connection
    std::function<void(int cells)> lost;  // typed where somebody else deleted the row or column

    void setMyself(const std::string& name) { name_ = name; }
    void connected();     // also after a break
    void disconnected();  // the workbook can only be read until the host is back
    void receive(const std::string& message);
    void setPlace(int sheet, int row, int col);
    void sendView(int sheet);
    bool ready() const { return ready_; }
    bool edits() const { return edits_; }
    bool waiting() const { return !pending_.empty(); }  // the host doesn't have everything yet
    std::vector<Person> everyone() const { return people_; }  // the others, with the host first
    int myId() const { return id_; }
    uint64_t version() const { return version_; }

private:
    void made(const Workbook::ChangePtr& c);
    void push();
    void acked();
    void take(const std::string& change);
    Workbook* wb_ = nullptr;
    std::string name_, session_, token_;
    int id_ = 0;
    bool ready_ = false, edits_ = false, flying_ = false, busy_ = false;
    uint64_t version_ = 0;
    int64_t seq_ = 0, offset_ = 0;
    Workbook::StatePtr agreed_;  // the newest version from the host; the workbook is this and then `pending_`
    std::deque<Workbook::ChangePtr> pending_;
    std::vector<Person> people_;
    int sheet_ = 0, row_ = -1, col_ = -1;
};

}  // namespace cells
