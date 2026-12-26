#include "krust/Driver/Options.h"

#include <unistd.h>

#include <iostream>
#include <string_view>

namespace krust
{

void printUsage(std::ostream &os)
{
    os << "krustc - Krust Language Compiler (LLVM backend)\n"
       << "\n"
       << "Usage: krustc [options] <input files...>\n"
       << "\n"
       << "Options:\n"
       << "  -o <file>            Write output to <file>\n"
       << "  -c                   Compile only (emit native object file .o)\n"
       << "  --emit=<kind>        Output kind: tokens, ast, sema, llvm-ir, asm, obj, bin\n"
       << "  -O0|-O1|-O2|-O3|-Os|-Oz  Optimization level (default: -O0)\n"
       << "  --target=<triple>    Target triple (default: host)\n"
       << "  -I<dir>              Add import search path <dir>\n"
       << "  -l<lib>              Link with library <lib>\n"
       << "  -L<dir>              Add library search path <dir>\n"
       << "  -Wl,<arg>            Pass argument directly to linker\n"
       << "  -Werror              Treat warnings as errors\n"
       << "  -w                   Suppress warnings\n"
       << "  -fcolor-diagnostics  Force colored diagnostics\n"
       << "  -v, --version        Show version information\n"
       << "  -h, --help           Show this help message\n";
}

bool parseCommandLine(int argc, char **argv, CompilerOptions &opts, std::string &errorOut)
{
    opts.colorDiagnostics = (::isatty(::fileno(stderr)) != 0);
    for (int i = 1; i < argc; ++i)
    {
        std::string_view arg(argv[i]);
        if (arg == "-h" || arg == "--help")
        {
            opts.showHelp = true;
            return true;
        }
        if (arg == "-v" || arg == "--version")
        {
            opts.showVersion = true;
            return true;
        }
        if (arg == "-c")
        {
            opts.emit = EmitKind::Obj;
            continue;
        }
        if (arg == "-o")
        {
            if (i + 1 >= argc)
            {
                errorOut = "missing filename after '-o'";
                return false;
            }
            opts.outputFile = argv[++i];
            continue;
        }
        if (arg.starts_with("-o") && arg.size() > 2)
        {
            opts.outputFile = std::string(arg.substr(2));
            continue;
        }
        if (arg.starts_with("--emit="))
        {
            std::string_view v = arg.substr(7);
            if (v == "tokens")
                opts.emit = EmitKind::Tokens;
            else if (v == "ast")
                opts.emit = EmitKind::AST;
            else if (v == "sema")
                opts.emit = EmitKind::Sema;
            else if (v == "llvm-ir" || v == "ir")
                opts.emit = EmitKind::LLVMIR;
            else if (v == "asm" || v == "s")
                opts.emit = EmitKind::Asm;
            else if (v == "obj" || v == "o")
                opts.emit = EmitKind::Obj;
            else if (v == "bin" || v == "exe")
                opts.emit = EmitKind::Bin;
            else
            {
                errorOut = "unknown emit kind '" + std::string(v) + "'";
                return false;
            }
            continue;
        }
        if (arg == "-O0")
        {
            opts.opt = OptLevel::O0;
            continue;
        }
        if (arg == "-O1")
        {
            opts.opt = OptLevel::O1;
            continue;
        }
        if (arg == "-O2")
        {
            opts.opt = OptLevel::O2;
            continue;
        }
        if (arg == "-O3")
        {
            opts.opt = OptLevel::O3;
            continue;
        }
        if (arg == "-Os")
        {
            opts.opt = OptLevel::Os;
            continue;
        }
        if (arg == "-Oz")
        {
            opts.opt = OptLevel::Oz;
            continue;
        }
        if (arg.starts_with("--target="))
        {
            opts.targetTriple = std::string(arg.substr(9));
            continue;
        }
        if (arg == "-target" && i + 1 < argc)
        {
            opts.targetTriple = argv[++i];
            continue;
        }
        if (arg.starts_with("-I") && arg.size() > 2)
        {
            opts.importPaths.push_back(std::string(arg.substr(2)));
            continue;
        }
        if (arg == "-I" && i + 1 < argc)
        {
            opts.importPaths.push_back(argv[++i]);
            continue;
        }
        if (arg.starts_with("-l") && arg.size() > 2)
        {
            opts.linkLibs.push_back(std::string(arg.substr(2)));
            continue;
        }
        if (arg == "-l" && i + 1 < argc)
        {
            opts.linkLibs.push_back(argv[++i]);
            continue;
        }
        if (arg.starts_with("-L") && arg.size() > 2)
        {
            opts.libPaths.push_back(std::string(arg.substr(2)));
            continue;
        }
        if (arg.starts_with("-Wl,"))
        {
            opts.extraLinkerArgs.push_back(std::string(arg));
            continue;
        }
        if (arg == "-Werror")
        {
            opts.warningsAsErrors = true;
            continue;
        }
        if (arg == "-w")
        {
            opts.suppressWarnings = true;
            continue;
        }
        if (arg == "-fcolor-diagnostics")
        {
            opts.colorDiagnostics = true;
            continue;
        }
        if (arg == "-fno-color-diagnostics")
        {
            opts.colorDiagnostics = false;
            continue;
        }
        if (arg.starts_with("-"))
        {
            errorOut = "unknown option '" + std::string(arg) + "'";
            return false;
        }
        opts.inputFiles.push_back(std::string(arg));
    }
    return true;
}

} // namespace krust
