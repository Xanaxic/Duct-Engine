#include "engine/ui/editor_surfaces/editor_material_workspace_surface.h"

#include <gtest/gtest.h>

#include <array>
#include <variant>

namespace duct::editor::test {
namespace {

constexpr std::array<MaterialNodeCategoryModel, 1> kCategories{
    MaterialNodeCategoryModel{.label = "Inputs", .count = "1"},
};

constexpr std::array<std::string_view, 1> kOutputLines{"Base Color"};

constexpr std::array<MaterialNodeModel, 3> kNodes{
    MaterialNodeModel{.stableId = "texture",
                            .title = "Texture",
                            .subtitle = "RGBA",
                            .status = "Compiled",
                            .type = "Texture2D",
                            .preview = "Enabled"},
    MaterialNodeModel{.stableId = "multiply",
                            .title = "Multiply",
                            .subtitle = "A x B",
                            .status = "Compiled",
                            .type = "Float3",
                            .preview = "Enabled"},
    MaterialNodeModel{.stableId = "output",
                            .title = "Output",
                            .subtitle = "PBR",
                            .status = "Compiled",
                            .type = "Material",
                            .preview = "Surface",
                            .detailLines = kOutputLines},
};

constexpr std::array<MaterialParameterModel, 1> kParameters{
    MaterialParameterModel{.label = "Roughness", .value = "0.42"},
};

[[nodiscard]] auto ValidModel() -> MaterialWorkspaceModel {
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

    EXPECT_TRUE(ValidateMaterialWorkspaceModel(model).IsOk());
    EXPECT_TRUE(IsValidMaterialWorkspaceView(model.view));
    EXPECT_TRUE(IsValidMaterialWorkspaceTool(model.tool));
}

TEST(EditorMaterialWorkspaceSurfaceContract, RejectsUnknownSelectionAndDuplicateIdentity) {
    auto missingSelection = ValidModel();
    missingSelection.selectedNodeId = "missing";
    EXPECT_TRUE(ValidateMaterialWorkspaceModel(missingSelection).IsErr());

    auto duplicateNodes = kNodes;
    duplicateNodes[1].stableId = duplicateNodes[0].stableId;
    auto duplicateIdentity = ValidModel();
    duplicateIdentity.nodes = duplicateNodes;
    EXPECT_TRUE(ValidateMaterialWorkspaceModel(duplicateIdentity).IsErr());
}

TEST(EditorMaterialWorkspaceSurfaceContract, StoresOwningTypedIntents) {
    const MaterialWorkspaceResult result{
        .intents = {
            SetMaterialWorkspaceViewIntent{MaterialWorkspaceView::Preview},
            SetMaterialWorkspaceToolIntent{MaterialWorkspaceTool::Texture},
            SelectMaterialNodeIntent{.stableId = "multiply"},
            SetMaterialWorkspaceOptionIntent{
                .option = MaterialWorkspaceOption::TwoSided,
                .enabled = true,
            },
        }};

    ASSERT_EQ(result.intents.size(), 4U);
    EXPECT_TRUE(std::holds_alternative<SetMaterialWorkspaceViewIntent>(result.intents[0]));
    EXPECT_TRUE(std::holds_alternative<SetMaterialWorkspaceToolIntent>(result.intents[1]));
    const auto& selected = std::get<SelectMaterialNodeIntent>(result.intents[2]);
    EXPECT_EQ(selected.stableId, "multiply");
    EXPECT_TRUE(std::holds_alternative<SetMaterialWorkspaceOptionIntent>(result.intents[3]));
}

} // namespace
} // namespace duct::editor::test
