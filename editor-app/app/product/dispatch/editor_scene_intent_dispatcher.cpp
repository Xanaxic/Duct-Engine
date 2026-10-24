#include "editor-app/app/product/dispatch/editor_scene_intent_dispatcher.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_layout.h"

#include <cmath>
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
    if (intents.empty())
        return Result<void>::Ok();
    auto next = viewport;
    for (const auto& intent : intents) {
        if (const auto* grid = std::get_if<scene_viewport::SetGridVisibleIntent>(&intent)) {
            if (grid->slot >= next.ViewCount())
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Grid requires a visible viewport slot",
                                         ErrorSubsystem::Editor);
            next.SetGridVisible(grid->slot, grid->visible);
            continue;
        }
        if (const auto* bounds = std::get_if<scene_viewport::SetBoundsVisibleIntent>(&intent)) {
            if (next.PrimaryOnly() || bounds->slot >= next.ViewCount())
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Bounds requires a visible Scene slot",
                                         ErrorSubsystem::Editor);
            next.SetBoundsVisible(bounds->slot, bounds->visible);
            continue;
        }
        if (const auto* bounds =
                std::get_if<scene_viewport::SetVolumeBoundsVisibleIntent>(&intent)) {
            if (next.PrimaryOnly() || bounds->slot >= next.ViewCount())
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Volume Bounds requires a visible Scene slot",
                                         ErrorSubsystem::Editor);
            next.SetVolumeBoundsVisible(bounds->slot, bounds->visible);
            continue;
        }
        if (const auto* icons = std::get_if<scene_viewport::SetIconsVisibleIntent>(&intent)) {
            if (next.PrimaryOnly() || icons->slot >= next.ViewCount())
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Viewport Icons requires a visible Scene slot",
                                         ErrorSubsystem::Editor);
            next.SetIconsVisible(icons->slot, icons->visible);
            continue;
        }
        if (const auto* previews =
                std::get_if<scene_viewport::SetReflectionProbesVisibleIntent>(&intent)) {
            if (previews->slot >= next.ViewCount())
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Reflection Probes requires a visible Scene slot",
                                         ErrorSubsystem::Editor);
            next.SetReflectionProbesVisible(previews->slot, previews->visible);
            continue;
        }
        if (const auto* volumes =
                std::get_if<scene_viewport::SetIrradianceVolumesVisibleIntent>(&intent)) {
            if (volumes->slot >= next.ViewCount())
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Irradiance Volumes requires a visible Scene slot",
                                         ErrorSubsystem::Editor);
            next.SetIrradianceVolumesVisible(volumes->slot, volumes->visible);
            continue;
        }
        if (const auto* splitter = std::get_if<scene_viewport::ResizeSplitterIntent>(&intent)) {
            if (!desc.capabilities.layoutControl)
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Viewport splitter control is unavailable",
                                         ErrorSubsystem::Editor);
            DUCT_TRY(next.ResizeSplitter(*splitter));
            continue;
        }
        if (const auto* layout = std::get_if<scene_viewport::SetLayoutIntent>(&intent)) {
            if (!desc.capabilities.layoutControl ||
                !scene_viewport::IsValidLayoutMode(layout->mode)) {
                return Result<void>::Err(
                    ErrorCode::InvalidState,
                    "Scene viewport layout control is unavailable on the product render path",
                    ErrorSubsystem::Editor);
            }
            DUCT_TRY(next.SetLayout(layout->mode));
            continue;
        }
        if (const auto* projection = std::get_if<scene_viewport::SetProjectionIntent>(&intent)) {
            if (!desc.capabilities.layoutControl || projection->slot >= next.ViewCount()) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Scene viewport projection intent is invalid",
                                         ErrorSubsystem::Editor);
            }
            ViewportProjection target;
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
            DUCT_TRY(next.SetProjection(projection->slot, target));
            continue;
        }
        if (const auto* mode = std::get_if<scene_viewport::SetRenderModeIntent>(&intent)) {
            if (!desc.capabilities.layoutControl || mode->slot >= next.ViewCount()) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Scene viewport render mode intent is invalid",
                                         ErrorSubsystem::Editor);
            }
            if (mode->renderMode == scene_viewport::RenderMode::Wireframe &&
                !desc.capabilities.wireframeShading) {
                return Result<void>::Err(
                    ErrorCode::InvalidState,
                    "Scene viewport wireframe shading is unavailable on this device",
                    ErrorSubsystem::Editor);
            }
            auto indirect = render::IndirectLightingView::Normal;
            switch (mode->renderMode) {
            case scene_viewport::RenderMode::Lit:
                DUCT_TRY(next.SetRenderMode(mode->slot, ViewportRenderMode::Lit));
                break;
            case scene_viewport::RenderMode::Wireframe:
                DUCT_TRY(next.SetRenderMode(mode->slot, ViewportRenderMode::Wireframe));
                break;
            case scene_viewport::RenderMode::IndirectOff:
                indirect = render::IndirectLightingView::IndirectOff;
                break;
            case scene_viewport::RenderMode::IndirectOnly:
                indirect = render::IndirectLightingView::IndirectOnly;
                break;
            case scene_viewport::RenderMode::AOOnly:
                indirect = render::IndirectLightingView::AOOnly;
                break;
            default:
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Scene viewport render mode intent is invalid",
                                         ErrorSubsystem::Editor);
            }
            DUCT_TRY(next.SetIndirectLightingView(mode->slot, desc.playWorld, indirect));
            continue;
        }
        if (std::holds_alternative<scene_viewport::DropAssetIntoSceneIntent>(intent))
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Asset drop requires the Scene placement owner",
                                     ErrorSubsystem::Editor);
    }
    viewport = std::move(next);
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
        if (position != nullptr && geometry.ContainsSplitter({position->x, position->y}))
            return Result<SceneViewportEventTarget>::Ok(SceneViewportEventTarget::None);
        if (position != nullptr && scene_viewport::ChromeContainsPointer(
                                       geometry.chromeRects, {position->x, position->y})) {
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
