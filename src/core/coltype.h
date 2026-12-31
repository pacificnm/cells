// What a column holds: options with colors, dates, check boxes and so on. A type says how the
// column's cells are shown, edited and tidied up. Cells that don't fit it keep what they hold.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "value.h"

namespace cells {

enum class Kind : uint8_t { Any, Select, MultiSelect, LongText, Date, Checkbox, Phone, Email, Url, Currency, Percent, Whole, Decimal, Link };
constexpr int kKindCount = 14;
const char* kindName(Kind k);  // as saved in the file
bool kindFromName(const std::string& s, Kind& out);

// The colors that options and groups get in turn, in the order their values first appear.
constexpr int kGroupColors[] = {0x2D7FF9, 0xF2802B, 0x20A35A, 0x8B46FF, 0xE5484D, 0x12A5B5, 0xE0369A, 0xD9A200, 0x4C55D6, 0x7CB518, 0xA0693B, 0x5B7C99};

struct Option {
    std::string name;
    int color = 0;  // 0xRRGGBB
    bool operator==(const Option&) const = default;
};

// How a column of numbers looks. It is kept as an Excel number format.
enum class Negative : uint8_t { Minus, Brackets, RedMinus, RedBrackets };  // -$5, ($5), and the same in red
struct NumberLook {
    std::string symbol = "$";  // for money
    int decimals = 2;          // 0 to 10
    Negative negative = Negative::Minus;
    bool commas = true;        // 1,000
    bool operator==(const NumberLook&) const = default;
};
constexpr int kLinkColor = 0x5B7C99;  // tags for rows of another sheet

constexpr const char* kPhoneFormats[] = {"(###) ###-####", "###-###-####", "###.###.####", ""};  // the last leaves numbers as typed
struct ColumnType {
    Kind kind = Kind::Any;
    int header = 0;               // rows on top that hold names, not data
    std::string format;           // for dates, phone numbers and numbers
    std::vector<Option> options;  // in the order they sort
    int target = 0;               // for links: the sheet whose primary column has the names
    bool many = false;            // for links: several in one cell, with commas between them
    bool operator==(const ColumnType&) const = default;

    bool picks() const { return kind == Kind::Select || kind == Kind::MultiSelect; }
    bool textual() const { return kind != Kind::Any && kind != Kind::Date && kind != Kind::Checkbox && !numeric(); }  // cells hold text
    bool numeric() const { return kind == Kind::Currency || kind == Kind::Percent || kind == Kind::Whole || kind == Kind::Decimal; }
    NumberLook look() const;             // from the format
    void setLook(const NumberLook& l);   // into the format
    std::string settings() const;        // the format or the link, as saved in the file
    void setSettings(const std::string& s);
    int option(const std::string& name) const;  // capitals don't matter; -1 if there is none
    int nextColor() const;
    void add(const std::string& name) { options.push_back({name, nextColor()}); }
    // The options in one cell. Names can have commas in them.
    std::vector<std::string> parts(const std::string& text) const;
    static std::string join(const std::vector<std::string>& parts);

    // The value as this column holds it, or unchanged if it doesn't fit. `shown` is how it looks now.
    Value convert(const Value& v, const std::string& shown) const;
    Value read(const std::string& typed) const;  // what someone typed
    bool fits(const Value& v) const;  // links always do here; see Workbook::linkParts
    // What to sort by: options go in their own order, and an empty box counts as not checked.
    Value order(const Value& v) const;
    void tidy();  // no empty or repeated options
};

std::string tidyPhone(const std::string& text, const std::string& format);
// The address to open for an email address or a web address; empty if it isn't one.
std::string linkOf(Kind k, const std::string& text);

// Formatted text is kept as a few plain tags: p h2 ul ol li b i u s a br. The cell's value is the
// same text without them, so formulas and searches never see a tag.
std::string richToPlain(const std::string& rich);
std::string richEscape(const std::string& text);
// Replaces text inside the tags. Empty when the match runs across them.
std::string richReplace(const std::string& rich, const std::string& from, const std::string& to, bool matchCase);

}  // namespace cells
