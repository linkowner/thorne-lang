#ifndef LEXER_HPP
#define LEXER_HPP

#include <vector>
#include <string>
#include <string_view>

#include <cctype>
#include <cstddef>
#include <utility>

#include "diagnostics.hpp"
#include "tokens.hpp"

namespace lang {

class Lexer {
private:
    std::string source;
    DiagnosticEngine& diagnostics;
    std::vector<int> fstr_brace_stack; // tracks `{` nesting inside active f"..." strings

    std::size_t start_offset = 0;
    std::size_t start_line = 1;
    std::size_t start_column = 1;

    std::size_t offset = 0;
    std::size_t line = 1;
    std::size_t column = 1;

    // --- Helpers ---
    bool is_at_end() const { return offset >= source.size(); }
    void skip_whitespace();

    char next() {
        if (is_at_end()) return '\0';
        char c = source[offset++];
        if (c == '\n') {
            line++;
            column = 1;
        } else {
            column++;
        }
        return c;
    }
    char peek(std::size_t lookahead = 0) const { 
        return offset + lookahead >= source.size() ? '\0' : source[offset + lookahead]; 
    }

    // --- Tokenizer Helpers ---
    TokenType get_keyword(std::string_view keyword) const;

    Token scan_token();
    Token make_token(TokenType type) const;
    Token error_token(std::string message) const;
    
    Token scan_fstr_chunk();
public:
    Lexer(std::string source, DiagnosticEngine& diagnostics) 
        : source(std::move(source)), diagnostics(diagnostics) {}

    std::vector<Token> tokenize();
};

}
#endif