#pragma once

#include "krust/AST/ASTContext.h"
#include "krust/Basic/Diagnostic.h"
#include "krust/Basic/SourceManager.h"
#include "krust/Basic/TargetInfo.h"
#include "krust/CodeGen/CodeGen.h"
#include "krust/Sema/Sema.h"

#include <memory>
#include <string>
#include <vector>

namespace krust {

// Mirrors clang::CompilerInstance — encapsulates the full single-TU compilation lifecycle.
class CompilerInstance {
public:
    explicit CompilerInstance(TargetInfo target, std::ostream &diagOut, bool colorDiags = false);

    SourceManager &sourceManager() { return sm_; }
    DiagnosticsEngine &diagnostics() { return diags_; }
    ASTContext &astContext() { return astCtx_; }
    const TargetInfo &targetInfo() const { return target_; }

    bool runSingleFile(const std::string &inputPath, EmitKind emit, OptLevel opt,
                       const std::string &outputPath, std::vector<std::string> &outLinkLibs,
                       std::vector<std::string> *outImportedFiles = nullptr,
                       const std::vector<std::string> &importPaths = {});

private:
    TargetInfo target_;
    SourceManager sm_;
    DiagnosticsEngine diags_;
    ASTContext astCtx_;
};

} // namespace krust
