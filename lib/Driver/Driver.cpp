#include "krust/Driver/Driver.h"
#include "krust/Frontend/CompilerInstance.h"

#include <llvm/Support/Program.h>

#include <algorithm>
#include <filesystem>
#include <iostream>
#include <unistd.h>
#include <unordered_set>

namespace krust
{

namespace
{

bool isKrustSource(const std::string &path)
{
    auto ext = std::filesystem::path(path).extension().string();
    return ext == ".kr" || ext == ".krust";
}

std::string defaultOutputFor(const std::string &input, EmitKind emit)
{
    std::filesystem::path p(input);
    switch (emit)
    {
    case EmitKind::Obj:
        return p.stem().string() + ".o";
    case EmitKind::Asm:
        return p.stem().string() + ".s";
    case EmitKind::LLVMIR:
    case EmitKind::Tokens:
    case EmitKind::AST:
    case EmitKind::Sema:
        return "";
    case EmitKind::Bin:
        return "a.out";
    }
    return "a.out";
}

} // namespace

bool Driver::invokeLinker(const CompilerOptions &opts, const std::vector<std::string> &objectFiles,
                          const std::vector<std::string> &autoLinkLibs)
{
    auto linkerOpt = llvm::sys::findProgramByName("clang");
    if (!linkerOpt)
        linkerOpt = llvm::sys::findProgramByName("cc");
    if (!linkerOpt)
        linkerOpt = llvm::sys::findProgramByName("gcc");
    if (!linkerOpt)
    {
        std::cerr << "error[E0504]: cannot find system linker (clang/cc/gcc)\n";
        return false;
    }

    std::string outPath = opts.outputFile.empty() ? "a.out" : opts.outputFile;
    std::vector<std::string> args;
    args.push_back(*linkerOpt);
    if (!opts.targetTriple.empty())
    {
        args.push_back("--target=" + opts.targetTriple);
    }
    args.push_back("-o");
    args.push_back(outPath);
    for (const auto &obj : objectFiles)
    {
        args.push_back(obj);
    }
    for (const auto &lp : opts.libPaths)
    {
        args.push_back("-L" + lp);
    }
    // Deduplicate linked libraries while preserving order
    std::vector<std::string> libs;
    for (const auto &l : autoLinkLibs)
    {
        if (std::find(libs.begin(), libs.end(), l) == libs.end())
            libs.push_back(l);
    }
    for (const auto &l : opts.linkLibs)
    {
        if (std::find(libs.begin(), libs.end(), l) == libs.end())
            libs.push_back(l);
    }
    for (const auto &l : libs)
    {
        args.push_back("-l" + l);
    }
    for (const auto &ea : opts.extraLinkerArgs)
    {
        args.push_back(ea);
    }

    std::vector<llvm::StringRef> argvRef;
    argvRef.reserve(args.size());
    for (const auto &a : args)
        argvRef.push_back(a);

    std::string errMsg;
    int rc = llvm::sys::ExecuteAndWait(*linkerOpt, argvRef, std::nullopt, {}, 0, 0, &errMsg);
    if (rc != 0)
    {
        std::cerr << "error[E0504]: linker failed (exit " << rc << ")";
        if (!errMsg.empty())
            std::cerr << ": " << errMsg;
        std::cerr << "\n";
        return false;
    }
    return true;
}

int Driver::run(int argc, char **argv)
{
    CompilerOptions opts;
    std::string parseErr;
    if (!parseCommandLine(argc, argv, opts, parseErr))
    {
        std::cerr << "error[E0505]: " << parseErr << "\n";
        return 1;
    }
    if (opts.showHelp)
    {
        printUsage(std::cout);
        return 0;
    }
    if (opts.showVersion)
    {
        std::cout << "krustc 1.0.0 (LLVM backend)\n";
        return 0;
    }
    if (opts.inputFiles.empty())
    {
        std::cerr << "error[E0506]: no input files\n";
        return 1;
    }

    TargetInfo target =
        opts.targetTriple.empty() ? TargetInfo::host() : TargetInfo::fromTripleString(opts.targetTriple);

    std::vector<std::string> tempObjects;
    std::vector<std::string> linkInputs;
    std::vector<std::string> autoLinkLibs;

    auto cleanupTemps = [&]() {
        for (const auto &tmp : tempObjects)
        {
            std::error_code ec;
            std::filesystem::remove(tmp, ec);
        }
    };

    std::vector<std::string> worklist = opts.inputFiles;
    std::unordered_set<std::string> seenKrustCanon;
    std::unordered_set<std::string> importedSources;

    for (size_t i = 0; i < worklist.size(); ++i)
    {
        const std::string &inPath = worklist[i];
        // Anything named by 'import' is Krust source, whatever its extension.
        if (!isKrustSource(inPath) && !importedSources.count(inPath))
        {
            if (opts.emit != EmitKind::Bin)
            {
                std::cerr << "error[E0505]: non-Krust input '" << inPath << "' only supported when linking\n";
                cleanupTemps();
                return 1;
            }
            linkInputs.push_back(inPath);
            continue;
        }

        std::string canon = SourceManager::canonicalizePath(inPath);
        if (!seenKrustCanon.insert(canon).second)
        {
            continue; // already compiled (e.g. passed explicitly and also imported)
        }

        CompilerInstance ci(target, std::cerr, opts.colorDiagnostics);
        ci.diagnostics().setWarningsAsErrors(opts.warningsAsErrors);
        ci.diagnostics().setSuppressWarnings(opts.suppressWarnings);

        std::string outPath = opts.outputFile;
        EmitKind stageEmit = opts.emit;
        if (opts.emit == EmitKind::Bin)
        {
            stageEmit = EmitKind::Obj;
            auto tmpName = std::filesystem::temp_directory_path() /
                           ("krustc_" + std::to_string(::getpid()) + "_" + std::to_string(i) + ".o");
            outPath = tmpName.string();
            tempObjects.push_back(outPath);
            linkInputs.push_back(outPath);
        }
        else if (outPath.empty())
        {
            outPath = defaultOutputFor(inPath, opts.emit);
        }

        std::vector<std::string> importedFiles;
        if (!ci.runSingleFile(inPath, stageEmit, opts.opt, outPath, autoLinkLibs,
                              opts.emit == EmitKind::Bin ? &importedFiles : nullptr, opts.importPaths))
        {
            cleanupTemps();
            return 1;
        }
        // Automatically compile imported Krust files as separate translation units when linking
        if (opts.emit == EmitKind::Bin)
        {
            for (const auto &imp : importedFiles)
            {
                if (!seenKrustCanon.count(imp))
                {
                    importedSources.insert(imp);
                    worklist.push_back(imp);
                }
            }
        }
    }

    if (opts.emit == EmitKind::Bin)
    {
        bool ok = invokeLinker(opts, linkInputs, autoLinkLibs);
        cleanupTemps();
        return ok ? 0 : 1;
    }
    return 0;
}

} // namespace krust
