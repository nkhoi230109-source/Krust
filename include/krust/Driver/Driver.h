#pragma once

#include "krust/Driver/Options.h"

namespace krust {

class Driver {
public:
    int run(int argc, char **argv);

private:
    bool invokeLinker(const CompilerOptions &opts,
                      const std::vector<std::string> &objectFiles,
                      const std::vector<std::string> &autoLinkLibs);
};

} // namespace krust
