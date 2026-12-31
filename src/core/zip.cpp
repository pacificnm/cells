#include "zip.h"

#include <zlib.h>

#include <algorithm>
#include <fstream>

#include "value.h"

namespace cells {

static constexpr uint64_t kMaxPart = 1ull << 30, kMaxTotal = 3ull << 30;  // stops a tiny file from filling the memory

std::string Zip::key(const std::string& name) {
    std::string k = lower(name);
    std::replace(k.begin(), k.end(), '\\', '/');
    while (!k.empty() && k[0] == '/') k.erase(0, 1);
    return k;
}
uint64_t Zip::le(uint64_t p, int n) const {
    uint64_t v = 0;
    if (p > data_.size() || data_.size() - p < uint64_t(n)) return 0;
    for (int i = n; i-- > 0;) v = v << 8 | uint8_t(data_[p + i]);
    return v;
}
bool Zip::open(const std::string& path, std::string* error) {
    auto fail = [&](const char* m) { if (error) *error = m; return false; };
    std::ifstream in(toPath(path), std::ios::binary | std::ios::ate);
    if (!in) return fail("Cells couldn't read this file.");
    const std::streamoff size = in.tellg();
    if (size < 0) return fail("Cells couldn't read this file.");
    if (uint64_t(size) > kMaxPart) return fail("This file is too large.");
    data_.resize(size_t(size));
    in.seekg(0);
    if (size && !in.read(data_.data(), size)) return fail("Cells couldn't read this file.");

    const char* damaged = "This file is damaged, or isn't an Excel workbook.";
    const size_t end = data_.rfind("PK\5\6");
    if (end == data_.npos || data_.size() - end < 22) return fail(damaged);
    uint64_t count = le(end + 10, 2), dir = le(end + 16, 4);
    if ((count == 0xFFFF || dir == 0xFFFFFFFF) && end >= 20 && data_.compare(end - 20, 4, "PK\6\7") == 0) {
        const uint64_t e = le(end - 12, 8);
        count = le(e + 32, 8);
        dir = le(e + 48, 8);
    }
    for (uint64_t p = dir; count-- > 0;) {
        if (p > data_.size() || data_.size() - p < 46 || data_.compare(p, 4, "PK\1\2") != 0) return fail(damaged);
        const uint64_t name = le(p + 28, 2), extra = le(p + 30, 2), note = le(p + 32, 2);
        if (data_.size() - p - 46 < name + extra) return fail(damaged);
        File f;
        f.method = int(le(p + 10, 2));
        f.crc = uint32_t(le(p + 16, 4));
        f.packed = le(p + 20, 4);
        f.at = le(p + 42, 4);
        const bool bigSize = le(p + 24, 4) == 0xFFFFFFFF;
        for (uint64_t x = p + 46 + name, stop = x + extra; x + 4 <= stop; x += 4 + le(x + 2, 2)) {
            if (le(x, 2) != 1) continue;  // sizes that need 64 bits
            uint64_t q = x + 4 + (bigSize ? 8 : 0);
            if (f.packed == 0xFFFFFFFF) { f.packed = le(q, 8); q += 8; }
            if (f.at == 0xFFFFFFFF) f.at = le(q, 8);
        }
        if (le(p + 8, 2) & 1) return fail("This workbook is protected with a password. Remove the password in Excel, then import it.");
        files_[key(data_.substr(p + 46, name))] = f;
        p += 46 + name + extra + note;
    }
    return true;
}
bool Zip::read(const std::string& name, std::string& out) {
    out.clear();
    const auto i = files_.find(key(name));
    if (i == files_.end()) return false;
    const File& f = i->second;
    if (f.at > data_.size() || data_.size() - f.at < 30 || data_.compare(f.at, 4, "PK\3\4") != 0) return false;
    const uint64_t start = f.at + 30 + le(f.at + 26, 2) + le(f.at + 28, 2);
    if (start > data_.size() || data_.size() - start < f.packed) return false;
    if (f.method == 0) out.assign(data_, start, f.packed);
    else if (f.method == 8) {
        z_stream z{};
        if (inflateInit2(&z, -15) != Z_OK) return false;
        z.next_in = reinterpret_cast<Bytef*>(data_.data() + start);
        z.avail_in = uInt(f.packed);
        int rc = Z_OK;
        size_t have = 0;
        while (rc == Z_OK) {
            if (have > kMaxPart) break;
            out.resize(std::max<size_t>(have * 2, 1 << 16));
            const size_t room = out.size() - have;
            z.next_out = reinterpret_cast<Bytef*>(out.data() + have);
            z.avail_out = uInt(room);
            rc = inflate(&z, Z_NO_FLUSH);
            have += room - z.avail_out;
            if (rc == Z_OK && z.avail_out == room) break;  // cut short
        }
        inflateEnd(&z);
        out.resize(have);
        if (rc != Z_STREAM_END) { out.clear(); return false; }
    } else return false;
    unpacked_ += out.size();
    uLong crc = crc32(0, nullptr, 0);
    for (size_t p = 0; p < out.size(); p += 1u << 30) crc = crc32(crc, reinterpret_cast<const Bytef*>(out.data() + p), uInt(std::min<size_t>(out.size() - p, 1u << 30)));
    if (crc != f.crc || unpacked_ > kMaxTotal) { out.clear(); return false; }
    return true;
}

}  // namespace cells
