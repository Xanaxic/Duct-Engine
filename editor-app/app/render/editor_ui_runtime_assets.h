#pragma once

#include "engine/ui/ui_runtime/ui_texture_policy.h"

#include <cstdint>

namespace duct::editor {

// Fixed backend texture registry ceiling for font/icon/viewport and future
// session resources. It is a resource-lifetime guard, not a visual-quality tier.
inline constexpr std::uint32_t kUiMaxTextures = 16;

[[nodiscard]] auto BuildUiTexturePolicyDesc() noexcept -> ui_runtime::UiTexturePolicyDesc;

} // namespace duct::editor
