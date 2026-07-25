#pragma once

#include "engine/core/error/result.h"

#include <cstdint>

namespace duct::dgui {

class DguiContext;
struct DguiStyleScopeDesc;

namespace detail {

using DguiNativeStyleToken = std::uint8_t;

[[nodiscard]] auto PushNativeStylePreset(const DguiContext& context, const DguiStyleScopeDesc& desc)
    -> Result<DguiNativeStyleToken>;
[[nodiscard]] auto PushNativeModalPopupStyle(const DguiContext& context)
    -> Result<DguiNativeStyleToken>;
[[nodiscard]] auto PushNativeWindowStyle(bool noWindowPadding, bool noWindowBorder) noexcept
    -> DguiNativeStyleToken;

void PopNativeStyle(DguiNativeStyleToken token) noexcept;

} // namespace detail
} // namespace duct::dgui
