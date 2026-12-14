#include <filesystem>
#include <iostream>
#include <string_view>

#include "diagnostics.hpp"
#include "driver.hpp"

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "Usage: thornec <file...> [-o <output>] [--emit-llvm] [-O0] [-q|--quiet] [--all-errors]\n";
        return 1;
    }

    lang::BuildOptions options;
    bool all_errors = false;

    for (int i = 1; i < argc; ++i) {
        std::string_view arg = argv[i];
        if (arg == "-o") {
            if (i + 1 >= argc || std::string_view(argv[i + 1]).starts_with('-')) {
                std::cerr << "Error: expected output filename after '-o'\n";
                return 1;
            }
            options.output_path = argv[++i];
        } else if (arg == "--emit-llvm") {
            options.emit_llvm = true;
        } else if (arg == "-O0") {
            options.optimize = false;
        } else if (arg == "-q" || arg == "--quiet") {
            options.verbose = false;
        } else if (arg == "--all-errors") {
            all_errors = true;
        } else {
            std::filesystem::path p(arg);
            if (p.extension() == ".exe" || p.extension() == ".o" || p.extension() == ".obj") {
                std::cerr << "Error: '" << arg << "' is a binary file, not a source file (did you forget '-o'?)\n";
                return 1;
            }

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
    if (all_errors) {
        diagnostics.set_max_errors(0);
    }

    lang::Driver driver(diagnostics);

    bool ok = driver.build(options);
    if (diagnostics.has_diagnostics()) {
        diagnostics.print_all();
    }
    return ok ? 0 : 1;
}
