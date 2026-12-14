#ifndef DIAGNOSTICS_HPP
#define DIAGNOSTICS_HPP

#include <cstddef>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

#include "tokens.hpp"
#include "config.hpp"

namespace lang {

enum class Severity { Error, Warning, Note };
enum class Stage { Lexer, Parser, Semantic, Codegen, Linker };

inline std::ostream& operator<<(std::ostream& os, Stage stage) {
    switch (stage) {
        case Stage::Lexer:      return os << "Lexer";
        case Stage::Parser:     return os << "Parser";
        case Stage::Semantic:   return os << "Semantic";
        case Stage::Codegen:    return os << "Codegen";
        case Stage::Linker:     return os << "Linker";
    }
    return os << "Unknown";
}

struct Diagnostic {
    Severity severity;
    Stage stage;
    SourceLocation location;
    std::string message;
};

class DiagnosticEngine {
private:
    std::vector<Diagnostic> diagnostics;
    std::size_t max_errors = 3;
    std::size_t error_count = 0;
    std::size_t suppressed_errors = 0;

    static std::string_view to_string(Severity severity) {
        switch (severity) {
            case Severity::Error:   return "Error";
            case Severity::Warning: return "Warning";
            case Severity::Note:    return "Note";
            default:                return "Unknown";
        }
    }

public:
    void set_max_errors(std::size_t limit) { max_errors = limit; }

    void report(Stage stage, SourceLocation location, std::string message, Severity severity = Severity::Error) {
        if (severity == Severity::Error) {
            // Suppress cascaded errors on the exact same line in the same stage
            if (!diagnostics.empty()) {
                const auto& prev = diagnostics.back();
                if (prev.severity == Severity::Error &&
                    prev.stage == stage &&
                    prev.location.line == location.line) {
                    return;
                }
            }

            if (max_errors > 0 && error_count >= max_errors) {
                ++suppressed_errors;
                return;
            }
            ++error_count;
        }

        diagnostics.push_back(Diagnostic{
            .severity = severity,
            .stage = stage,
            .location = location,
            .message = std::move(message)
        });
    }

    bool has_diagnostics() const { return !diagnostics.empty(); }
    bool has_errors() const { return error_count > 0; }
    const std::vector<Diagnostic>& get_diagnostics() const { return diagnostics; }

    void print_all() const {
        for (const auto& diag : diagnostics) {
            #ifdef LANG_DEBUG
                std::cerr << "[" << diag.stage << "] ";
            #endif
            std::cerr << "[" << to_string(diag.severity) << "] [Line " << diag.location.line << "] " << diag.message << '\n';
        }
        if (suppressed_errors > 0) {
            std::cerr << "... (" << suppressed_errors << " more error"
                      << (suppressed_errors == 1 ? "" : "s") << " omitted)\n";
        }
    }
};

}
#endif
