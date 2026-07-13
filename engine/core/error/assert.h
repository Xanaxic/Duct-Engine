#pragma once

#include <source_location>
#include <string_view>

namespace duct {

class Error;

[[noreturn]] void Fatal(std::string_view moduleName, std::string_view message,
                        std::source_location location = std::source_location::current());

[[noreturn]] void Fatal(std::string_view moduleName, const Error& error,
                        std::source_location location = std::source_location::current());

void AssertFailed(const char* condition, const char* message, const char* file, int line);

void VerifyFailed(const char* condition, const char* message, const char* file, int line);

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
            ::duct::VerifyFailed(#condition, message, __FILE__, __LINE__);                         \
        }                                                                                          \
    } while (false)
