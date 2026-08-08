#include "editor-app/app/product/dispatch/editor_scene_intent_dispatcher.h"

#include "engine/core/error/error_code.h"

#include <cmath>
#include <string_view>
#include <utility>

namespace duct::editor {

namespace {

[[nodiscard]] auto ViewFromStableId(std::string_view stableId) -> Result<EditorSceneViewportView> {
    if (stableId == "perspective") {
        return Result<EditorSceneViewportView>::Ok(EditorSceneViewportView::Perspective);
    }
    if (stableId == "top") {
        return Result<EditorSceneViewportView>::Ok(EditorSceneViewportView::Top);
    }
    if (stableId == "front") {
        return Result<EditorSceneViewportView>::Ok(EditorSceneViewportView::Front);
    }
    if (stableId == "side") {
        return Result<EditorSceneViewportView>::Ok(EditorSceneViewportView::Side);
    }
    return Result<EditorSceneViewportView>::Err(ErrorCode::InvalidData,
                                                "Scene viewport intent references an unknown view",
                                                ErrorSubsystem::Editor);
}

[[nodiscard]] auto IsFiniteNonEmpty(const dgui::DguiRect& rect) noexcept -> bool {
    return std::isfinite(rect.min.x) && std::isfinite(rect.min.y) && std::isfinite(rect.max.x) &&
           std::isfinite(rect.max.y) && rect.Width() > 0.0F && rect.Height() > 0.0F;
}

[[nodiscard]] auto Contains(const dgui::DguiRect& rect,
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

auto DispatchEditorSceneViewportIntents(EditorSceneViewportUiState& state,
                                        std::span<const EditorSceneViewportIntent> intents,
                                        const EditorSceneViewportIntentDispatchDesc& desc)
    -> Result<void> {
    auto next = state;
    for (const auto& intent : intents) {
        if (const auto* layout = std::get_if<EditorSetSceneViewportLayoutIntent>(&intent)) {
            if (!desc.capabilities.layoutControl ||
                !IsValidEditorSceneViewportLayoutMode(layout->mode)) {
                return Result<void>::Err(
                    ErrorCode::InvalidState,
                    "Scene viewport layout control is unavailable on the product render path",
                    ErrorSubsystem::Editor);
            }
            next.layoutMode = layout->mode;
            if (layout->mode == EditorSceneViewportLayoutMode::Single) {
                next.activeView = EditorSceneViewportView::Perspective;
            }
            continue;
        }
        if (const auto* selected = std::get_if<EditorSelectSceneViewportCellIntent>(&intent)) {
            if (!desc.capabilities.layoutControl ||
                next.layoutMode != EditorSceneViewportLayoutMode::Quad) {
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
        if (std::holds_alternative<EditorRequestSceneViewportTransportIntent>(intent)) {
            return Result<void>::Err(
                ErrorCode::InvalidState,
                desc.capabilities.transportControls
                    ? "Scene transport has no product-domain owner"
                    : "Scene transport is unavailable on the product render path",
                ErrorSubsystem::Editor);
        }
    }
    auto valid = ValidateEditorSceneViewportUiState(next);
    if (valid.IsErr()) {
        return valid;
    }
    state = next;
    return Result<void>::Ok();
}

auto ResolveEditorSceneViewportEventTarget(const EditorSceneViewportInputBinding& binding,
                                           const platform::Event& event)
    -> Result<EditorSceneViewportEventTarget> {
    const auto& geometry = binding.geometry;
    if (!binding.pane.IsValid() || !binding.window.IsValid() || !geometry.dockHost.IsValid() ||
        !geometry.dockPane.IsValid() || !geometry.platformViewport.IsValid() ||
        !IsFiniteNonEmpty(geometry.imageRect) || !std::isfinite(geometry.dpiScale) ||
        geometry.dpiScale <= 0.0F) {
        return Result<EditorSceneViewportEventTarget>::Err(
            ErrorCode::InvalidData,
            "Scene viewport input binding requires pane, host, window, and image geometry",
            ErrorSubsystem::Editor);
    }
    if (!geometry.visible || event.windowId != binding.window) {
        return Result<EditorSceneViewportEventTarget>::Ok(EditorSceneViewportEventTarget::None);
    }

    switch (event.type) {
    case platform::EventType::MouseMove:
    case platform::EventType::MouseButtonDown:
    case platform::EventType::MouseButtonUp:
    case platform::EventType::MouseWheel: {
        const auto* position = PointerDesktopPosition(event);
        const bool targeted =
            position != nullptr ? Contains(geometry.imageRect, *position) : geometry.imageHovered;
        return Result<EditorSceneViewportEventTarget>::Ok(
            targeted ? EditorSceneViewportEventTarget::Pointer
                     : EditorSceneViewportEventTarget::None);
    }
    case platform::EventType::KeyDown:
    case platform::EventType::KeyUp:
        return Result<EditorSceneViewportEventTarget>::Ok(
            geometry.imageFocused || geometry.paneFocused ? EditorSceneViewportEventTarget::Keyboard
                                                          : EditorSceneViewportEventTarget::None);
    default:
        return Result<EditorSceneViewportEventTarget>::Ok(EditorSceneViewportEventTarget::None);
    }
}

} // namespace duct::editor
