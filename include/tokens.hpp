#ifndef TOKENS_HPP
#define TOKENS_HPP

#include <cstddef>
#include <string>

namespace lang {

enum class TokenType {
    // Utils
    Load, Extend,
    Extern, Export,
     
    // Keywords
    Let, Const, Func,
    Struct, Namespace,

    For, In,
    While, Loop,
    Continue, Break,
    If, Else,
    Return,

    Enum,
    Switch, Case, Default,

    Sizeof,

    // Types 
    Void,

    Int64, Int32,
    Float64, Float32,

    Str, Char, Bool,

    // Type Literals
    IntLiteral, FloatLiteral,
    StrLiteral, CharLiteral,
    True, False, Null,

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
    DotDot, ColonColon,
    AmpersandAmpersand, PipePipe,

    PlusPlus, MinusMinus,

    PlusEqual, MinusEqual,
    StarEqual, SlashEqual,
    PercentEqual,

    // Syntax
    Semicolon, Colon, Ellipsis,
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