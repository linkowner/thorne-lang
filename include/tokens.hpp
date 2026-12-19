#ifndef TOKENS_HPP
#define TOKENS_HPP
#define THORNE_PRIMITIVES(X) \
    X(Void,    Void,    "void",  llvm::Type::getVoidTy(context))   \
    X(Int8,    Int8,    "i8",    llvm::Type::getInt8Ty(context))   \
    X(Int16,   Int16,   "i16",   llvm::Type::getInt16Ty(context))  \
    X(Int32,   Int32,   "i32",   llvm::Type::getInt32Ty(context))  \
    X(Int64,   Int64,   "int",   llvm::Type::getInt64Ty(context))  \
    X(Float32, Float32, "f32",   llvm::Type::getFloatTy(context))  \
    X(Float64, Float64, "float", llvm::Type::getDoubleTy(context)) \
    X(Bool,    Bool,    "bool",  llvm::Type::getInt1Ty(context))   \
    X(Char,    Char,    "char",  llvm::Type::getInt8Ty(context))   \
    X(Str,     Str,     "str",   llvm::PointerType::getUnqual(context))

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

    Int8, Int16,
    Int32, Int64,

    Float32, Float64,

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