#include "engine/ui/editor_surfaces/editor_scene_context_deck_surface.h"

#include <gtest/gtest.h>

#include <array>
#include <variant>

namespace duct::editor::test {

TEST(EditorSceneContextDeckContract, DefaultsToAValidSelectDeck) {
    const EditorSceneContextDeckModel model{};

    auto tool = EditorSceneContextDeckTool(model);

    ASSERT_TRUE(tool.IsOk()) << tool.GetError().Message();
    EXPECT_EQ(tool.Unwrap(), EditorSceneTool::Select);
    EXPECT_TRUE(ValidateEditorSceneContextDeckModel(model).IsOk());
}

TEST(EditorSceneContextDeckContract, AcceptsEveryTransformTool) {
    constexpr std::array kTools{EditorSceneTool::Move, EditorSceneTool::Rotate,
                                EditorSceneTool::Scale, EditorSceneTool::Transform,
                                EditorSceneTool::Pivot};

    for (const EditorSceneTool expected : kTools) {
        const EditorSceneContextDeckModel model{
            .content = EditorSceneTransformDeckModel{.tool = expected}};
        auto tool = EditorSceneContextDeckTool(model);

        ASSERT_TRUE(tool.IsOk()) << tool.GetError().Message();
        EXPECT_EQ(tool.Unwrap(), expected);
        EXPECT_TRUE(ValidateEditorSceneContextDeckModel(model).IsOk());
    }
}

TEST(EditorSceneContextDeckContract, AcceptsCreateAndRejectsInvalidDomains) {
    EditorSceneContextDeckModel create{.content = EditorSceneCreateDeckModel{}};
    auto tool = EditorSceneContextDeckTool(create);
    ASSERT_TRUE(tool.IsOk()) << tool.GetError().Message();
    EXPECT_EQ(tool.Unwrap(), EditorSceneTool::Create);

    create.content =
        EditorSceneCreateDeckModel{.category = EditorSceneCreateCategory::Scene, .type = 2};
    EXPECT_TRUE(ValidateEditorSceneContextDeckModel(create).IsErr());

    const EditorSceneContextDeckModel invalidTransform{
        .content = EditorSceneTransformDeckModel{.tool = EditorSceneTool::Create}};
    EXPECT_TRUE(ValidateEditorSceneContextDeckModel(invalidTransform).IsErr());

    const EditorSceneContextDeckModel invalidChoice{
        .content = EditorSceneTransformDeckModel{.tool = EditorSceneTool::Move, .constraint = 4}};
    EXPECT_TRUE(ValidateEditorSceneContextDeckModel(invalidChoice).IsErr());
}

TEST(EditorSceneContextDeckContract, SceneToolIndexRoundTripsExactly) {
    for (std::size_t index = 0; index < kEditorSceneToolCount; ++index) {
        const auto tool = EditorSceneToolFromIndex(index);
        ASSERT_TRUE(tool.has_value());
        EXPECT_EQ(EditorSceneToolIndex(*tool), index);
        EXPECT_TRUE(IsValidEditorSceneTool(*tool));
    }
    EXPECT_FALSE(EditorSceneToolFromIndex(kEditorSceneToolCount).has_value());
}

TEST(EditorSceneContextDeckContract, ProductCapabilitiesKeepOnlyPrimitiveBoxReady) {
    const auto capabilities = MakeProductEditorSceneCreateCapabilities();
    EXPECT_TRUE(EditorSurfaceIsReady(capabilities.categories[0]));
    EXPECT_FALSE(EditorSurfaceIsReady(capabilities.categories[1]));
    EXPECT_TRUE(EditorSurfaceIsReady(capabilities.types[0]));
    EXPECT_FALSE(EditorSurfaceIsReady(capabilities.types[1]));
    EXPECT_FALSE(EditorSurfaceIsReady(capabilities.types[2]));
    EXPECT_FALSE(EditorSurfaceIsReady(capabilities.types[3]));
    EXPECT_FALSE(EditorSurfaceIsReady(capabilities.placement));
    EXPECT_FALSE(EditorSurfaceIsReady(capabilities.gridSnap));
}

TEST(EditorSceneContextDeckContract, StoresEveryTypedIntentWithoutPreviewTypes) {
    const EditorSceneContextDeckResult result{
        .intents = {
            EditorCollapseSceneContextDeckIntent{},
            EditorToggleSceneContextDeckSectionIntent{EditorSceneContextDeckSection::PreciseInput},
            EditorSetSceneContextDeckScrollIntent{18.0F},
            EditorSelectSceneContextDeckChoiceIntent{EditorSceneContextDeckChoice::Constraint,
                                                     "free"},
            EditorSetSceneContextDeckOptionIntent{EditorSceneContextDeckOption::GridSnap, false},
            EditorSetSceneSelectionFilterIntent{EditorSceneSelectionFilter::Prefab, false},
            EditorSelectSceneCreateCategoryIntent{EditorSceneCreateCategory::Light},
            EditorSelectSceneCreateTypeIntent{2},
            EditorExecuteScenePivotActionIntent{EditorScenePivotAction::ResetPivot},
        }};

    ASSERT_EQ(result.intents.size(), 9U);
    EXPECT_TRUE(std::holds_alternative<EditorCollapseSceneContextDeckIntent>(result.intents[0]));
    EXPECT_TRUE(
        std::holds_alternative<EditorToggleSceneContextDeckSectionIntent>(result.intents[1]));
    EXPECT_TRUE(std::holds_alternative<EditorSetSceneContextDeckScrollIntent>(result.intents[2]));
    EXPECT_TRUE(
        std::holds_alternative<EditorSelectSceneContextDeckChoiceIntent>(result.intents[3]));
    EXPECT_TRUE(std::holds_alternative<EditorSetSceneContextDeckOptionIntent>(result.intents[4]));
    EXPECT_TRUE(std::holds_alternative<EditorSetSceneSelectionFilterIntent>(result.intents[5]));
    EXPECT_TRUE(std::holds_alternative<EditorSelectSceneCreateCategoryIntent>(result.intents[6]));
    EXPECT_TRUE(std::holds_alternative<EditorSelectSceneCreateTypeIntent>(result.intents[7]));
    EXPECT_TRUE(std::holds_alternative<EditorExecuteScenePivotActionIntent>(result.intents[8]));
}

} // namespace duct::editor::test
