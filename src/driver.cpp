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
#include "semantic/monomorphizer.hpp"

namespace fs = std::filesystem;

using std::error_code;
using std::move;
using std::string;
using std::vector;
using std::unordered_map;
using std::unordered_set;
using std::optional;
using std::string_view;

#ifdef LANG_HAS_LLD
    #include <llvm/ADT/ArrayRef.h>
    #include <llvm/Support/raw_ostream.h>
    #if __has_include(<lld/Common/Driver.h>)
        #include <lld/Common/Driver.h>
    #else
        namespace lld {
            struct CommonLinkerContext { static void destroy(); };
            struct Result { int retCode; bool canRunAgain; };
            namespace mingw {
                bool link(llvm::ArrayRef<const char*> args, llvm::raw_ostream& out, llvm::raw_ostream& err, bool exitEarly, bool disableOutput);
            }
            namespace coff {
                Result link(llvm::ArrayRef<const char*> args, llvm::raw_ostream& out, llvm::raw_ostream& err, bool exitEarly, bool disableOutput);
            }
            namespace elf {
                Result link(llvm::ArrayRef<const char*> args, llvm::raw_ostream& out, llvm::raw_ostream& err, bool exitEarly, bool disableOutput);
            }
            namespace macho {
                Result link(llvm::ArrayRef<const char*> args, llvm::raw_ostream& out, llvm::raw_ostream& err, bool exitEarly, bool disableOutput);
            }
        }
    #endif
#endif

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#elif defined(__APPLE__)
#include <mach-o/dyld.h>
#else
#include <unistd.h>
#endif

namespace {
fs::path get_executable_dir() {
#ifdef _WIN32
    wchar_t buf[MAX_PATH];
    DWORD len = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    if (len > 0 && len < MAX_PATH) {
        return fs::path(buf).parent_path();
    }
#elif defined(__APPLE__)
    char buf[4096];
    uint32_t size = sizeof(buf);
    if (_NSGetExecutablePath(buf, &size) == 0) {
        return fs::weakly_canonical(buf).parent_path();
    }
#else
    char buf[4096];
    ssize_t len = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (len > 0) {
        buf[len] = '\0';
        return fs::path(buf).parent_path();
    }
#endif
    return fs::current_path();
}

} 

namespace lang {
namespace {
    string read_source(const fs::path& path) {
        std::ifstream file(path, std::ios::in | std::ios::binary);
        if(!file.is_open()) return {};
        std::ostringstream ss;
        ss << file.rdbuf();
        return ss.str();
    }
}

fs::path Driver::resolve_load_path(
    const ast::LoadDecl& load,
    const fs::path& from_file,
    const vector<fs::path>& search_paths
) {
    if(!load.is_global) {
        fs::path candidate = from_file.parent_path() / load.target;
        if(!candidate.has_extension() && !fs::exists(candidate)) {
            candidate += ".th";
        }
        return candidate;
    }

    string rel = load.target;
    if(!fs::path(rel).has_extension()) {
        rel += ".th";
    }

    for(const auto& dir : search_paths) {
        fs::path candidate = dir / rel;
        if(fs::exists(candidate)) return candidate;
    }

    fs::path cur = get_executable_dir();
    for(int depth = 0; depth < 4 && !cur.empty(); ++depth) {
        fs::path candidate = cur / "std" / rel;
        if(fs::exists(candidate)) return candidate;
        cur = cur.parent_path();
    }

    fs::path default_std = fs::current_path() / "std" / rel;
    if(fs::exists(default_std)) return default_std;

    return get_executable_dir() / "std" / rel;
}

bool Driver::load_module_recursive(
    const fs::path& file_path,
    SourceLocation load_loc,
    const vector<fs::path>& search_paths,
    unordered_map<string, ModuleUnit>& modules,
    unordered_set<string>& visiting,
    vector<string>& topo_order
) {
    error_code ec;
    fs::path canon = fs::weakly_canonical(file_path, ec);
    if(ec || !fs::exists(canon)) {
        diagnostics.report(Stage::Parser, load_loc,
            "Could not find module: '" + file_path.string() + "'", Severity::Error);
        return false;
    }

    string key = canon.string();
    if(modules.contains(key)) return true;
    if(visiting.contains(key)) {
        diagnostics.report(Stage::Parser, load_loc,
            "Circular module load detected involving '" + canon.filename().string() + "'", Severity::Error);
        return false;
    }

    string code = read_source(canon);
    if(code.empty()) {
        diagnostics.report(Stage::Lexer, load_loc,
            "Could not open or read module: " + canon.string(), Severity::Error);
        return false;
    }

    visiting.insert(key);

    Lexer lexer(code, diagnostics);
    auto tokens = lexer.tokenize();

    Parser parser(tokens, diagnostics);
    ast::Program prog = parser.parse();
    if(diagnostics.has_errors()) return false;

    vector<string> deps;
    deps.reserve(prog.loads.size());
    for(const auto& ld : prog.loads) {
        fs::path dep_path = resolve_load_path(ld, canon, search_paths);
        if(!load_module_recursive(dep_path, ld.loc, search_paths, modules, visiting, topo_order)) {
            return false;
        }
        deps.push_back(fs::weakly_canonical(dep_path).string());
    }

    visiting.erase(key);
    modules.emplace(key, ModuleUnit{canon, move(prog), move(deps)});
    topo_order.push_back(key);
    return true;
}

bool Driver::emit_object_file(llvm::Module& module, const fs::path& obj_path, bool optimize) {
    llvm::InitializeNativeTarget();
    llvm::InitializeNativeTargetAsmPrinter();
    llvm::InitializeNativeTargetAsmParser();

    string triple_str = llvm::sys::getDefaultTargetTriple();

#ifdef _WIN32
    llvm::Triple host_triple(triple_str);
    if(!host_triple.isOSWindows()) {
        triple_str = "x86_64-w64-windows-gnu";
    }
#endif

    llvm::Triple triple(triple_str);
    module.setTargetTriple(triple);

    string error;
    const llvm::Target* target = llvm::TargetRegistry::lookupTarget(triple, error);
    if(!target) {
        diagnostics.report(Stage::Codegen, {0, 0}, "Target lookup failed: " + error, Severity::Error);
        return false;
    }

    llvm::TargetOptions opt;
    auto target_machine = std::unique_ptr<llvm::TargetMachine>(
        target->createTargetMachine(triple, "generic", "", opt, llvm::Reloc::PIC_)
    );

    module.setDataLayout(target_machine->createDataLayout());

    if(optimize) {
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

    error_code ec;
    llvm::raw_fd_ostream dest(obj_path.string(), ec, llvm::sys::fs::OF_None);
    if(ec) {
        diagnostics.report(Stage::Codegen, {0, 0}, "Could not open temporary object file: " + ec.message(), Severity::Error);
        return false;
    }

    llvm::legacy::PassManager pass;
    if(target_machine->addPassesToEmitFile(pass, dest, nullptr, llvm::CodeGenFileType::ObjectFile)) {
        diagnostics.report(Stage::Codegen, {0, 0}, "TargetMachine cannot emit object file", Severity::Error);
        return false;
    }

    pass.run(module);
    dest.flush();
    return true;
}

bool Driver::link_executable(const fs::path& obj_path, const BuildOptions& options, string& used_linker) {
#ifdef LANG_HAS_LLD
    {
        string lld_out, lld_err;
        llvm::raw_string_ostream out_os(lld_out), err_os(lld_err);

#if defined(_WIN32) && defined(__MINGW32__)
        fs::path mingw_lib;
        fs::path mingw_gcc_lib;
        fs::path probe_base;
        if(auto cc = llvm::sys::findProgramByName("gcc")) {
            probe_base = fs::path(*cc).parent_path().parent_path();
        } else {
            probe_base = get_executable_dir().parent_path();
        }
        if(fs::exists(probe_base / "x86_64-w64-mingw32" / "lib" / "crt2.o")) {
            mingw_lib = probe_base / "x86_64-w64-mingw32" / "lib";
        } else if(fs::exists(probe_base / "lib" / "crt2.o")) {
            mingw_lib = probe_base / "lib";
        }

        if(!mingw_lib.empty()) {
            fs::path gcc_root = probe_base / "lib" / "gcc" / "x86_64-w64-mingw32";
            if(fs::exists(gcc_root)) {
                for(const auto& entry : fs::directory_iterator(gcc_root)) {
                    if(entry.is_directory() && fs::exists(entry.path() / "crtbegin.o")) {
                        mingw_gcc_lib = entry.path();
                        break;
                    }
                }
            }

            vector<string> owned_lld = {
                "ld.lld",
                "--threads=1",
                "-m", "i386pep",
                "-Bdynamic",
                "-o", options.output_path.string(),
                (mingw_lib / "crt2.o").string()
            };
            if(!mingw_gcc_lib.empty()) {
                owned_lld.push_back((mingw_gcc_lib / "crtbegin.o").string());
            }
            owned_lld.push_back("-L" + mingw_lib.string());
            if(!mingw_gcc_lib.empty()) {
                owned_lld.push_back("-L" + mingw_gcc_lib.string());
            }
            for(const auto& dir : options.lib_paths) {
                owned_lld.push_back("-L" + dir);
            }

            owned_lld.push_back(obj_path.string());

            for(const auto& lib : options.libs) {
                owned_lld.push_back("-l" + lib);
            }

            owned_lld.push_back("-lmingw32");
            if(!mingw_gcc_lib.empty()) {
                owned_lld.push_back("-lgcc");
                owned_lld.push_back("-lgcc_eh");
            }
            owned_lld.push_back("-lmoldname");
            owned_lld.push_back("-lmingwex");
            owned_lld.push_back("-lmsvcrt");
            owned_lld.push_back("-ladvapi32");
            owned_lld.push_back("-lshell32");
            owned_lld.push_back("-luser32");
            owned_lld.push_back("-lkernel32");
            if(!mingw_gcc_lib.empty()) {
                owned_lld.push_back((mingw_gcc_lib / "crtend.o").string());
            }

            vector<const char*> lld_args;
            lld_args.reserve(owned_lld.size());
            for(const auto& a : owned_lld) lld_args.push_back(a.c_str());

            bool linked = lld::mingw::link(lld_args, out_os, err_os, false, false);
            lld::CommonLinkerContext::destroy();
            if(linked) {
                used_linker = "LLD (MinGW)";
                return true;
            }
        }
#elif defined(_WIN32)
        string out_arg = "/out:" + options.output_path.string();
        vector<string> owned_lld = {
            "lld-link",
            "/threads:1",
            obj_path.string(),
            out_arg,
            "/defaultlib:libcmt",
            "/defaultlib:oldnames"
        };
        for(const auto& dir : options.lib_paths) owned_lld.push_back("/libpath:" + dir);
        for(const auto& lib : options.libs) owned_lld.push_back(lib.ends_with(".lib") ? lib : (lib + ".lib"));

        vector<const char*> lld_args;
        lld_args.reserve(owned_lld.size());
        for(const auto& a : owned_lld) lld_args.push_back(a.c_str());

        bool linked = (lld::coff::link(lld_args, out_os, err_os, false, false).retCode == 0);
        lld::CommonLinkerContext::destroy();
        if(linked) {
            used_linker = "LLD (COFF)";
            return true;
        }
#elif defined(__APPLE__)
        vector<string> owned_lld = {
            "ld64.lld",
            "--threads=1",
            obj_path.string(),
            "-o", options.output_path.string(),
            "-lSystem"
        };
        for(const auto& dir : options.lib_paths) owned_lld.push_back("-L" + dir);
        for(const auto& lib : options.libs) owned_lld.push_back("-l" + lib);

        vector<const char*> lld_args;
        lld_args.reserve(owned_lld.size());
        for(const auto& a : owned_lld) lld_args.push_back(a.c_str());

        bool linked = (lld::macho::link(lld_args, out_os, err_os, false, false).retCode == 0);
        lld::CommonLinkerContext::destroy();
        if(linked) {
            used_linker = "LLD (Mach-O)";
            return true;
        }
#else
        vector<string> owned_lld = {
            "ld.lld",
            "--threads=1",
            obj_path.string(),
            "-o", options.output_path.string(),
            "-lc"
        };
        for(const auto& dir : options.lib_paths) owned_lld.push_back("-L" + dir);
        for(const auto& lib : options.libs) owned_lld.push_back("-l" + lib);

        vector<const char*> lld_args;
        lld_args.reserve(owned_lld.size());
        for(const auto& a : owned_lld) lld_args.push_back(a.c_str());

        bool linked = (lld::elf::link(lld_args, out_os, err_os, false, false).retCode == 0);
        lld::CommonLinkerContext::destroy();
        if(linked) {
            used_linker = "LLD (ELF)";
            return true;
        }
#endif
    }
#endif

    auto linker = llvm::sys::findProgramByName("clang");
    if(!linker) linker = llvm::sys::findProgramByName("g++");
    if(!linker) linker = llvm::sys::findProgramByName("gcc");

    if(!linker) {
        diagnostics.report(Stage::Linker, {0, 0},
            "No system linker (lld, clang, g++, or gcc) found", Severity::Error);
        return false;
    }

    vector<string> owned_args = {
        *linker,
        obj_path.string(),
        "-o",
        options.output_path.string()
    };
    for(const auto& dir : options.lib_paths) {
        owned_args.push_back("-L" + dir);
    }
    for(const auto& lib : options.libs) {
        owned_args.push_back("-l" + lib);
    }

    vector<llvm::StringRef> args;
    args.reserve(owned_args.size());
    for(const auto& a : owned_args) {
        args.emplace_back(a);
    }

    string err_msg;
    int rc = llvm::sys::ExecuteAndWait(*linker, args, std::nullopt, {}, 0, 0, &err_msg);
    if(rc != 0) {
        diagnostics.report(Stage::Linker, {0, 0},
            "Linking failed" + (err_msg.empty() ? "" : ": " + err_msg), Severity::Error);
        return false;
    }

    used_linker = fs::path(*linker).filename().string();
    return true;
}

bool Driver::build(const BuildOptions& options) {
    if(options.input_files.empty()) return false;

    auto step_msg = [&](int pct, string_view msg) {
        if(!options.verbose) return;
        std::cout << "[" << pct << "%] " << msg << '\n';
    };

    step_msg(10, "Parsing & resolving modules...");

    unordered_map<string, ModuleUnit> modules;
    unordered_set<string> visiting;
    vector<string> topo_order;

    for(const auto& file : options.input_files) {
        if(!load_module_recursive(file, {0, 0}, options.search_paths, modules, visiting, topo_order)) {
            return false;
        }
    }

    auto combined = std::make_unique<llvm::Module>("program", context);
    llvm::Linker linker(*combined);
    Monomorphizer mono(diagnostics);

    std::size_t n = topo_order.size();
    for(std::size_t idx = 0; idx < n; ++idx) {
        auto& unit = modules.at(topo_order[idx]);
        string mod_name = unit.canonical_path.filename().string();
        int base_pct = 20 + static_cast<int>((idx * 50) / n);

        vector<const ast::Program*> imported_progs;
        imported_progs.reserve(idx);
        for(std::size_t dep_i = 0; dep_i < idx; ++dep_i) {
            imported_progs.push_back(&modules.at(topo_order[dep_i]).ast);
        }

        step_msg(base_pct, "Type checking " + mod_name + "...");
        
        mono.run(unit.ast, imported_progs);
        if (diagnostics.has_errors()) return false;
        
        TypeChecker checker(diagnostics);
        checker.check(unit.ast, imported_progs);
        if(diagnostics.has_errors()) return false;

        step_msg(base_pct + static_cast<int>(25 / n), "Generating IR for " + mod_name + "...");
        Codegen codegen(context, diagnostics, unit.canonical_path.stem().string());
        codegen.generate(unit.ast, imported_progs);
        if(diagnostics.has_errors()) return false;

        if(linker.linkInModule(codegen.take_module())) {
            diagnostics.report(Stage::Linker, {0, 0},
                "Failed to link module: " + unit.canonical_path.string(), Severity::Error);
            return false;
        }
    }

    unordered_set<string> exported_funcs = {"main"};
    for(const auto& [_, unit] : modules) {
        for(const auto& fn : unit.ast.functions) {
            if(fn.is_export_c) {
                exported_funcs.insert(fn.name);
            }
        }
    }

    for(llvm::Function& fn : *combined) {
        if(!fn.isDeclaration() && !exported_funcs.count(fn.getName().str())) {
            fn.setLinkage(llvm::GlobalValue::InternalLinkage);
        }
    }

    if(options.emit_llvm || options.output_path.extension() == ".ll") {
        error_code ec;
        llvm::raw_fd_ostream out(options.output_path.string(), ec, llvm::sys::fs::OF_None);
        if(ec) return false;
        combined->print(out, nullptr);
        step_msg(100, "Wrote LLVM IR -> " + options.output_path.string());
        return true;
    }

    step_msg(80, options.optimize ? "Optimizing (-O2) & emitting object file..." : "Emitting object file (-O0)...");
    fs::path temp_obj = fs::temp_directory_path() / (options.output_path.stem().string() + "_tmp.o");
    if(!emit_object_file(*combined, temp_obj, options.optimize)) {
        error_code ec;
        fs::remove(temp_obj, ec);
        return false;
    }

    step_msg(92, "Linking " + options.output_path.string() + "...");
    string used_linker;
    bool ok = link_executable(temp_obj, options, used_linker);

    error_code ec;
    fs::remove(temp_obj, ec);
    if(ok) {
        step_msg(96, "Linked via " + used_linker);
        step_msg(100, "Done -> " + options.output_path.string());
    }
    return ok;
}
bool Driver::check_buffer(
    const fs::path& file_path,
    const string& source_text,
    const vector<fs::path>& search_paths
) {
    error_code ec;
    fs::path canon = fs::weakly_canonical(file_path, ec);
    if(ec) canon = file_path;

    Lexer lexer(source_text, diagnostics);
    auto tokens = lexer.tokenize();

    Parser parser(tokens, diagnostics);
    ast::Program main_prog = parser.parse();
    if(diagnostics.has_errors()) return false;

    unordered_map<string, ModuleUnit> modules;
    unordered_set<string> visiting;
    vector<string> topo_order;

    string main_key = canon.string();
    visiting.insert(main_key);

    vector<string> deps;
    for(const auto& ld : main_prog.loads) {
        fs::path dep_path = resolve_load_path(ld, canon, search_paths);
        if(!load_module_recursive(dep_path, ld.loc, search_paths, modules, visiting, topo_order)) {
            return false;
        }
        deps.push_back(fs::weakly_canonical(dep_path).string());
    }

    visiting.erase(main_key);
    modules.emplace(main_key, ModuleUnit{canon, move(main_prog), move(deps)});
    topo_order.push_back(main_key);

    Monomorphizer mono(diagnostics);
    for(std::size_t idx = 0; idx < topo_order.size(); ++idx) {
        auto& unit = modules.at(topo_order[idx]);
        vector<const ast::Program*> imported_progs;
        imported_progs.reserve(idx);
        for(std::size_t dep_i = 0; dep_i < idx; ++dep_i) {
            imported_progs.push_back(&modules.at(topo_order[dep_i]).ast);
        }

        mono.run(unit.ast, imported_progs);
        if(diagnostics.has_errors()) return false;

        TypeChecker checker(diagnostics);
        checker.check(unit.ast, imported_progs);
        if(diagnostics.has_errors()) return false;
    }
    return true;
}

vector<Driver::CompletionSymbol> Driver::get_completions(
    const fs::path& file_path,
    const string& source_text,
    int line,
    int character
) {
    vector<CompletionSymbol> results;
    unordered_set<string> seen;
    auto add_item = [&](string label, string detail, int kind, string insert_text = "") {
        if(label.empty() || seen.contains(label)) return;
        seen.insert(label);
        if(insert_text.empty()) insert_text = label;
        results.push_back({move(label), move(detail), move(insert_text), kind});
    };

    vector<string> lines;
    {
        std::istringstream ss(source_text);
        string l;
        while(std::getline(ss, l)) {
            if(!l.empty() && l.back() == '\r') l.pop_back();
            lines.push_back(move(l));
        }
    }

    string prefix_line;
    if(line >= 0 && static_cast<std::size_t>(line) < lines.size()) {
        std::size_t col = std::min(static_cast<std::size_t>(std::max(0, character)), lines[line].size());
        prefix_line = lines[line].substr(0, col);
    }

    std::size_t end = prefix_line.size();
    while(end > 0 && (std::isalnum(static_cast<unsigned char>(prefix_line[end - 1])) || prefix_line[end - 1] == '_')) {
        --end;
    }

    bool after_dot = (end > 0 && prefix_line[end - 1] == '.');
    string ns_prefix;
    if(!after_dot && end >= 2 && prefix_line[end - 1] == ':' && prefix_line[end - 2] == ':') {
        std::size_t ns_end = end - 2;
        std::size_t ns_start = ns_end;
        while(ns_start > 0 && (std::isalnum(static_cast<unsigned char>(prefix_line[ns_start - 1])) ||
                               prefix_line[ns_start - 1] == '_' || prefix_line[ns_start - 1] == ':')) {
            --ns_start;
        }
        ns_prefix = prefix_line.substr(ns_start, ns_end - ns_start);
    }

    string clean_source;
    for(std::size_t i = 0; i < lines.size(); ++i) {
        if(static_cast<int>(i) == line && (after_dot || !ns_prefix.empty())) {
            std::size_t cut = after_dot ? (end - 1) : (end - 2 - ns_prefix.size());
            clean_source += lines[i].substr(0, cut) + "\n";
        } else {
            clean_source += lines[i] + "\n";
        }
    }

    error_code ec;
    fs::path canon = fs::weakly_canonical(file_path, ec);
    if(ec) canon = file_path;

    DiagnosticEngine quiet;
    quiet.set_max_errors(100);

    Lexer lexer(clean_source, quiet);
    auto tokens = lexer.tokenize();
    Parser parser(tokens, quiet);
    ast::Program main_prog = parser.parse();

    unordered_map<string, ModuleUnit> modules;
    unordered_set<string> visiting;
    vector<string> topo_order;
    visiting.insert(canon.string());

    for(const auto& ld : main_prog.loads) {
        fs::path dep_path = resolve_load_path(ld, canon, {});
        load_module_recursive(dep_path, ld.loc, {}, modules, visiting, topo_order);
    }

    auto is_extend_method = [](const string& full_name) -> bool {
        auto sep = full_name.rfind("::");
        if(sep == string::npos) return false;
        string owner = full_name.substr(0, sep);
        if(owner.empty()) return false;
        return std::isupper(static_cast<unsigned char>(owner[0])) ||
               owner.starts_with("[") ||
               owner == "int" || owner == "float" || owner == "bool" || owner == "char" || owner == "str" ||
               owner == "i8" || owner == "i16" || owner == "i32" || owner == "i64" ||
               owner == "u8" || owner == "u16" || owner == "u32" || owner == "u64" ||
               owner == "f32" || owner == "f64";
    };

    // 1. Prioritize local variables & parameters first in general scope
    if(!after_dot && ns_prefix.empty()) {
        for(const auto& fn : main_prog.functions) {
            for(const auto& p : fn.params) add_item(p.name, "param " + p.name, 6);
            for(const auto& stmt : fn.body.stmts) {
                if(auto* vd = dynamic_cast<const ast::VarDecl*>(stmt.get())) {
                    add_item(vd->name, "local " + vd->name, 6);
                }
            }
        }
    }

    auto collect_from_prog = [&](const ast::Program& prog) {
        if(after_dot) {
            for(const auto& st : prog.structs) {
                for(const auto& f : st.fields) {
                    add_item(f.name, st.name + "." + f.name, 5);
                }
            }
            for(const auto& fn : prog.functions) {
                if(is_extend_method(fn.name)) {
                    auto sep = fn.name.rfind("::");
                    add_item(fn.name.substr(sep + 2), fn.name + "(...)", 2);
                }
            }
            return;
        }

        if(!ns_prefix.empty()) {
            string pfx = ns_prefix + "::";
            for(const auto& fn : prog.functions) {
                if(fn.name.starts_with(pfx)) {
                    string rem = fn.name.substr(pfx.size());
                    if(rem.find("::") == string::npos) add_item(rem, "func " + fn.name, 3);
                }
            }
            for(const auto& st : prog.structs) {
                if(st.name.starts_with(pfx)) {
                    string rem = st.name.substr(pfx.size());
                    if(rem.find("::") == string::npos) add_item(rem, "struct " + st.name, 22);
                }
            }
            for(const auto& en : prog.enums) {
                if(en.name == ns_prefix) {
                    for(const auto& v : en.variants) {
                        add_item(v.name, en.name + "::" + v.name, 20);
                    }
                } else if(en.name.starts_with(pfx)) {
                    string rem = en.name.substr(pfx.size());
                    if(rem.find("::") == string::npos) add_item(rem, "enum " + en.name, 13);
                }
            }
            for(const auto& g : prog.globals) {
                if(g.name.starts_with(pfx)) {
                    string rem = g.name.substr(pfx.size());
                    if(rem.find("::") == string::npos) add_item(rem, g.name, 6);
                }
            }
            return;
        }

        // General scope (also expose symbols brought in by `use`)
        auto try_add_used = [&](const string& full_name, const string& detail, int kind) {
            add_item(full_name, detail, kind);
            for(const auto& u : main_prog.uses) {
                if(u.path == full_name) {
                    auto sep = full_name.rfind("::");
                    if(sep != string::npos) add_item(full_name.substr(sep + 2), detail, kind);
                } else if(full_name.starts_with(u.path + "::")) {
                    string rem = full_name.substr(u.path.size() + 2);
                    if(rem.find("::") == string::npos) add_item(rem, detail, kind);
                }
            }
        };

        for(const auto& fn : prog.functions) {
            if(fn.is_extern || is_extend_method(fn.name)) continue;
            try_add_used(fn.name, "func " + fn.name, 3);
        }
        for(const auto& st : prog.structs) try_add_used(st.name, "struct " + st.name, 22);
        for(const auto& en : prog.enums)   try_add_used(en.name, "enum " + en.name, 13);
        for(const auto& g : prog.globals)  try_add_used(g.name, "global " + g.name, 6);
    };

    collect_from_prog(main_prog);
    for(const auto& [_, unit] : modules) {
        collect_from_prog(unit.ast);
    }

    return results;
}

}