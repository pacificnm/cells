// Encrypted columns. A cell in one holds only its encrypted text, a "sealed" value, whether or not the password has been
// entered: everything that reads cells, such as formulas, filters, sharing, the assistant and the file, gets that or kMask.
// Only Workbook::reveal and editable() open it, for what is on screen.
//
// A random key encrypts the cells (XChaCha20-Poly1305). The password makes another key (Argon2id) that encrypts that one; the
// result, the "lock", is what the file keeps, in ColumnType::format. Neither the password nor a key is ever written anywhere.
#pragma once
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "value.h"

namespace cells {

constexpr const char* kMask = "\u2022\u2022\u2022\u2022\u2022\u2022";  // shown instead of a sealed value
constexpr int kShortestPassword = 8;

bool isSealed(std::string_view text);
inline bool isSealed(const Value& v) { return v.isText() && isSealed(std::string_view(v.str())); }
const Value& masked(const Value& v);       // kMask for a sealed value

class Vault {
public:
    std::string make(const std::string& password);                          // a new key, which stays open. Gives its lock, or nothing if there is no memory
    bool unlock(const std::string& lock, const std::string& password);      // false: not the password
    static bool fits(const std::string& lock, const std::string& password);
    std::string relock(const std::string& lock, const std::string& password) const;  // the same key with another password; it has to be open
    bool open(const std::string& lock) const;
    void clear() { keys_.clear(); }                                         // wipes the keys
    std::optional<std::string> seal(const std::string& lock, const std::string& text) const;
    std::optional<std::string> reveal(std::string_view sealed) const;       // nothing: its key isn't open, or somebody changed it
private:
    using Key = std::shared_ptr<unsigned char>;  // in memory that isn't swapped to disk where the system allows it, wiped at the end
    std::map<std::string, Key> keys_;            // by the name that is in the lock and in each sealed value
};

}  // namespace cells
