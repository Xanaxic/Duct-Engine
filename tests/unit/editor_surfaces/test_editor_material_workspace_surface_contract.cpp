#include "engine/ui/editor_surfaces/editor_material_workspace_surface.h"

#include <gtest/gtest.h>

#include <array>
#include <variant>

namespace duct::editor::test {
namespace {

constexpr std::array<EditorMaterialNodeCategoryModel, 1> kCategories{
    EditorMaterialNodeCategoryModel{.label = "Inputs", .count = "1"},
};

constexpr std::array<std::string_view, 1> kOutputLines{"Base Color"};

constexpr std::array<EditorMaterialNodeModel, 3> kNodes{
    EditorMaterialNodeModel{.stableId = "texture",
                            .title = "Texture",
                            .subtitle = "RGBA",
                            .status = "Compiled",
                            .type = "Texture2D",
                            .preview = "Enabled"},
    EditorMaterialNodeModel{.stableId = "multiply",
                            .title = "Multiply",
                            .subtitle = "A x B",
                            .status = "Compiled",
                            .type = "Float3",
                            .preview = "Enabled"},
    EditorMaterialNodeModel{.stableId = "output",
                            .title = "Output",
                            .subtitle = "PBR",
                            .status = "Compiled",
                            .type = "Material",
                            .preview = "Surface",
                            .detailLines = kOutputLines},
};

constexpr std::array<EditorMaterialParameterModel, 1> kParameters{
    EditorMaterialParameterModel{.label = "Roughness", .value = "0.42"},
};

[[nodiscard]] auto ValidModel() -> EditorMaterialWorkspaceModel {
    return {.materialName = "M_Test",
            .toolbarStatus = "SURFACE",
            .compileStatus = "COMPILED",
            .graphStats = "3 nodes",
            .domain = "Surface",
            .blendMode = "Opaque",
            .selectedNodeId = "output",
            .nodeCategories = kCategories,
            .nodes = kNodes,
            .parameters = kParameters};
}

TEST(EditorMaterialWorkspaceSurfaceContract, AcceptsTheApprovedThreeSlotModel) {
    const auto model = ValidModel();

    EXPECT_TRUE(ValidateEditorMaterialWorkspaceModel(model).IsOk());
    EXPECT_TRUE(IsValidEditorMaterialWorkspaceView(model.view));
    EXPECT_TRUE(IsValidEditorMaterialWorkspaceTool(model.tool));
}

TEST(EditorMaterialWorkspaceSurfaceContract, RejectsUnknownSelectionAndDuplicateIdentity) {
    auto missingSelection = ValidModel();
    missingSelection.selectedNodeId = "missing";
    EXPECT_TRUE(ValidateEditorMaterialWorkspaceModel(missingSelection).IsErr());

    auto duplicateNodes = kNodes;
    duplicateNodes[1].stableId = duplicateNodes[0].stableId;
    auto duplicateIdentity = ValidModel();
    duplicateIdentity.nodes = duplicateNodes;
    EXPECT_TRUE(ValidateEditorMaterialWorkspaceModel(duplicateIdentity).IsErr());
}

TEST(EditorMaterialWorkspaceSurfaceContract, StoresOwningTypedIntents) {
    const EditorMaterialWorkspaceResult result{
        .intents = {
            EditorSetMaterialWorkspaceViewIntent{EditorMaterialWorkspaceView::Preview},
            EditorSetMaterialWorkspaceToolIntent{EditorMaterialWorkspaceTool::Texture},
            EditorSelectMaterialNodeIntent{.stableId = "multiply"},
            EditorSetMaterialWorkspaceOptionIntent{
                .option = EditorMaterialWorkspaceOption::TwoSided,
                .enabled = true,
            },
        }};

    ASSERT_EQ(result.intents.size(), 4U);
    EXPECT_TRUE(std::holds_alternative<EditorSetMaterialWorkspaceViewIntent>(result.intents[0]));
    EXPECT_TRUE(std::holds_alternative<EditorSetMaterialWorkspaceToolIntent>(result.intents[1]));
    const auto& selected = std::get<EditorSelectMaterialNodeIntent>(result.intents[2]);
    EXPECT_EQ(selected.stableId, "multiply");
    EXPECT_TRUE(std::holds_alternative<EditorSetMaterialWorkspaceOptionIntent>(result.intents[3]));
}

} // namespace
} // namespace duct::editor::test
