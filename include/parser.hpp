#ifndef PARSER_HPP
#define PARSER_HPP

#include <memory>
#include <vector>
#include <string>

#include <cctype>
#include <cstddef>
#include <utility>

#include "diagnostics.hpp"
#include "ast.hpp"

namespace lang {

class Parser {
private:
    std::vector<Token> tokens;
    DiagnosticEngine& diagnostics;

    std::size_t current = 0;

    // --- Token Helpers ---
    bool is_at_end() const { return peek().type == TokenType::Eof; }

    bool check(TokenType type) const { return peek().type == type; }
    template<typename... Types>
    bool match(Types... types) {
        if ((check(types) || ...)) {
            next();
            return true;
        }
        return false;
    }

    const Token& next() {
        if (!is_at_end()) return tokens[current++];
        return tokens.back();
    }
    const Token& peek(std::size_t lookahead = 0) const {
        return (current + lookahead >= tokens.size()) ? tokens.back() : tokens[current + lookahead];
    }
    const Token& previous() const {
        return tokens[current - 1];
    }
    const Token& consume(TokenType type, std::string message) {
        if (check(type)) return next();
        diagnostics.report(Stage::Parser, peek().location, message);
        return peek();
    }

    // --- AST Helpers ---
    template<typename Node, typename... Args>
    std::unique_ptr<Node> make_node(SourceLocation loc, Args&&... args) {
        auto node = std::make_unique<Node>(std::forward<Args>(args)...);
        node->loc = loc;
        return node;
    }

    template<auto NextLevel, typename... Ops>
    std::unique_ptr<ast::Expr> parse_binary(Ops... ops) {
        auto expr = (this->*NextLevel)();
        while (match(ops...)) {
            Token op = previous();
            auto right = (this->*NextLevel)();
            expr = make_node<ast::BinaryExpr>(op.location, op.type, std::move(expr), std::move(right));
        }
        return expr;
    }

    // --- Type Parsing ---
    bool has_type() const;
    bool is_cast_ahead() const;
    ast::Type parse_type();
    std::vector<std::string> parse_type_params();
    std::vector<ast::Type> parse_type_args();
    bool looks_like_generic_args() const;

    // --- Expressions ---
    std::unique_ptr<ast::Expr> parse_expr();

    std::unique_ptr<ast::Expr> parse_logical_or();
    std::unique_ptr<ast::Expr> parse_logical_and();

    std::unique_ptr<ast::Expr> parse_equality();
    std::unique_ptr<ast::Expr> parse_comparison();

    std::unique_ptr<ast::Expr> parse_term();
    std::unique_ptr<ast::Expr> parse_factor();

    std::unique_ptr<ast::Expr> parse_unary();
    std::unique_ptr<ast::Expr> parse_postfix();
    std::unique_ptr<ast::Expr> parse_primary();

    // --- Statements ---
    std::unique_ptr<ast::Stmt> parse_stmt();
    std::unique_ptr<ast::Stmt> parse_expr_stmt();
    
    ast::BlockStmt parse_block();
    std::unique_ptr<ast::Stmt> parse_return();

    std::unique_ptr<ast::Stmt> parse_if();
    
    std::unique_ptr<ast::Stmt> parse_loop();
    std::unique_ptr<ast::Stmt> parse_while();
    std::unique_ptr<ast::Stmt> parse_for();

    std::unique_ptr<ast::Stmt> parse_break();
    std::unique_ptr<ast::Stmt> parse_continue();

    std::unique_ptr<ast::Stmt> parse_switch_stmt();

    // --- Declarations ---
    std::string parse_qualified_name();
    void parse_namespace_decl(ast::Program& program, const std::string& prefix);
    void parse_extend_decl(ast::Program& program, const std::string& ns_prefix);
    ast::LoadDecl parse_load_decl();
    ast::UseDecl parse_use_decl(const std::string& scope_ns = "");

    ast::VarDecl parse_var_decl(bool is_const);

    ast::Param parse_param();
    ast::FuncDecl parse_func_decl();
    ast::StructDecl parse_struct_decl();

    ast::EnumDecl parse_enum_decl();

    ast::FuncDecl parse_extern_decl();
    ast::FuncDecl parse_export_decl();
public:
    Parser(std::vector<Token>& tokens, DiagnosticEngine& diagnostics)
        : tokens(std::move(tokens)), diagnostics(diagnostics) {}

    ast::Program parse();
};

}

#endif
