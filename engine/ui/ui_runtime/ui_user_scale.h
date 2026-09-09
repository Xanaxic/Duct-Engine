#pragma once

#include "engine/core/error/result.h"

#include <cstdint>

namespace duct::ui_runtime {

// Process-wide user/accessibility scale preference. Platform framebuffer DPI is a separate input
// owned by the UI host and must never be folded into this value.
enum class UserScale : std::uint8_t {
    Percent100,
    Percent125,
    Percent150,
};

[[nodiscard]] auto ResolveUserScaleMultiplier(UserScale scale) -> Result<float>;

} // namespace duct::ui_runtime
