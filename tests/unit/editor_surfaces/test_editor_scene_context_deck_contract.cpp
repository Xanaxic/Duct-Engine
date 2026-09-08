#include "engine/ui/editor_surfaces/editor_scene_context_deck_surface.h"

#include <gtest/gtest.h>

#include <array>
#include <variant>

namespace duct::editor::test {

TEST(EditorSceneContextDeckContract, DefaultsToAValidSelectDeck) {
    const SceneContextDeckModel model{};

    auto tool = SceneContextDeckTool(model);

    ASSERT_TRUE(tool.IsOk()) << tool.GetError().Message();
    EXPECT_EQ(tool.Unwrap(), SceneTool::Select);
    EXPECT_TRUE(ValidateSceneContextDeckModel(model).IsOk());
}

TEST(EditorSceneContextDeckContract, AcceptsEveryTransformTool) {
    constexpr std::array kTools{SceneTool::Move, SceneTool::Rotate,
                                SceneTool::Scale, SceneTool::Transform,
                                SceneTool::Pivot};

    for (const SceneTool expected : kTools) {
        const SceneContextDeckModel model{
            .content = SceneTransformDeckModel{.tool = expected}};
        auto tool = SceneContextDeckTool(model);

        ASSERT_TRUE(tool.IsOk()) << tool.GetError().Message();
        EXPECT_EQ(tool.Unwrap(), expected);
        EXPECT_TRUE(ValidateSceneContextDeckModel(model).IsOk());
    }
}

TEST(EditorSceneContextDeckContract, AcceptsCreateAndRejectsInvalidDomains) {
    SceneContextDeckModel create{.content = SceneCreateDeckModel{}};
    auto tool = SceneContextDeckTool(create);
    ASSERT_TRUE(tool.IsOk()) << tool.GetError().Message();
    EXPECT_EQ(tool.Unwrap(), SceneTool::Create);

    create.content =
        SceneCreateDeckModel{.category = SceneCreateCategory::Scene, .type = 2};
    EXPECT_TRUE(ValidateSceneContextDeckModel(create).IsErr());

    const SceneContextDeckModel invalidTransform{
        .content = SceneTransformDeckModel{.tool = SceneTool::Create}};
    EXPECT_TRUE(ValidateSceneContextDeckModel(invalidTransform).IsErr());

    const SceneContextDeckModel invalidChoice{
        .content = SceneTransformDeckModel{.tool = SceneTool::Move, .constraint = 4}};
    EXPECT_TRUE(ValidateSceneContextDeckModel(invalidChoice).IsErr());
}

TEST(EditorSceneContextDeckContract, SceneToolIndexRoundTripsExactly) {
    for (std::size_t index = 0; index < kSceneToolCount; ++index) {
        const auto tool = SceneToolFromIndex(index);
        ASSERT_TRUE(tool.has_value());
        EXPECT_EQ(SceneToolIndex(*tool), index);
        EXPECT_TRUE(IsValidSceneTool(*tool));
    }
    EXPECT_FALSE(SceneToolFromIndex(kSceneToolCount).has_value());
}

TEST(EditorSceneContextDeckContract, ProductCapabilitiesKeepOnlyPrimitiveBoxReady) {
    const auto capabilities = MakeProductSceneCreateCapabilities();
    EXPECT_TRUE(SurfaceIsReady(capabilities.categories[0]));
    EXPECT_FALSE(SurfaceIsReady(capabilities.categories[1]));
    EXPECT_TRUE(SurfaceIsReady(capabilities.types[0]));
    EXPECT_FALSE(SurfaceIsReady(capabilities.types[1]));
    EXPECT_FALSE(SurfaceIsReady(capabilities.types[2]));
    EXPECT_FALSE(SurfaceIsReady(capabilities.types[3]));
    EXPECT_FALSE(SurfaceIsReady(capabilities.placement));
    EXPECT_FALSE(SurfaceIsReady(capabilities.gridSnap));
}

TEST(EditorSceneContextDeckContract, StoresEveryTypedIntentWithoutPreviewTypes) {
    const SceneContextDeckResult result{
        .intents = {
            CollapseSceneContextDeckIntent{},
            ToggleSceneContextDeckSectionIntent{SceneContextDeckSection::PreciseInput},
            SetSceneContextDeckScrollIntent{18.0F},
            SelectSceneContextDeckChoiceIntent{SceneContextDeckChoice::Constraint,
                                                     "free"},
            SetSceneContextDeckOptionIntent{SceneContextDeckOption::GridSnap, false},
            SetSceneSelectionFilterIntent{SceneSelectionFilter::Prefab, false},
            SelectSceneCreateCategoryIntent{SceneCreateCategory::Light},
            SelectSceneCreateTypeIntent{2},
            ExecuteScenePivotActionIntent{ScenePivotAction::ResetPivot},
        }};

    ASSERT_EQ(result.intents.size(), 9U);
    EXPECT_TRUE(std::holds_alternative<CollapseSceneContextDeckIntent>(result.intents[0]));
    EXPECT_TRUE(
        std::holds_alternative<ToggleSceneContextDeckSectionIntent>(result.intents[1]));
    EXPECT_TRUE(std::holds_alternative<SetSceneContextDeckScrollIntent>(result.intents[2]));
    EXPECT_TRUE(
        std::holds_alternative<SelectSceneContextDeckChoiceIntent>(result.intents[3]));
    EXPECT_TRUE(std::holds_alternative<SetSceneContextDeckOptionIntent>(result.intents[4]));
    EXPECT_TRUE(std::holds_alternative<SetSceneSelectionFilterIntent>(result.intents[5]));
    EXPECT_TRUE(std::holds_alternative<SelectSceneCreateCategoryIntent>(result.intents[6]));
    EXPECT_TRUE(std::holds_alternative<SelectSceneCreateTypeIntent>(result.intents[7]));
    EXPECT_TRUE(std::holds_alternative<ExecuteScenePivotActionIntent>(result.intents[8]));
}

} // namespace duct::editor::test
