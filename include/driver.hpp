#ifndef DRIVER_HPP
#define DRIVER_HPP

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Module.h>

#include "diagnostics.hpp"

namespace lang {

struct BuildOptions {
    std::vector<std::filesystem::path> input_files;
    std::filesystem::path output_path;
    bool optimize = true;
    bool emit_llvm = false;
};

class Driver {
private:
    DiagnosticEngine& diagnostics;
    llvm::LLVMContext context;

    std::unique_ptr<llvm::Module> compile_file(const std::filesystem::path& path);
    bool emit_object_file(llvm::Module& module, const std::filesystem::path& obj_path, bool optimize);
    bool link_executable(const std::filesystem::path& obj_path, const std::filesystem::path& exe_path);

public:
    explicit Driver(DiagnosticEngine& diagnostics) : diagnostics(diagnostics) {}

    bool build(const BuildOptions& options);
};

}

#endif
