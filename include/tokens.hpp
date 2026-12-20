#ifndef TOKENS_HPP
#define TOKENS_HPP
#define THORNE_PRIMITIVES(PRIMITIVE) \
    PRIMITIVE(Void,    Void,    "void")  \
    PRIMITIVE(Int8,    Int8,    "i8")    \
    PRIMITIVE(Int16,   Int16,   "i16")   \
    PRIMITIVE(Int32,   Int32,   "i32")   \
    PRIMITIVE(Int64,   Int64,   "int")   \
    PRIMITIVE(Float32, Float32, "f32")   \
    PRIMITIVE(Float64, Float64, "float") \
    PRIMITIVE(Bool,    Bool,    "bool")  \
    PRIMITIVE(Char,    Char,    "char")  \
    PRIMITIVE(Str,     Str,     "str")

#include <cstddef>
#include <string>

namespace lang {

enum class TokenType {
    // Utils
    Load, Use, 
    Extend,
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
    #define PRIMITIVE(tok, kind, kw) tok,
    THORNE_PRIMITIVES(PRIMITIVE)
    #undef PRIMITIVE

    // Type Literals
    IntLiteral, FloatLiteral,
    StrLiteral, FStrStart, FStrEnd, CharLiteral,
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
    std::size_t column;
};

struct Token {
    TokenType type;
    std::string name;
    SourceLocation location;
};

constexpr bool is_primitive_token(TokenType t) {
    switch (t) {
        #define PRIMITIVE(tok, kind, kw) case TokenType::tok:
        THORNE_PRIMITIVES(PRIMITIVE)
        #undef PRIMITIVE
            return true;
        default:
            return false;
    }
}

}
#endif