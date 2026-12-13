#include <iostream>
#include <string_view>

#include "diagnostics.hpp"
#include "driver.hpp"

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "Usage: compilator <file...> [-o <output>] [--emit-llvm] [-O0]\n";
        return 1;
    }

    lang::BuildOptions options;
    for (int i = 1; i < argc; ++i) {
        std::string_view arg = argv[i];
        if (arg == "-o" && i + 1 < argc) {
            options.output_path = argv[++i];
        } else if (arg == "--emit-llvm") {
            options.emit_llvm = true;
        } else if (arg == "-O0") {
            options.optimize = false;
        } else {
            options.input_files.emplace_back(arg);
        }
    }

    if (options.input_files.empty()) return 1;
    if (options.output_path.empty()) {
        #ifdef _WIN32
        options.output_path = options.emit_llvm ? "out.ll" : "a.exe";
        #else
        options.output_path = options.emit_llvm ? "out.ll" : "a.out";
        #endif
    }

    lang::DiagnosticEngine diagnostics;
    lang::Driver driver(diagnostics);

    bool ok = driver.build(options);
    if (diagnostics.has_diagnostics()) {
        diagnostics.print_all();
    }
    return ok ? 0 : 1;
}
