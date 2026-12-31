// Works out the value of a formula, and lists the built-in functions.
#pragma once
#include <string>
#include <vector>

#include "formula.h"
#include "script.h"

namespace cells {

class Workbook;

struct FunctionInfo {
    const char* name;
    const char* group;
    const char* args;
    const char* help;
    int min, max;  // number of arguments; max -1 is no limit
};
const std::vector<FunctionInfo>& builtinFunctions();
const FunctionInfo* findBuiltin(const std::string& upperName);
bool isVolatile(const std::string& upperName);  // worked out again after every change
bool isUnsteady(const std::string& upperName);  // volatile, with an answer that changes by itself
// Whether a built-in takes one value here, so that a range runs it for every cell.
bool takesOneValue(const std::string& upperName, int argument);
bool isRoving(const std::string& upperName);    // reads cells that aren't written in the formula

// The formula in one cell. When it has more than one answer they go in *many, and the first is returned.
Value evaluate(Workbook& wb, int sheet, int row, int col, const ExprPtr& e, std::shared_ptr<Matrix>* many);
// For cells.call() inside a script.
Value callBuiltin(const std::string& name, const std::vector<Matrix>& args);

// Excel's order: numbers, then text, then FALSE and TRUE. Returns -1, 0 or 1.
int compareValues(const Value& a, const Value& b);

}  // namespace cells
