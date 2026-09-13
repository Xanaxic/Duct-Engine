#pragma once

#include <cstdint>

namespace duct::editor::project_manager {

enum class ResponsiveClass : std::uint8_t {
    Narrow,
    Compact,
    Wide,
};

} // namespace duct::editor::project_manager
