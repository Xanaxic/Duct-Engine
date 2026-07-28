#include "editor_ui_preview_layout.h"

#include "engine/core/error/error_code.h"

#include <algorithm>
#include <cmath>

namespace duct::editor {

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
    const float fixedWidth =
        metrics.toolRailWidth + metrics.contextDeckWidth + metrics.rightPanelWidth;
    const float fixedHeight = metrics.titleBarHeight + metrics.globalToolbarHeight +
                              metrics.contextToolbarHeight + metrics.workTrayHeight +
                              metrics.statusBarHeight;
    if (!std::isfinite(logicalWidth) || !std::isfinite(logicalHeight) ||
        logicalWidth <= fixedWidth || logicalHeight <= fixedHeight) {
        return Result<EditorUiPreviewLayout>::Err(
            ErrorCode::InvalidData,
            "Editor UI preview requires a finite window larger than its fixed layout regions",
            ErrorSubsystem::Editor);
    }

    const float workspaceY =
        metrics.titleBarHeight + metrics.globalToolbarHeight + metrics.contextToolbarHeight;
    const float statusY = logicalHeight - metrics.statusBarHeight;
    const float trayY = statusY - metrics.workTrayHeight;
    const float contentHeight = trayY - workspaceY;
    const float viewportX = metrics.toolRailWidth + metrics.contextDeckWidth;
    const float rightX = logicalWidth - metrics.rightPanelWidth;
    const float viewportWidth = rightX - viewportX;
    const float sceneHeight = std::max(0.0F, (contentHeight - metrics.rightPanelSplitterHeight) *
                                                 metrics.scenePanelRatio);
    const float inspectorY = workspaceY + sceneHeight + metrics.rightPanelSplitterHeight;

    EditorUiPreviewLayout layout;
    layout.titleBar = {0.0F, 0.0F, logicalWidth, metrics.titleBarHeight};
    layout.globalToolbar = {0.0F, metrics.titleBarHeight, logicalWidth,
                            metrics.globalToolbarHeight};
    layout.contextToolbar = {0.0F, metrics.titleBarHeight + metrics.globalToolbarHeight,
                             logicalWidth, metrics.contextToolbarHeight};
    layout.toolRail = {0.0F, workspaceY, metrics.toolRailWidth,
                       contentHeight + metrics.workTrayHeight};
    layout.contextDeck = {metrics.toolRailWidth, workspaceY, metrics.contextDeckWidth,
                          contentHeight};
    layout.viewport = {viewportX, workspaceY, viewportWidth, contentHeight};
    auto cellsResult =
        BuildEditorUiPreviewViewportCells(layout.viewport, metrics.viewportCellGap);
    if (cellsResult.IsErr()) {
        return Result<EditorUiPreviewLayout>::Err(std::move(cellsResult).TakeError());
    }
    layout.viewportCells = cellsResult.Unwrap();
    layout.viewportToolbar = {viewportX, workspaceY, viewportWidth, metrics.viewportToolbarHeight};
    layout.scenePanel = {rightX, workspaceY, metrics.rightPanelWidth, sceneHeight};
    layout.rightPanelSplitter = {rightX, workspaceY + sceneHeight, metrics.rightPanelWidth,
                                 metrics.rightPanelSplitterHeight};
    layout.contextInspector = {rightX, inspectorY, metrics.rightPanelWidth, trayY - inspectorY};
    // The reference HTML deliberately spans the tray across context deck, viewport, and right side.
    layout.workTray = {metrics.toolRailWidth, trayY, logicalWidth - metrics.toolRailWidth,
                       metrics.workTrayHeight};
    layout.statusBar = {0.0F, statusY, logicalWidth, metrics.statusBarHeight};
    return Result<EditorUiPreviewLayout>::Ok(layout);
}

} // namespace duct::editor
