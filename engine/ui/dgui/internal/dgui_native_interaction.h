#pragma once

#include "engine/ui/dgui/dgui_id.h"

#include <cstdint>

namespace duct::dgui::detail {

[[nodiscard]] auto CaptureNativeInteraction(bool pressed, bool edited = false,
                                            bool disabled = false) noexcept
    -> DguiInteractionResult;
[[nodiscard]] auto CaptureActivatedNativeInteraction(bool edited = false,
                                                     bool disabled = false) noexcept
    -> DguiInteractionResult;
[[nodiscard]] auto SubmitNativeInvisibleButton(const char* nativeId, float width, float height,
                                               bool disabled = false) noexcept
    -> DguiInteractionResult;
[[nodiscard]] auto CaptureNativePointerInteraction(bool hovered, bool disabled = false) noexcept
    -> DguiInteractionResult;

[[nodiscard]] auto NativeItemHovered() noexcept -> bool;
[[nodiscard]] auto NativeItemActive() noexcept -> bool;
[[nodiscard]] auto NativeItemActivated() noexcept -> bool;
[[nodiscard]] auto NativeItemEdited() noexcept -> bool;
[[nodiscard]] auto NativeItemId() noexcept -> std::uint32_t;

} // namespace duct::dgui::detail
