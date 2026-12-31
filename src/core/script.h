// Runs custom JavaScript functions with QuickJS-ng. Scripts get no files, network or
// programs, and each call has a time limit and a memory limit.
#pragma once
#include <memory>
#include <string>
#include <vector>

#include "value.h"

namespace cells {

struct Matrix {
    int rows = 0, cols = 0;
    std::vector<Value> v;
    Matrix() = default;
    Matrix(int r, int c) : rows(r), cols(c), v(size_t(r) * c) {}
    Value& at(int r, int c) { return v[size_t(r) * cols + c]; }
    const Value& at(int r, int c) const { return v[size_t(r) * cols + c]; }
};

struct ScriptParam {
    std::string name, type;  // number, text, boolean, range or any
    bool hasDefault = false;
    Value def;
};
struct ScriptFunction {
    std::string name, description, script;
    std::vector<ScriptParam> params;
    bool inLibrary = false;
};
struct ScriptError { std::string script, message; };

class ScriptEngine {
public:
    ScriptEngine();
    ~ScriptEngine();

    void setLimits(int milliseconds, size_t megabytes);  // applies from the next reset
    void reset();
    // Runs a script that calls cells.defineFunction(). Returns an error message, or nothing.
    std::string load(const std::string& name, const std::string& source, bool library);
    const std::vector<ScriptFunction>& functions() const;
    const ScriptFunction* find(const std::string& name) const;
    Value call(const std::string& name, const std::vector<Matrix>& args, const std::vector<bool>& given);
    // Call before a recalculation: a function that ran out of time isn't tried again until the next one.
    void newRound();

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

}  // namespace cells
