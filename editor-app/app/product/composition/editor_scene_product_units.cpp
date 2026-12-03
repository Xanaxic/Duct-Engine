#include "editor_scene_product_units.h"
#include "editor-app/app/workbench/command/editor_command_router.h"
#include "editor-app/app/workbench/viewport/editor_viewport_picker.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/math/epsilon.h"
#include "engine/core/math/projection.h"
#include "engine/ecs/world.h"
#include "engine/platform/window.h"
#include "engine/rendering/render_core/reflection_probe_preview.h"
#include "engine/rendering/scene_renderer/loaded_resource_resolver.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/reflection_probe.h"
#include "engine/scene/components/scene_id.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_color.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_tools/editor_tool_manager.h"
#include "engine/ui/editor_widgets/duct_color_picker.h"
#include "engine/ui/editor_widgets/duct_tooltip.h"
#include "engine/ui/editor_widgets/editor_viewport_rect.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <string>
#include <utility>

namespace duct::editor {

namespace {

[[nodiscard]] auto Srgb(std::uint8_t red, std::uint8_t green, std::uint8_t blue,
                        std::uint8_t alpha = 255) noexcept -> dgui::Color {
    return dgui::PackColor(
        ui_theme::MakeLinearColorFromSrgb8(red, green, blue, static_cast<float>(alpha) / 255.0F));
}

[[nodiscard]] auto BuildToolboxStyle(const ProductPalette& palette) noexcept -> ToolboxStyle {
    return {.toolRail = {.surface = palette.toolbar,
                         .selectedSurface = palette.surfaceSelected,
                         .accent = palette.accent,
                         .primaryText = palette.text,
                         .secondaryText = palette.textSecondary,
                         .mutedText = palette.textMuted,
                         .tooltipSurface = dgui::WithAlpha(palette.popup, 248),
                         .tooltipBorder = dgui::WithAlpha(palette.borderStrong, 210),
                         .tooltipShortcut = palette.accentHigh},
            .contextDeck = {.panel = palette.panel,
                            .header = palette.toolbar,
                            .headerShadow = palette.shadow,
                            .raised = palette.raised,
                            .raisedHover = palette.raisedHover,
                            .surfaceSelected = palette.surfaceSelected,
                            .control = palette.control,
                            .controlHover = palette.controlHover,
                            .inset = palette.inset,
                            .border = palette.border,
                            .borderStrong = palette.borderStrong,
                            .accent = palette.accent,
                            .accentHigh = palette.accentHigh,
                            .accentBorder = palette.accentBorder,
                            .axisText = {palette.gizmoX, palette.gizmoY, palette.gizmoZ},
                            .text = palette.text,
                            .textSecondary = palette.textSecondary,
                            .textMuted = palette.textMuted,
                            .textOnAccent = palette.textOnAccent}};
}

[[nodiscard]] auto BuildViewportStyle(const ProductPalette& palette) noexcept
    -> scene_viewport::Style {
    return {.canvas = palette.canvas,
            .borderStrong = palette.borderStrong,
            .text = palette.text,
            .textSecondary = palette.textSecondary,
            .textMuted = palette.textMuted,
            .accent = palette.accent,
            .accentHigh = palette.accentHigh,
            .shadow = palette.shadow};
}

[[nodiscard]] auto BuildHierarchyStyle(const ProductPalette& palette) noexcept -> hierarchy::Style {
    return {.panel = palette.browser,
            .header = palette.toolbar,
            .headerShadow = palette.shadow,
            .border = palette.border,
            .raisedHover = palette.raisedHover,
            .tabSelected = palette.surfaceActive,
            .surfaceSelected = palette.surfaceSelected,
            .accent = palette.accent,
            .text = palette.text,
            .textSecondary = palette.textSecondary,
            .textMuted = palette.textMuted};
}

[[nodiscard]] auto BuildInspectorStyle(const ProductPalette& palette) noexcept -> inspector::Style {
    return {
        .panel = palette.panel,
        .toolbar = palette.toolbar,
        .border = palette.border,
        .borderStrong = palette.borderStrong,
        .surfaceActive = palette.surfaceActive,
        .raised = palette.raised,
        .headerShadow = palette.shadow,
        .accent = palette.accent,
        .accentHigh = palette.accentHigh,
        .text = palette.text,
        .textSecondary = palette.textSecondary,
        .textMuted = palette.textMuted,
        .axisColors = {palette.gizmoX, palette.gizmoY, palette.gizmoZ},
        .meshGradient = {Srgb(101, 112, 113), Srgb(48, 55, 56), Srgb(25, 29, 30), Srgb(62, 70, 71)},
        .materialBase = Srgb(53, 51, 47),
        .materialMid = Srgb(91, 87, 78),
        .materialHighlight = Srgb(145, 140, 125),
        .materialOutline = Srgb(118, 115, 105)};
}

[[nodiscard]] auto BuildAssetBrowserStyle(const ProductPalette& palette) noexcept
    -> asset_browser::Style {
    return {.canvas = palette.canvas,
            .browser = palette.browser,
            .toolbar = palette.toolbar,
            .raised = palette.raised,
            .raisedHover = palette.raisedHover,
            .control = palette.control,
            .thumbnail = palette.thumbnail,
            .popup = palette.popup,
            .border = palette.border,
            .borderStrong = palette.borderStrong,
            .divider = palette.divider,
            .text = palette.text,
            .textSecondary = palette.textSecondary,
            .textMuted = palette.textMuted,
            .accent = palette.accent,
            .accentHigh = palette.accentHigh,
            .surfaceSelected = palette.surfaceSelected,
            .folder = Srgb(201, 164, 73),
            .meshStrip = dgui::WithAlpha(palette.info, 140),
            .prefabStrip = dgui::WithAlpha(palette.success, 140),
            .materialStrip = dgui::WithAlpha(palette.accent, 140),
            .textureStrip = dgui::WithAlpha(palette.gizmoZ, 140),
            .sceneStrip = dgui::WithAlpha(palette.warning, 140)};
}

[[nodiscard]] auto BuildWorkTrayStyle(const ProductPalette& palette) noexcept -> WorkTrayStyle {
    return {.canvas = palette.canvas,
            .browser = palette.browser,
            .panel = palette.panel,
            .toolbar = palette.toolbar,
            .raised = palette.raised,
            .raisedHover = palette.raisedHover,
            .inset = palette.inset,
            .border = palette.border,
            .borderStrong = palette.borderStrong,
            .divider = palette.divider,
            .shadow = palette.shadow,
            .text = palette.text,
            .textSecondary = palette.textSecondary,
            .textMuted = palette.textMuted,
            .accent = palette.accent,
            .accentHigh = palette.accentHigh,
            .surfaceSelected = palette.surfaceSelected,
            .warning = palette.warning,
            .error = palette.error,
            .success = palette.success};
}

[[nodiscard]] auto ToDguiRect(const workspace::LogicalRect& rect) noexcept -> dgui::Rect {
    return {
        .min = {.x = rect.x, .y = rect.y},
        .max = {.x = rect.x + rect.width, .y = rect.y + rect.height},
    };
}

[[nodiscard]] auto IsFiniteNonEmptyRect(const workspace::LogicalRect& rect) noexcept -> bool {
    return std::isfinite(rect.x) && std::isfinite(rect.y) && std::isfinite(rect.width) &&
           std::isfinite(rect.height) && rect.width > 0.0F && rect.height > 0.0F;
}

class SceneViewportOverlay final : public scene_viewport::IOverlay {
  public:
    SceneViewportOverlay(DomainSession& domain, const app::EngineContext& engine,
                         float deltaSeconds, const profiler::Overlay* stats,
                         ui_runtime::LayoutScale scale, scene_viewport::Style style,
                         editor_widgets::TooltipStyle tooltip) noexcept
        : domain_(&domain), engine_(&engine), deltaSeconds_(deltaSeconds), stats_(stats),
          scale_(scale), style_(style), tooltip_(tooltip) {}

    auto Draw(dgui::Canvas& viewportCanvas, const dgui::Context& context,
              const scene_viewport::OverlayFrame& frame)
        -> Result<scene_viewport::OverlayResult> override {
        auto& viewport = domain_->Viewport();
        if (stats_ && frame.slot == viewport.DisplayActiveSlot())
            DUCT_TRY(profiler::DrawStatsOverlay(viewportCanvas, context, frame.imageRect, *stats_,
                                                scale_));
        DUCT_TRY_ASSIGN(const bool pointerOwned, dgui::QueryPointerHover(context, frame.imageRect));
        const bool sceneEditing = domain_->CommandRouter().CanExecute().executable;
        const bool activationAllowed = frame.activationAllowed && pointerOwned && sceneEditing;
        if (frame.slot != viewport.DisplayActiveSlot()) {
            if (activationAllowed && frame.input.primaryPointerPressed &&
                !domain_->SceneEdit().HasActiveInteraction()) {
                DUCT_TRY(viewport.Activate(frame.slot));
            }
        }
        if (!sceneEditing) {
            return Result<scene_viewport::OverlayResult>::Ok({});
        }
        const editor_widgets::ViewportRect viewportRect{
            .x = frame.imageRect.min.x,
            .y = frame.imageRect.min.y,
            .width = frame.imageRect.Width(),
            .height = frame.imageRect.Height(),
        };
        std::optional<ViewportEntityMarker> hoveredMarker;
        if (!viewport.PrimaryOnly()) {
            DUCT_TRY_ASSIGN(hoveredMarker,
                            DrawEntityMarkers(
                                viewportCanvas, frame,
                                activationAllowed && !domain_->SceneEdit().HasActiveInteraction() &&
                                    !domain_->ViewportNavigationCaptured() &&
                                    ViewportToolPicksOnClick(domain_->Tools().ActiveToolName())));
        }
        if (frame.slot == viewport.DisplayActiveSlot()) {
            DUCT_TRY(domain_->DrawViewportOverlay(
                viewportCanvas, context, viewportRect, frame.dpiScale, deltaSeconds_,
                GizmoOwnerFacts{.imageFocused = frame.imageFocused,
                                .activationAllowed = activationAllowed}));
        }
        const auto gizmoClaim = frame.slot == viewport.DisplayActiveSlot()
                                    ? domain_->Tools().ViewportGizmoClaim()
                                    : ViewportGizmoClaim{};
        if (hoveredMarker && !gizmoClaim.hovered && !gizmoClaim.active)
            DUCT_TRY(DrawMarkerTooltip(viewportCanvas, context, frame, *hoveredMarker));
        if (!viewport.PrimaryOnly() && viewport.BoundsVisible(frame.slot))
            DUCT_TRY(DrawSelectedBounds(viewportCanvas, frame));
        return Result<scene_viewport::OverlayResult>::Ok(scene_viewport::OverlayResult{
            .pointerHovered = gizmoClaim.hovered,
            .pointerActive = gizmoClaim.active,
        });
    }

  private:
    auto DrawEntityMarkers(dgui::Canvas& canvas, const scene_viewport::OverlayFrame& frame,
                           bool hoverAllowed) -> Result<std::optional<ViewportEntityMarker>> {
        const auto* world = domain_->SceneWorld();
        if (!world)
            return Result<std::optional<ViewportEntityMarker>>::Ok({});
        DUCT_TRY_ASSIGN(const auto size,
                        ViewportController::MakeRenderSize(
                            frame.imageRect.Width(), frame.imageRect.Height(), frame.dpiScale));
        DUCT_TRY_ASSIGN(const auto view, domain_->Viewport().BuildCameraView(frame.slot, size));
        DUCT_TRY_ASSIGN(auto previews, domain_->ReflectionProbePreviews(frame.slot));
        const auto icons = ProjectViewportEntityMarkers(
            *world, view.viewProjectionMatrix, frame.imageRect, scale_.Value(),
            &domain_->SceneEdit().EffectiveHiddenSceneIds(),
            &domain_->SceneEdit().EffectiveLockedSceneIds(), previews,
            domain_->Viewport().IconsVisible(frame.slot), view.cameraPosition);
        const auto selected = domain_->SceneEdit().SelectedSceneIds();
        const ViewportEntityMarker* hovered = nullptr;
        if (hoverAllowed && !icons.empty()) {
            DUCT_TRY_ASSIGN(auto inverse, view.viewProjectionMatrix.TryInverse());
            hovered = HitViewportEntityMarker(icons, frame.input.pointerPosition, inverse,
                                              frame.imageRect);
        }
        const auto project = [&](math::float3 point) -> std::optional<dgui::Vec2> {
            const auto clip =
                view.viewProjectionMatrix * math::float4{point.x, point.y, point.z, 1};
            if (!math::IsFinite(clip) || clip.w <= math::kEpsilon || clip.z < 0 || clip.z > clip.w)
                return std::nullopt;
            const auto screen =
                math::TryProjectWorldToScreen(point, view.viewProjectionMatrix,
                                              frame.imageRect.Width(), frame.imageRect.Height())
                    .Unwrap();
            return dgui::Vec2{frame.imageRect.min.x + screen.x, frame.imageRect.min.y + screen.y};
        };
        for (const auto& icon : icons) {
            const bool isSelected = std::ranges::find(selected, icon.entityId) != selected.end();
            if (icon.kind == ViewportEntityMarkerKind::ReflectionProbe) {
                if (isSelected || &icon == hovered)
                    DUCT_TRY(DrawProbeOutline(canvas, frame, view, icon,
                                              isSelected ? style_.accent : style_.text));
                if (isSelected)
                    DUCT_TRY(DrawProbeName(canvas, frame, icon));
                continue;
            }
            const auto tint = isSelected         ? style_.accent
                              : &icon == hovered ? style_.text
                                                 : style_.textSecondary;
            if (isSelected && icon.light &&
                icon.light->icon == ui_theme::EditorIconRole::EditorLight) {
                const auto direction = math::TryNormalize(icon.light->emissionDirection);
                if (direction.IsOk()) {
                    const auto clip =
                        math::ProjectWorldToClip(icon.worldPosition, view.viewProjectionMatrix);
                    const float worldLength =
                        144 * scale_.Value() * clip.w /
                        (std::abs(view.projectionMatrix.m[1][1]) * frame.imageRect.Height());
                    const auto start = project(icon.worldPosition);
                    const auto end = project(icon.worldPosition + direction.Unwrap() * worldLength);
                    if (start && end) {
                        const float dx = end->x - start->x;
                        const float dy = end->y - start->y;
                        const float length = std::hypot(dx, dy);
                        if (length >= 1) {
                            DUCT_TRY(
                                canvas.AddLine(*start, *end, style_.accent, 2 * scale_.Value()));
                            const float head = std::min(12 * scale_.Value(), length * 0.25F);
                            const std::array triangle{
                                *end,
                                dgui::Vec2{end->x - dx / length * head + dy / length * head * 0.5F,
                                           end->y - dy / length * head - dx / length * head * 0.5F},
                                dgui::Vec2{end->x - dx / length * head - dy / length * head * 0.5F,
                                           end->y - dy / length * head +
                                               dx / length * head * 0.5F}};
                            DUCT_TRY(canvas.AddConvexPolygonFilled(triangle, style_.accent));
                        }
                    }
                }
            }
            using Role = ui_theme::EditorIconRole;
            const auto role = icon.kind == ViewportEntityMarkerKind::IrradianceVolume
                                  ? Role::EditorIrradianceVolume
                                  : icon.light->icon;
            if (icon.light && icon.light->enabled) {
                const auto lightTint = math::IsFinite(icon.light->color)
                                           ? editor_widgets::ColorPreview(icon.light->color)
                                           : style_.text;
                std::optional<Role> fill;
                switch (role) {
                case Role::EditorPointLight:
                    fill = Role::EditorPointLightFill;
                    break;
                case Role::EditorSpotLight:
                    fill = Role::EditorSpotLightFill;
                    break;
                case Role::EditorAreaLight:
                    fill = Role::EditorAreaLightFill;
                    break;
                case Role::EditorLight: {
                    const dgui::Vec2 center{(icon.rect.min.x + icon.rect.max.x) * 0.5F,
                                            (icon.rect.min.y + icon.rect.max.y) * 0.5F};
                    DUCT_TRY(canvas.AddCircleFilled(center, 6 * scale_.Value(), lightTint));
                    break;
                }
                default:
                    break;
                }
                if (fill)
                    DUCT_TRY(canvas.AddIcon(*fill, icon.rect.min, icon.rect.max, lightTint));
            }
            DUCT_TRY(canvas.AddIcon(role, icon.rect.min, icon.rect.max, tint));
        }
        return Result<std::optional<ViewportEntityMarker>>::Ok(hovered ? std::optional{*hovered}
                                                                       : std::nullopt);
    }

    auto DrawBox(dgui::Canvas& canvas, const scene_viewport::OverlayFrame& frame,
                 const math::float4x4& viewProjection, const math::AABB& bounds, dgui::Color color)
        -> Result<void> {
        std::array<math::float3, 8> corners;
        for (unsigned i = 0; i < 8; ++i)
            corners[i] = {i & 1 ? bounds.max.x : bounds.min.x, i & 2 ? bounds.max.y : bounds.min.y,
                          i & 4 ? bounds.max.z : bounds.min.z};
        for (unsigned i = 0; i < 8; ++i)
            for (unsigned axis = 1; axis <= 4; axis <<= 1)
                if (!(i & axis))
                    if (auto edge = ProjectViewportEdge(corners[i], corners[i | axis],
                                                        viewProjection, frame.imageRect))
                        DUCT_TRY(canvas.AddLine(edge->first, edge->second, color, scale_.Value()));
        return Result<void>::Ok();
    }

    auto DrawSelectedBounds(dgui::Canvas& canvas, const scene_viewport::OverlayFrame& frame)
        -> Result<void> {
        const auto* world = domain_->SceneWorld();
        if (!world)
            return Result<void>::Ok();
        DUCT_TRY_ASSIGN(const auto size,
                        ViewportController::MakeRenderSize(
                            frame.imageRect.Width(), frame.imageRect.Height(), frame.dpiScale));
        DUCT_TRY_ASSIGN(const auto view, domain_->Viewport().BuildCameraView(frame.slot, size));
        const auto& hidden = domain_->SceneEdit().EffectiveHiddenSceneIds();
        for (const auto id : domain_->SceneEdit().SelectedSceneIds()) {
            if (hidden.contains(id))
                continue;
            const auto entity = world->FindBySceneId(id);
            if (!entity)
                continue;
            const auto* mesh = world->GetWorld().TryGetComponent<scene::MeshRenderer>(*entity);
            const auto* transform = world->GetWorld().TryGetComponent<scene::LocalToWorld>(*entity);
            if (!mesh || mesh->meshRef.IsNull() || !transform)
                continue;
            auto loaded =
                scene_renderer::FindLoadedResourceRef(mesh->meshRef, *engine_->assetRegistry,
                                                      *engine_->resourceRegistry)
                    .AndThen([&](auto handle) {
                        return engine_->resourceRegistry->Get<resource::MeshResource>(handle);
                    });
            if (loaded.IsErr()) {
                if (scene_renderer::IsOptionalResourceMissing(loaded.GetError().Code()))
                    continue;
                return Result<void>::Err(std::move(loaded).TakeError());
            }
            DUCT_TRY(DrawBox(
                canvas, frame, view.viewProjectionMatrix,
                math::TransformAABB(transform->matrix, loaded.Unwrap().get().GetBoundingBox()),
                style_.text));
        }
        return Result<void>::Ok();
    }

    auto DrawProbeOutline(dgui::Canvas& canvas, const scene_viewport::OverlayFrame& frame,
                          const scene::CameraView& view, const ViewportEntityMarker& marker,
                          dgui::Color color) -> Result<void> {
        constexpr float radius = render::kReflectionProbePreviewRadius;
        const auto& matrix = view.viewMatrix;
        const bool perspective = view.projectionMatrix.m[3][3] == 0;
        const auto toCamera = view.cameraPosition - marker.worldPosition;
        const float distance = math::Length(toCamera);
        const auto normal = perspective
                                ? toCamera / distance
                                : math::float3{matrix.m[0][2], matrix.m[1][2], matrix.m[2][2]};
        const math::float3 cameraRight{matrix.m[0][0], matrix.m[1][0], matrix.m[2][0]};
        const auto tangent = cameraRight - normal * math::Dot(cameraRight, normal);
        const auto right = tangent / math::Length(tangent);
        const auto up = math::Cross(normal, right);
        // Perspective silhouette lies on the tangent circle, not the sphere's equator.
        // Projecting that circle keeps the outline aligned off-axis and under camera rotation.
        const float ratio = perspective ? radius / distance : 0;
        const auto center = marker.worldPosition + normal * (radius * ratio);
        const float ringRadius = radius * std::sqrt(std::max(0.0F, 1 - ratio * ratio));
        constexpr unsigned segments = 64;
        auto previous = center + right * ringRadius;
        for (unsigned i = 1; i <= segments; ++i) {
            const float angle = 2 * std::numbers::pi_v<float> * i / segments;
            const auto point =
                center + (right * std::cos(angle) + up * std::sin(angle)) * ringRadius;
            if (const auto edge = ProjectViewportEdge(previous, point, view.viewProjectionMatrix,
                                                      frame.imageRect))
                DUCT_TRY(canvas.AddLine(edge->first, edge->second, color, scale_.Value()));
            previous = point;
        }
        return Result<void>::Ok();
    }

    auto DrawProbeName(dgui::Canvas& canvas, const scene_viewport::OverlayFrame& frame,
                       const ViewportEntityMarker& marker) -> Result<void> {
        const auto* world = domain_->SceneWorld();
        const auto entity = world->FindBySceneId(marker.entityId);
        const std::string name = entity ? world->GetName(*entity) : std::string{};
        if (name.empty())
            return Result<void>::Ok();
        const float outline = scale_.Value();
        const float width = frame.imageRect.Width() - 2 * outline;
        if (width <= 0)
            return Result<void>::Ok();
        DUCT_TRY_ASSIGN(const auto text,
                        canvas.ElideText(tooltip_.bodyFont, name, width, dgui::TextElideMode::End));
        DUCT_TRY_ASSIGN(const auto measured, canvas.MeasureText(tooltip_.bodyFont, text.text));
        const float gap = 8 * scale_.Value();
        const float top = frame.imageRect.min.y + outline;
        float y = marker.rect.min.y - gap - measured.y;
        if (y < top)
            y = marker.rect.max.y + gap;
        const dgui::Vec2 position{
            std::clamp((marker.rect.min.x + marker.rect.max.x - measured.x) * .5F,
                       frame.imageRect.min.x + outline,
                       std::max(frame.imageRect.min.x + outline,
                                frame.imageRect.max.x - outline - measured.x)),
            std::clamp(y, top, std::max(top, frame.imageRect.max.y - outline - measured.y))};
        // Text only: no hit target or tooltip shell can claim the viewport pointer.
        for (const dgui::Vec2 offset :
             {dgui::Vec2{-outline, 0}, {outline, 0}, {0, -outline}, {0, outline}})
            DUCT_TRY(canvas.AddTextClipped(
                tooltip_.bodyFont, {position.x + offset.x, position.y + offset.y}, style_.shadow,
                text.text, frame.imageRect.min, frame.imageRect.max));
        return canvas.AddTextClipped(tooltip_.bodyFont, position, style_.text, text.text,
                                     frame.imageRect.min, frame.imageRect.max);
    }

    auto DrawMarkerTooltip(dgui::Canvas& canvas, const dgui::Context& context,
                           const scene_viewport::OverlayFrame& frame,
                           const ViewportEntityMarker& hovered) -> Result<void> {
        if (hovered.kind == ViewportEntityMarkerKind::ReflectionProbe) {
            const auto selected = domain_->SceneEdit().SelectedSceneIds();
            if (std::ranges::find(selected, hovered.entityId) != selected.end())
                return Result<void>::Ok(); // Its persistent name already identifies it.
        }
        const auto* world = domain_->SceneWorld();
        const auto entity = world->FindBySceneId(hovered.entityId);
        const std::string name = entity ? world->GetName(*entity) : std::string{};
        if (!name.empty()) {
            const std::string id = "editor.viewport.marker." + std::to_string(frame.slot) + "." +
                                   core::FormatGuid(hovered.entityId);
            DUCT_TRY_ASSIGN(const bool ready, editor_widgets::TooltipReady(context, {id}, true));
            if (!ready)
                return Result<void>::Ok();
            const editor_widgets::TooltipMetrics metrics{
                .minimumWidth = 0, .maximumWidth = 280, .height = 26};
            DUCT_TRY_ASSIGN(const auto rect, editor_widgets::PositionTooltip(
                                                 canvas, {.title = name}, hovered.rect,
                                                 frame.imageRect, tooltip_, metrics, scale_));
            DUCT_TRY(editor_widgets::Tooltip(canvas,
                                             {.rect = rect, .title = name, .elideText = true},
                                             tooltip_, metrics, scale_));
        }
        return Result<void>::Ok();
    }
    DomainSession* domain_ = nullptr;
    const app::EngineContext* engine_ = nullptr;
    float deltaSeconds_ = 0.0F;
    const profiler::Overlay* stats_ = nullptr;
    ui_runtime::LayoutScale scale_;
    scene_viewport::Style style_{};
    editor_widgets::TooltipStyle tooltip_{};
};

} // namespace

auto BuildSceneProductUnitsStyle(const ProductPalette& palette) -> SceneProductUnitsStyle {
    return {.toolbox = BuildToolboxStyle(palette),
            .viewport = BuildViewportStyle(palette),
            .hierarchy = BuildHierarchyStyle(palette),
            .inspector = BuildInspectorStyle(palette),
            .assetBrowser = BuildAssetBrowserStyle(palette),
            .workTray = BuildWorkTrayStyle(palette)};
}

auto ComposeSceneProductUnits(const SceneProductUnitsDesc& desc)
    -> Result<SceneProductUnitsResult> {
    if (desc.engine == nullptr || desc.engine->window == nullptr || desc.domain == nullptr ||
        desc.frame == nullptr || desc.typography == nullptr || desc.geometry == nullptr ||
        desc.scene == nullptr || !std::isfinite(desc.uiScale.Value()) ||
        desc.uiScale.Value() <= 0.0F || !IsFiniteNonEmptyRect(desc.geometry->scopes.viewport) ||
        !std::isfinite(desc.frameDeltaSeconds) || desc.frameDeltaSeconds < 0.0F) {
        return Result<SceneProductUnitsResult>::Err(
            ErrorCode::InvalidData,
            "Scene product units require a window, solved geometry, and live projections",
            ErrorSubsystem::Editor);
    }

    SceneProductUnitsResult result{
        .nextToolRailScrollOffset = desc.toolRailScrollOffset,
        .contextDeckTool = std::nullopt,
    };
    DUCT_TRY_ASSIGN(auto canvas, dgui::Canvas::Create(*desc.frame));
    if (desc.geometry->scopes.toolStation.has_value()) {
        if (!IsFiniteNonEmptyRect(*desc.geometry->scopes.toolStation)) {
            return Result<SceneProductUnitsResult>::Err(
                ErrorCode::InvalidData, "Tool Station requires finite solved geometry",
                ErrorSubsystem::Editor);
        }
        DUCT_TRY_ASSIGN(auto foreground,
                        dgui::Canvas::Create(*desc.frame, dgui::CanvasLayer::Foreground));
        DUCT_TRY_ASSIGN(
            auto toolbox,
            DrawToolbox(canvas, foreground, desc.frame->Context(),
                        {.contentRect = ToDguiRect(*desc.geometry->scopes.toolStation),
                         .model = desc.controls.toolbox,
                         .fonts = {.panelTitle = desc.typography->panelTitle,
                                   .deckSectionTitle = desc.typography->deckSectionTitle,
                                   .body = desc.typography->body,
                                   .annotation = desc.typography->annotation},
                         .style = desc.style.toolbox,
                         .input = desc.input,
                         .uiScale = desc.uiScale,
                         .toolRailScrollOffset = desc.toolRailScrollOffset,
                         .interactionEnabled = desc.interactionEnabled}));
        result.toolboxIntents = std::move(toolbox.intents);
        result.nextToolRailScrollOffset = toolbox.nextToolRailScrollOffset;
        result.contextDeckTool = toolbox.contextDeckTool;
    }

    DUCT_TRY(ComposeSceneViewport(desc, ToDguiRect(desc.geometry->scopes.viewport), result));
    return Result<SceneProductUnitsResult>::Ok(std::move(result));
}

auto ComposeSceneViewport(const SceneProductUnitsDesc& desc, dgui::Rect rect,
                          SceneProductUnitsResult& result) -> Result<void> {
    DUCT_TRY_ASSIGN(auto canvas, dgui::Canvas::Create(*desc.frame));
    auto scene = desc.scene->View();
    DUCT_TRY_ASSIGN(auto iconsCommand,
                    desc.domain->Commands().Find("duct.command.view.show.icons"));
    DUCT_TRY_ASSIGN(auto iconsAvailability, desc.domain->Commands().CanExecute(iconsCommand, {}));
    DUCT_TRY_ASSIGN(auto gridCommand, desc.domain->Commands().Find("duct.command.view.show.grid"));
    DUCT_TRY_ASSIGN(auto gridAvailability, desc.domain->Commands().CanExecute(gridCommand, {}));
    scene.viewport.gridControlEnabled = gridAvailability.executable;
    DUCT_TRY_ASSIGN(auto boundsCommand,
                    desc.domain->Commands().Find("duct.command.view.show.bounds"));
    DUCT_TRY_ASSIGN(auto boundsAvailability, desc.domain->Commands().CanExecute(boundsCommand, {}));
    scene.viewport.boundsControlEnabled = boundsAvailability.executable;
    scene.viewport.boundsDisabledReason = boundsAvailability.reason;
    DUCT_TRY_ASSIGN(auto volumeBoundsCommand,
                    desc.domain->Commands().Find("duct.command.view.show.volume_bounds"));
    DUCT_TRY_ASSIGN(auto volumeBoundsAvailability,
                    desc.domain->Commands().CanExecute(volumeBoundsCommand, {}));
    scene.viewport.volumeBoundsControlEnabled = volumeBoundsAvailability.executable;
    scene.viewport.volumeBoundsDisabledReason = volumeBoundsAvailability.reason;
    scene.viewport.iconsControlEnabled = iconsAvailability.executable;
    scene.viewport.iconsDisabledReason = iconsAvailability.reason;
    DUCT_TRY_ASSIGN(auto previewsCommand,
                    desc.domain->Commands().Find("duct.command.view.show.reflection_probes"));
    DUCT_TRY_ASSIGN(auto previewsAvailability,
                    desc.domain->Commands().CanExecute(previewsCommand, {}));
    scene.viewport.reflectionProbesControlEnabled = previewsAvailability.executable;
    DUCT_TRY_ASSIGN(auto volumesCommand,
                    desc.domain->Commands().Find("duct.command.view.show.irradiance_volumes"));
    DUCT_TRY_ASSIGN(auto volumesAvailability,
                    desc.domain->Commands().CanExecute(volumesCommand, {}));
    scene.viewport.irradianceVolumesControlEnabled = volumesAvailability.executable;
    for (std::size_t slot = 0; slot < kViewportSlotCount; ++slot) {
        scene.viewport.gridVisible[slot] = desc.domain->Viewport().GridVisible(slot);
        scene.viewport.boundsVisible[slot] = desc.domain->Viewport().BoundsVisible(slot);
        scene.viewport.volumeBoundsVisible[slot] =
            desc.domain->Viewport().VolumeBoundsVisible(slot);
        scene.viewport.iconsVisible[slot] = desc.domain->Viewport().IconsVisible(slot);
        scene.viewport.reflectionProbesVisible[slot] =
            desc.domain->Viewport().ReflectionProbesVisible(slot);
        scene.viewport.irradianceVolumesVisible[slot] =
            desc.domain->Viewport().IrradianceVolumesVisible(slot);
    }
    std::array<scene_viewport::TextureSlot, kViewportSlotCount> textures{};
    std::copy(scene.textures.begin(), scene.textures.end(), textures.begin());
    SceneViewportOverlay overlay{
        *desc.domain,
        *desc.engine,
        desc.frameDeltaSeconds,
        desc.statsOverlay,
        desc.uiScale,
        desc.style.viewport,
        {.bodyFont = desc.typography->body,
         .annotationFont = desc.typography->annotation,
         // Viewport labels use the translucent viewport shell, not
         // the opaque tool-rail tooltip background.
         .surface = dgui::WithAlpha(desc.style.toolbox.contextDeck.surfaceSelected, 153),
         .border = 0,
         .title = desc.style.viewport.text}};
    DUCT_TRY_ASSIGN(
        auto viewport,
        scene_viewport::DrawPane(
            canvas, {.contentRect = rect,
                     .mode = scene_viewport::PaneMode::Product,
                     .metrics = {.cellGap = scene_viewport::PaneMetrics::kCellGap,
                                 .minimumCellSize = scene_viewport::PaneMetrics::kMinimumCellSize},
                     .splitRatios = desc.domain->Viewport().SplitRatios(),
                     .splitterGesture = desc.domain->Viewport().SplitterGesture(),
                     .model = scene.viewport,
                     .fonts = {.body = desc.typography->body},
                     .style = desc.style.viewport,
                     .textures = textures,
                     .uiScale = desc.uiScale,
                     .input = desc.input,
                     .interactionEnabled = desc.interactionEnabled,
                     .focused = desc.viewportFocused,
                     .context = &desc.frame->Context(),
                     .overlay = &overlay}));
    result.viewportIntents = std::move(viewport.intents);
    for (const auto& intent : result.viewportIntents) {
        if (const auto* drop = std::get_if<scene_viewport::DropAssetIntoSceneIntent>(&intent)) {
            DUCT_TRY(desc.domain->Viewport().Activate(drop->slot));
        }
    }
    if (viewport.geometry.visible && viewport.geometry.imageRect.Width() > 0.0F &&
        viewport.geometry.imageRect.Height() > 0.0F) {
        DUCT_TRY(
            dgui::ObserveInputScope(desc.frame->Context(), {.id = {"editor.viewport"},
                                                            .rect = viewport.geometry.imageRect,
                                                            .enabled = desc.interactionEnabled}));
        for (std::size_t slot = 0; slot < viewport.viewCount; ++slot) {
            const auto& cell = viewport.cells[slot];
            DUCT_TRY_ASSIGN(const auto pointerOwned,
                            dgui::QueryPointerHover(desc.frame->Context(), cell.imageRect));
            DUCT_TRY(
                desc.domain->Viewport().ObserveViewportPane(slot, desc.engine->window->Id(), cell));
            DUCT_TRY(desc.domain->ApplyViewportPointerSelection(
                {.imageRect = cell.imageRect,
                 .dpiScale = cell.dpiScale,
                 .iconScale = desc.uiScale.Value(),
                 .input = desc.input,
                 .interactionEnabled = desc.interactionEnabled,
                 .pointerOwned = pointerOwned,
                 .chromeClaimed = viewport.chromePointerClaimed,
                 .scenePreviewAvailable =
                     textures[slot].state == scene_viewport::TextureState::Valid,
                 .gizmoClaim = viewport.overlayClaims[slot],
                 .slot = slot}));
            if (!viewport.chromePointerClaimed && desc.viewportContextMenuAt &&
                !cell.ContainsSplitter(*desc.viewportContextMenuAt) &&
                dgui::ContainsPoint(cell.imageRect, *desc.viewportContextMenuAt)) {
                auto contextInput = desc.input;
                contextInput.pointerPosition = *desc.viewportContextMenuAt;
                DUCT_TRY_ASSIGN(
                    result.viewportContextSelection,
                    desc.domain->ApplyViewportContextSelection({.imageRect = cell.imageRect,
                                                                .dpiScale = cell.dpiScale,
                                                                .iconScale = desc.uiScale.Value(),
                                                                .input = contextInput,
                                                                .slot = slot}));
                result.viewportContextMenuAt = desc.viewportContextMenuAt;
            }
        }
    }
    return Result<void>::Ok();
}

} // namespace duct::editor
