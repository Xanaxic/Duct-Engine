#include "editor_ui_preview_viewport.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <string_view>
#include <utility>

namespace duct::editor {

namespace {

constexpr std::array kViewportCells{
    EditorSceneViewportCellModel{.stableId = "perspective", .viewLabel = "Perspective"},
    EditorSceneViewportCellModel{.stableId = "top", .viewLabel = "Top"},
    EditorSceneViewportCellModel{.stableId = "front", .viewLabel = "Front"},
    EditorSceneViewportCellModel{.stableId = "side", .viewLabel = "Side"},
};

constexpr std::array<std::string_view, 3> kViewportStats{
    "144 FPS",
    "2.84 M tris",
    "1,126 draws",
};

[[nodiscard]] auto ToSurfaceTransport(EditorUiPreviewTransportState transport)
    -> Result<EditorSceneViewportTransportState> {
    switch (transport) {
    case EditorUiPreviewTransportState::Stopped:
        return Result<EditorSceneViewportTransportState>::Ok(
            EditorSceneViewportTransportState::Stopped);
    case EditorUiPreviewTransportState::Playing:
        return Result<EditorSceneViewportTransportState>::Ok(
            EditorSceneViewportTransportState::Playing);
    case EditorUiPreviewTransportState::Paused:
        return Result<EditorSceneViewportTransportState>::Ok(
            EditorSceneViewportTransportState::Paused);
    default:
        return Result<EditorSceneViewportTransportState>::Err(
            ErrorCode::InvalidState, "Editor preview viewport transport is outside its domain",
            ErrorSubsystem::Editor);
    }
}

[[nodiscard]] auto FindCellIndex(std::string_view stableId) noexcept -> std::size_t {
    const auto found = std::find_if(kViewportCells.begin(), kViewportCells.end(),
                                    [&](const auto& cell) { return cell.stableId == stableId; });
    return found == kViewportCells.end()
               ? kViewportCells.size()
               : static_cast<std::size_t>(std::distance(kViewportCells.begin(), found));
}

[[nodiscard]] auto ToOutputRect(const EditorUiPreviewRect& rect, float scale) noexcept
    -> dgui::DguiRect {
    return {.min = {.x = rect.x * scale, .y = rect.y * scale},
            .max = {.x = (rect.x + rect.width) * scale, .y = (rect.y + rect.height) * scale}};
}

[[nodiscard]] auto BuildOutputLayout(const EditorUiPreviewSceneViewportDesc& desc)
    -> Result<EditorSceneViewportLayout> {
    if (!std::isfinite(desc.uiScale) || desc.uiScale <= 0.0F) {
        return Result<EditorSceneViewportLayout>::Err(
            ErrorCode::InvalidData, "Preview Scene Viewport requires a positive UI scale",
            ErrorSubsystem::Editor);
    }
    EditorSceneViewportLayout layout{
        .viewport = ToOutputRect(desc.logicalViewport, desc.uiScale),
        .occludedBottom = desc.logicalOccludedBottom * desc.uiScale,
    };
    for (std::size_t index = 0; index < layout.cells.size(); ++index) {
        layout.cells[index] = ToOutputRect(desc.logicalCells[index], desc.uiScale);
    }
    auto valid = ValidateEditorSceneViewportLayout(layout);
    if (valid.IsErr()) {
        return Result<EditorSceneViewportLayout>::Err(std::move(valid).TakeError());
    }
    return Result<EditorSceneViewportLayout>::Ok(layout);
}

} // namespace

auto BuildEditorUiPreviewSceneViewportModel(const EditorUiPreviewWorkspaceState& state)
    -> Result<EditorSceneViewportModel> {
    if (state.activeViewportCell >= kViewportCells.size()) {
        return Result<EditorSceneViewportModel>::Err(
            ErrorCode::InvalidState, "Editor preview viewport selection is outside its domain",
            ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(auto transport, ToSurfaceTransport(state.transport));
    const std::size_t activeCell = state.viewportQuad ? state.activeViewportCell : 0U;
    EditorSceneViewportModel model{
        .cells = kViewportCells,
        .activeCellId = kViewportCells[activeCell].stableId,
        .stats = kViewportStats,
        .toolLabel = "SELECT",
        .coordinateSummary = "OBJECT · WORLD  /  Grid 16 cm  Angle 15°",
        .layoutMode = state.viewportQuad ? EditorSceneViewportLayoutMode::Quad
                                         : EditorSceneViewportLayoutMode::Single,
        .transport = transport,
    };
    auto valid = ValidateEditorSceneViewportModel(model);
    if (valid.IsErr()) {
        return Result<EditorSceneViewportModel>::Err(std::move(valid).TakeError());
    }
    return Result<EditorSceneViewportModel>::Ok(model);
}

auto ApplyEditorUiPreviewSceneViewportResult(EditorUiPreviewWorkspaceState& state,
                                             const EditorSceneViewportResult& result)
    -> Result<void> {
    auto next = state;
    for (const EditorSceneViewportIntent& intent : result.intents) {
        if (const auto* layout = std::get_if<EditorSetSceneViewportLayoutIntent>(&intent)) {
            if (!IsValidEditorSceneViewportLayoutMode(layout->mode)) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Scene Viewport returned an invalid layout intent",
                                         ErrorSubsystem::Editor);
            }
            next.viewportQuad = layout->mode == EditorSceneViewportLayoutMode::Quad;
        } else if (const auto* selected =
                       std::get_if<EditorSelectSceneViewportCellIntent>(&intent)) {
            if (!next.viewportQuad) {
                return Result<void>::Err(
                    ErrorCode::InvalidState,
                    "Scene Viewport cannot select a cell while using the single layout",
                    ErrorSubsystem::Editor);
            }
            const std::size_t index = FindCellIndex(selected->stableId);
            if (index == kViewportCells.size()) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Scene Viewport returned an unknown cell intent",
                                         ErrorSubsystem::Editor);
            }
            next.activeViewportCell = index;
        } else if (const auto* transport =
                       std::get_if<EditorRequestSceneViewportTransportIntent>(&intent)) {
            switch (transport->action) {
            case EditorSceneViewportTransportAction::Play:
                next.transport = EditorUiPreviewTransportState::Playing;
                break;
            case EditorSceneViewportTransportAction::Pause:
                if (next.transport == EditorUiPreviewTransportState::Stopped) {
                    return Result<void>::Err(
                        ErrorCode::InvalidState,
                        "Scene Viewport cannot pause a stopped preview transport",
                        ErrorSubsystem::Editor);
                }
                next.transport = EditorUiPreviewTransportState::Paused;
                break;
            case EditorSceneViewportTransportAction::Stop:
                next.transport = EditorUiPreviewTransportState::Stopped;
                break;
            default:
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Scene Viewport returned an invalid transport intent",
                                         ErrorSubsystem::Editor);
            }
        }
    }
    auto valid = BuildEditorUiPreviewSceneViewportModel(next);
    if (valid.IsErr()) {
        return Result<void>::Err(std::move(valid).TakeError());
    }
    state = std::move(next);
    return Result<void>::Ok();
}

auto DrawEditorUiPreviewSceneViewport(dgui::DguiCanvas& canvas,
                                      EditorUiPreviewWorkspaceState& state,
                                      const EditorUiPreviewSceneViewportDesc& desc)
    -> Result<void> {
    DUCT_TRY_ASSIGN(auto model, BuildEditorUiPreviewSceneViewportModel(state));
    DUCT_TRY_ASSIGN(auto layout, BuildOutputLayout(desc));
    DUCT_TRY_ASSIGN(auto result, DrawEditorSceneViewport(
                                     canvas, {.layout = layout,
                                              .model = model,
                                              .fonts = desc.fonts,
                                              .style = desc.style,
                                              .uiScale = desc.uiScale,
                                              .interactionEnabled = desc.interactionEnabled}));
    return ApplyEditorUiPreviewSceneViewportResult(state, result);
}

} // namespace duct::editor
