#pragma once

#include <functional>
#include <sstream>
#include <stdexcept>
#include <string>

void registerTest(const std::string &name, std::function<void()> fn);

#define KTEST(name)                                                              \
    static void test_##name();                                                   \
    static const bool reg_##name = (registerTest(#name, test_##name), true);     \
    static void test_##name()

#define KASSERT(cond)                                                            \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::ostringstream _oss;                                             \
            _oss << "assertion failed (" #cond ") at " << __FILE__ << ":" << __LINE__; \
            throw std::runtime_error(_oss.str());                                \
        }                                                                        \
    } while (0)

#define KASSERT_EQ(a, b)                                                         \
    do {                                                                         \
        auto _a = (a);                                                           \
        auto _b = (b);                                                           \
        if (!(_a == _b)) {                                                       \
            std::ostringstream _oss;                                             \
            _oss << "expected (" #a ") == (" #b "), got '" << _a << "' vs '" << _b \
                 << "' at " << __FILE__ << ":" << __LINE__;                      \
            throw std::runtime_error(_oss.str());                                \
        }                                                                        \
    } while (0)
