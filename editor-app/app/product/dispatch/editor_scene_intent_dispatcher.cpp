#include "editor-app/app/product/dispatch/editor_scene_intent_dispatcher.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_layout.h"

#include <algorithm>
#include <cmath>
#include <string_view>
#include <utility>

namespace duct::editor {

namespace {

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

auto DispatchSceneViewportIntents(ViewportController& viewport,
                                  std::span<const scene_viewport::Intent> intents,
                                  const SceneViewportIntentDispatchDesc& desc) -> Result<void> {
    auto next = viewport.State();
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
            if (next.activeSlot >= scene_viewport::VisibleCellCount(layout->mode))
                next.activeSlot = 0;
            continue;
        }
        if (const auto* projection = std::get_if<scene_viewport::SetProjectionIntent>(&intent)) {
            if (!desc.capabilities.layoutControl ||
                projection->slot >= scene_viewport::VisibleCellCount(next.layoutMode)) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Scene viewport projection intent is invalid",
                                         ErrorSubsystem::Editor);
            }
            auto& target = next.cameras[projection->slot].projection;
            switch (projection->projection) {
            case scene_viewport::Projection::Perspective:
                target = ViewportProjection::Perspective;
                break;
            case scene_viewport::Projection::Top:
                target = ViewportProjection::Top;
                break;
            case scene_viewport::Projection::Front:
                target = ViewportProjection::Front;
                break;
            case scene_viewport::Projection::Left:
                target = ViewportProjection::Left;
                break;
            case scene_viewport::Projection::Right:
                target = ViewportProjection::Right;
                break;
            default:
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Scene viewport projection intent is invalid",
                                         ErrorSubsystem::Editor);
            }
            continue;
        }
        if (std::holds_alternative<scene_viewport::DropAssetIntoSceneIntent>(intent))
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Asset drop requires the Scene placement owner",
                                     ErrorSubsystem::Editor);
    }
    auto valid = ValidateViewportWorkspaceState(next);
    if (valid.IsErr()) {
        return valid;
    }
    DUCT_TRY(viewport.SetLayout(next.layoutMode));
    for (std::size_t slot = 0; slot < viewport.ViewCount(); ++slot) {
        DUCT_TRY(viewport.SetProjection(slot, next.cameras[slot].projection));
    }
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
        if (position != nullptr &&
            std::any_of(geometry.chromeRects.begin(), geometry.chromeRects.end(),
                        [&](const auto& rect) {
                            return dgui::ContainsPoint(rect, {.x = position->x, .y = position->y});
                        })) {
            return Result<SceneViewportEventTarget>::Ok(SceneViewportEventTarget::None);
        }
        const bool targeted =
            position != nullptr
                ? dgui::ContainsPoint(geometry.imageRect, {.x = position->x, .y = position->y})
                : geometry.imageHovered;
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
