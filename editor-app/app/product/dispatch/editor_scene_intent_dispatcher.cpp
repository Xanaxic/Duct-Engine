#include "editor-app/app/product/dispatch/editor_scene_intent_dispatcher.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_layout.h"

#include <cmath>
#include <string_view>
#include <utility>

namespace duct::editor {

namespace {

[[nodiscard]] auto ViewFromStableId(std::string_view stableId) -> Result<SceneViewportView> {
    if (stableId == "perspective") {
        return Result<SceneViewportView>::Ok(SceneViewportView::Perspective);
    }
    if (stableId == "top") {
        return Result<SceneViewportView>::Ok(SceneViewportView::Top);
    }
    if (stableId == "front") {
        return Result<SceneViewportView>::Ok(SceneViewportView::Front);
    }
    if (stableId == "side") {
        return Result<SceneViewportView>::Ok(SceneViewportView::Side);
    }
    return Result<SceneViewportView>::Err(ErrorCode::InvalidData,
                                          "Scene viewport intent references an unknown view",
                                          ErrorSubsystem::Editor);
}

[[nodiscard]] auto Contains(const dgui::Rect& rect,
                            const platform::DesktopLogicalPosition& point) noexcept -> bool {
    return point.x >= rect.min.x && point.y >= rect.min.y && point.x < rect.max.x &&
           point.y < rect.max.y;
}

[[nodiscard]] auto PointerDesktopPosition(const platform::Event& event)
    -> const platform::DesktopLogicalPosition* {
    switch (event.type) {
    case platform::EventType::MouseMove:
        return event.data.mouseMove.position.hasDesktop ? &event.data.mouseMove.position.desktop
                                                        : nullptr;
    case platform::EventType::MouseButtonDown:
    case platform::EventType::MouseButtonUp:
        return event.data.mouseButton.position.hasDesktop ? &event.data.mouseButton.position.desktop
                                                          : nullptr;
    case platform::EventType::MouseWheel:
        return event.data.mouseWheel.position.hasDesktop ? &event.data.mouseWheel.position.desktop
                                                         : nullptr;
    default:
        return nullptr;
    }
}

} // namespace

auto DispatchSceneViewportIntents(SceneViewportUiState& state,
                                  std::span<const scene_viewport::Intent> intents,
                                  const SceneViewportIntentDispatchDesc& desc) -> Result<void> {
    auto next = state;
    for (const auto& intent : intents) {
        if (const auto* layout = std::get_if<scene_viewport::SetLayoutIntent>(&intent)) {
            if (!desc.capabilities.layoutControl ||
                !scene_viewport::IsValidLayoutMode(layout->mode)) {
                return Result<void>::Err(
                    ErrorCode::InvalidState,
                    "Scene viewport layout control is unavailable on the product render path",
                    ErrorSubsystem::Editor);
            }
            next.layoutMode = layout->mode;
            if (layout->mode == scene_viewport::LayoutMode::Single) {
                next.activeView = SceneViewportView::Perspective;
            }
            continue;
        }
        if (const auto* selected = std::get_if<scene_viewport::SelectCellIntent>(&intent)) {
            if (!desc.capabilities.layoutControl ||
                next.layoutMode != scene_viewport::LayoutMode::Quad) {
                return Result<void>::Err(
                    ErrorCode::InvalidState,
                    "Scene viewport cell selection requires an enabled quad layout",
                    ErrorSubsystem::Editor);
            }
            auto view = ViewFromStableId(selected->stableId);
            if (view.IsErr()) {
                return Result<void>::Err(std::move(view).TakeError());
            }
            next.activeView = view.Unwrap();
            continue;
        }
        if (std::holds_alternative<scene_viewport::DropAssetIntoSceneIntent>(intent))
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Asset drop requires the Scene placement owner",
                                     ErrorSubsystem::Editor);
        if (std::holds_alternative<scene_viewport::RequestTransportIntent>(intent)) {
            return Result<void>::Err(
                ErrorCode::InvalidState,
                desc.capabilities.transportControls
                    ? "Scene transport has no product-domain owner"
                    : "Scene transport is unavailable on the product render path",
                ErrorSubsystem::Editor);
        }
    }
    auto valid = ValidateSceneViewportUiState(next);
    if (valid.IsErr()) {
        return valid;
    }
    state = next;
    return Result<void>::Ok();
}

auto ResolveSceneViewportEventTarget(const SceneViewportInputBinding& binding,
                                     const platform::Event& event)
    -> Result<SceneViewportEventTarget> {
    const auto& geometry = binding.geometry;
    if (!binding.window.IsValid() || !dgui::IsFiniteNonEmptyRect(geometry.imageRect) ||
        !std::isfinite(geometry.dpiScale) || geometry.dpiScale <= 0.0F) {
        return Result<SceneViewportEventTarget>::Err(
            ErrorCode::InvalidData,
            "Scene viewport input binding requires a window and image geometry",
            ErrorSubsystem::Editor);
    }
    if (!geometry.visible || event.windowId != binding.window) {
        return Result<SceneViewportEventTarget>::Ok(SceneViewportEventTarget::None);
    }

    switch (event.type) {
    case platform::EventType::MouseMove:
    case platform::EventType::MouseButtonDown:
    case platform::EventType::MouseButtonUp:
    case platform::EventType::MouseWheel: {
        const auto* position = PointerDesktopPosition(event);
        const bool targeted =
            position != nullptr ? Contains(geometry.imageRect, *position) : geometry.imageHovered;
        return Result<SceneViewportEventTarget>::Ok(targeted ? SceneViewportEventTarget::Pointer
                                                             : SceneViewportEventTarget::None);
    }
    case platform::EventType::KeyDown:
    case platform::EventType::KeyUp:
        return Result<SceneViewportEventTarget>::Ok(geometry.imageFocused || geometry.paneFocused
                                                        ? SceneViewportEventTarget::Keyboard
                                                        : SceneViewportEventTarget::None);
    default:
        return Result<SceneViewportEventTarget>::Ok(SceneViewportEventTarget::None);
    }
}

} // namespace duct::editor
