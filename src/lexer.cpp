#ifdef LANG_DEBUG
#include <iostream>
#endif

#include <unordered_map>

#include "lexer.hpp"
#include "config.hpp"

using std::vector;
using std::unordered_map;

using std::size_t;
using std::string;
using std::string_view;

using std::isdigit;
using std::move;

namespace lang {

// --- Helpers ---
void Lexer::skip_whitespace() {
    while (!is_at_end()) {
        if(std::isspace(static_cast<unsigned char>(peek()))) {
            next();
        } else if(peek() == '/' && peek(1) == '/') {
            while (peek() != '\n' && !is_at_end()) {
                next();
            }
        } else {
            break;
        }
    }
}

// --- Tokenizer Helpers ---
Token Lexer::make_token(TokenType type) const {
    return Token{
        .type = type,
        .name = source.substr(start_offset, offset - start_offset),
        .location = SourceLocation{start_offset, start_line}
    };
}

Token Lexer::error_token(string message) const {
    diagnostics.report(
        Stage::Lexer,
        SourceLocation{start_offset, start_line},
        move(message)
    );
    return make_token(TokenType::Unknown);
} // For DiagnosticEngine

TokenType Lexer::get_keyword(string_view keyword) const {
    static const unordered_map<string_view, TokenType> keywords = {
        // Utils
        {"load",        TokenType::Load},
        {"extend",      TokenType::Extend},

        {"extern",      TokenType::Extern},
        {"export",      TokenType::Export},

        // Keywords
        {"for",         TokenType::For},
        {"in",          TokenType::In},
        
        {"loop",        TokenType::Loop},
        {"while",       TokenType::While},

        {"break",       TokenType::Break},
        {"continue",    TokenType::Continue},

        {"if",          TokenType::If},
        {"else",        TokenType::Else},

        {"return",      TokenType::Return},

        {"enum",        TokenType::Enum},
        
        {"switch",      TokenType::Switch},
        {"case",        TokenType::Case},
        {"default",     TokenType::Default},

        {"sizeof",      TokenType::Sizeof},

        // Declarations
        {"let",         TokenType::Let},
        {"const",       TokenType::Const},
        {"func",        TokenType::Func},
        {"struct",      TokenType::Struct},
        {"namespace",   TokenType::Namespace},

        // Types
        {"void",        TokenType::Void},

        {"int",         TokenType::Int64},
        {"i64",         TokenType::Int64},
        {"i32",         TokenType::Int32},
        {"i16",         TokenType::Int16},
        {"i8",          TokenType::Int8},

        {"float",       TokenType::Float64},
        {"f64",         TokenType::Float64},
        {"f32",         TokenType::Float32},
        
        {"bool",        TokenType::Bool},
        {"char",        TokenType::Char},
        {"str",         TokenType::Str},

        // Literals
        {"true",        TokenType::True},
        {"false",       TokenType::False},
        {"null",        TokenType::Null},
    };

    if(auto it = keywords.find(keyword); it != keywords.end()) {
        return it->second;
    }

    return TokenType::Identifier;
}

Token Lexer::scan_token() {
    start_offset = offset;
    start_line = line;

    char c = next();

    // Keyword/Identifier:
    if(std::isalpha(static_cast<unsigned char>(c)) || c == '_') {
        while(std::isalnum(static_cast<unsigned char>(peek())) || peek() == '_') {
            next();
        }

        string_view word(source.data() + start_offset, offset - start_offset);
        return make_token(get_keyword(word));
    }

    // Number:
    if(isdigit(static_cast<unsigned char>(c))) {
        while(isdigit(static_cast<unsigned char>(peek()))) { next(); }
        
        // Float check
        if(peek() == '.' && isdigit(static_cast<unsigned char>(peek(1)))) {
            next();

            while(isdigit(static_cast<unsigned char>(peek()))) { next(); }
            return make_token(TokenType::FloatLiteral);
        }

        return make_token(TokenType::IntLiteral);
    }

    // Symbol
    switch(c) {
        case '"': {
            while(peek() != '"' && !is_at_end()) {
                if(peek() == '\\' && peek(1) != '\0') {
                    next();
                }
                next();
            }
            if(is_at_end()) {
                return error_token("Unterminated string literal");
            }

            next(); 
            return make_token(TokenType::StrLiteral);
        }
        case '\'': {
            if(is_at_end() || peek() == '\'') {
                return error_token("Empty char literal");
            }
            if(peek() == '\\') {
                next();
            }
            
            next();
            if(peek() != '\'') {
                return error_token("Unterminated char literal");
            }

            next();
            return make_token(TokenType::CharLiteral);
        }
        case ',': return make_token(TokenType::Comma);
        
        case '=':
            if(peek() == '=') { next(); return make_token(TokenType::EqualEqual); }
            return make_token(TokenType::Equal);

        case '!':
            if(peek() == '=') { next(); return make_token(TokenType::BangEqual); }
            return make_token(TokenType::Bang);
        
        case '+':
            if(peek() == '+') { next(); return make_token(TokenType::PlusPlus); }
            if(peek() == '=') { next(); return make_token(TokenType::PlusEqual); }
            return make_token(TokenType::Plus);
        case '-':
            if(peek() == '-') { next(); return make_token(TokenType::MinusMinus); }
            if(peek() == '=') { next(); return make_token(TokenType::MinusEqual); }
            return make_token(TokenType::Minus);
        case '*':
            if(peek() == '=') { next(); return make_token(TokenType::StarEqual); }
            return make_token(TokenType::Star);
        case '/':
            if(peek() == '=') { next(); return make_token(TokenType::SlashEqual); }
            return make_token(TokenType::Slash);
        case '%':
            if(peek() == '=') { next(); return make_token(TokenType::PercentEqual); }
            return make_token(TokenType::Percent);

        case '<':
            if(peek() == '=') { next(); return make_token(TokenType::LessEqual); }
            return make_token(TokenType::Less);
        case '>':
            if(peek() == '=') { next(); return make_token(TokenType::GreaterEqual); }
            return make_token(TokenType::Greater);
        case '.':
            if(peek() == '.') {
                next();
                if(peek() == '.') { next(); return make_token(TokenType::Ellipsis); }
                return make_token(TokenType::DotDot);
            }
            return make_token(TokenType::Dot);
        case '&':
            if(peek() == '&') { next(); return make_token(TokenType::AmpersandAmpersand); }
            return make_token(TokenType::Ampersand);
        case '|':
            if(peek() == '|') { next(); return make_token(TokenType::PipePipe); }
            break;

        case '(': return make_token(TokenType::LParen);
        case ')': return make_token(TokenType::RParen);

        case '[': return make_token(TokenType::LBracket);
        case ']': return make_token(TokenType::RBracket);

        case '{': return make_token(TokenType::LBrace);
        case '}': return make_token(TokenType::RBrace);
        
        case ':':
            if(peek() == ':') { next(); return make_token(TokenType::ColonColon); }
            return make_token(TokenType::Colon);
        case ';': return make_token(TokenType::Semicolon);
    }
    return error_token(string("Unexpected character '") + c + "'");
}

vector<Token> Lexer::tokenize() {
    vector<Token> tokenized;

    while(!is_at_end()) {
        skip_whitespace();
        if(is_at_end()) break;

        Token token = scan_token();
        tokenized.push_back(token);
    };

    tokenized.push_back(Token{TokenType::Eof, "", SourceLocation{offset, line}});
    return tokenized;
}

}