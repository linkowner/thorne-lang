#ifndef MANGLER_HPP
#define MANGLER_HPP

#include <string>
#include <vector>

#include "ast.hpp"

namespace lang {

class Mangler {
private:
    static inline std::string mangle_scoped_name(const std::string& name, const std::vector<std::string>& scope_path) {
        std::vector<std::string> full_path = scope_path;
        std::size_t start = 0;
        while (true) {
            std::size_t pos = name.find("::", start);
            if (pos == std::string::npos) break;
            full_path.push_back(name.substr(start, pos - start));
            start = pos + 2;
        }
        std::string short_name = name.substr(start);

        std::string out = "_L";
        if (full_path.empty()) {
            out += std::to_string(short_name.size()) + short_name;
        } else {
            out += "N";
            for (const auto& scope : full_path) {
                out += std::to_string(scope.size()) + scope;
            }
            out += std::to_string(short_name.size()) + short_name + "E";
        }
        return out;
    }

public:
    static inline std::string mangle_type(const ast::Type& type) {
        if (!type) return "v";

        using enum ast::TypeKind;
        switch (type->kind) {
            case Void:    return "v";
            case Int32:   return "i";
            case Int64:   return "x";
            case Float32: return "f";
            case Float64: return "d";
            case Bool:    return "b";
            case Char:    return "c";
            case Str:     return "s";
            case Ptr:     return "P" + mangle_type(type->inner);
            case Ref:     return "R" + mangle_type(type->inner);
            case Array:   return "A" + std::to_string(type->array_size) + "_" + mangle_type(type->inner);
            case Custom:  return std::to_string(type->name.size()) + type->name;
            case Func: {
                std::string sig = "F";
                for (const auto& p : type->param_types) sig += mangle_type(p);
                sig += "E" + mangle_type(type->inner);
                return sig;
            }
        }
        return "v";
    }

    // Functions & Methods: `_L3add_xx` or `_LN4main6helperE_x` (raw for `main` and `extern`)
    static inline std::string mangle_func(const ast::FuncDecl& func, const std::vector<std::string>& scope_path = {}) {
        if (func.is_extern || func.is_export_c || func.name == "main") {
            return func.name;
        }

        std::string out = mangle_scoped_name(func.name, scope_path) + "_";
        if (func.params.empty()) {
            out += "v";
        } else {
            for (const auto& param : func.params) {
                out += mangle_type(param.type);
            }
            if (func.is_variadic) out += "z";
        }
        return out;
    }

    // Global Variables: `_L12global_ticks`
    static inline std::string mangle_global(const std::string& name, const std::vector<std::string>& scope_path = {}) {
        return mangle_scoped_name(name, scope_path);
    }

    // Struct Type Names in IR: `_LT4Vec2`
    static inline std::string mangle_struct(const std::string& name, const std::vector<std::string>& scope_path = {}) {
        return mangle_scoped_name(name, scope_path);
    }
};

}

#endif
