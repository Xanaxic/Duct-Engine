#pragma once

#include "engine/core/error/result.h"
#include "engine/platform/platform.h"

#include <optional>
#include <string_view>

namespace duct::platform::detail {

[[nodiscard]] auto ResolveSdlVideoDriverHint(WindowSystemPreference preference)
    -> Result<std::optional<std::string_view>>;

} // namespace duct::platform::detail
