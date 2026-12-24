#pragma once

#include "krust/CodeGen/CodeGen.h"

#include <string>
#include <vector>

namespace krust {

struct CompilerOptions {
    std::vector<std::string> inputFiles;
    std::string outputFile;
    EmitKind emit = EmitKind::Bin;
    OptLevel opt = OptLevel::O0;
    std::string targetTriple;
    std::vector<std::string> linkLibs;
    std::vector<std::string> libPaths;
    std::vector<std::string> importPaths;
    std::vector<std::string> extraLinkerArgs;
    bool warningsAsErrors = false;
    bool suppressWarnings = false;
    bool showHelp = false;
    bool showVersion = false;
    bool colorDiagnostics = false;
};

bool parseCommandLine(int argc, char **argv, CompilerOptions &opts, std::string &errorOut);
void printUsage(std::ostream &os);

} // namespace krust
