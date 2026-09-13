#include "engine/ui/editor_surfaces/editor_workspace_host_surface.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <cmath>
#include <cstddef>
#include <string>
#include <utility>

namespace duct::editor {

namespace {

[[nodiscard]] auto Color(const dgui::Context& context, ui_theme::ColorRole role)
    -> Result<dgui::Color> {
    return context.ResolveColor(role);
}

} // namespace

auto BuildWorkspaceHostSurfaceLayout(const WorkspaceHostSurfaceDesc& desc)
    -> Result<WorkspaceHostSurfaceLayout> {
    const float stripHeight = desc.tabStrip.metrics.height * desc.tabStrip.scale.Value();
    if (!desc.id.IsValid() || !dgui::IsFiniteNonEmptyRect(desc.rect) ||
        !std::isfinite(stripHeight) || stripHeight <= 0.0F || stripHeight >= desc.rect.Height()) {
        return Result<WorkspaceHostSurfaceLayout>::Err(
            ErrorCode::InvalidData,
            "Workspace host surface requires valid identity and fitting tab strip",
            ErrorSubsystem::Editor);
    }
    if (desc.tabStrip.activeTab.has_value() != !desc.tabStrip.tabs.empty()) {
        return Result<WorkspaceHostSurfaceLayout>::Err(
            ErrorCode::InvalidData,
            "Workspace host tab membership and active selection are inconsistent",
            ErrorSubsystem::Editor);
    }

    auto columnResult = dgui::Column(desc.rect);
    if (columnResult.IsErr()) {
        return Result<WorkspaceHostSurfaceLayout>::Err(
            ErrorCode::InvalidData,
            "Workspace host surface requires valid identity and fitting tab strip",
            ErrorSubsystem::Editor);
    }
    auto column = std::move(columnResult).Unwrap();
    auto tabStripResult = column.Take(stripHeight);
    if (tabStripResult.IsErr()) {
        return Result<WorkspaceHostSurfaceLayout>::Err(
            ErrorCode::InvalidData,
            "Workspace host surface requires valid identity and fitting tab strip",
            ErrorSubsystem::Editor);
    }
    return Result<WorkspaceHostSurfaceLayout>::Ok({
        .tabStripRect = std::move(tabStripResult).Unwrap(),
        .contentRect = column.Remaining(),
        .empty = desc.tabStrip.tabs.empty(),
    });
}

auto DrawWorkspaceHostSurface(const dgui::Context& context, dgui::Canvas& canvas,
                              const WorkspaceHostSurfaceDesc& desc)
    -> Result<WorkspaceHostSurfaceResult> {
    if (!context.IsActive() || canvas.Layer() != dgui::CanvasLayer::Window ||
        canvas.HostFrameSerial() != context.HostFrameSerial()) {
        return Result<WorkspaceHostSurfaceResult>::Err(
            ErrorCode::InvalidState,
            "Workspace host surface requires a same-frame canvas and theme",
            ErrorSubsystem::Editor);
    }
    auto layoutResult = BuildWorkspaceHostSurfaceLayout(desc);
    if (layoutResult.IsErr()) {
        return Result<WorkspaceHostSurfaceResult>::Err(std::move(layoutResult).TakeError());
    }
    WorkspaceHostSurfaceResult result{.layout = layoutResult.Unwrap()};
    DUCT_TRY_ASSIGN(const auto fillColor, Color(context, ui_theme::ColorRole::SurfaceCanvas));
    auto fill = canvas.AddRectFilled(result.layout.contentRect.min, result.layout.contentRect.max,
                                     fillColor);
    if (fill.IsErr()) {
        return Result<WorkspaceHostSurfaceResult>::Err(std::move(fill).TakeError());
    }

    auto tabDesc = desc.tabStrip;
    tabDesc.id = {.value = "workspace-tabs"};
    tabDesc.rect = result.layout.tabStripRect;
    tabDesc.primaryHost = desc.primaryHost;
    DUCT_TRY_ASSIGN(auto scope, dgui::IdScope::Begin(context, desc.id));
    auto tabs = editor_widgets::WorkspaceTabStrip(context, canvas, tabDesc);
    if (tabs.IsErr()) {
        return Result<WorkspaceHostSurfaceResult>::Err(std::move(tabs).TakeError());
    }
    result.tabStrip = std::move(tabs).Unwrap();

    if (result.layout.empty) {
        auto empty =
            DrawWorkspaceEmptySurface(context, canvas,
                                      WorkspaceEmptySurfaceDesc{
                                          .id = {.value = "empty-workspace-host"},
                                          .rect = result.layout.contentRect,
                                          .input = desc.tabStrip.input,
                                          .restoreSceneAvailable = desc.restoreSceneAvailable,
                                          .restoreAllAvailable = desc.restoreAllAvailable,
                                          .workspaceDragActive = desc.tabStrip.drag.has_value() &&
                                                                 desc.tabStrip.drag->acceptsDrop,
                                          .interactionEnabled = desc.tabStrip.interactionEnabled,
                                          .scale = desc.tabStrip.scale,
                                      });
        if (empty.IsErr()) {
            return Result<WorkspaceHostSurfaceResult>::Err(std::move(empty).TakeError());
        }
        result.empty = std::move(empty).Unwrap();
    }
    DUCT_TRY(scope.End());
    return Result<WorkspaceHostSurfaceResult>::Ok(std::move(result));
}

} // namespace duct::editor
