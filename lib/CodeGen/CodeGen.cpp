#include "krust/CodeGen/CodeGen.h"
#include "krust/CodeGen/CGModule.h"

#include <llvm/IR/LegacyPassManager.h>
#include <llvm/IR/Verifier.h>
#include <llvm/MC/TargetRegistry.h>
#include <llvm/Passes/PassBuilder.h>
#include <llvm/Support/CodeGen.h>
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/TargetSelect.h>
#include <llvm/Support/raw_ostream.h>
#include <llvm/Target/TargetOptions.h>

#include <optional>
#include <system_error>

namespace krust
{

void CodeGen::initializeLLVMTargets()
{
    static bool initialized = false;
    if (initialized)
        return;
    initialized = true;
    llvm::InitializeAllTargetInfos();
    llvm::InitializeAllTargets();
    llvm::InitializeAllTargetMCs();
    llvm::InitializeAllAsmParsers();
    llvm::InitializeAllAsmPrinters();
}

CodeGen::CodeGen(const TargetInfo &target, LayoutCalculator &layout, DiagnosticsEngine &diags)
    : target_(target), layout_(layout), diags_(diags)
{
    initializeLLVMTargets();
}

bool CodeGen::initTargetMachine(OptLevel opt)
{
    std::string err;
    const llvm::Target *llvmTarget = llvm::TargetRegistry::lookupTarget(target_.triple(), err);
    if (!llvmTarget)
    {
        diags_.error(DiagID::TargetInitFailed, SourceRange{},
                     "failed to lookup LLVM target '" + target_.tripleString() + "': " + err);
        return false;
    }

    llvm::CodeGenOptLevel cgOpt = llvm::CodeGenOptLevel::None;
    switch (opt)
    {
    case OptLevel::O0:
        cgOpt = llvm::CodeGenOptLevel::None;
        break;
    case OptLevel::O1:
        cgOpt = llvm::CodeGenOptLevel::Less;
        break;
    case OptLevel::O2:
    case OptLevel::Os:
    case OptLevel::Oz:
        cgOpt = llvm::CodeGenOptLevel::Default;
        break;
    case OptLevel::O3:
        cgOpt = llvm::CodeGenOptLevel::Aggressive;
        break;
    }

    llvm::TargetOptions topts;
    targetMachine_.reset(llvmTarget->createTargetMachine(target_.triple(), "generic", "", topts, llvm::Reloc::PIC_,
                                                         std::nullopt, cgOpt));
    if (!targetMachine_)
    {
        diags_.error(DiagID::TargetInitFailed, SourceRange{},
                     "failed to create TargetMachine for '" + target_.tripleString() + "'");
        return false;
    }
    return true;
}

void CodeGen::runOptimizations(OptLevel opt)
{
    if (opt == OptLevel::O0 || !module_)
        return;

    llvm::LoopAnalysisManager LAM;
    llvm::FunctionAnalysisManager FAM;
    llvm::CGSCCAnalysisManager CGAM;
    llvm::ModuleAnalysisManager MAM;

    llvm::PassBuilder PB(targetMachine_.get());
    PB.registerModuleAnalyses(MAM);
    PB.registerCGSCCAnalyses(CGAM);
    PB.registerFunctionAnalyses(FAM);
    PB.registerLoopAnalyses(LAM);
    PB.crossRegisterProxies(LAM, FAM, CGAM, MAM);

    llvm::OptimizationLevel lvl = llvm::OptimizationLevel::O2;
    switch (opt)
    {
    case OptLevel::O0:
        lvl = llvm::OptimizationLevel::O0;
        break;
    case OptLevel::O1:
        lvl = llvm::OptimizationLevel::O1;
        break;
    case OptLevel::O2:
        lvl = llvm::OptimizationLevel::O2;
        break;
    case OptLevel::O3:
        lvl = llvm::OptimizationLevel::O3;
        break;
    case OptLevel::Os:
        lvl = llvm::OptimizationLevel::O2;
        for (llvm::Function &fn : *module_)
        {
            if (!fn.isDeclaration())
                fn.addFnAttr(llvm::Attribute::OptimizeForSize);
        }
        break;
    case OptLevel::Oz:
        lvl = llvm::OptimizationLevel::O2;
        for (llvm::Function &fn : *module_)
        {
            if (!fn.isDeclaration())
            {
                fn.addFnAttr(llvm::Attribute::OptimizeForSize);
                fn.addFnAttr(llvm::Attribute::MinSize);
            }
        }
        break;
    }

    llvm::ModulePassManager MPM = PB.buildPerModuleDefaultPipeline(lvl);
    MPM.run(*module_, MAM);
}

bool CodeGen::generate(const TranslationUnit &tu, const std::string &moduleName, OptLevel opt)
{
    if (!initTargetMachine(opt))
        return false;

    module_ = std::make_unique<llvm::Module>(moduleName, llvmCtx_);
    module_->setTargetTriple(target_.triple());
    module_->setDataLayout(targetMachine_->createDataLayout());

    CGModule cgm(llvmCtx_, *module_, target_, layout_, diags_);
    if (!cgm.emitTranslationUnit(tu))
        return false;

    std::string verifyErr;
    llvm::raw_string_ostream verrStream(verifyErr);
    if (llvm::verifyModule(*module_, &verrStream))
    {
        verrStream.flush();
        diags_.error(DiagID::LLVMVerifyFailed, SourceRange{}, "LLVM IR verification failed:\n" + verifyErr);
        return false;
    }

    runOptimizations(opt);
    return true;
}

std::string CodeGen::dumpIR() const
{
    if (!module_)
        return "";
    std::string out;
    llvm::raw_string_ostream os(out);
    module_->print(os, nullptr);
    return out;
}

bool CodeGen::emitIRFile(const std::string &path) const
{
    if (!module_)
        return false;
    std::error_code ec;
    llvm::raw_fd_ostream dest(path, ec, llvm::sys::fs::OF_Text);
    if (ec)
    {
        diags_.error(DiagID::EmitFailed, SourceRange{}, "cannot open output file '" + path + "': " + ec.message());
        return false;
    }
    module_->print(dest, nullptr);
    return true;
}

bool CodeGen::emitCodeGenFile(const std::string &path, bool isAsm) const
{
    if (!module_ || !targetMachine_)
        return false;
    std::error_code ec;
    llvm::raw_fd_ostream dest(path, ec, llvm::sys::fs::OF_None);
    if (ec)
    {
        diags_.error(DiagID::EmitFailed, SourceRange{}, "cannot open output file '" + path + "': " + ec.message());
        return false;
    }

    llvm::legacy::PassManager pass;
    auto fileType = isAsm ? llvm::CodeGenFileType::AssemblyFile : llvm::CodeGenFileType::ObjectFile;
    if (targetMachine_->addPassesToEmitFile(pass, dest, nullptr, fileType))
    {
        diags_.error(DiagID::EmitFailed, SourceRange{},
                     "LLVM TargetMachine cannot emit requested file type for '" + target_.tripleString() + "'");
        return false;
    }
    pass.run(*module_);
    dest.flush();
    return true;
}

bool CodeGen::emitObjectFile(const std::string &path) const
{
    return emitCodeGenFile(path, false);
}

bool CodeGen::emitAssemblyFile(const std::string &path) const
{
    return emitCodeGenFile(path, true);
}

} // namespace krust
