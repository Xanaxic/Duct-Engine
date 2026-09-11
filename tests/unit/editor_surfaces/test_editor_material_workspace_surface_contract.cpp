#include "engine/ui/editor_surfaces/editor_material_workspace_surface.h"

#include <gtest/gtest.h>

#include <array>
#include <variant>

namespace duct::editor::test {
namespace {

constexpr std::array<material::NodeCategoryModel, 1> kCategories{
    material::NodeCategoryModel{.label = "Inputs", .count = "1"},
};

constexpr std::array<std::string_view, 1> kOutputLines{"Base Color"};

constexpr std::array<material::NodeModel, 3> kNodes{
    material::NodeModel{.stableId = "texture",
                        .title = "Texture",
                        .subtitle = "RGBA",
                        .status = "Compiled",
                        .type = "Texture2D",
                        .preview = "Enabled"},
    material::NodeModel{.stableId = "multiply",
                        .title = "Multiply",
                        .subtitle = "A x B",
                        .status = "Compiled",
                        .type = "Float3",
                        .preview = "Enabled"},
    material::NodeModel{.stableId = "output",
                        .title = "Output",
                        .subtitle = "PBR",
                        .status = "Compiled",
                        .type = "Material",
                        .preview = "Surface",
                        .detailLines = kOutputLines},
};

constexpr std::array<material::ParameterModel, 1> kParameters{
    material::ParameterModel{.label = "Roughness", .value = "0.42"},
};

[[nodiscard]] auto ValidModel() -> material::WorkspaceModel {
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

    EXPECT_TRUE(material::ValidateWorkspaceModel(model).IsOk());
    EXPECT_TRUE(material::IsValidWorkspaceView(model.view));
    EXPECT_TRUE(material::IsValidWorkspaceTool(model.tool));
}

TEST(EditorMaterialWorkspaceSurfaceContract, RejectsUnknownSelectionAndDuplicateIdentity) {
    auto missingSelection = ValidModel();
    missingSelection.selectedNodeId = "missing";
    EXPECT_TRUE(material::ValidateWorkspaceModel(missingSelection).IsErr());

    auto duplicateNodes = kNodes;
    duplicateNodes[1].stableId = duplicateNodes[0].stableId;
    auto duplicateIdentity = ValidModel();
    duplicateIdentity.nodes = duplicateNodes;
    EXPECT_TRUE(material::ValidateWorkspaceModel(duplicateIdentity).IsErr());
}

TEST(EditorMaterialWorkspaceSurfaceContract, StoresOwningTypedIntents) {
    const material::WorkspaceResult result{
        .intents = {
            material::SetWorkspaceViewIntent{material::WorkspaceView::Preview},
            material::SetWorkspaceToolIntent{material::WorkspaceTool::Texture},
            material::SelectNodeIntent{.stableId = "multiply"},
            material::SetWorkspaceOptionIntent{
                .option = material::WorkspaceOption::TwoSided,
                .enabled = true,
            },
        }};

    ASSERT_EQ(result.intents.size(), 4U);
    EXPECT_TRUE(std::holds_alternative<material::SetWorkspaceViewIntent>(result.intents[0]));
    EXPECT_TRUE(std::holds_alternative<material::SetWorkspaceToolIntent>(result.intents[1]));
    const auto& selected = std::get<material::SelectNodeIntent>(result.intents[2]);
    EXPECT_EQ(selected.stableId, "multiply");
    EXPECT_TRUE(std::holds_alternative<material::SetWorkspaceOptionIntent>(result.intents[3]));
}

} // namespace
} // namespace duct::editor::test
