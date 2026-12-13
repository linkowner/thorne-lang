#include <cassert>
#include <utility>

#include "semantic/symbol_table.hpp"

using std::string;
using std::string_view;
using std::move;

namespace lang {

void SymbolTable::enter_scope(bool is_function) {
    scopes.push_back(Scope{.is_function_boundary = is_function});
}

void SymbolTable::exit_scope() {
    assert(scopes.size() > 1 && "Cannot exit global scope");
    if(scopes.size() <= 1) return;
    scopes.pop_back();
}

bool SymbolTable::define_var(const string& name, VarSymbol symbol) {
    auto& current = scopes.back().vars;
    if(current.contains(name)) return false;
    current.emplace(name, move(symbol));
    return true;
}
const VarSymbol* SymbolTable::lookup_var(const std::string& name) const {
    for (std::size_t i = scopes.size(); i-- > 0;) {
        auto found = scopes[i].vars.find(name);
        if (found != scopes[i].vars.end()) return &found->second;
        if (scopes[i].is_function_boundary) break;
    }
    if (scopes.size() > 1) {
        auto found = scopes[0].vars.find(name);
        if (found != scopes[0].vars.end()) return &found->second;
    }
    return nullptr;
}

bool SymbolTable::define_func(const string& name, FuncSymbol symbol) {
    auto& current = scopes.back().funcs;
    if(current.contains(name)) return false;
    current.emplace(name, move(symbol));
    return true;
}
const FuncSymbol* SymbolTable::lookup_func(const string& name) const {
    for (auto it = scopes.rbegin(); it != scopes.rend(); ++it) {
        auto found = it->funcs.find(string(name));
        if (found != it->funcs.end()) return &found->second;
    }
    return nullptr;
}

}