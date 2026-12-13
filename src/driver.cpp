#include "driver.hpp"

#include <fstream>
#include <optional>
#include <sstream>
#include <system_error>

#include <llvm/IR/LegacyPassManager.h>
#include <llvm/Linker/Linker.h>
#include <llvm/MC/TargetRegistry.h>
#include <llvm/Passes/PassBuilder.h>
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/Program.h>
#include <llvm/Support/TargetSelect.h>
#include <llvm/Support/raw_ostream.h>
#include <llvm/Target/TargetMachine.h>
#include <llvm/Target/TargetOptions.h>
#include <llvm/TargetParser/Host.h>

#include "codegen.hpp"
#include "lexer.hpp"
#include "parser.hpp"
#include "semantic/type_checker.hpp"

namespace fs = std::filesystem;

namespace lang {
namespace {
    std::string read_source(const fs::path& path) {
        std::ifstream file(path, std::ios::in | std::ios::binary);
        if (!file.is_open()) return {};
        std::ostringstream ss;
        ss << file.rdbuf();
        return ss.str();
    }
}

std::unique_ptr<llvm::Module> Driver::compile_file(const fs::path& path) {
    std::string code = read_source(path);
    if (code.empty()) {
        diagnostics.report(Stage::Lexer, {0, 0}, "Could not open or read file: " + path.string(), Severity::Error);
        return nullptr;
    }

    Lexer lexer(code, diagnostics);
    auto tokens = lexer.tokenize();

    Parser parser(tokens, diagnostics);
    auto parsed = parser.parse();
    if (diagnostics.has_errors()) return nullptr;

    TypeChecker checker(diagnostics);
    checker.check(parsed);
    if (diagnostics.has_errors()) return nullptr;

    Codegen codegen(context, diagnostics, path.stem().string());
    codegen.generate(parsed);
    if (diagnostics.has_errors()) return nullptr;

    return codegen.take_module();
}

bool Driver::emit_object_file(llvm::Module& module, const fs::path& obj_path, bool optimize) {
    llvm::InitializeNativeTarget();
    llvm::InitializeNativeTargetAsmPrinter();
    llvm::InitializeNativeTargetAsmParser();

    std::string triple_str = llvm::sys::getDefaultTargetTriple();
    llvm::Triple triple(triple_str);
    module.setTargetTriple(triple);

    std::string error;
    const llvm::Target* target = llvm::TargetRegistry::lookupTarget(triple, error);
    if (!target) {
        diagnostics.report(Stage::Codegen, {0, 0}, "Target lookup failed: " + error, Severity::Error);
        return false;
    }

    llvm::TargetOptions opt;
    auto target_machine = std::unique_ptr<llvm::TargetMachine>(
        target->createTargetMachine(triple, "generic", "", opt, llvm::Reloc::PIC_)
    );
    module.setDataLayout(target_machine->createDataLayout());

    if (optimize) {
        llvm::LoopAnalysisManager lam;
        llvm::FunctionAnalysisManager fam;
        llvm::CGSCCAnalysisManager cgam;
        llvm::ModuleAnalysisManager mam;

        llvm::PassBuilder pb(target_machine.get());
        pb.registerModuleAnalyses(mam);
        pb.registerCGSCCAnalyses(cgam);
        pb.registerFunctionAnalyses(fam);
        pb.registerLoopAnalyses(lam);
        pb.crossRegisterProxies(lam, fam, cgam, mam);

        auto mpm = pb.buildPerModuleDefaultPipeline(llvm::OptimizationLevel::O2);
        mpm.run(module, mam);
    }

    std::error_code ec;
    llvm::raw_fd_ostream dest(obj_path.string(), ec, llvm::sys::fs::OF_None);
    if (ec) {
        diagnostics.report(Stage::Codegen, {0, 0}, "Could not open temporary object file: " + ec.message(), Severity::Error);
        return false;
    }

    llvm::legacy::PassManager pass;
    if (target_machine->addPassesToEmitFile(pass, dest, nullptr, llvm::CodeGenFileType::ObjectFile)) {
        diagnostics.report(Stage::Codegen, {0, 0}, "TargetMachine cannot emit object file", Severity::Error);
        return false;
    }

    pass.run(module);
    dest.flush();
    return true;
}

bool Driver::link_executable(const fs::path& obj_path, const fs::path& exe_path) {
    auto linker = llvm::sys::findProgramByName("clang");
    if (!linker) linker = llvm::sys::findProgramByName("g++");
    if (!linker) linker = llvm::sys::findProgramByName("gcc");

    if (!linker) {
        diagnostics.report(Stage::Linker, {0, 0},
            "No system linker (clang, g++, or gcc) found in PATH", Severity::Error);
        return false;
    }

    std::string obj_str = obj_path.string();
    std::string exe_str = exe_path.string();
    std::vector<llvm::StringRef> args = {*linker, obj_str, "-o", exe_str};

    std::string err_msg;
    int rc = llvm::sys::ExecuteAndWait(*linker, args, std::nullopt, {}, 0, 0, &err_msg);
    if (rc != 0) {
        diagnostics.report(Stage::Linker, {0, 0},
            "Linking failed" + (err_msg.empty() ? "" : ": " + err_msg), Severity::Error);
        return false;
    }
    return true;
}

bool Driver::build(const BuildOptions& options) {
    if (options.input_files.empty()) return false;

    auto combined = std::make_unique<llvm::Module>("program", context);
    llvm::Linker linker(*combined);

    for (const auto& file : options.input_files) {
        auto mod = compile_file(file);
        if (!mod) return false;
        if (linker.linkInModule(std::move(mod))) {
            diagnostics.report(Stage::Linker, {0, 0}, "Failed to link module: " + file.string(), Severity::Error);
            return false;
        }
    }

    if (options.emit_llvm || options.output_path.extension() == ".ll") {
        std::error_code ec;
        llvm::raw_fd_ostream out(options.output_path.string(), ec, llvm::sys::fs::OF_None);
        if (ec) return false;
        combined->print(out, nullptr);
        return true;
    }

    fs::path temp_obj = fs::temp_directory_path() / (options.output_path.stem().string() + "_tmp.o");
    bool ok = emit_object_file(*combined, temp_obj, options.optimize) &&
              link_executable(temp_obj, options.output_path);

    std::error_code ec;
    fs::remove(temp_obj, ec);
    return ok;
}

}