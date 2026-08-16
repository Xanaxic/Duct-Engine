#include "engine/ui/editor_surfaces/editor_workspace_host_surface.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <cmath>
#include <cstddef>
#include <string>
#include <utility>

namespace duct::editor {

namespace {

[[nodiscard]] auto Color(const dgui::DguiContext& context, ui_theme::UiColorRole role) noexcept
    -> dgui::DguiColor {
    return dgui::PackColor(context.Ui()->theme->Current()->colors[static_cast<std::size_t>(role)]);
}

} // namespace

auto BuildEditorWorkspaceHostSurfaceLayout(const EditorWorkspaceHostSurfaceDesc& desc)
    -> Result<EditorWorkspaceHostSurfaceLayout> {
    const float stripHeight = desc.tabStrip.metrics.height * desc.tabStrip.scale;
    if (!desc.id.IsValid() || !dgui::IsFiniteNonEmptyRect(desc.rect) ||
        !std::isfinite(stripHeight) || stripHeight <= 0.0F || stripHeight >= desc.rect.Height()) {
        return Result<EditorWorkspaceHostSurfaceLayout>::Err(
            ErrorCode::InvalidData,
            "Workspace host surface requires valid identity and fitting tab strip",
            ErrorSubsystem::Editor);
    }
    if (desc.tabStrip.activeTab.has_value() != !desc.tabStrip.tabs.empty()) {
        return Result<EditorWorkspaceHostSurfaceLayout>::Err(
            ErrorCode::InvalidData,
            "Workspace host tab membership and active selection are inconsistent",
            ErrorSubsystem::Editor);
    }

    auto columnResult = dgui::Column(desc.rect);
    if (columnResult.IsErr()) {
        return Result<EditorWorkspaceHostSurfaceLayout>::Err(
            ErrorCode::InvalidData,
            "Workspace host surface requires valid identity and fitting tab strip",
            ErrorSubsystem::Editor);
    }
    auto column = std::move(columnResult).Unwrap();
    auto tabStripResult = column.Take(stripHeight);
    if (tabStripResult.IsErr()) {
        return Result<EditorWorkspaceHostSurfaceLayout>::Err(
            ErrorCode::InvalidData,
            "Workspace host surface requires valid identity and fitting tab strip",
            ErrorSubsystem::Editor);
    }
    return Result<EditorWorkspaceHostSurfaceLayout>::Ok({
        .tabStripRect = std::move(tabStripResult).Unwrap(),
        .contentRect = column.Remaining(),
        .empty = desc.tabStrip.tabs.empty(),
    });
}

auto DrawEditorWorkspaceHostSurface(const dgui::DguiContext& context, dgui::DguiCanvas& canvas,
                                    const EditorWorkspaceHostSurfaceDesc& desc)
    -> Result<EditorWorkspaceHostSurfaceResult> {
    if (!context.IsActive() || context.Ui() == nullptr || context.Ui()->theme == nullptr ||
        context.Ui()->theme->Current() == nullptr ||
        canvas.Layer() != dgui::DguiCanvasLayer::Window ||
        canvas.HostFrameSerial() != context.HostFrameSerial()) {
        return Result<EditorWorkspaceHostSurfaceResult>::Err(
            ErrorCode::InvalidState,
            "Workspace host surface requires a same-frame canvas and theme",
            ErrorSubsystem::Editor);
    }
    auto layoutResult = BuildEditorWorkspaceHostSurfaceLayout(desc);
    if (layoutResult.IsErr()) {
        return Result<EditorWorkspaceHostSurfaceResult>::Err(std::move(layoutResult).TakeError());
    }
    EditorWorkspaceHostSurfaceResult result{.layout = layoutResult.Unwrap()};
    auto fill = canvas.AddRectFilled(result.layout.contentRect.min, result.layout.contentRect.max,
                                     Color(context, ui_theme::UiColorRole::SurfaceCanvas));
    if (fill.IsErr()) {
        return Result<EditorWorkspaceHostSurfaceResult>::Err(std::move(fill).TakeError());
    }

    auto tabDesc = desc.tabStrip;
    tabDesc.id = {.value = "workspace-tabs"};
    tabDesc.rect = result.layout.tabStripRect;
    tabDesc.primaryHost = desc.primaryHost;
    auto idScope = dgui::DguiIdScope::Begin(context, desc.id);
    if (idScope.IsErr()) {
        return Result<EditorWorkspaceHostSurfaceResult>::Err(std::move(idScope).TakeError());
    }
    auto scope = std::move(idScope).Unwrap();
    auto tabs = editor_widgets::DuctWorkspaceTabStrip(context, canvas, tabDesc);
    if (tabs.IsErr()) {
        return Result<EditorWorkspaceHostSurfaceResult>::Err(std::move(tabs).TakeError());
    }
    result.tabStrip = std::move(tabs).Unwrap();

    if (result.layout.empty) {
        auto empty = DrawEditorWorkspaceEmptySurface(
            context, canvas,
            EditorWorkspaceEmptySurfaceDesc{
                .id = {.value = "empty-workspace-host"},
                .rect = result.layout.contentRect,
                .input = desc.tabStrip.input,
                .restoreSceneAvailable = desc.restoreSceneAvailable,
                .restoreAllAvailable = desc.restoreAllAvailable,
                .workspaceDragActive =
                    desc.tabStrip.drag.has_value() && desc.tabStrip.drag->acceptsDrop,
                .interactionEnabled = desc.tabStrip.interactionEnabled,
                .scale = desc.tabStrip.scale,
            });
        if (empty.IsErr()) {
            return Result<EditorWorkspaceHostSurfaceResult>::Err(std::move(empty).TakeError());
        }
        result.empty = std::move(empty).Unwrap();
    }
    auto ended = scope.End();
    if (ended.IsErr()) {
        return Result<EditorWorkspaceHostSurfaceResult>::Err(std::move(ended).TakeError());
    }
    return Result<EditorWorkspaceHostSurfaceResult>::Ok(std::move(result));
}

} // namespace duct::editor
