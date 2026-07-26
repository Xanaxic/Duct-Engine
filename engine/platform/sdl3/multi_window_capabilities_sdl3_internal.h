#pragma once

#include "engine/platform/display.h"

#include <string_view>

namespace duct::platform::detail {

[[nodiscard]] auto ResolveSdlMultiWindowCapabilities(std::string_view videoDriver) noexcept
    -> MultiWindowCapabilities;

} // namespace duct::platform::detail
