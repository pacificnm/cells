// Keeps a sheet up to date with a table in an Excel file that another program writes. It goes one way: from the file
// to the sheet. Rows are found again by the columns that name them, so that what the person adds beside them stays.
#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "value.h"

namespace cells {

class Workbook;

// Where a sheet gets its rows from, and what goes where
struct Sync {
    std::string path;                 // the file; or the folder, if there is a pattern. Empty: the sheet has no source
    std::string pattern;              // the newest file with a name like this, such as "orders-*.xlsx"
    std::string tab;                  // the sheet in the file; empty: the first
    int head = 0;                     // its row with the names of the columns, counted from 0
    std::map<int, std::string> cols;  // the sheet's columns that the file fills, and what they are called there
    std::set<std::string> keys;       // the names of those that tell rows apart. Empty: rows are replaced in order
    std::set<std::string> skipped;    // columns of the file that stay out
    bool removes = false;             // rows that leave the file leave the sheet too
    bool grows = true;                // columns that are new in the file come along
    bool automatic = true;            // whenever the file changes, while the workbook is open
    std::string stamp;                // which version of the file was last brought in, by its name, time and size
    int64_t when = 0;                 // and when, in seconds since 1970
    std::string note;                 // and what changed
    bool on() const { return !path.empty(); }
    bool operator==(const Sync&) const = default;
    void remap(const std::function<int(int)>& fn);  // columns have new numbers; -1: gone. What is gone stays out from then on
    std::string settings() const;     // all but the columns, as saved in the file
    void setSettings(const std::string& s);
    std::string place() const;        // names the file or files, to remember that the person allowed them
};

struct SourceTable {
    struct Item { Value value; std::string format; };
    std::vector<std::string> names;             // every column has one, and no two are the same
    std::vector<std::vector<Item>> rows;        // as long as names; rows with nothing in them are left out
};
// Reads the whole file, with the answers its formulas had. `book` has to be new. Can run beside the window.
bool readSource(const std::string& path, Workbook& book, std::string* why);
int guessHead(const Workbook& book, int sheet);  // the row that looks like the names
SourceTable sourceTable(const Workbook& book, int sheet, int head);
// The sheet and row that the settings mean, in this version of the file. Says why if it isn't there
bool findTable(const Workbook& book, const Sync& s, SourceTable& out, std::string* why);
// Rows that can't be told apart by these columns, or have nothing in them
struct KeyCheck { int repeated = 0, blank = 0; };
KeyCheck checkKeys(const SourceTable& t, const std::set<std::string>& keys);
std::string guessKey(const SourceTable& t);  // a column that is different in every row, or nothing

struct SyncResult {
    int added = 0, updated = 0, removed = 0;
    int kept = 0;      // rows of the sheet that aren't in the file
    int blank = 0;     // rows of the file without anything to tell them by, which were left out
    int repeated = 0;  // rows of the file with the same key as one before
    std::vector<std::string> fresh, missing;  // columns that came along, and those that the file doesn't have any more
    bool changed() const { return added || updated || removed || !fresh.empty(); }
    std::string text() const;  // "3 rows added, 12 changed"
};

// The file's name as a pattern: what changes from day to day becomes *. Empty if nothing looks like that.
std::string patternOf(const std::string& file);
bool matchesPattern(const std::string& file, const std::string& pattern);  // capitals don't matter

}  // namespace cells
