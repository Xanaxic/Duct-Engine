#pragma once

#include <cstdint>

namespace duct::editor {

enum class WorkspacePage : std::uint8_t {
    Scene,
    Materials,
    Animation,
    Profiler,
};

} // namespace duct::editor
