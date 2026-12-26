#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

struct TestCase
{
    std::string name;
    std::function<void()> fn;
};

static std::vector<TestCase> &registry()
{
    static std::vector<TestCase> r;
    return r;
}

void registerTest(const std::string &name, std::function<void()> fn)
{
    registry().push_back({name, std::move(fn)});
}

void registerLexerTests();
void registerParserTests();
void registerSemaLayoutTests();
void registerUnifierConstEvalTests();
void registerABICodeGenTests();

int main()
{
    registerLexerTests();
    registerParserTests();
    registerSemaLayoutTests();
    registerUnifierConstEvalTests();
    registerABICodeGenTests();

    int passed = 0;
    int failed = 0;
    for (const auto &tc : registry())
    {
        try
        {
            tc.fn();
            std::cout << "[PASS] " << tc.name << "\n";
            ++passed;
        }
        catch (const std::exception &e)
        {
            std::cout << "[FAIL] " << tc.name << ": " << e.what() << "\n";
            ++failed;
        }
    }
    std::cout << "\nUnit test summary: " << passed << " passed, " << failed << " failed.\n";
    return failed == 0 ? 0 : 1;
}
