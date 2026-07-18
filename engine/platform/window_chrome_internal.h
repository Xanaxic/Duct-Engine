#pragma once

#include "engine/platform/window_chrome.h"

#include <cstdint>
#include <optional>

namespace duct::platform::detail {

[[nodiscard]] auto ResolveWindowHitTestRegion(const std::optional<WindowHitTestProvider>& provider,
                                              std::int32_t providerWidth,
                                              std::int32_t providerHeight, std::int32_t xProvider,
                                              std::int32_t yProvider) noexcept
    -> WindowHitTestRegion;

[[nodiscard]] auto IsResizeHitTestRegion(WindowHitTestRegion region) noexcept -> bool;

} // namespace duct::platform::detail
