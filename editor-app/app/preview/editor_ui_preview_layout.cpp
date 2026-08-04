#include "editor_ui_preview_layout.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/editor_surfaces/editor_workspace_layout.h"

#include <algorithm>
#include <cmath>

namespace duct::editor {

auto EditorUiPreviewCoordinateSpace::Create(float scale) -> Result<EditorUiPreviewCoordinateSpace> {
    if (!std::isfinite(scale) || scale <= 0.0F || scale > 8.0F) {
        return Result<EditorUiPreviewCoordinateSpace>::Err(
            ErrorCode::InvalidData,
            "Editor UI preview coordinate scale must be finite and in (0,8]",
            ErrorSubsystem::Editor);
    }
    return Result<EditorUiPreviewCoordinateSpace>::Ok(EditorUiPreviewCoordinateSpace{scale});
}

auto EditorUiPreviewCoordinateSpace::ToOutput(float value) const noexcept -> float {
    return value * scale_;
}

auto EditorUiPreviewCoordinateSpace::ToOutput(EditorUiPreviewPoint point) const noexcept
    -> EditorUiPreviewPoint {
    return {.x = ToOutput(point.x), .y = ToOutput(point.y)};
}

auto EditorUiPreviewCoordinateSpace::ToOutput(const EditorUiPreviewRect& rect) const noexcept
    -> EditorUiPreviewRect {
    return {
        .x = ToOutput(rect.x),
        .y = ToOutput(rect.y),
        .width = ToOutput(rect.width),
        .height = ToOutput(rect.height),
    };
}

auto ScaleEditorUiPreviewMetrics(const EditorUiPreviewMetrics& metrics, float scale)
    -> Result<EditorUiPreviewMetrics> {
    if (!std::isfinite(scale) || scale <= 0.0F || scale > 8.0F) {
        return Result<EditorUiPreviewMetrics>::Err(
            ErrorCode::InvalidData, "Editor UI preview metric scale must be finite and in (0,8]",
            ErrorSubsystem::Editor);
    }
    EditorUiPreviewMetrics scaled = metrics;
    scaled.titleBarHeight *= scale;
    scaled.globalToolbarHeight *= scale;
    scaled.contextToolbarTopGap *= scale;
    scaled.workspaceGap *= scale;
    scaled.contextToolbarHeight *= scale;
    scaled.contextToolbarBottomGap *= scale;
    scaled.toolRailWidth *= scale;
    scaled.contextDeckWidth *= scale;
    scaled.rightPanelWidth *= scale;
    scaled.workTrayHeight *= scale;
    scaled.statusBarHeight *= scale;
    scaled.viewportToolbarHeight *= scale;
    scaled.viewportCellGap *= scale;
    scaled.rightPanelSplitterHeight *= scale;
    return Result<EditorUiPreviewMetrics>::Ok(scaled);
}

auto BuildEditorUiPreviewLayout(float logicalWidth, float logicalHeight,
                                const EditorUiPreviewMetrics& metrics)
    -> Result<EditorUiPreviewLayout> {
    const float fixedWidth = metrics.toolRailWidth + metrics.contextDeckWidth +
                             metrics.rightPanelWidth + metrics.workspaceGap * 5.0F;
    const float fixedHeight = metrics.titleBarHeight + metrics.globalToolbarHeight +
                              metrics.contextToolbarHeight + metrics.workTrayHeight +
                              metrics.statusBarHeight + metrics.contextToolbarTopGap +
                              metrics.contextToolbarBottomGap + metrics.workspaceGap * 2.0F;
    if (!std::isfinite(logicalWidth) || !std::isfinite(logicalHeight) ||
        logicalWidth <= fixedWidth || logicalHeight <= fixedHeight) {
        return Result<EditorUiPreviewLayout>::Err(
            ErrorCode::InvalidData,
            "Editor UI preview requires a finite window larger than its fixed layout regions",
            ErrorSubsystem::Editor);
    }

    const float globalToolbarBottom = metrics.titleBarHeight + metrics.globalToolbarHeight;
    const float contextToolbarY = globalToolbarBottom + metrics.contextToolbarTopGap;
    const float workspaceY =
        contextToolbarY + metrics.contextToolbarHeight + metrics.contextToolbarBottomGap;
    const float statusY = logicalHeight - metrics.statusBarHeight;
    const float workspaceBottom = statusY - metrics.workspaceGap;
    const float trayY = workspaceBottom - metrics.workTrayHeight;
    const float contentBottom = trayY - metrics.workspaceGap;
    const float contentHeight = contentBottom - workspaceY;
    const float toolRailX = metrics.workspaceGap;
    const float contextDeckX = toolRailX + metrics.toolRailWidth + metrics.workspaceGap;
    const float viewportX = contextDeckX + metrics.contextDeckWidth + metrics.workspaceGap;
    const float rightX = logicalWidth - metrics.workspaceGap - metrics.rightPanelWidth;
    const float viewportRight = rightX - metrics.workspaceGap;
    const float viewportWidth = viewportRight - viewportX;
    const float rightPanelHeight = workspaceBottom - workspaceY;
    const float sceneHeight = std::max(0.0F, (rightPanelHeight - metrics.rightPanelSplitterHeight) *
                                                 metrics.scenePanelRatio);
    const float inspectorY = workspaceY + sceneHeight + metrics.rightPanelSplitterHeight;

    EditorUiPreviewLayout layout;
    layout.titleBar = {0.0F, 0.0F, logicalWidth, metrics.titleBarHeight};
    layout.globalToolbar = {0.0F, metrics.titleBarHeight, logicalWidth,
                            metrics.globalToolbarHeight};
    layout.workspaceBackground = {0.0F, globalToolbarBottom, logicalWidth,
                                  statusY - globalToolbarBottom};
    layout.contextToolbar = {metrics.workspaceGap, contextToolbarY,
                             logicalWidth - metrics.workspaceGap * 2.0F,
                             metrics.contextToolbarHeight};
    layout.toolRail = {toolRailX, workspaceY, metrics.toolRailWidth, workspaceBottom - workspaceY};
    layout.contextDeck = {contextDeckX, workspaceY, metrics.contextDeckWidth,
                          workspaceBottom - workspaceY};
    layout.viewport = {viewportX, workspaceY, viewportWidth, contentHeight};
    auto cellsResult = BuildEditorWorkspaceViewportCells({.x = layout.viewport.x,
                                                          .y = layout.viewport.y,
                                                          .width = layout.viewport.width,
                                                          .height = layout.viewport.height},
                                                         metrics.viewportCellGap);
    if (cellsResult.IsErr()) {
        return Result<EditorUiPreviewLayout>::Err(std::move(cellsResult).TakeError());
    }
    for (std::size_t index = 0; index < layout.viewportCells.size(); ++index) {
        const EditorWorkspaceRect& cell = cellsResult.Unwrap()[index];
        layout.viewportCells[index] = {cell.x, cell.y, cell.width, cell.height};
    }
    layout.viewportToolbar = {viewportX, workspaceY, viewportWidth, metrics.viewportToolbarHeight};
    layout.scenePanel = {rightX, workspaceY, metrics.rightPanelWidth, sceneHeight};
    layout.rightPanelSplitter = {rightX, workspaceY + sceneHeight, metrics.rightPanelWidth,
                                 metrics.rightPanelSplitterHeight};
    layout.contextInspector = {rightX, inspectorY, metrics.rightPanelWidth,
                               workspaceBottom - inspectorY};
    layout.workTray = {viewportX, trayY, viewportWidth, metrics.workTrayHeight};
    layout.statusBar = {0.0F, statusY, logicalWidth, metrics.statusBarHeight};
    return Result<EditorUiPreviewLayout>::Ok(layout);
}

} // namespace duct::editor
