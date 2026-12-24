#pragma once

#include "krust/AST/AST.h"
#include "krust/Basic/Diagnostic.h"
#include "krust/Basic/TargetInfo.h"
#include "krust/Sema/Layout.h"

#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Module.h>
#include <llvm/Target/TargetMachine.h>

#include <memory>
#include <string>

namespace krust {

enum class OptLevel {
    O0,
    O1,
    O2,
    O3,
    Os,
    Oz,
};

enum class EmitKind {
    Tokens,
    AST,
    Sema,
    LLVMIR,
    Asm,
    Obj,
    Bin,
};

class CodeGen {
public:
    CodeGen(const TargetInfo &target, LayoutCalculator &layout, DiagnosticsEngine &diags);

    bool generate(const TranslationUnit &tu, const std::string &moduleName, OptLevel opt);

    std::string dumpIR() const;
    bool emitIRFile(const std::string &path) const;
    bool emitObjectFile(const std::string &path) const;
    bool emitAssemblyFile(const std::string &path) const;

    llvm::Module *module() const { return module_.get(); }

    static void initializeLLVMTargets();

private:
    bool initTargetMachine(OptLevel opt);
    void runOptimizations(OptLevel opt);
    bool emitCodeGenFile(const std::string &path, bool isAsm) const;

    const TargetInfo &target_;
    LayoutCalculator &layout_;
    DiagnosticsEngine &diags_;

    llvm::LLVMContext llvmCtx_;
    std::unique_ptr<llvm::Module> module_;
    std::unique_ptr<llvm::TargetMachine> targetMachine_;
};

} // namespace krust
