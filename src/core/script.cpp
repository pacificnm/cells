#include "script.h"

#include <quickjs.h>

#include <chrono>
#include <cmath>
#include <map>
#include <set>

#include "eval.h"
#include "formula.h"

namespace cells {

using Clock = std::chrono::steady_clock;

struct ScriptEngine::Impl {
    JSRuntime* rt = nullptr;
    JSContext* ctx = nullptr;
    int ms = 2000;
    size_t mb = 256;
    Clock::time_point deadline;
    bool timedOut = false;
    std::vector<ScriptFunction> fns;
    std::map<std::string, std::pair<size_t, JSValue>> byName;
    std::set<std::string> skip;  // ran out of time in this round
    std::string loading;
    bool loadingLibrary = false;

    static int onInterrupt(JSContext*, void* p) {
        auto* d = static_cast<Impl*>(p);
        if (Clock::now() < d->deadline) return 0;
        d->timedOut = true;
        return 1;
    }
    void start() {
        deadline = Clock::now() + std::chrono::milliseconds(ms);
        timedOut = false;
        JS_UpdateStackTop(rt);
    }
    void close() {
        if (!rt) return;
        for (auto& [k, v] : byName) JS_FreeValue(ctx, v.second);
        byName.clear();
        fns.clear();
        skip.clear();
        JS_FreeContext(ctx);
        JS_FreeRuntime(rt);
        rt = nullptr;
        ctx = nullptr;
    }
    std::string toStr(JSValueConst v) {
        size_t n = 0;
        const char* s = JS_ToCStringLen(ctx, &n, v);
        if (!s) { JS_FreeValue(ctx, JS_GetException(ctx)); return {}; }
        std::string o(s, n);
        JS_FreeCString(ctx, s);
        return o;
    }
    std::string prop(JSValueConst o, const char* k) {
        JSValue v = JS_GetPropertyStr(ctx, o, k);
        std::string s = JS_IsUndefined(v) || JS_IsNull(v) ? std::string() : toStr(v);
        JS_FreeValue(ctx, v);
        return s;
    }
    // The error that was just thrown, with its line number.
    std::string takeError() {
        JSValue ex = JS_GetException(ctx);
        std::string m;
        if (timedOut) m = "This function took longer than " + std::to_string(ms / 1000) + " seconds, so Cells stopped it";
        else {
            m = JS_IsNull(ex) ? "This function used too much memory" : toStr(ex);
            if (m.find("out of memory") != m.npos) m = "This function used more than " + std::to_string(mb) + " MB of memory";
            else if (JS_IsObject(ex)) {
                const std::string st = prop(ex, "stack");
                for (size_t p = st.find(':'); p != st.npos; p = st.find(':', p + 1)) {
                    size_t q = p + 1;
                    while (q < st.size() && std::isdigit(static_cast<unsigned char>(st[q]))) ++q;
                    if (q > p + 1) { m += " (line " + st.substr(p + 1, q - p - 1) + ")"; break; }
                }
            }
        }
        JS_FreeValue(ctx, ex);
        return m;
    }

    JSValue toJs(const Value& v) {
        switch (v.type()) {
            case Value::Type::Number: return JS_NewFloat64(ctx, v.num());
            case Value::Type::Text: return JS_NewStringLen(ctx, v.str().data(), v.str().size());
            case Value::Type::Bool: return JS_NewBool(ctx, v.boolean());
            case Value::Type::Error: return JS_NewString(ctx, errText(v.err()));
            default: return JS_NULL;
        }
    }
    JSValue toJs(const Matrix& m) {
        JSValue rows = JS_NewArray(ctx);
        for (int i = 0; i < m.rows && !JS_IsException(rows); ++i) {
            JSValue row = JS_NewArray(ctx);
            for (int j = 0; j < m.cols; ++j) JS_SetPropertyUint32(ctx, row, j, toJs(m.at(i, j)));
            JS_SetPropertyUint32(ctx, rows, i, row);
        }
        return rows;
    }
    Value fromJs(JSValueConst v) {
        if (JS_IsNumber(v)) { double d = 0; JS_ToFloat64(ctx, &d, v); return Value::number(d); }
        if (JS_IsBool(v)) return Value::boolean(JS_ToBool(ctx, v));
        if (JS_IsString(v)) {
            std::string s = toStr(v);
            Err e;
            if (errFromText(s, e)) return Value::error(e);
            return Value::text(std::move(s));
        }
        if (JS_IsNull(v)) return Value();
        if (JS_IsUndefined(v)) return Value::error(Err::Custom, "This function didn't return anything");
        return Value::error(Err::Custom, "A function has to return a number, text, true or false");
    }
    Matrix matrixFromJs(JSValueConst v) {
        Matrix one(1, 1);
        if (!JS_IsArray(v)) { one.at(0, 0) = fromJs(v); return one; }
        auto len = [&](JSValueConst a) { int64_t n = 0; JS_GetLength(ctx, a, &n); return int(std::min<int64_t>(n, 1000000)); };
        const int rows = len(v);
        if (!rows) return one;
        JSValue f = JS_GetPropertyUint32(ctx, v, 0);
        const bool two = JS_IsArray(f);
        const int cols = two ? len(f) : 1;
        JS_FreeValue(ctx, f);
        if (!cols || double(rows) * cols > 2e6) return one;
        Matrix m(rows, cols);
        for (int i = 0; i < rows; ++i) {
            JSValue r = JS_GetPropertyUint32(ctx, v, i);
            for (int j = 0; j < cols; ++j) {
                if (!two) { m.at(i, 0) = fromJs(r); continue; }
                JSValue x = JS_GetPropertyUint32(ctx, r, j);
                m.at(i, j) = JS_IsUndefined(x) ? Value() : fromJs(x);
                JS_FreeValue(ctx, x);
            }
            JS_FreeValue(ctx, r);
        }
        return m;
    }

    static JSValue define(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
        auto* d = static_cast<Impl*>(JS_GetContextOpaque(ctx));
        auto bad = [&](const std::string& m) { return JS_ThrowTypeError(ctx, "%s", m.c_str()); };
        if (d->loading.empty()) return bad("Functions can only be added when a script loads");
        if (argc < 1 || !JS_IsObject(argv[0])) return bad("defineFunction needs an object with a name and a run function");
        ScriptFunction f;
        f.name = upper(trim(d->prop(argv[0], "name")));
        f.description = d->prop(argv[0], "description");
        f.script = d->loading;
        f.inLibrary = d->loadingLibrary;
        bool ok = !f.name.empty() && f.name.size() <= 64 && !std::isdigit(static_cast<unsigned char>(f.name[0])) && f.name[0] != '.';
        for (unsigned char c : f.name) ok = ok && (std::isalnum(c) || c == '_' || c == '.');
        if (!ok) return bad("Function names use letters, numbers and _ and start with a letter");
        if (findBuiltin(f.name) || f.name == "TRUE" || f.name == "FALSE") return bad(f.name + " is already a built-in name");
        if (looksLikeCell(f.name)) return bad(f.name + " looks like a cell, so it can't be a function name");
        JSValue ps = JS_GetPropertyStr(ctx, argv[0], "params");
        if (JS_IsArray(ps)) {
            int64_t n = 0;
            JS_GetLength(ctx, ps, &n);
            for (int64_t i = 0; i < n && i < 64; ++i) {
                JSValue p = JS_GetPropertyUint32(ctx, ps, uint32_t(i));
                ScriptParam q;
                if (JS_IsString(p)) { q.name = d->toStr(p); q.type = "any"; }
                else if (JS_IsObject(p)) {
                    q.name = d->prop(p, "name");
                    q.type = lower(d->prop(p, "type"));
                    JSValue def = JS_GetPropertyStr(ctx, p, "default");
                    if (!JS_IsUndefined(def)) { q.hasDefault = true; q.def = d->fromJs(def); }
                    JS_FreeValue(ctx, def);
                }
                JS_FreeValue(ctx, p);
                if (q.type.empty()) q.type = "any";
                if (q.type != "number" && q.type != "text" && q.type != "boolean" && q.type != "range" && q.type != "any") {
                    JS_FreeValue(ctx, ps);
                    return bad("Parameter types are number, text, boolean, range and any, not " + q.type);
                }
                f.params.push_back(q);
            }
        }
        JS_FreeValue(ctx, ps);
        JSValue run = JS_GetPropertyStr(ctx, argv[0], "run");
        if (!JS_IsFunction(ctx, run)) { JS_FreeValue(ctx, run); return bad(f.name + " needs a run function"); }
        if (auto i = d->byName.find(f.name); i != d->byName.end()) {
            JS_FreeValue(ctx, i->second.second);  // a workbook's function replaces the library's
            i->second.second = run;
            d->fns[i->second.first] = f;
        } else {
            d->byName[f.name] = {d->fns.size(), run};
            d->fns.push_back(f);
        }
        return JS_UNDEFINED;
    }
    static JSValue callFn(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
        auto* d = static_cast<Impl*>(JS_GetContextOpaque(ctx));
        if (argc < 1) return JS_ThrowTypeError(ctx, "cells.call needs a function name");
        const std::string name = d->toStr(argv[0]);
        std::vector<Matrix> args;
        for (int i = 1; i < argc; ++i) args.push_back(d->matrixFromJs(argv[i]));
        const Value v = callBuiltin(name, args);
        if (v.isError()) {
            const std::string m = v.str().empty() ? name + " gave " + errText(v.err()) : v.str();
            return JS_ThrowTypeError(ctx, "%s", m.c_str());
        }
        return d->toJs(v);
    }
};

ScriptEngine::ScriptEngine() : d(std::make_unique<Impl>()) { reset(); }
ScriptEngine::~ScriptEngine() { d->close(); }
void ScriptEngine::setLimits(int ms, size_t mb) { d->ms = ms; d->mb = mb; }
void ScriptEngine::newRound() { d->skip.clear(); }
const std::vector<ScriptFunction>& ScriptEngine::functions() const { return d->fns; }
const ScriptFunction* ScriptEngine::find(const std::string& n) const {
    const auto i = d->byName.find(n);
    return i == d->byName.end() ? nullptr : &d->fns[i->second.first];
}

void ScriptEngine::reset() {
    d->close();
    d->rt = JS_NewRuntime();
    JS_SetMemoryLimit(d->rt, d->mb * 1024 * 1024);
    JS_SetMaxStackSize(d->rt, 512 * 1024);
    JS_SetInterruptHandler(d->rt, Impl::onInterrupt, d.get());
    // The core language only. QuickJS keeps files, processes and networking in a separate
    // library (quickjs-libc) that Cells doesn't include.
    d->ctx = JS_NewContext(d->rt);
    JS_SetContextOpaque(d->ctx, d.get());
    JSValue g = JS_GetGlobalObject(d->ctx), c = JS_NewObject(d->ctx);
    JS_SetPropertyStr(d->ctx, c, "defineFunction", JS_NewCFunction(d->ctx, Impl::define, "defineFunction", 1));
    JS_SetPropertyStr(d->ctx, c, "call", JS_NewCFunction(d->ctx, Impl::callFn, "call", 1));
    JS_SetPropertyStr(d->ctx, g, "cells", c);
    JS_FreeValue(d->ctx, g);
}

std::string ScriptEngine::load(const std::string& name, const std::string& source, bool library) {
    d->start();
    d->loading = name.empty() ? "script" : name;
    d->loadingLibrary = library;
    // Each script gets its own scope, so two scripts can use the same variable names.
    const std::string body = "(function(){\"use strict\";" + source + "\n})()";
    JSValue r = JS_Eval(d->ctx, body.c_str(), body.size(), "script", JS_EVAL_TYPE_GLOBAL);
    d->loading.clear();
    if (JS_IsException(r)) return d->takeError();
    JS_FreeValue(d->ctx, r);
    return {};
}

Value ScriptEngine::call(const std::string& name, const std::vector<Matrix>& args, const std::vector<bool>& given) {
    const auto it = d->byName.find(name);
    if (it == d->byName.end()) return Value::error(Err::Name, "There's no function called " + name);
    if (d->skip.count(name)) return Value::error(Err::Custom, "Cells stopped " + name + " because another cell ran out of time");
    const ScriptFunction& f = d->fns[it->second.first];
    if (args.size() > f.params.size()) return Value::error(Err::Value, name + " takes " + std::to_string(f.params.size()) + (f.params.size() == 1 ? " value" : " values"));
    d->start();
    std::vector<JSValue> js;
    Value bad;
    for (size_t i = 0; i < f.params.size() && bad.isBlank(); ++i) {
        const ScriptParam& p = f.params[i];
        if (i >= args.size() || !given[i]) {
            if (!p.hasDefault) { bad = Value::error(Err::Value, name + " needs a value for " + p.name); break; }
            js.push_back(d->toJs(p.def));
            continue;
        }
        const Matrix& m = args[i];
        for (auto& v : m.v) if (v.isError()) { bad = v; break; }
        if (!bad.isBlank()) break;
        if (p.type == "range" || (p.type == "any" && m.v.size() != 1)) { js.push_back(d->toJs(m)); continue; }
        if (m.v.size() != 1) { bad = Value::error(Err::Value, p.name + " needs one value, not a range"); break; }
        Value v = m.at(0, 0);
        if (p.type == "number") {
            v = callBuiltin("SUM", {m});
            if (v.isError()) { bad = Value::error(Err::Value, p.name + " needs a number"); break; }
        } else if (p.type == "text") v = Value::text(valueToText(v));
        else if (p.type == "boolean") {
            v = callBuiltin("NOT", {m});
            if (v.isError()) { bad = Value::error(Err::Value, p.name + " needs TRUE or FALSE"); break; }
            v = Value::boolean(!v.boolean());
        }
        js.push_back(d->toJs(v));
    }
    Value out;
    if (!bad.isBlank()) out = bad;
    else {
        JSValue r = JS_Call(d->ctx, it->second.second, JS_UNDEFINED, int(js.size()), js.data());
        if (JS_IsException(r)) {
            if (d->timedOut) d->skip.insert(name);
            out = Value::error(Err::Custom, d->takeError());
        } else out = d->fromJs(r);
        JS_FreeValue(d->ctx, r);
    }
    for (auto& v : js) JS_FreeValue(d->ctx, v);
    return out;
}

}  // namespace cells
