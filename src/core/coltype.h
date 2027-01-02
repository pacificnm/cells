// What a column holds: options with colors, dates, check boxes and so on. A type says how the
// column's cells are shown, edited and tidied up. Cells that don't fit it keep what they hold.
#pragma once
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "value.h"

namespace cells {

enum class Kind : uint8_t { Any, Text, Select, MultiSelect, LongText, Date, Checkbox, Phone, Email, Url, Currency, Percent, Whole, Decimal, Link, Encrypted, Created, CreatedBy, Modified, ModifiedBy, Lookup };
constexpr int kKindCount = 21;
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

// What the cells of a column have to be, besides fitting its type. A cell that breaks a rule keeps
// what it holds and is marked; a form doesn't take the answer.
struct Rules {
    bool required = false;    // no empty cells in rows that are in use. Check boxes: has to be checked
    bool loose = false;       // emails, web addresses and phone numbers don't have to look like one
    std::string least, most;  // as typed; what they limit depends on the type. Empty: no limit
    std::string domains;      // emails and web addresses: the only ones allowed, such as "example.com, example.org"
    bool operator==(const Rules&) const = default;
    bool empty() const { return *this == Rules(); }
};
enum class Limits : uint8_t { None, Numbers, Dates, Characters, Digits, Choices };  // what the smallest and largest are about

constexpr const char* kPhoneFormats[] = {"(###) ###-####", "###-###-####", "###.###.####", ""};  // the last leaves numbers as typed
struct ColumnType {
    Kind kind = Kind::Any;
    std::string format;           // for dates, phone numbers and numbers. Encrypted columns: their lock; see vault.h
    std::vector<Option> options;  // in the order they sort
    int target = 0;               // for links: the sheet whose primary column has the names. Lookups: the sheet they show
    bool many = false;            // for links: several in one cell, with commas between them
    int via = -1, show = -1;      // for lookups: the link column beside it, and the column of the target to show. -1: it is gone
    Rules rules;
    bool operator==(const ColumnType&) const = default;

    bool picks() const { return kind == Kind::Select || kind == Kind::MultiSelect; }
    bool filled() const { return kind >= Kind::Created; }  // Cells fills it in by itself
    bool stamped() const { return filled() && kind != Kind::Lookup; }  // from RowLog
    bool dated() const { return kind == Kind::Date || kind == Kind::Created || kind == Kind::Modified; }
    bool textual() const { return kind != Kind::Any && !dated() && kind != Kind::Checkbox && !numeric(); }  // cells hold text
    bool numeric() const { return kind == Kind::Currency || kind == Kind::Percent || kind == Kind::Whole || kind == Kind::Decimal; }
    NumberLook look() const;             // from the format
    void setLook(const NumberLook& l);   // into the format
    std::string settings() const;        // the format or the link, as saved in the file
    void setSettings(const std::string& s);
    Limits limits() const;
    bool looks() const { return kind == Kind::Email || kind == Kind::Url || kind == Kind::Phone; }  // the cells have to look like one
    std::optional<double> limit(const std::string& s) const;  // rules.least or rules.most as a number, if it is one
    std::string badRules() const;                             // what is wrong with the rules themselves; empty if nothing is
    std::string rulesText() const;                            // the rules in words; empty if there are none
    std::string ruleSettings() const;                         // as saved in the file
    void setRules(std::map<std::string, std::string> saved);
    void takeRules(const ColumnType& from);                   // those that mean the same here
    // Why the value breaks a rule. `choices` is how many options or links the cell has.
    std::optional<std::string> breaks(const Value& v, int choices) const;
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

constexpr int kMaxAbout = 2000;  // characters in a column's description
std::string cleanAbout(const std::string& text);  // no odd characters, no spaces around it, and not too long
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
