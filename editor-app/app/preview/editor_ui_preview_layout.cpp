#include "editor_ui_preview_layout.h"

#include "engine/core/error/error_code.h"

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

auto BuildEditorUiPreviewViewportCells(const EditorUiPreviewRect& viewport, float gap)
    -> Result<std::array<EditorUiPreviewRect, 4>> {
    using Cells = std::array<EditorUiPreviewRect, 4>;
    if (!std::isfinite(viewport.width) || !std::isfinite(viewport.height) || !std::isfinite(gap) ||
        gap < 0.0F || viewport.width <= gap || viewport.height <= gap) {
        return Result<Cells>::Err(
            ErrorCode::InvalidData,
            "Editor UI preview viewport must be finite and larger than the quad-split gap",
            ErrorSubsystem::Editor);
    }
    const float cellWidth = (viewport.width - gap) * 0.5F;
    const float cellHeight = (viewport.height - gap) * 0.5F;
    const float rightX = viewport.x + cellWidth + gap;
    const float bottomY = viewport.y + cellHeight + gap;
    return Result<Cells>::Ok(Cells{
        EditorUiPreviewRect{viewport.x, viewport.y, cellWidth, cellHeight},
        EditorUiPreviewRect{rightX, viewport.y, cellWidth, cellHeight},
        EditorUiPreviewRect{viewport.x, bottomY, cellWidth, cellHeight},
        EditorUiPreviewRect{rightX, bottomY, cellWidth, cellHeight},
    });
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
    auto cellsResult = BuildEditorUiPreviewViewportCells(layout.viewport, metrics.viewportCellGap);
    if (cellsResult.IsErr()) {
        return Result<EditorUiPreviewLayout>::Err(std::move(cellsResult).TakeError());
    }
    layout.viewportCells = cellsResult.Unwrap();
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
