#ifndef TOKENS_HPP
#define TOKENS_HPP

#include <cstddef>
#include <string>

namespace lang {

enum class TokenType {
    // Keywords
    Let, Const, Func, Struct,

    For, In,
    While, Loop,
    Continue, Break,
    If, Else,
    Return,

    // Types 
    Void,

    Int64, Int32,
    Float64, Float32,

    Str, Char, Bool,

    // Type Literals
    IntLiteral, FloatLiteral,
    StrLiteral, CharLiteral,
    True, False,

    // Math signs
    Plus, Minus, 
    Star, Slash,
    Equal, Bang,
    Ampersand, Percent,
    
    // Comparison
    Greater, Less,
    GreaterEqual, LessEqual,

    // Double signs
    EqualEqual, BangEqual,
    DotDot,
    AmpersandAmpersand, PipePipe,

    // Syntax
    Semicolon, Colon,
    Dot, Comma,
    LParen, RParen,     // ()
    LBracket, RBracket, // []
    LBrace, RBrace,     // {}

    // Base
    Identifier,
    Eof,
    Unknown
};

struct SourceLocation {
    std::size_t offset;
    std::size_t line;
};

struct Token {
    TokenType type;
    std::string name;
    SourceLocation location;
};

}
#endif