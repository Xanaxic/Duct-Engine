#pragma once

#include "engine/core/error/result.h"

#include <array>

namespace duct::editor {

struct EditorUiPreviewRect {
    float x = 0.0F;
    float y = 0.0F;
    float width = 0.0F;
    float height = 0.0F;
};

struct EditorUiPreviewPoint {
    float x = 0.0F;
    float y = 0.0F;
};

class EditorUiPreviewCoordinateSpace {
  public:
    [[nodiscard]] static auto Create(float scale) -> Result<EditorUiPreviewCoordinateSpace>;

    [[nodiscard]] auto ToOutput(float value) const noexcept -> float;
    [[nodiscard]] auto ToOutput(EditorUiPreviewPoint point) const noexcept -> EditorUiPreviewPoint;
    [[nodiscard]] auto ToOutput(const EditorUiPreviewRect& rect) const noexcept
        -> EditorUiPreviewRect;

  private:
    explicit EditorUiPreviewCoordinateSpace(float scale) noexcept : scale_(scale) {}

    float scale_ = 1.0F;
};

struct EditorUiPreviewMetrics {
    float titleBarHeight = 44.0F;
    float globalToolbarHeight = 34.0F;
    float contextToolbarTopGap = 1.0F;
    float workspaceGap = 4.0F;
    float contextToolbarHeight = 31.0F;
    float contextToolbarBottomGap = 2.0F;
    float toolRailWidth = 33.0F;
    float contextDeckWidth = 226.0F;
    float rightPanelWidth = 334.0F;
    float workTrayHeight = 29.0F;
    float statusBarHeight = 22.0F;
    float viewportToolbarHeight = 28.0F;
    float viewportCellGap = 2.0F;
    float rightPanelSplitterHeight = 4.0F;
    float scenePanelRatio = 0.32F;
};

struct EditorUiPreviewLayout {
    EditorUiPreviewRect titleBar;
    EditorUiPreviewRect globalToolbar;
    EditorUiPreviewRect workspaceBackground;
    EditorUiPreviewRect contextToolbar;
    EditorUiPreviewRect toolRail;
    EditorUiPreviewRect contextDeck;
    EditorUiPreviewRect viewport;
    // Quad split of `viewport`: top-left, top-right, bottom-left, bottom-right.
    // Always populated; the Scene page picks between `viewport` and these cells.
    std::array<EditorUiPreviewRect, 4> viewportCells{};
    // Retained for the Materials / Animation / Profiler pages, which still draw a
    // header bar over their canvas.  The Scene viewport no longer uses it: its
    // controls are overlays on the rendered image instead of a second chrome layer.
    EditorUiPreviewRect viewportToolbar;
    EditorUiPreviewRect scenePanel;
    EditorUiPreviewRect rightPanelSplitter;
    EditorUiPreviewRect contextInspector;
    EditorUiPreviewRect workTray;
    EditorUiPreviewRect statusBar;
};

[[nodiscard]] auto ScaleEditorUiPreviewMetrics(const EditorUiPreviewMetrics& metrics, float scale)
    -> Result<EditorUiPreviewMetrics>;

[[nodiscard]] auto
BuildEditorUiPreviewLayout(float logicalWidth, float logicalHeight,
                           const EditorUiPreviewMetrics& metrics = EditorUiPreviewMetrics{})
    -> Result<EditorUiPreviewLayout>;

// Exposed so callers that resize the viewport after layout (e.g. the Scene page
// reclaiming the collapsed context deck) can rebuild the cells instead of shifting
// stale ones.
[[nodiscard]] auto
BuildEditorUiPreviewViewportCells(const EditorUiPreviewRect& viewport,
                                  float gap = EditorUiPreviewMetrics{}.viewportCellGap)
    -> Result<std::array<EditorUiPreviewRect, 4>>;

} // namespace duct::editor
