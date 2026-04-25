#pragma once

#include <cstdlib>
#include <iostream>
#include <string>

namespace duct {

[[noreturn]] inline void Fatal(const char* moduleName, const std::string& message) {
    std::cerr << "Fatal [" << moduleName << "]: " << message << '\n';
    std::abort();
}

[[noreturn]] inline void Fatal(const char* moduleName, const char* message) {
    std::cerr << "Fatal [" << moduleName << "]: " << message << '\n';
    std::abort();
}

inline void AssertFailed(const char* condition, const char* message, const char* file, int line) {
    std::cerr << "Assert failed: " << condition << " at " << file << ':' << line << " - "
              << message << '\n';
    std::abort();
}

} // namespace duct

#if defined(DUCT_DEBUG) || defined(DUCT_DEVELOPMENT)
#define DUCT_ASSERT(condition, message)                                                            \
    do {                                                                                           \
        if (!(condition)) {                                                                        \
            ::duct::AssertFailed(#condition, message, __FILE__, __LINE__);                         \
        }                                                                                          \
    } while (false)
#else
#define DUCT_ASSERT(condition, message) ((void)0)
#endif

#define DUCT_VERIFY(condition, message)                                                            \
    do {                                                                                           \
        if (!(condition)) {                                                                        \
            ::duct::AssertFailed(#condition, message, __FILE__, __LINE__);                         \
        }                                                                                          \
    } while (false)
