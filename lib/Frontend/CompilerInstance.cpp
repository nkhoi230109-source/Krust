#include "krust/Frontend/CompilerInstance.h"
#include "krust/AST/ASTPrinter.h"
#include "krust/Lex/Lexer.h"
#include "krust/Parse/Parser.h"

#include <fstream>
#include <iostream>

namespace krust
{

CompilerInstance::CompilerInstance(TargetInfo target, std::ostream &diagOut, bool colorDiags)
    : target_(std::move(target)), diags_(sm_, std::make_unique<TextDiagnosticPrinter>(diagOut, colorDiags)),
      astCtx_(target_)
{}

bool CompilerInstance::runSingleFile(const std::string &inputPath, EmitKind emit, OptLevel opt,
                                     const std::string &outputPath, std::vector<std::string> &outLinkLibs,
                                     std::vector<std::string> *outImportedFiles,
                                     const std::vector<std::string> &importPaths)
{
    std::string err;
    auto fidOpt = sm_.loadFile(inputPath, &err);
    if (!fidOpt)
    {
        diags_.error(DiagID::FileNotFound, SourceRange{}, err);
        return false;
    }

    Lexer lexer(*fidOpt, sm_, diags_);
    auto tokens = lexer.lexAll();
    if (emit == EmitKind::Tokens)
    {
        std::ofstream ofs;
        std::ostream *out = &std::cout;
        if (!outputPath.empty())
        {
            ofs.open(outputPath);
            out = &ofs;
        }
        for (const auto &tok : tokens)
        {
            auto lc = sm_.getLineCol(tok.range.begin);
            *out << lc.line << ":" << lc.col << "\t" << tokenKindName(tok.kind) << "\t'" << tok.spelling << "'\n";
        }
        return !diags_.hasErrors();
    }
    if (diags_.hasErrors())
        return false;

    Parser parser(std::move(tokens), *fidOpt, astCtx_, diags_);
    TranslationUnit *tu = parser.parseTranslationUnit();
    if (emit == EmitKind::AST)
    {
        std::ofstream ofs;
        std::ostream *out = &std::cout;
        if (!outputPath.empty())
        {
            ofs.open(outputPath);
            out = &ofs;
        }
        ASTPrinter printer(*out, /*showTypes=*/false);
        printer.print(*tu);
        return !diags_.hasErrors();
    }
    if (diags_.hasErrors())
        return false;

    Sema sema(astCtx_, sm_, diags_);
    sema.setImportPaths(importPaths);
    if (!sema.analyze(tu))
    {
        return false;
    }
    for (const auto &lib : tu->linkLibs)
    {
        outLinkLibs.push_back(lib);
    }
    if (outImportedFiles)
    {
        for (const auto &imp : tu->importedFiles)
        {
            outImportedFiles->push_back(imp);
        }
    }

    if (emit == EmitKind::Sema)
    {
        std::ofstream ofs;
        std::ostream *out = &std::cout;
        if (!outputPath.empty())
        {
            ofs.open(outputPath);
            out = &ofs;
        }
        ASTPrinter printer(*out, /*showTypes=*/true);
        printer.print(*tu);
        return true;
    }

    CodeGen cg(target_, sema.layout(), diags_);
    if (!cg.generate(*tu, inputPath, opt))
    {
        return false;
    }

    if (emit == EmitKind::LLVMIR)
    {
        if (!outputPath.empty())
        {
            return cg.emitIRFile(outputPath);
        }
        std::cout << cg.dumpIR();
        return true;
    }
    if (emit == EmitKind::Asm)
    {
        return cg.emitAssemblyFile(outputPath);
    }
    return cg.emitObjectFile(outputPath);
}

} // namespace krust
