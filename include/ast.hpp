#ifndef AST_HPP
#define AST_HPP

#include <vector>
#include <string>
#include <memory>
#include <variant>

#include <cstddef>
#include <cstdint>
#include <utility>
#include <cassert>

#include "tokens.hpp"

namespace lang::ast {

// --- Types ---
enum class TypeKind {
    Void,

    Int32,
    Int64,

    Float32,
    Float64,

    Bool,
    Char,
    Str,

    Ref, 
    Ptr,
    
    Array,
    Custom
};

struct TypeNode {
    TypeKind kind;
    std::string name;
    std::shared_ptr<const TypeNode> inner; // arrays, refs, ptrs
    std::size_t array_size = 0;            // fixed-size arrays: [T; N]
};
using Type = std::shared_ptr<const TypeNode>;

// Basic
inline Type make_type(TypeKind kind) {
    assert(kind != TypeKind::Array && kind != TypeKind::Custom && 
        kind != TypeKind::Ref && kind != TypeKind::Ptr);
    return std::make_shared<TypeNode>(TypeNode{.kind = kind});
}
// Pointers
inline Type make_ptr(Type inner) {
    assert(inner && "ptr inner type must be non-null");
    return std::make_shared<TypeNode>(TypeNode{.kind = TypeKind::Ptr, .inner = std::move(inner)});
}
// References
inline Type make_ref(Type inner) {
    assert(inner && "ref inner type must be non-null");
    return std::make_shared<TypeNode>(TypeNode{.kind = TypeKind::Ref, .inner = std::move(inner)});
}
// Arrays
inline Type make_array(Type inner, std::size_t size = 0) {
    assert(inner && "array element type must be non-null");
    return std::make_shared<TypeNode>(TypeNode{.kind = TypeKind::Array, .inner = std::move(inner), .array_size = size});
}
// Custom
inline Type make_custom(std::string name) {
    assert(!name.empty() && "custom type name must be non-empty");
    return std::make_shared<TypeNode>(TypeNode{.kind = TypeKind::Custom, .name = std::move(name)});
}

inline bool same_type(const Type& a, const Type& b) {
    if(a == b) return true;
    if(!a || !b) return false;
    if(a->kind != b->kind || a->name != b->name || a->array_size != b->array_size) return false;
    return same_type(a->inner, b->inner);
}

// --- Base Structs --- 
struct Expr { 
    Type type;
    SourceLocation loc;
    virtual ~Expr() = default; 
};
struct Stmt {
    SourceLocation loc;
    virtual ~Stmt() = default; 
};

// --- Expressions ---
struct LiteralExpr : Expr {
    using TypeValue = std::variant<int64_t, double, std::string, char, bool>;
    TypeValue value;

    template <typename T>
    explicit LiteralExpr(T value) 
        : value(std::move(value)) {} 
};

struct VarExpr : Expr {
    std::string name;

    explicit VarExpr(std::string name) 
        : name(std::move(name)) {}
};

// (!x , -x , *x , &x)
struct UnaryExpr : Expr {
    TokenType op;
    std::unique_ptr<Expr> operand;

    explicit UnaryExpr(TokenType op, std::unique_ptr<Expr> operand)
        : op(op), 
          operand(std::move(operand)) {}
};

struct BinaryExpr : Expr { 
    TokenType op;
    std::unique_ptr<Expr> left;
    std::unique_ptr<Expr> right;

    explicit BinaryExpr(TokenType op, std::unique_ptr<Expr> left, std::unique_ptr<Expr> right)
        : op(op), 
          left(std::move(left)), 
          right(std::move(right)) {}
};

struct CallExpr : Expr {
    std::unique_ptr<Expr> callee;
    std::vector<std::unique_ptr<Expr>> args;
    
    explicit CallExpr(std::unique_ptr<Expr> callee, std::vector<std::unique_ptr<Expr>> args) 
        : callee(std::move(callee)), 
          args(std::move(args)) {}
};

// [1, 2, 3]
struct ArrayLiteralExpr : Expr {
    std::vector<std::unique_ptr<Expr>> elements;

    explicit ArrayLiteralExpr(std::vector<std::unique_ptr<Expr>> elements)
        : elements(std::move(elements)) {}
};

// arr[i]
struct IndexExpr : Expr {
    std::unique_ptr<Expr> target;
    std::unique_ptr<Expr> index;

    explicit IndexExpr(std::unique_ptr<Expr> target, std::unique_ptr<Expr> index)
        : target(std::move(target)),
          index(std::move(index)) {}
};

// Point { x: 10, y: 20 }
struct FieldInit {
    std::string name;
    std::unique_ptr<Expr> value;
    SourceLocation loc;
};

struct StructInitExpr : Expr {
    std::string struct_name;
    std::vector<FieldInit> fields;

    explicit StructInitExpr(std::string struct_name, std::vector<FieldInit> fields)
        : struct_name(std::move(struct_name)),
          fields(std::move(fields)) {}
};

// obj.member
struct MemberExpr : Expr {
    std::unique_ptr<Expr> object;
    std::string member;
    unsigned field_index = 0;
    bool is_pointer_access = false;

    explicit MemberExpr(std::unique_ptr<Expr> object, std::string member)
        : object(std::move(object)),
          member(std::move(member)) {}
};

// --- Statements ---
struct ExprStmt : Stmt {
    std::unique_ptr<Expr> expr;

    explicit ExprStmt(std::unique_ptr<Expr> expr) 
        : expr(std::move(expr)) {}
};

struct AssignStmt : Stmt {
    std::unique_ptr<Expr> target;
    std::unique_ptr<Expr> value;

    explicit AssignStmt(std::unique_ptr<Expr> target, std::unique_ptr<Expr> value)
        : target(std::move(target)), 
          value(std::move(value)) {}
};

struct BlockStmt : Stmt {
    std::vector<std::unique_ptr<Stmt>> stmts;

    explicit BlockStmt(std::vector<std::unique_ptr<Stmt>> stmts) 
        : stmts(std::move(stmts)) {}
};

struct ReturnStmt : Stmt {
    std::unique_ptr<Expr> value; // nullptr if 'return;'

    explicit ReturnStmt(std::unique_ptr<Expr> value = nullptr)
        : value(std::move(value)) {}
};

struct IfStmt : Stmt {
    std::unique_ptr<Expr> cond;
    BlockStmt then_branch;
    std::unique_ptr<Stmt> else_branch;

    explicit IfStmt(std::unique_ptr<Expr> cond, BlockStmt then_branch, std::unique_ptr<Stmt> else_branch) 
        : cond(std::move(cond)), 
          then_branch(std::move(then_branch)), 
          else_branch(std::move(else_branch)) {}
};

struct LoopStmt : Stmt {
    BlockStmt body;

    explicit LoopStmt(BlockStmt body)
        : body(std::move(body)) {}
};

struct WhileStmt : Stmt {
    std::unique_ptr<Expr> cond;
    BlockStmt body;

    explicit WhileStmt(std::unique_ptr<Expr> cond, BlockStmt body) 
        : cond(std::move(cond)), 
          body(std::move(body)) {}
};

struct ForStmt : Stmt {
    std::string var_name;
    std::unique_ptr<Expr> start;
    std::unique_ptr<Expr> end;
    std::unique_ptr<Expr> step;
    BlockStmt body;

    explicit ForStmt(std::string var_name, std::unique_ptr<Expr> start, std::unique_ptr<Expr> end, std::unique_ptr<Expr> step, BlockStmt body) 
        : var_name(std::move(var_name)), 
          start(std::move(start)), 
          end(std::move(end)), 
          step(std::move(step)), 
          body(std::move(body)) {}
};

struct BreakStmt : Stmt {};
struct ContinueStmt : Stmt {};

// --- Declarations ---
struct VarDecl : Stmt {
    std::string name;
    Type type;
    std::unique_ptr<Expr> init; // nullptr if declared without '='
    bool is_const = false;

    explicit VarDecl(std::string name, Type type, std::unique_ptr<Expr> init = nullptr, bool is_const = false)
        : name(std::move(name)), 
          type(std::move(type)), 
          init(std::move(init)), 
          is_const(is_const) {}
};
using Param = VarDecl;

struct FuncDecl : Stmt {
    std::string name;
    std::vector<Param> params;
    Type return_type;
    BlockStmt body;
    explicit FuncDecl(std::string name, std::vector<Param> params, Type return_type, BlockStmt body) 
        : name(std::move(name)), 
          params(std::move(params)), 
          return_type(std::move(return_type)), 
          body(std::move(body)) {}
};

struct StructField {
    std::string name;
    Type type;
    SourceLocation loc;
};

struct StructDecl : Stmt {
    std::string name;
    std::vector<StructField> fields;

    explicit StructDecl(std::string name, std::vector<StructField> fields)
        : name(std::move(name)),
          fields(std::move(fields)) {}
};

// --- Program ---
struct Program {
    std::vector<StructDecl> structs;
    std::vector<VarDecl> globals;
    std::vector<FuncDecl> functions;
};

}
#endif
