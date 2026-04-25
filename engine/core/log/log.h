#pragma once

#include <cstdint>

namespace duct {
namespace log {

enum class Level : std::uint8_t {
    Verbose,
    Debug,
    Info,
    Warn,
    Error,
    Fatal,
};

struct Category {
    const char* name = "Default";
    Level minLevel = Level::Verbose;
};

inline void Init() {}
inline void Shutdown() {}
inline void Flush() {}

} // namespace log
} // namespace duct
