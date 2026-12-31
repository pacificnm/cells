// Reads the files inside a .zip, which is what an .xlsx workbook is.
#pragma once
#include <cstdint>
#include <map>
#include <string>

namespace cells {

class Zip {
public:
    bool open(const std::string& path, std::string* error);
    bool has(const std::string& name) const { return files_.count(key(name)) > 0; }
    // The unpacked file. False if it's missing or damaged, or if the workbook unpacks to an unreasonable size.
    bool read(const std::string& name, std::string& out);
    // Calls fn(name) with every file's name, in small letters.
    template <class F> void each(F fn) const { for (auto& [n, f] : files_) fn(n); }
    // The start of the file as it is on disk, to tell what an unreadable file really is.
    const std::string& raw() const { return data_; }

private:
    struct File { uint64_t at = 0, packed = 0; uint32_t crc = 0; int method = 0; };
    static std::string key(const std::string& name);
    uint64_t le(uint64_t p, int n) const;
    std::string data_;
    std::map<std::string, File> files_;
    uint64_t unpacked_ = 0;
};

}  // namespace cells
