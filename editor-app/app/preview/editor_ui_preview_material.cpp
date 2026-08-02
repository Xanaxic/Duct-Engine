#include "editor_ui_preview_material.h"

#include "editor_ui_preview_session.h"
#include "engine/core/error/error_code.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <ranges>
#include <string_view>
#include <utility>

namespace duct::editor {

namespace {

constexpr std::array<EditorMaterialNodeCategoryModel, 4> kNodeCategories{
    EditorMaterialNodeCategoryModel{.label = "Inputs", .count = "12"},
    EditorMaterialNodeCategoryModel{.label = "Textures", .count = "8"},
    EditorMaterialNodeCategoryModel{.label = "Math", .count = "24"},
    EditorMaterialNodeCategoryModel{.label = "Utility", .count = "11"},
};

constexpr std::array<std::string_view, 3> kOutputDetails{
    "Base Color",
    "Roughness   0.42",
    "Metallic      0.78",
};

constexpr std::array<EditorMaterialNodeModel, 3> kNodes{
    EditorMaterialNodeModel{.stableId = "preview.material.node.painted-steel-texture",
                            .title = "Painted Steel Texture",
                            .subtitle = "RGBA · sRGB",
                            .status = "Graph Node · Compiled",
                            .type = "Texture2D",
                            .preview = "Enabled"},
    EditorMaterialNodeModel{.stableId = "preview.material.node.multiply",
                            .title = "Multiply",
                            .subtitle = "A × B",
                            .status = "Graph Node · Compiled",
                            .type = "Float3",
                            .preview = "Enabled"},
    EditorMaterialNodeModel{.stableId = "preview.material.node.output",
                            .title = "Material Output",
                            .subtitle = "Standard PBR",
                            .status = "Graph Node · Compiled",
                            .type = "Material",
                            .preview = "Surface",
                            .detailLines = kOutputDetails},
};

constexpr std::array<EditorMaterialParameterModel, 5> kParameters{
    EditorMaterialParameterModel{.label = "Base Color", .value = "Texture"},
    EditorMaterialParameterModel{.label = "Roughness", .value = "0.42"},
    EditorMaterialParameterModel{.label = "Metallic", .value = "0.78"},
    EditorMaterialParameterModel{.label = "Normal", .value = "Enabled"},
    EditorMaterialParameterModel{.label = "UV Scale", .value = "1.00"},
};

[[nodiscard]] auto NodeIndex(std::string_view stableId) noexcept -> std::size_t {
    const auto found = std::ranges::find(kNodes, stableId, &EditorMaterialNodeModel::stableId);
    return found == kNodes.end() ? kNodes.size()
                                 : static_cast<std::size_t>(std::distance(kNodes.begin(), found));
}

[[nodiscard]] auto ValidatePreviewMaterialState(const EditorUiPreviewWorkspaceState& state)
    -> Result<void> {
    if (state.materialView > static_cast<std::size_t>(EditorMaterialWorkspaceView::Preview) ||
        state.materialTool >= kEditorMaterialWorkspaceToolCount ||
        state.materialNode >= kNodes.size()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Editor preview material state is outside its supported domain",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

} // namespace

auto BuildEditorUiPreviewMaterialWorkspaceModel(const EditorUiPreviewWorkspaceState& state)
    -> Result<EditorMaterialWorkspaceModel> {
    auto stateValid = ValidatePreviewMaterialState(state);
    if (stateValid.IsErr()) {
        return Result<EditorMaterialWorkspaceModel>::Err(std::move(stateValid).TakeError());
    }
    EditorMaterialWorkspaceModel model{
        .materialName = "M_PaintedSteel_Worn",
        .toolbarStatus = "SURFACE · STANDARD PBR",
        .compileStatus = "COMPILED · 0 ERRORS",
        .graphStats = "3 nodes · 2 links · 7 instructions",
        .domain = "Surface",
        .blendMode = "Opaque",
        .view = static_cast<EditorMaterialWorkspaceView>(state.materialView),
        .tool = static_cast<EditorMaterialWorkspaceTool>(state.materialTool),
        .selectedNodeId = kNodes[state.materialNode].stableId,
        .nodeCategories = kNodeCategories,
        .nodes = kNodes,
        .parameters = kParameters,
        .livePreview = state.materialLivePreview,
        .twoSided = state.materialTwoSided,
    };
    auto valid = ValidateEditorMaterialWorkspaceModel(model);
    if (valid.IsErr()) {
        return Result<EditorMaterialWorkspaceModel>::Err(std::move(valid).TakeError());
    }
    return Result<EditorMaterialWorkspaceModel>::Ok(model);
}

auto ApplyEditorUiPreviewMaterialWorkspaceResult(EditorUiPreviewWorkspaceState& state,
                                                 const EditorMaterialWorkspaceResult& result)
    -> Result<void> {
    auto next = state;
    for (const EditorMaterialWorkspaceIntent& intent : result.intents) {
        if (const auto* view = std::get_if<EditorSetMaterialWorkspaceViewIntent>(&intent)) {
            if (!IsValidEditorMaterialWorkspaceView(view->view)) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Material workspace returned an invalid view intent",
                                         ErrorSubsystem::Editor);
            }
            next.materialView = static_cast<std::size_t>(view->view);
        } else if (const auto* tool = std::get_if<EditorSetMaterialWorkspaceToolIntent>(&intent)) {
            if (!IsValidEditorMaterialWorkspaceTool(tool->tool)) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Material workspace returned an invalid tool intent",
                                         ErrorSubsystem::Editor);
            }
            next.materialTool = static_cast<std::size_t>(tool->tool);
        } else if (const auto* selected = std::get_if<EditorSelectMaterialNodeIntent>(&intent)) {
            const std::size_t index = NodeIndex(selected->stableId);
            if (index == kNodes.size()) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Material workspace returned an unknown node intent",
                                         ErrorSubsystem::Editor);
            }
            next.materialNode = index;
        } else if (const auto* option =
                       std::get_if<EditorSetMaterialWorkspaceOptionIntent>(&intent)) {
            switch (option->option) {
            case EditorMaterialWorkspaceOption::LivePreview:
                next.materialLivePreview = option->enabled;
                break;
            case EditorMaterialWorkspaceOption::TwoSided:
                next.materialTwoSided = option->enabled;
                break;
            default:
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Material workspace returned an invalid option intent",
                                         ErrorSubsystem::Editor);
            }
        }
    }
    auto valid = ValidatePreviewMaterialState(next);
    if (valid.IsErr()) {
        return valid;
    }
    state = std::move(next);
    return Result<void>::Ok();
}

} // namespace duct::editor
