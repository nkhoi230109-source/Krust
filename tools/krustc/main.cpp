#include "krust/Driver/Driver.h"

#include <llvm/Support/thread.h>

#include <optional>

int main(int argc, char **argv)
{
    // The front end and code generator recurse over the AST; give them a large stack.
    constexpr unsigned kStackSize = 256u << 20;
    int status = 1;
    llvm::thread worker(std::optional<unsigned>(kStackSize), [&] {
        krust::Driver driver;
        status = driver.run(argc, argv);
    });
    worker.join();
    return status;
}
