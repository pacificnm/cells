// A value that a cell can hold, or that a formula can produce.
#pragma once
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>

namespace cells {

enum class Err : uint8_t { Null, Div0, Value, Ref, Name, Num, NA, Circ, Custom, Spill, Calc };

constexpr int kErrCount = 11;
const char* errText(Err e);
bool errFromText(std::string_view s, Err& out);

class Value {
public:
    enum class Type : uint8_t { Blank, Number, Text, Bool, Error };

    Value() = default;
    static Value number(double n);  // infinities and NaN become #NUM!
    static Value text(std::string s);
    static Value boolean(bool b);
    // The optional message explains the error to the person, for custom functions.
    static Value error(Err e, std::string message = {});

    Type type() const { return type_; }
    bool isBlank() const { return type_ == Type::Blank; }
    bool isNumber() const { return type_ == Type::Number; }
    bool isText() const { return type_ == Type::Text; }
    bool isBool() const { return type_ == Type::Bool; }
    bool isError() const { return type_ == Type::Error; }

    double num() const { return num_; }
    bool boolean() const { return num_ != 0; }
    Err err() const { return err_; }
    const std::string& str() const;  // the text, or an error's message

    bool operator==(const Value& o) const;

private:
    Type type_ = Type::Blank;
    Err err_ = Err::Null;
    double num_ = 0;
    std::shared_ptr<const std::string> str_;
};

// Shortest text for a number at Excel's 15 significant digits.
std::string numberToText(double n);
// The text a value turns into when joined with &.
std::string valueToText(const Value& v);

// UTF-8 helpers.
std::u32string toU32(std::string_view s);
std::string toU8(std::u32string_view s);
std::string upper(std::string_view s);
std::string lower(std::string_view s);
std::string trim(std::string_view s);

// File paths are UTF-8 everywhere in Cells, on Windows too.
inline std::filesystem::path toPath(const std::string& utf8) { return std::filesystem::path(std::u8string(utf8.begin(), utf8.end())); }

}  // namespace cells
