#include "codegen.hpp"
#include "diagnostics.hpp"

#include <llvm/IR/Verifier.h>

using std::unordered_map;
using std::string;
using std::unique_ptr;

using std::make_unique;
using std::move;

namespace lang {
    
// --- Scope & Type Helpers ---
void Codegen::enter_scope() {
    locals.emplace_back();
}

void Codegen::exit_scope() {
    if(!locals.empty()) {
        locals.pop_back();
    }
}

Codegen::VarSlot* Codegen::lookup_local(const std::string& name) {
    for(auto it = locals.rbegin(); it != locals.rend(); ++it) {
        auto found = it->find(name);
        if(found != it->end()) return &found->second;
    }
    return nullptr;
}

llvm::Type* Codegen::to_llvm_type(const ast::Type& type) {
    if(!type) return builder.getVoidTy();

    using enum ast::TypeKind;
    switch (type->kind) {
        case Void:      return builder.getVoidTy();
        case Int32:     return builder.getInt32Ty();
        case Int64:     return builder.getInt64Ty();
        case Float32:   return builder.getFloatTy();
        case Float64:   return builder.getDoubleTy();
        case Bool:      return builder.getInt1Ty();
        case Char:      return builder.getInt8Ty();
        case Str:
        case Ptr:
        case Ref:       return llvm::PointerType::getUnqual(context);
        
        case Array:
            return llvm::ArrayType::get(to_llvm_type(type->inner), type->array_size);
        case Custom: {
            auto it = struct_types.find(type->name);
            return it != struct_types.end() ? it->second : builder.getVoidTy();
        }

        default:        return builder.getVoidTy();
    }
}

llvm::AllocaInst* Codegen::create_entry_alloca(llvm::Function* func, const std::string& name, llvm::Type* type) {
    llvm::IRBuilder<> tmp_builder(&func->getEntryBlock(), func->getEntryBlock().begin());
    return tmp_builder.CreateAlloca(type, nullptr, name);
}

llvm::Value* Codegen::get_lvalue_ptr(const ast::Expr& expr) {
    if(auto* var = dynamic_cast<const ast::VarExpr*>(&expr)) {
        if(auto* slot = lookup_local(var->name)) {
            if(slot->is_ref) {
                return builder.CreateLoad(slot->type, slot->alloca, var->name + "_ptr");
            }
            return slot->alloca;
        }
        if(auto it = globals.find(var->name); it != globals.end()) return it->second;
    }
    if(auto* un = dynamic_cast<const ast::UnaryExpr*>(&expr)) {
        if(un->op == TokenType::Star) return gen_expr(*un->operand);
    }
    if(auto* idx = dynamic_cast<const ast::IndexExpr*>(&expr)) {
        llvm::Value* idx_val = gen_expr(*idx->index);
        if(idx->target->type && idx->target->type->kind == ast::TypeKind::Ptr) {
            llvm::Value* base_ptr = gen_expr(*idx->target);
            return builder.CreateGEP(to_llvm_type(idx->type), base_ptr, idx_val, "ptridx");
        }
        llvm::Value* arr_ptr = get_lvalue_ptr(*idx->target);
        llvm::Type* arr_ty = to_llvm_type(idx->target->type);
        return builder.CreateGEP(arr_ty, arr_ptr, {builder.getInt64(0), idx_val}, "elemptr");
    }
    if(auto* mem = dynamic_cast<const ast::MemberExpr*>(&expr)) {
        bool is_var_ref = false;
        if(auto* obj_var = dynamic_cast<const ast::VarExpr*>(mem->object.get())) {
            if(auto* slot = lookup_local(obj_var->name); slot && slot->is_ref) {
                is_var_ref = true;
            }
        }

        llvm::Value* base_ptr = nullptr;
        ast::Type struct_ast_type = mem->object->type;
        if(mem->object->type && mem->object->type->kind == ast::TypeKind::Ptr) {
            base_ptr = gen_expr(*mem->object);
            struct_ast_type = mem->object->type->inner;
        } else if(is_var_ref) {
            base_ptr = get_lvalue_ptr(*mem->object);
        } else {
            base_ptr = get_lvalue_ptr(*mem->object);
        }

        llvm::Type* struct_ty = to_llvm_type(struct_ast_type);
        return builder.CreateStructGEP(struct_ty, base_ptr, mem->field_index, mem->member + "_ptr");
    }
    return nullptr;
}


// --- Declarations & Statements ---
// --- Declarations & Statements ---
void Codegen::declare_func(const ast::FuncDecl& func) {
    std::vector<llvm::Type*> param_types;
    std::vector<bool> ref_flags;
    param_types.reserve(func.params.size());
    ref_flags.reserve(func.params.size());
    for(const auto& param : func.params) {
        param_types.push_back(to_llvm_type(param.type));
        ref_flags.push_back(param.type && param.type->kind == ast::TypeKind::Ref);
    }
    func_ref_params[func.name] = std::move(ref_flags);

    auto* ret_type = to_llvm_type(func.return_type);
    auto* func_type = llvm::FunctionType::get(ret_type, param_types, false);
    llvm::Function::Create(func_type, llvm::Function::ExternalLinkage, func.name, module.get());
}

void Codegen::gen_func(const ast::FuncDecl& func) {
    llvm::Function* llvm_func = module->getFunction(func.name);
    if(!llvm_func) return;

    auto saved_insert = builder.saveIP(); 
    
    auto* entry = llvm::BasicBlock::Create(context, "entry", llvm_func);
    builder.SetInsertPoint(entry);
    enter_scope();

    std::size_t idx = 0;
    for(auto& arg : llvm_func->args()) {
        const auto& param = func.params[idx++];
        arg.setName(param.name);
        llvm::Type* param_t = to_llvm_type(param.type);
        llvm::AllocaInst* alloca = create_entry_alloca(llvm_func, param.name, param_t);
        builder.CreateStore(&arg, alloca);

        bool is_ref = param.type && param.type->kind == ast::TypeKind::Ref;
        llvm::Type* pointee_t = is_ref ? to_llvm_type(param.type->inner) : nullptr;
        locals.back()[param.name] = VarSlot{alloca, param_t, is_ref, pointee_t};
    }

    gen_block(func.body, false);

    if(!builder.GetInsertBlock()->hasTerminator()) {
        if(llvm_func->getReturnType()->isVoidTy()) {
            builder.CreateRetVoid();
        } else {
            builder.CreateRet(llvm::Constant::getNullValue(llvm_func->getReturnType()));
        }
    }
    exit_scope();
    llvm::verifyFunction(*llvm_func);

    builder.restoreIP(saved_insert);
}

void Codegen::gen_global(const ast::VarDecl& decl) {
    llvm::Type* llvm_t = to_llvm_type(decl.type);
    llvm::Constant* init_val = llvm::Constant::getNullValue(llvm_t);
    if(decl.init) {
        if(auto* val = gen_expr(*decl.init)) {
            if(auto* c = llvm::dyn_cast<llvm::Constant>(val)) {
                init_val = c;
            }
        }
    }
    auto* gv = new llvm::GlobalVariable(
        *module, llvm_t, decl.is_const, llvm::GlobalValue::InternalLinkage, init_val, decl.name
    );
    globals[decl.name] = gv;
}

void Codegen::gen_var_decl(const ast::VarDecl& decl) {
    llvm::Function* func = builder.GetInsertBlock()->getParent();

    if(decl.type && decl.type->kind == ast::TypeKind::Ref) {
        llvm::Type* ptr_t = llvm::PointerType::getUnqual(context);
        llvm::Type* pointee_t = to_llvm_type(decl.type->inner);
        llvm::AllocaInst* alloca = create_entry_alloca(func, decl.name, ptr_t);
        llvm::Value* target_ptr = get_lvalue_ptr(*decl.init);
        builder.CreateStore(target_ptr, alloca);
        locals.back()[decl.name] = VarSlot{alloca, ptr_t, true, pointee_t};
        return;
    }

    llvm::Type* llvm_t = to_llvm_type(decl.type);
    llvm::AllocaInst* alloca = create_entry_alloca(func, decl.name, llvm_t);

    llvm::Value* init_val = decl.init ? gen_expr(*decl.init) : llvm::Constant::getNullValue(llvm_t);
    if(init_val) {
        if(llvm_t->isIntegerTy() && init_val->getType()->isIntegerTy() && llvm_t != init_val->getType()) {
            init_val = builder.CreateSExt(init_val, llvm_t, "sext");
        } else if(llvm_t->isFloatingPointTy() && init_val->getType()->isFloatingPointTy() && llvm_t != init_val->getType()) {
            init_val = builder.CreateFPExt(init_val, llvm_t, "fpext");
        }
        builder.CreateStore(init_val, alloca);
    }

    locals.back()[decl.name] = VarSlot{alloca, llvm_t};
}

void Codegen::gen_block(const ast::BlockStmt& block, bool create_scope) {
    if(create_scope) enter_scope();
    for(const auto& stmt : block.stmts) {
        auto* bb = builder.GetInsertBlock();
        if(!bb || bb->hasTerminator()) break;
        if(stmt) gen_stmt(*stmt);
    }
    if(create_scope) exit_scope();
}

void Codegen::gen_stmt(const ast::Stmt& stmt) {
    if(auto* v  = dynamic_cast<const ast::VarDecl*>(&stmt))    return gen_var_decl(*v);
    if(auto* fn = dynamic_cast<const ast::FuncDecl*>(&stmt))   { declare_func(*fn); return gen_func(*fn); }
    if(auto* b  = dynamic_cast<const ast::BlockStmt*>(&stmt))  return gen_block(*b, true);
    if(auto* a  = dynamic_cast<const ast::AssignStmt*>(&stmt)) return gen_assign(*a);
    if(auto* r  = dynamic_cast<const ast::ReturnStmt*>(&stmt)) return gen_return(*r);
    if(auto* i  = dynamic_cast<const ast::IfStmt*>(&stmt))     return gen_if(*i);
    if(auto* w  = dynamic_cast<const ast::WhileStmt*>(&stmt))  return gen_while(*w);
    if(auto* f  = dynamic_cast<const ast::ForStmt*>(&stmt))    return gen_for(*f);
    if(auto* l  = dynamic_cast<const ast::LoopStmt*>(&stmt))   return gen_loop(*l);
    if(auto* e  = dynamic_cast<const ast::ExprStmt*>(&stmt))   { if(e->expr) gen_expr(*e->expr); return; }
    if(dynamic_cast<const ast::BreakStmt*>(&stmt))    { if(!loop_stack.empty()) builder.CreateBr(loop_stack.back().second); return; }
    if(dynamic_cast<const ast::ContinueStmt*>(&stmt)) { if(!loop_stack.empty()) builder.CreateBr(loop_stack.back().first); return; }

    diagnostics.report(Stage::Codegen, stmt.loc,
        "internal: unhandled statement kind in codegen", Severity::Error);
}

void Codegen::gen_assign(const ast::AssignStmt& stmt) {
    llvm::Value* ptr = get_lvalue_ptr(*stmt.target);
    llvm::Value* val = gen_expr(*stmt.value);
    if(ptr && val) {
        llvm::Type* target_ty = to_llvm_type(stmt.target->type);
        if(target_ty->isIntegerTy() && val->getType()->isIntegerTy() && target_ty != val->getType()) {
            val = builder.CreateSExt(val, target_ty, "sext");
        } else if(target_ty->isFloatingPointTy() && val->getType()->isFloatingPointTy() && target_ty != val->getType()) {
            val = builder.CreateFPExt(val, target_ty, "fpext");
        }
        builder.CreateStore(val, ptr);
    }
}

void Codegen::gen_return(const ast::ReturnStmt& stmt) {
    llvm::Function* F = builder.GetInsertBlock()->getParent();
    llvm::Type* ret_t = F->getReturnType();

    if(!stmt.value) {
        if(ret_t->isVoidTy()) builder.CreateRetVoid();
        else builder.CreateRet(llvm::Constant::getNullValue(ret_t));
        return;
    }

    llvm::Value* v = gen_expr(*stmt.value);
    if(!v) {
        diagnostics.report(Stage::Codegen, stmt.loc,
            "internal: return expression produced no LLVM value", Severity::Error);
        builder.CreateRet(llvm::Constant::getNullValue(ret_t));
        return;
    }

    if(v->getType() != ret_t) {
        diagnostics.report(Stage::Codegen, stmt.loc,
            "internal: return value type does not match function return type", Severity::Error);
        builder.CreateRet(llvm::Constant::getNullValue(ret_t));
        return;
    }

    builder.CreateRet(v);
}

void Codegen::gen_if(const ast::IfStmt& stmt) {
    llvm::Function* func = builder.GetInsertBlock()->getParent();
    llvm::Value* cond = gen_expr_or_fallback(*stmt.cond, builder.getInt1Ty());

    auto* then_bb = llvm::BasicBlock::Create(context, "then", func);
    auto* else_bb = stmt.else_branch ? llvm::BasicBlock::Create(context, "else", func) : nullptr;
    auto* merge_bb = llvm::BasicBlock::Create(context, "ifcont", func);

    builder.CreateCondBr(cond, then_bb, else_bb ? else_bb : merge_bb);

    // Then branch
    builder.SetInsertPoint(then_bb);
    gen_block(stmt.then_branch, true);
    if(!builder.GetInsertBlock()->hasTerminator()) {
        builder.CreateBr(merge_bb);
    }

    // Else branch
    if(else_bb) {
        builder.SetInsertPoint(else_bb);
        gen_stmt(*stmt.else_branch);
        if(!builder.GetInsertBlock()->hasTerminator()) {
            builder.CreateBr(merge_bb);
        }
    }

    builder.SetInsertPoint(merge_bb);
}

void Codegen::gen_while(const ast::WhileStmt& stmt) {
    llvm::Function* func = builder.GetInsertBlock()->getParent();

    auto* cond_bb = llvm::BasicBlock::Create(context, "whilecond", func);
    auto* body_bb = llvm::BasicBlock::Create(context, "whilebody", func);
    auto* end_bb  = llvm::BasicBlock::Create(context, "whileend", func);

    builder.CreateBr(cond_bb);

    builder.SetInsertPoint(cond_bb);
    llvm::Value* cond = gen_expr_or_fallback(*stmt.cond, builder.getInt1Ty());
    builder.CreateCondBr(cond, body_bb, end_bb);

    builder.SetInsertPoint(body_bb);
    loop_stack.push_back({cond_bb, end_bb});
    gen_block(stmt.body, true);
    loop_stack.pop_back();
    if(!builder.GetInsertBlock()->hasTerminator()) {
        builder.CreateBr(cond_bb);
    }

    builder.SetInsertPoint(end_bb);
}

void Codegen::gen_for(const ast::ForStmt& stmt) {
    llvm::Function* func = builder.GetInsertBlock()->getParent();
    llvm::Type* i64_t = builder.getInt64Ty();

    enter_scope();
    llvm::AllocaInst* var_alloca = create_entry_alloca(func, stmt.var_name, i64_t);
    llvm::Value* start_val = gen_expr(*stmt.start);
    if(start_val->getType() != i64_t) start_val = builder.CreateSExt(start_val, i64_t, "sext");
    builder.CreateStore(start_val, var_alloca);
    locals.back()[stmt.var_name] = VarSlot{var_alloca, i64_t};

    llvm::Value* end_val = gen_expr(*stmt.end);
    if(end_val->getType() != i64_t) end_val = builder.CreateSExt(end_val, i64_t, "sext");

    llvm::Value* step_val = stmt.step ? gen_expr(*stmt.step) : builder.getInt64(1);
    if(step_val->getType() != i64_t) step_val = builder.CreateSExt(step_val, i64_t, "sext");

    auto* cond_bb = llvm::BasicBlock::Create(context, "forcond", func);
    auto* body_bb = llvm::BasicBlock::Create(context, "forbody", func);
    auto* step_bb = llvm::BasicBlock::Create(context, "forstep", func);
    auto* end_bb  = llvm::BasicBlock::Create(context, "forend", func);

    builder.CreateBr(cond_bb);

    builder.SetInsertPoint(cond_bb);
    llvm::Value* cur_val = builder.CreateLoad(i64_t, var_alloca, stmt.var_name);
    llvm::Value* cond = builder.CreateICmpSLT(cur_val, end_val, "forcmp");
    builder.CreateCondBr(cond, body_bb, end_bb);

    builder.SetInsertPoint(body_bb);
    loop_stack.push_back({step_bb, end_bb});
    gen_block(stmt.body, true);
    loop_stack.pop_back();
    if(!builder.GetInsertBlock()->hasTerminator()) {
        builder.CreateBr(step_bb);
    }

    builder.SetInsertPoint(step_bb);
    llvm::Value* next_val = builder.CreateAdd(builder.CreateLoad(i64_t, var_alloca), step_val, "nextvar");
    builder.CreateStore(next_val, var_alloca);
    builder.CreateBr(cond_bb);

    exit_scope();
    builder.SetInsertPoint(end_bb);
}

void Codegen::gen_loop(const ast::LoopStmt& stmt) {
    llvm::Function* func = builder.GetInsertBlock()->getParent();

    auto* body_bb = llvm::BasicBlock::Create(context, "loopbody", func);
    auto* end_bb  = llvm::BasicBlock::Create(context, "loopend", func);

    builder.CreateBr(body_bb);

    builder.SetInsertPoint(body_bb);
    loop_stack.push_back({body_bb, end_bb});
    gen_block(stmt.body, true);
    loop_stack.pop_back();
    if(!builder.GetInsertBlock()->hasTerminator()) {
        builder.CreateBr(body_bb);
    }

    builder.SetInsertPoint(end_bb);
}

// --- Expressions ---
llvm::Value* Codegen::gen_expr(const ast::Expr& expr) {
    if(auto* lit  = dynamic_cast<const ast::LiteralExpr*>(&expr))      return gen_literal(*lit);
    if(auto* var  = dynamic_cast<const ast::VarExpr*>(&expr))          return gen_var(*var);
    if(auto* un   = dynamic_cast<const ast::UnaryExpr*>(&expr))        return gen_unary(*un);
    if(auto* bin  = dynamic_cast<const ast::BinaryExpr*>(&expr))       return gen_binary(*bin);
    if(auto* call = dynamic_cast<const ast::CallExpr*>(&expr))         return gen_call(*call);
    if(auto* arr  = dynamic_cast<const ast::ArrayLiteralExpr*>(&expr)) return gen_array_literal(*arr);
    if(auto* idx  = dynamic_cast<const ast::IndexExpr*>(&expr))        return gen_index(*idx);
    if(auto* st   = dynamic_cast<const ast::StructInitExpr*>(&expr))   return gen_struct_init(*st);
    if(auto* mem  = dynamic_cast<const ast::MemberExpr*>(&expr))       return gen_member(*mem);

    diagnostics.report(Stage::Codegen, expr.loc, "unhandled expression kind", Severity::Error);
    return nullptr;
}

llvm::Value* Codegen::gen_expr_or_fallback(const ast::Expr& expr, llvm::Type* fallback_t) {
    if(llvm::Value* v = gen_expr(expr)) return v;
    diagnostics.report(Stage::Codegen, expr.loc,
        "internal: expression produced no value", Severity::Error);
    return fallback_t ? llvm::Constant::getNullValue(fallback_t)
                      : llvm::UndefValue::get(builder.getInt64Ty());
}

llvm::Value* Codegen::gen_literal(const ast::LiteralExpr& expr) {
    if(auto* b = std::get_if<bool>(&expr.value)) {
        return builder.getInt1(*b);
    }
    if(auto* c = std::get_if<char>(&expr.value)) {
        return builder.getInt8(static_cast<uint8_t>(*c));
    }
    if(auto* s = std::get_if<std::string>(&expr.value)) {
        return builder.CreateGlobalString(*s, "str");
    }
    if(auto* i = std::get_if<int64_t>(&expr.value)) {
        bool is_i32 = expr.type && expr.type->kind == ast::TypeKind::Int32;
        return is_i32 ? builder.getInt32(static_cast<int32_t>(*i)) : builder.getInt64(*i);
    }
    if(auto* f = std::get_if<double>(&expr.value)) {
        bool is_f32 = expr.type && expr.type->kind == ast::TypeKind::Float32;
        return is_f32 ? llvm::ConstantFP::get(builder.getFloatTy(), static_cast<float>(*f))
                      : llvm::ConstantFP::get(builder.getDoubleTy(), *f);
    }
    return nullptr;
}

llvm::Value* Codegen::gen_var(const ast::VarExpr& expr) {
    if(auto* slot = lookup_local(expr.name)) {
        if(slot->is_ref) {
            llvm::Value* ref_ptr = builder.CreateLoad(slot->type, slot->alloca, expr.name + "_ptr");
            return builder.CreateLoad(slot->pointee_type, ref_ptr, expr.name);
        }
        return builder.CreateLoad(slot->type, slot->alloca, expr.name);
    }
    if(auto it = globals.find(expr.name); it != globals.end()) {
        return builder.CreateLoad(it->second->getValueType(), it->second, expr.name);
    }
    diagnostics.report(
        Stage::Codegen,
        expr.loc,
        "gen_var: unknown variable '" + expr.name + "'",
        Severity::Error
    );
    return nullptr;
}

llvm::Value* Codegen::gen_unary(const ast::UnaryExpr& expr) {
    if(expr.op == TokenType::Ampersand) {
        return get_lvalue_ptr(*expr.operand);
    }
    llvm::Value* val = gen_expr(*expr.operand);
    if(!val) return nullptr;

    switch (expr.op) {
        case TokenType::Minus:
            return val->getType()->isFloatingPointTy()
                ? builder.CreateFNeg(val, "fnegtmp")
                : builder.CreateNeg(val, "negtmp");
        case TokenType::Bang:
            return builder.CreateNot(val, "nottmp");
        case TokenType::Star:
            return builder.CreateLoad(to_llvm_type(expr.type), val, "deref");
        default:
            return nullptr;
    }
}

llvm::Value* Codegen::gen_binary(const ast::BinaryExpr& expr) {
    llvm::Value* lhs = gen_expr(*expr.left);
    llvm::Value* rhs = gen_expr(*expr.right);
    if(!lhs || !rhs) return nullptr;
    if(!lhs->getType()->isIntegerTy() && !lhs->getType()->isFloatingPointTy()) {
        diagnostics.report(
            Stage::Codegen,
            expr.loc,
            "binary operator on unsupported operand type",
            Severity::Error
        );
        return nullptr;
    }

    bool is_float = lhs->getType()->isFloatingPointTy();
    switch (expr.op) {
         case TokenType::AmpersandAmpersand:    return builder.CreateAnd(lhs, rhs, "andtmp");
        case TokenType::PipePipe:               return builder.CreateOr(lhs, rhs, "ortmp");
        case TokenType::Plus:                   return is_float ? builder.CreateFAdd(lhs, rhs, "fadd") : builder.CreateAdd(lhs, rhs, "add");
        case TokenType::Minus:                  return is_float ? builder.CreateFSub(lhs, rhs, "fsub") : builder.CreateSub(lhs, rhs, "sub");
        case TokenType::Star:                   return is_float ? builder.CreateFMul(lhs, rhs, "fmul") : builder.CreateMul(lhs, rhs, "mul");
        case TokenType::Slash:                  return is_float ? builder.CreateFDiv(lhs, rhs, "fdiv") : builder.CreateSDiv(lhs, rhs, "sdiv");
        case TokenType::Percent:                return builder.CreateSRem(lhs, rhs, "srem");
        case TokenType::Less:                   return is_float ? builder.CreateFCmpOLT(lhs, rhs, "fcmp") : builder.CreateICmpSLT(lhs, rhs, "icmp");
        case TokenType::LessEqual:              return is_float ? builder.CreateFCmpOLE(lhs, rhs, "fcmp") : builder.CreateICmpSLE(lhs, rhs, "icmp");
        case TokenType::Greater:                return is_float ? builder.CreateFCmpOGT(lhs, rhs, "fcmp") : builder.CreateICmpSGT(lhs, rhs, "icmp");
        case TokenType::GreaterEqual:           return is_float ? builder.CreateFCmpOGE(lhs, rhs, "fcmp") : builder.CreateICmpSGE(lhs, rhs, "icmp");
        case TokenType::EqualEqual:             return is_float ? builder.CreateFCmpOEQ(lhs, rhs, "fcmp") : builder.CreateICmpEQ(lhs, rhs, "icmp");
        case TokenType::BangEqual:              return is_float ? builder.CreateFCmpONE(lhs, rhs, "fcmp") : builder.CreateICmpNE(lhs, rhs, "icmp");
        default: return nullptr;
    }
}

llvm::Value* Codegen::gen_call(const ast::CallExpr& expr) {
    auto* callee_var = dynamic_cast<const ast::VarExpr*>(expr.callee.get());
    if(!callee_var) return nullptr;

    llvm::Function* callee = module->getFunction(callee_var->name);
    if(!callee) return nullptr;

    std::vector<llvm::Value*> args;
    args.reserve(expr.args.size());
    const auto& ref_flags = func_ref_params[callee_var->name];

    for(std::size_t i = 0; i < expr.args.size(); ++i) {
        llvm::Value* a = (i < ref_flags.size() && ref_flags[i])
            ? get_lvalue_ptr(*expr.args[i])
            : gen_expr(*expr.args[i]);

        if(!a) {
            diagnostics.report(Stage::Codegen, expr.loc,
                "internal: call argument produced no value", Severity::Error);
            return nullptr;
        }
        args.push_back(a);
    }

    return callee->getReturnType()->isVoidTy()
        ? builder.CreateCall(callee, args)
        : builder.CreateCall(callee, args, "calltmp");
}

llvm::Value* Codegen::gen_array_literal(const ast::ArrayLiteralExpr& expr) {
    llvm::Function* func = builder.GetInsertBlock()->getParent();
    llvm::Type* arr_ty = to_llvm_type(expr.type);
    llvm::AllocaInst* tmp_alloca = create_entry_alloca(func, "arrtmp", arr_ty);

    for(std::size_t i = 0; i < expr.elements.size(); ++i) {
        llvm::Value* elem_val = gen_expr(*expr.elements[i]);
        if(!elem_val) {
            diagnostics.report(Stage::Codegen, expr.elements[i]->loc,
                "internal: array element produced no value", Severity::Error);
            return nullptr;
        }
        llvm::Value* elem_ptr = builder.CreateGEP(
            arr_ty, tmp_alloca, {builder.getInt64(0), builder.getInt64(i)}, "arrinit"
        );
        builder.CreateStore(elem_val, elem_ptr);
    }
    return builder.CreateLoad(arr_ty, tmp_alloca, "arrval");
}

llvm::Value* Codegen::gen_index(const ast::IndexExpr& expr) {
    llvm::Value* ptr = get_lvalue_ptr(expr);
    if(!ptr) {
        diagnostics.report(Stage::Codegen, expr.loc,
            "internal: invalid array index target", Severity::Error);
        return nullptr;
    }
    return builder.CreateLoad(to_llvm_type(expr.type), ptr, "idxval");
}

llvm::Value* Codegen::gen_struct_init(const ast::StructInitExpr& expr) {
    llvm::Function* func = builder.GetInsertBlock()->getParent();
    llvm::Type* struct_ty = to_llvm_type(expr.type);
    llvm::AllocaInst* tmp_alloca = create_entry_alloca(func, "structtmp", struct_ty);

    const auto& field_map = struct_field_indices[expr.struct_name];
    for(const auto& f : expr.fields) {
        unsigned field_idx = field_map.at(f.name);
        llvm::Value* val = gen_expr(*f.value);
        if(!val) {
            diagnostics.report(Stage::Codegen, f.loc,
                "internal: struct field initializer produced no value", Severity::Error);
            return nullptr;
        }
        llvm::Value* field_ptr = builder.CreateStructGEP(struct_ty, tmp_alloca, field_idx, f.name + "_init");
        builder.CreateStore(val, field_ptr);
    }
    return builder.CreateLoad(struct_ty, tmp_alloca, "structval");
}

llvm::Value* Codegen::gen_member(const ast::MemberExpr& expr) {
    llvm::Value* ptr = get_lvalue_ptr(expr);
    if(!ptr) {
        diagnostics.report(Stage::Codegen, expr.loc,
            "internal: invalid struct member target", Severity::Error);
        return nullptr;
    }
    return builder.CreateLoad(to_llvm_type(expr.type), ptr, expr.member);
}

// --- Codegen ---
void Codegen::generate(const ast::Program& program) {
    for(const auto& s : program.structs) {
        struct_types[s.name] = llvm::StructType::create(context, s.name);
        unsigned idx = 0;

        for(const auto& f : s.fields) {
                struct_field_indices[s.name][f.name] = idx++;
            }
        }
        for(const auto& s : program.structs) {
            std::vector<llvm::Type*> field_tys;
            field_tys.reserve(s.fields.size());
            for(const auto& f : s.fields) {
                field_tys.push_back(to_llvm_type(f.type));
            }
            struct_types[s.name]->setBody(field_tys, false);
        }
        for(const auto& func : program.functions) {
            declare_func(func);
        }
        for(const auto& global : program.globals) {
            gen_global(global);
        }
        for(const auto& func : program.functions) {
            gen_func(func);
        }
    }
    void Codegen::print_ir() const {
        module->print(llvm::outs(), nullptr);
    }
    bool Codegen::write_ir_to_file(const std::string& filename) const {
        std::error_code ec;
        llvm::raw_fd_ostream out(filename, ec);
        if(ec) return false;
        module->print(out, nullptr);
        return true;
    }
}