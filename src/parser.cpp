#ifdef LANG_DEBUG
#include <iostream>
#endif

#include "parser.hpp"
#include "config.hpp"

using std::vector;
using std::unique_ptr;
using std::make_unique;
using std::string;
using std::string_view;

using std::move;
using std::stoll;
using std::stod;

namespace lang {

// --- Internal Helpers ---
namespace {
    char unescape_seq(char c) {
        switch (c) {
            case 'n':  return '\n';
            case 't':  return '\t';
            case 'r':  return '\r';
            case '\\': return '\\';
            case '\'': return '\'';
            case '"':  return '"';
            case '0':  return '\0';
            default:   return c;
        }
    }

    char unescape_char(string_view raw) {
        if (raw.size() >= 4 && raw[1] == '\\') return unescape_seq(raw[2]);
        return raw.size() >= 3 ? raw[1] : '\0';
    }

    string unescape_string(string_view raw) {
        if (raw.size() >= 2) raw = raw.substr(1, raw.size() - 2);
        string out;
        out.reserve(raw.size());
        for (std::size_t i = 0; i < raw.size(); ++i) {
            if (raw[i] == '\\' && i + 1 < raw.size()) {
                out += unescape_seq(raw[++i]);
            } else {
                out += raw[i];
            }
        }
        return out;
    }
}

// --- Type Parsing ---
bool Parser::has_type() const {
    switch (peek().type) {
        case TokenType::Void:
        case TokenType::Int32:
        case TokenType::Int64:
        case TokenType::Float32:
        case TokenType::Float64:
        case TokenType::Bool:
        case TokenType::Char:
        case TokenType::Str:
        case TokenType::Ampersand:  // &T
        case TokenType::Star:       // *T
        case TokenType::LBracket:   // [T]
            return true;
        case TokenType::Identifier:
            return peek(1).type == TokenType::Identifier;
        default:
            return false;
    }
}

ast::Type Parser::parse_type() {
    if (match(TokenType::Star))         return ast::make_ptr(parse_type());
    if (match(TokenType::Ampersand))    return ast::make_ref(parse_type());

    if (match(TokenType::LBracket)) {
        ast::Type elem_type = parse_type();
        consume(TokenType::Semicolon, "Expected ';' after array element type");
        const Token& size_tok = consume(TokenType::IntLiteral, "Expected array size integer literal");
        std::size_t size = static_cast<std::size_t>(std::stoull(std::string(size_tok.name)));
        consume(TokenType::RBracket, "Expected ']' after array size");
        return ast::make_array(std::move(elem_type), size);
    }

    if (match(TokenType::Void))         return ast::make_type(ast::TypeKind::Void);
    if (match(TokenType::Int32))        return ast::make_type(ast::TypeKind::Int32);
    if (match(TokenType::Int64))        return ast::make_type(ast::TypeKind::Int64);
    if (match(TokenType::Float32))      return ast::make_type(ast::TypeKind::Float32);
    if (match(TokenType::Float64))      return ast::make_type(ast::TypeKind::Float64);
    if (match(TokenType::Bool))         return ast::make_type(ast::TypeKind::Bool);
    if (match(TokenType::Char))         return ast::make_type(ast::TypeKind::Char);
    if (match(TokenType::Str))          return ast::make_type(ast::TypeKind::Str);

    if (match(TokenType::Identifier)) {
        return ast::make_custom(std::string(previous().name));
    }

    diagnostics.report(Stage::Parser, peek().location, "Expected type name");
    return nullptr;
}

// --- Expressions ---
unique_ptr<ast::Expr> Parser::parse_expr()        { return parse_logical_or(); }
unique_ptr<ast::Expr> Parser::parse_logical_or()  { return parse_binary<&Parser::parse_logical_and>(TokenType::PipePipe); }
unique_ptr<ast::Expr> Parser::parse_logical_and() { return parse_binary<&Parser::parse_equality>(TokenType::AmpersandAmpersand); }

unique_ptr<ast::Expr> Parser::parse_equality() {
    return parse_binary<&Parser::parse_comparison>(TokenType::EqualEqual, TokenType::BangEqual);
}

unique_ptr<ast::Expr> Parser::parse_comparison() {
    return parse_binary<&Parser::parse_term>(TokenType::Less, TokenType::LessEqual, TokenType::Greater, TokenType::GreaterEqual);
}

unique_ptr<ast::Expr> Parser::parse_term() {
    return parse_binary<&Parser::parse_factor>(TokenType::Plus, TokenType::Minus);
}

unique_ptr<ast::Expr> Parser::parse_factor() {
    return parse_binary<&Parser::parse_unary>(TokenType::Star, TokenType::Slash, TokenType::Percent);
}

unique_ptr<ast::Expr> Parser::parse_unary() {
    if (match(TokenType::Minus, TokenType::Bang, TokenType::Star, TokenType::Ampersand)) {
        Token op = previous();
        auto expr = parse_unary();
        return make_node<ast::UnaryExpr>(op.location, op.type, move(expr));
    }
    return parse_postfix();
}

unique_ptr<ast::Expr> Parser::parse_postfix() {
    auto expr = parse_primary();

    while (true) {
        if (match(TokenType::LParen)) {
            SourceLocation loc = previous().location;
            vector<unique_ptr<ast::Expr>> args;
            if (!check(TokenType::RParen)) {
                do {
                    args.push_back(parse_expr());
                } while (match(TokenType::Comma) && !is_at_end());
            }
            consume(TokenType::RParen, "Expected ')' after arguments");
            expr = make_node<ast::CallExpr>(loc, move(expr), move(args));
        } else if (match(TokenType::LBracket)) {
            SourceLocation loc = previous().location;
            auto index = parse_expr();
            consume(TokenType::RBracket, "Expected ']' after index");
            expr = make_node<ast::IndexExpr>(loc, move(expr), move(index));
        } else if (match(TokenType::Dot)) {
            SourceLocation loc = previous().location;
            const Token& member = consume(TokenType::Identifier, "Expected member name after '.'");
            expr = make_node<ast::MemberExpr>(loc, move(expr), string(member.name));
        } else {
            break;
        }
    }

    return expr;
}

unique_ptr<ast::Expr> Parser::parse_primary() {
    SourceLocation loc = peek().location;

    // Bool
    if (match(TokenType::True))         return make_node<ast::LiteralExpr>(loc, true);
    if (match(TokenType::False))        return make_node<ast::LiteralExpr>(loc, false);

    // Int & Float
    if (match(TokenType::IntLiteral))   return make_node<ast::LiteralExpr>(loc, stoll(string(previous().name)));
    if (match(TokenType::FloatLiteral)) return make_node<ast::LiteralExpr>(loc, stod(string(previous().name)));

    // String & Char
    if (match(TokenType::CharLiteral))  return make_node<ast::LiteralExpr>(loc, unescape_char(previous().name));
    if (match(TokenType::StrLiteral))   return make_node<ast::LiteralExpr>(loc, unescape_string(previous().name));

    if (match(TokenType::LParen)) {
        auto expr = parse_expr();
        consume(TokenType::RParen, "Expected ')' after expression");
        return expr;
    }

    // Array literal: [1, 2, 3]
    if (match(TokenType::LBracket)) {
        vector<unique_ptr<ast::Expr>> elements;
        if (!check(TokenType::RBracket)) {
            do {
                elements.push_back(parse_expr());
            } while (match(TokenType::Comma) && !check(TokenType::RBracket));
        }
        consume(TokenType::RBracket, "Expected ']' after array literal");
        return make_node<ast::ArrayLiteralExpr>(loc, move(elements));
    }

    // Identifier or Struct initializer
    if (match(TokenType::Identifier)) {
        string name(previous().name);

        bool is_struct_init = check(TokenType::LBrace) && (
            peek(1).type == TokenType::RBrace ||
            (peek(1).type == TokenType::Identifier && peek(2).type == TokenType::Colon)
        );

        if (is_struct_init) {
            next(); // consume '{'
            vector<ast::FieldInit> fields;
            if (!check(TokenType::RBrace)) {
                do {
                    SourceLocation f_loc = peek().location;
                    const Token& f_name = consume(TokenType::Identifier, "Expected field name");
                    consume(TokenType::Colon, "Expected ':' after field name");
                    auto val = parse_expr();
                    fields.push_back(ast::FieldInit{string(f_name.name), move(val), f_loc});
                } while (match(TokenType::Comma) && !check(TokenType::RBrace));
            }
            consume(TokenType::RBrace, "Expected '}' after struct initializer");
            return make_node<ast::StructInitExpr>(loc, move(name), move(fields));
        }

        return make_node<ast::VarExpr>(loc, move(name));
    }

    diagnostics.report(Stage::Parser, loc, "Expected expression");
    next();
    return nullptr;
}

// --- Statements ---
std::unique_ptr<ast::Stmt> Parser::parse_stmt() {
    if (match(TokenType::Let, TokenType::Const)) {
        return std::make_unique<ast::VarDecl>(parse_var_decl(previous().type == TokenType::Const));
    }
    if (match(TokenType::Func))                     return std::make_unique<ast::FuncDecl>(parse_func_decl());
    if (match(TokenType::Return))                   return parse_return();
    if (match(TokenType::If))                       return parse_if();
    if (match(TokenType::While))                    return parse_while();
    if (match(TokenType::For))                      return parse_for();
    if (match(TokenType::Loop))                     return parse_loop();
    if (match(TokenType::Break))                    return parse_break();
    if (match(TokenType::Continue))                 return parse_continue();
    if (check(TokenType::LBrace))                   return std::make_unique<ast::BlockStmt>(parse_block());

    return parse_expr_stmt();
}

unique_ptr<ast::Stmt> Parser::parse_expr_stmt() {
    auto expr = parse_expr();
    if (!expr) return nullptr;

    if(match(TokenType::Equal)) {
        SourceLocation loc = previous().location;
        auto value = parse_expr();

        consume(TokenType::Semicolon, "Expected ';' after assignment");
        return make_node<ast::AssignStmt>(loc, move(expr), move(value));
    }

    consume(TokenType::Semicolon, "Expected ';' after expression");
    return make_node<ast::ExprStmt>(expr->loc, move(expr));
}

ast::BlockStmt Parser::parse_block() {
    SourceLocation loc = previous().location;
    consume(TokenType::LBrace, "Expected '{'");

    vector<unique_ptr<ast::Stmt>> stmts;
    while(!check(TokenType::RBrace) && !is_at_end()) {
        stmts.push_back(parse_stmt());
    }

    consume(TokenType::RBrace, "Expected '}' after block");

    ast::BlockStmt block(move(stmts));
    block.loc = loc; 
    return block;
}

std::unique_ptr<ast::Stmt> Parser::parse_return() {
    SourceLocation loc = previous().location;
    unique_ptr<ast::Expr> value = !check(TokenType::Semicolon) 
        ? parse_expr() 
        : nullptr;

    consume(TokenType::Semicolon, "Expected ';' after expression");
    return make_node<ast::ReturnStmt>(loc, move(value));
}
// if <cond> {}
std::unique_ptr<ast::Stmt> Parser::parse_if() {
    SourceLocation loc = previous().location;
    auto cond = parse_expr();
    ast::BlockStmt then_branch = parse_block();

    unique_ptr<ast::Stmt> else_branch = nullptr;
    if(match(TokenType::Else)) {
        else_branch = match(TokenType::If) 
            ? parse_if() 
            : make_unique<ast::BlockStmt>(parse_block());
    }
    return make_node<ast::IfStmt>(loc, move(cond), move(then_branch), move(else_branch));
}
// loop {}
std::unique_ptr<ast::Stmt> Parser::parse_loop() {
    SourceLocation loc = previous().location;
    ast::BlockStmt body = parse_block();
    return make_node<ast::LoopStmt>(loc, move(body));
}
// while <cond> {}
std::unique_ptr<ast::Stmt> Parser::parse_while() {
    SourceLocation loc = previous().location;
    auto cond = parse_expr();
    ast::BlockStmt body = parse_block();
    return make_node<ast::WhileStmt>(loc, move(cond), move(body));
}
// for i in start..end..step {}
std::unique_ptr<ast::Stmt> Parser::parse_for() {
    SourceLocation loc = previous().location;
    const Token& var_token = consume(TokenType::Identifier, "Expected loop variable name");
    string var_name(var_token.name);

    consume(TokenType::In, "Expected 'in' after loop variable");
    auto start = parse_expr();
    consume(TokenType::DotDot, "Expected '..' in range");
    auto end = parse_expr();

    unique_ptr<ast::Expr> step = match(TokenType::DotDot) 
        ? parse_expr() 
        : make_node<ast::LiteralExpr>(loc, int64_t{1});
    
    auto body = parse_block();
    return make_node<ast::ForStmt>(loc, move(var_name), move(start), move(end), move(step), move(body));
}

std::unique_ptr<ast::Stmt> Parser::parse_break() {
    SourceLocation loc = previous().location;
    consume(TokenType::Semicolon, "Expected ';' after 'break'");
    return make_node<ast::BreakStmt>(loc);
}
std::unique_ptr<ast::Stmt> Parser::parse_continue() {
    SourceLocation loc = previous().location;
    consume(TokenType::Semicolon, "Expected ';' after 'continue'");
    return make_node<ast::ContinueStmt>(loc);
}

// --- Declarations ---
ast::VarDecl Parser::parse_var_decl(bool is_const) {
    SourceLocation loc = previous().location;

    ast::Type type = has_type() 
        ? parse_type() 
        : nullptr;
    const Token& name_token = consume(TokenType::Identifier, "Expected variable name");
    string name(name_token.name);

    unique_ptr<ast::Expr> init = match(TokenType::Equal) 
        ? parse_expr() 
        : nullptr;
    consume(TokenType::Semicolon, "Expected ';' after variable declaration");

    ast::VarDecl decl(move(name), move(type), move(init), is_const);
    decl.loc = loc;
    return decl;
}

ast::Param Parser::parse_param() {
    SourceLocation loc = peek().location;

    bool is_const = match(TokenType::Const);
    ast::Type type = parse_type();
    const Token& name_token = consume(TokenType::Identifier, "Expected parameter name");
    string name(name_token.name);

    unique_ptr<ast::Expr> init = match(TokenType::Equal) 
        ? parse_expr() 
        : nullptr;

    ast::Param param(move(name), move(type), move(init), is_const);
    param.loc = loc;
    return param;
}

ast::FuncDecl Parser::parse_func_decl() {
    SourceLocation loc = previous().location;

    const Token& name_token = consume(TokenType::Identifier, "Expected function name");
    string name(name_token.name);

    consume(TokenType::LParen, "Expected '(' after function name");
    vector<ast::Param> params;
    if(!check(TokenType::RParen)) {
        do {
            params.push_back(parse_param());
        } while(match(TokenType::Comma));
    }
    consume(TokenType::RParen, "Expected ')' after function parameters");

    ast::Type return_type = !check(TokenType::LBrace) 
        ? parse_type() 
        : ast::make_type(ast::TypeKind::Void);

    ast::BlockStmt body = parse_block();

    ast::FuncDecl decl(move(name), move(params), move(return_type), move(body));
    decl.loc = loc;
    return decl;
}

ast::StructDecl Parser::parse_struct_decl() {
    SourceLocation loc = previous().location;
    const Token& name_tok = consume(TokenType::Identifier, "Expected struct name");
    std::string name(name_tok.name);

    consume(TokenType::LBrace, "Expected '{' after struct name");
    std::vector<ast::StructField> fields;
    while (!check(TokenType::RBrace) && !is_at_end()) {
        SourceLocation field_loc = peek().location;
        ast::Type field_type = parse_type();
        const Token& field_name = consume(TokenType::Identifier, "Expected field name");
        consume(TokenType::Semicolon, "Expected ';' after struct field");
        fields.push_back(ast::StructField{std::string(field_name.name), std::move(field_type), field_loc});
    }
    consume(TokenType::RBrace, "Expected '}' after struct fields");

    ast::StructDecl decl(std::move(name), std::move(fields));
    decl.loc = loc;
    return decl;
}


// --- Entry Point ---
ast::Program Parser::parse() {
    ast::Program program;
    while (!is_at_end()) {
        if (match(TokenType::Struct)) {
            program.structs.push_back(parse_struct_decl());
        } else if (match(TokenType::Func)) {
            program.functions.push_back(parse_func_decl());
        } else if (match(TokenType::Let, TokenType::Const)) {
            program.globals.push_back(parse_var_decl(previous().type == TokenType::Const));
        } else {
            diagnostics.report(Stage::Parser, peek().location, "Expected top-level declaration ('struct', 'func', 'let', or 'const')");
            next();
        }
    }

    #ifdef LANG_DEBUG
    std::cout << "\n--- PARSER ---\n";
    auto dump = [](auto& self, const lang::ast::Expr* e, int d = 2) -> void {
        if (!e) return;
        std::cout << std::string(d * 2, ' ');
        if (auto* l = dynamic_cast<const lang::ast::LiteralExpr*>(e)) {
            std::visit([](const auto& v) { std::cout << v << '\n'; }, l->value);
        } else if (auto* v = dynamic_cast<const lang::ast::VarExpr*>(e)) {
            std::cout << v->name << '\n';
        } else if (auto* f = dynamic_cast<const lang::ast::FuncDecl*>(e)) {
            std::cout << f->name << '\n';
        } else if (auto* u = dynamic_cast<const lang::ast::UnaryExpr*>(e)) {
            std::cout << "Unary(" << (int)u->op << ")\n"; self(self, u->operand.get(), d + 1);
        } else if (auto* b = dynamic_cast<const lang::ast::BinaryExpr*>(e)) {
            std::cout << "Bin(" << (int)b->op << ")\n"; self(self, b->left.get(), d + 1); self(self, b->right.get(), d + 1);
        } else if (auto* c = dynamic_cast<const lang::ast::CallExpr*>(e)) {
            std::cout << "Call\n";
            self(self, c->callee.get(), d + 1);
            for (const auto& arg : c->args) {
                self(self, arg.get(), d + 1);
            }
        }
    };

    auto dump_stmt = [&](auto& self, const lang::ast::Stmt* s, int d = 2) -> void {
        if (!s) return;
        std::cout << std::string(d * 2, ' ');
        if (auto* a = dynamic_cast<const lang::ast::AssignStmt*>(s)) {
            std::cout << "Assign\n";
            dump(dump, a->target.get(), d + 1);
            dump(dump, a->value.get(), d + 1);
        } else if (auto* r = dynamic_cast<const lang::ast::ReturnStmt*>(s)) {
            std::cout << "Return\n";
            dump(dump, r->value.get(), d + 1);
        } else if (auto* v = dynamic_cast<const lang::ast::VarDecl*>(s)) {
            std::cout << (v->is_const ? "const " : "let ") << v->name << '\n';
            dump(dump, v->init.get(), d + 1);
        } else if (auto* e = dynamic_cast<const lang::ast::ExprStmt*>(s)) {
            std::cout << "ExprStmt\n";
            dump(dump, e->expr.get(), d + 1);
        } else if (auto* b = dynamic_cast<const lang::ast::BlockStmt*>(s)) {
            std::cout << "Block\n";
            for (const auto& inner : b->stmts) self(self, inner.get(), d + 1);
        }
    };


    for (const auto& g : program.globals) {
        std::cout << (g.is_const ? "const " : "let ") << g.name << (g.type ? " [typed]\n" : " [auto]\n");
        dump(dump, g.init.get());
    }

    for (const auto& f : program.functions) {
        std::cout << "func " << f.name << "(...)\n";
        for (const auto& s : f.body.stmts) {
            dump_stmt(dump_stmt, s.get());
        }
    }
    #endif

    return program;
}

} // namespace lang