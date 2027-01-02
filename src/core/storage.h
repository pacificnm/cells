// Reads and writes a workbook's SQLite file. Writing happens on its own thread.
#pragma once
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "workbook.h"

struct sqlite3;

namespace cells {

class Storage {
public:
    ~Storage();
    static std::unique_ptr<Storage> open(const std::string& path, bool create, std::string* error);
    // A workbook in memory, for sending parts of one to another computer
    static std::unique_ptr<Storage> fromBytes(const std::string& bytes, std::string* error);
    std::string bytes();
    uint64_t hash();  // of every row in it
    // `spilled` gets each cell that a formula in another cell fills, with that cell.
    bool load(Workbook& wb, std::vector<std::pair<CellKey, CellKey>>& spilled, std::string* error);
    void remember(const Workbook& wb);  // the file already holds exactly this
    // Queues whatever changed since the last call.
    void save(const Workbook& wb);
    bool flush(std::string* error);
    bool copyTo(const std::string& path, std::string* error);
    std::string error() const;
    bool busy() const;

private:
    static std::unique_ptr<Storage> open(const std::string& path, bool create, const std::string* bytes, std::string* error);
    struct CellRow { int sheet, row, col; Cell cell; CellKey by = 0; };
    struct Job {
        std::vector<CellRow> cells;
        std::vector<std::shared_ptr<const Sheet>> layouts;       // sheets whose sizes or styles changed
        std::vector<std::tuple<int, int, RowLog>> logs;          // sheet, row
        std::vector<std::shared_ptr<const Sheet>> forms;         // sheets whose forms changed
        std::vector<std::tuple<int, std::string, int, int, int>> tabs;  // id, name, position, freeze rows, freeze columns
        std::vector<int> removed;
        std::vector<std::pair<int, std::string>> styles;
        std::optional<std::string> names;
        std::optional<Interfaces> faces;
        std::optional<Reports> reports;
        std::vector<int> pages;  // ids of the pages in there that changed
        bool scripts = false;
        bool scrub = false;  // a column became encrypted: what was readable has to leave the file
        std::vector<Script> scriptRows;
    };
    void run();
    bool write(const Job& j, std::string& error);
    static std::string nameRows(const Workbook& wb);

    sqlite3* db_ = nullptr;
    std::thread thread_;
    mutable std::mutex mu_;
    std::condition_variable wake_, idle_;
    std::deque<Job> jobs_;
    bool scrub_ = false;  // still to do
    bool stop_ = false, working_ = false;
    std::string error_;

    // What is (or will be) on disk.
    std::unordered_map<int, std::shared_ptr<const Sheet>> saved_;
    std::vector<int> savedOrder_;
    std::vector<Script> savedScripts_;
    Interfaces savedFaces_;
    Reports savedReports_;
    std::optional<std::string> savedNames_;  // nothing: the file is from before 0.11
    size_t savedStyles_ = 1;
};

}  // namespace cells
