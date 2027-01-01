// Dates, number formats, and reading what someone types into a cell.
#pragma once
#include <optional>
#include <string>

#include "value.h"

namespace cells {

struct Ymd { int y = 1900, m = 1, d = 1; };

// Excel's 1900 day numbers, including its February 29, 1900.
double serialFromDate(int y, int m, int d);  // month and day may overflow, as in DATE()
Ymd dateFromSerial(double serial);
int weekdayOf(double serial);  // 1 = Sunday
int daysInMonth(int y, int m);
double nowSerial();
double serialOf(int64_t unixSeconds);  // on this computer's clock

// Shows a value with an Excel number format. An empty format is "General".
// *red is set when the format asks for red.
std::string formatValue(const Value& v, const std::string& fmt, bool* red = nullptr);
bool isDateFormat(const std::string& fmt);
std::string changeDecimals(const std::string& fmt, int delta);

struct Input { Value value; std::string format; };  // format is a suggestion, or empty
Input parseInput(const std::string& text);
// Numbers, percentages, money, dates and times written as text.
std::optional<double> textToNumber(const std::string& text, std::string* fmt = nullptr);
// The text to put in the editor for a constant.
std::string editText(const Value& v, const std::string& fmt);

}  // namespace cells
