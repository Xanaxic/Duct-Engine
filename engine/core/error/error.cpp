#include "assert.h"

#include "../log/log.h"

#include <cstdio>
#include <cstdlib>

namespace duct {

[[noreturn]] void Fatal(std::string_view moduleName, std::string_view message) {
    std::fprintf(stderr, "Fatal [%.*s]: %.*s\n", static_cast<int>(moduleName.size()),
        moduleName.data(), static_cast<int>(message.size()), message.data());
    std::fflush(stderr);
    std::abort();
}

void AssertFailed(const char* condition, const char* message, const char* file, int line) {
    std::fprintf(stderr, "Assert failed: %s at %s:%d - %s\n", condition, file, line, message);
    std::fflush(stderr);
    std::abort();
}

void VerifyFailed(const char* condition, const char* message, const char* file, int line) {
    log::Write(log::Level::Warn, log::Category{"Verify", log::Level::Verbose},
        "Verify failed: %s (%s:%d). %s", condition, file, line, message);
}

} // namespace duct
