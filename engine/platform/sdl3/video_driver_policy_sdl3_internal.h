#pragma once

#include "engine/core/error/result.h"
#include "engine/platform/platform.h"

#include <optional>
#include <string_view>

namespace duct::platform::detail {

[[nodiscard]] auto ResolveSdlVideoDriverHint(WindowSystemPreference preference)
    -> Result<std::optional<std::string_view>>;

/// Absolute top-level window coordinates are a real contract only on the desktop backends
/// supported by Duct. Wayland deliberately does not expose this capability.
[[nodiscard]] auto SdlVideoDriverSupportsAbsoluteWindowPosition(std::string_view driver) noexcept
    -> bool;

} // namespace duct::platform::detail
