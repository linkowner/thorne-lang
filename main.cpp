#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string_view>

#include "config.hpp"
#include "diagnostics.hpp"
#include "driver.hpp"
#include "lsp/lsp_server.hpp"

namespace {
    void print_help() {
        std::cout
            << "Thorne Compiler (thc)\n\n"
            << "Usage:\n"
            << "  thc <file...> [options]\n\n"
            << "Options:\n"
            << "  -o <output>     Specify output file path (default: a.exe / a.out)\n"
            << "  -L<dir>         Add library search directory for linker\n"
            << "  -l<lib>         Link against external library (e.g. -lvulkan-1)\n"
            << "  --emit-llvm     Emit textual LLVM IR (.ll) instead of native binary\n"
            << "  -O0             Disable -O2 optimizations\n"
            << "  --verbose       Show stage progress output\n"
            << "  --all-errors    Show all errors instead of stopping at the first\n"
            << "  -v, --version   Show compiler's version\n"
            << "  -h, --help      Show this help message and exit\n";
    }
}

int main(int argc, char** argv) {
    if(argc < 2) {
        std::cerr << "Usage: thc <file...> [-o <output>] [--emit-llvm] [-O0] [--verbose] [--all-errors]\n";
        return 1;
    }

    lang::BuildOptions options;
    bool all_errors = false;

    for (int i = 1; i < argc; ++i) {
        std::string_view arg = argv[i];
        if(arg == "-h" || arg == "--help") {
            print_help();
            return 0;
        } else if (arg == "--lsp") {
            return lang::lsp::run_server();
        } else if (arg == "-v" || arg == "--version") {
            std::cout << lang::config::COMPILER_NAME << " (" << lang::config::LANG_NAME << ") "
                      << lang::config::VERSION << '\n';
            return 0;
        } else if (arg == "-o") {
            if (i + 1 >= argc || std::string_view(argv[i + 1]).starts_with('-')) {
                std::cerr << "Error: expected output filename after '-o'\n";
                return 1;
            }
            options.output_path = argv[++i];
        } else if (arg.starts_with("-L")) {
            if (arg.size() > 2) {
                options.lib_paths.emplace_back(arg.substr(2));
            } else {
                if (i + 1 >= argc || std::string_view(argv[i + 1]).starts_with('-')) {
                    std::cerr << "Error: expected directory path after '-L'\n";
                    return 1;
                }
                options.lib_paths.emplace_back(argv[++i]);
            }
        } else if (arg.starts_with("-l")) {
            if (arg.size() > 2) {
                options.libs.emplace_back(arg.substr(2));
            } else {
                if (i + 1 >= argc || std::string_view(argv[i + 1]).starts_with('-')) {
                    std::cerr << "Error: expected library name after '-l'\n";
                    return 1;
                }
                options.libs.emplace_back(argv[++i]);
            }
        } else if(arg == "--emit-llvm") {
            options.emit_llvm = true;
        } else if(arg == "-O0") {
            options.optimize = false;
        } else if(arg == "--verbose") {
            options.verbose = true;
        } else if(arg == "--all-errors") {
            all_errors = true;
        } else {
            std::filesystem::path p(arg);
            if(p.extension() == ".exe" || p.extension() == ".o" || p.extension() == ".obj") {
                std::cerr << "Error: '" << arg << "' is a binary file, not a source file (did you forget '-o'?)\n";
                return 1;
            }

            options.input_files.emplace_back(arg);
        }
    }

    if(options.input_files.empty()) return 1;
    if(options.output_path.empty()) {
        #ifdef _WIN32
        options.output_path = options.emit_llvm ? "out.ll" : "a.exe";
        #else
        options.output_path = options.emit_llvm ? "out.ll" : "a.out";
        #endif
    }

    lang::DiagnosticEngine diagnostics;
    if(all_errors) {
        diagnostics.set_max_errors(0);
    }

    lang::Driver driver(diagnostics);

    bool ok = driver.build(options);
    if(diagnostics.has_diagnostics()) {
        diagnostics.print_all();
    }

    return ok ? 0 : 1;
}
