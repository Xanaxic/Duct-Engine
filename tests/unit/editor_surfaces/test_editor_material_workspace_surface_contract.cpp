#include "engine/ui/editor_surfaces/editor_material_workspace_surface.h"
#include "tests/shared/ui_draw_test_support.h"
#include "tests/support/ui_layout_scale_test_support.h"
#include "tests/unit/dgui/dgui_test_frame.h"

#include <gtest/gtest.h>

#include <algorithm>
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

TEST(EditorMaterialWorkspaceSurfaceContract, ReservedTypeUsesDisabledTriggerWithoutInteraction) {
    dgui::test::ImGuiContextGuard guard(400.0F, 500.0F);
    tests::ui_draw::Context fixture;
    ASSERT_TRUE(fixture.Initialize().IsOk());
    const auto& fonts = fixture.theme.Current()->fonts;
    const material::WorkspaceFonts workspaceFonts{
        .panelTitle = fonts[static_cast<std::size_t>(ui_theme::FontRole::PanelTitle)],
        .body = fonts[static_cast<std::size_t>(ui_theme::FontRole::Body)],
        .annotation = fonts[static_cast<std::size_t>(ui_theme::FontRole::Annotation)],
    };
    auto nodes = kNodes;
    nodes[2].type = "VALUE";
    auto model = ValidModel();
    model.nodes = nodes;
    dgui::Runtime runtime;
    std::vector<dgui::test::LabelDrawCommandRecord> records;
    const auto drawFrame = [&] {
        dgui::test::ImGuiWindowScope window{"reserved material trigger", 400.0F, 500.0F};
        auto frameResult = dgui::test::BeginFrame(runtime, fixture.ui);
        ASSERT_TRUE(frameResult.IsOk());
        auto frame = std::move(frameResult).Unwrap();
        auto canvasResult = dgui::Canvas::Create(frame);
        ASSERT_TRUE(canvasResult.IsOk());
        auto canvas = std::move(canvasResult).Unwrap();
        const auto drawn = material::DrawNodeInspectorPane(
            canvas, frame.Context(),
            {.contentRect = {.min = {10.0F, 30.0F}, .max = {390.0F, 490.0F}},
             .model = model,
             .fonts = workspaceFonts,
             .uiScale = duct::test::MakeLayoutScale()});
        records = dgui::test::RecordWindowLabelDrawCommands("VALUE", workspaceFonts.body.sizePx);
        const auto background =
            frame.Context().ResolveColor(ui_theme::ColorRole::SurfaceControl).Unwrap();
        const auto border = frame.Context().ResolveColor(ui_theme::ColorRole::Border).Unwrap();
        const auto disabled =
            frame.Context().ResolveColor(ui_theme::ColorRole::TextDisabled).Unwrap();
        ASSERT_TRUE(frame.End().IsOk());
        ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
        EXPECT_TRUE(drawn.Unwrap().intents.empty());
        EXPECT_FALSE(dgui::test::HasOpenPopup());
        ASSERT_EQ(records.size(), 1U);
        EXPECT_NE(std::ranges::find(records[0].precedingColors, background),
                  records[0].precedingColors.end());
        EXPECT_NE(std::ranges::find(records[0].precedingColors, border),
                  records[0].precedingColors.end());
        EXPECT_EQ(records[0].textColor, disabled);
        EXPECT_EQ(records[0].followingIconColor, disabled);
    };
    drawFrame();
    ASSERT_EQ(records.size(), 1U);
    const auto clip = records[0].clipRect;
    dgui::test::QueueMousePosition((clip[0] + clip[2]) * 0.5F, (clip[1] + clip[3]) * 0.5F);
    drawFrame();
    dgui::test::QueuePrimaryMouseButton(true);
    drawFrame();
    dgui::test::QueuePrimaryMouseButton(false);
    drawFrame();
}

} // namespace
} // namespace duct::editor::test
