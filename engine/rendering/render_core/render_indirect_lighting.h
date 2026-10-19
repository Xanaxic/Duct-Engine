#pragma once

#include <cstdint>

namespace duct::render {

// Per-view shader ABI; independent of Scene authoring and the selected environment.
enum class IndirectLightingView : std::uint32_t {
    Normal = 0,
    IndirectOff = 1,
    IndirectOnly = 2,
    AOOnly = 3,
};

} // namespace duct::render
