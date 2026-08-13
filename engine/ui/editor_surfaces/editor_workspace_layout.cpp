#include "engine/ui/editor_surfaces/editor_workspace_layout.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_layout.h"

#include <cmath>
#include <utility>

namespace duct::editor {

namespace {

[[nodiscard]] auto ToDguiRect(const EditorWorkspaceRect& rect) noexcept -> dgui::DguiRect {
    return dgui::DguiRect{
        .min = {.x = rect.x, .y = rect.y},
        .max = {.x = rect.x + rect.width, .y = rect.y + rect.height},
    };
}

[[nodiscard]] auto IsValidRect(const EditorWorkspaceRect& rect) noexcept -> bool {
    return dgui::IsFiniteNonEmptyRect(ToDguiRect(rect));
}

[[nodiscard]] auto IsValidPage(EditorWorkspacePage page) noexcept -> bool {
    return page == EditorWorkspacePage::Scene || page == EditorWorkspacePage::Materials ||
           page == EditorWorkspacePage::Animation || page == EditorWorkspacePage::Profiler;
}

[[nodiscard]] auto ValidateAuthoredLayout(const EditorWorkspaceLayout& layout) -> Result<void> {
    if (!IsValidRect(layout.workspaceBackground) || !IsValidRect(layout.contextToolbar) ||
        !IsValidRect(layout.toolRail) || !IsValidRect(layout.contextDeck) ||
        !IsValidRect(layout.viewport) || !IsValidRect(layout.viewportToolbar) ||
        !IsValidRect(layout.primarySidePanel) || !IsValidRect(layout.sidePanelSplitter) ||
        !IsValidRect(layout.secondarySidePanel) || !IsValidRect(layout.workTray) ||
        !IsValidRect(layout.statusBar)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor Workspace requires valid authored regions",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

} // namespace

auto BuildEditorWorkspaceViewportCells(const EditorWorkspaceRect& viewport, float gap)
    -> Result<std::array<EditorWorkspaceRect, 4>> {
    using Cells = std::array<EditorWorkspaceRect, 4>;
    if (!IsValidRect(viewport) || !std::isfinite(gap) || gap < 0.0F || viewport.width <= gap ||
        viewport.height <= gap) {
        return Result<Cells>::Err(
            ErrorCode::InvalidData,
            "Editor Workspace viewport must be finite and larger than the quad-split gap",
            ErrorSubsystem::Editor);
    }

    const float cellWidth = (viewport.width - gap) * 0.5F;
    const float cellHeight = (viewport.height - gap) * 0.5F;
    const float rightX = viewport.x + cellWidth + gap;
    const float bottomY = viewport.y + cellHeight + gap;
    return Result<Cells>::Ok(Cells{
        EditorWorkspaceRect{viewport.x, viewport.y, cellWidth, cellHeight},
        EditorWorkspaceRect{rightX, viewport.y, cellWidth, cellHeight},
        EditorWorkspaceRect{viewport.x, bottomY, cellWidth, cellHeight},
        EditorWorkspaceRect{rightX, bottomY, cellWidth, cellHeight},
    });
}

auto ResolveEditorWorkspaceLayout(const EditorWorkspaceLayout& authored, EditorWorkspacePage page,
                                  bool sceneContextDeckOpen, float viewportCellGap)
    -> Result<EditorWorkspaceLayout> {
    auto valid = ValidateAuthoredLayout(authored);
    if (valid.IsErr()) {
        return Result<EditorWorkspaceLayout>::Err(std::move(valid).TakeError());
    }
    if (!IsValidPage(page) || !std::isfinite(viewportCellGap) || viewportCellGap < 0.0F) {
        return Result<EditorWorkspaceLayout>::Err(
            ErrorCode::InvalidData, "Editor Workspace requires a valid page and viewport gap",
            ErrorSubsystem::Editor);
    }

    EditorWorkspaceLayout resolved = authored;
    if (page == EditorWorkspacePage::Scene && !sceneContextDeckOpen) {
        const float reclaimedWidth = resolved.viewport.x - resolved.contextDeck.x;
        if (!std::isfinite(reclaimedWidth) || reclaimedWidth <= 0.0F) {
            return Result<EditorWorkspaceLayout>::Err(
                ErrorCode::InvalidData,
                "Collapsed Scene Context Deck must precede the authored viewport",
                ErrorSubsystem::Editor);
        }
        resolved.contextDeck.width = 0.0F;
        resolved.viewport.x = resolved.contextDeck.x;
        resolved.viewport.width += reclaimedWidth;
        resolved.viewportToolbar.x = resolved.contextDeck.x;
        resolved.viewportToolbar.width += reclaimedWidth;
        resolved.workTray.x = resolved.viewport.x;
        resolved.workTray.width = resolved.viewport.width;
    }

    auto cells = BuildEditorWorkspaceViewportCells(resolved.viewport, viewportCellGap);
    if (cells.IsErr()) {
        return Result<EditorWorkspaceLayout>::Err(std::move(cells).TakeError());
    }
    resolved.viewportCells = cells.Unwrap();
    return Result<EditorWorkspaceLayout>::Ok(resolved);
}

} // namespace duct::editor
