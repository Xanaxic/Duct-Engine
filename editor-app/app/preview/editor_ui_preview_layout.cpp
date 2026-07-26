#include "editor_ui_preview_layout.h"

#include "engine/core/error/error_code.h"

#include <algorithm>
#include <cmath>

namespace duct::editor {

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
