#pragma once

#include "engine/core/error/result.h"

#include <cstdint>

namespace duct::dgui {

class DguiContext;
struct DguiStyleScopeDesc;

namespace detail {

using DguiNativeStyleToken = std::uint8_t;

struct DguiNativeDockStyleToken {
    DguiNativeStyleToken style = 0;
    bool fontPushed = false;
    bool restoreNativeWindowBorderHoverPadding = false;
    float previousNativeWindowBorderHoverPadding = 0.0F;
};

[[nodiscard]] auto PushNativeStylePreset(const DguiContext& context, const DguiStyleScopeDesc& desc)
    -> Result<DguiNativeStyleToken>;
[[nodiscard]] auto PushNativeModalPopupStyle(const DguiContext& context)
    -> Result<DguiNativeStyleToken>;
[[nodiscard]] auto PushNativeDockHostStyle(const DguiContext& context)
    -> Result<DguiNativeDockStyleToken>;
[[nodiscard]] auto PushNativeDockPaneStyle(const DguiContext& context)
    -> Result<DguiNativeDockStyleToken>;
[[nodiscard]] auto PushNativeAuxiliaryHostStyle() noexcept -> DguiNativeStyleToken;
[[nodiscard]] auto PushNativeWindowStyle(bool noWindowPadding, bool noWindowBorder) noexcept
    -> DguiNativeStyleToken;

void PopNativeStyle(DguiNativeStyleToken token) noexcept;
void PopNativeDockStyle(DguiNativeDockStyleToken token) noexcept;

} // namespace detail
} // namespace duct::dgui
