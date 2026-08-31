#include "editor-app/app/workspace/editor_scene_pane_frame_context.h"
#include "editor-app/app/workspace/editor_scene_pane_providers.h"

#include <gtest/gtest.h>

#include <array>
#include <string_view>

namespace {

using namespace duct::editor;

TEST(EditorScenePaneProviders, RegistersBuiltInPanesInStableProductOrder) {
    EditorScenePaneFrameContext frameContext;
    EditorPaneRegistry registry;

    auto paneKeys = RegisterEditorScenePanes(registry, frameContext);
    ASSERT_TRUE(paneKeys.IsOk()) << paneKeys.GetError().Message();
    auto frozen = registry.Freeze();
    ASSERT_TRUE(frozen.IsOk()) << frozen.GetError().Message();
    const auto descriptors = frozen.Unwrap().Descriptors();
    ASSERT_EQ(descriptors.size(), 5U);
    constexpr std::array expectedKeys{"scene.hierarchy", "scene.inspector", "scene.asset_browser",
                                      "scene.console", "scene.output_log"};
    for (std::size_t index = 0; index < expectedKeys.size(); ++index) {
        EXPECT_EQ(descriptors[index].stableKey.value, expectedKeys[index]);
        EXPECT_NE(descriptors[index].provider, nullptr);
    }
    EXPECT_EQ(descriptors[0].category, EditorPaneCategory::Panel);
    EXPECT_EQ(descriptors[1].category, EditorPaneCategory::Panel);
    EXPECT_EQ(descriptors[2].category, EditorPaneCategory::Utility);
    EXPECT_EQ(descriptors[3].category, EditorPaneCategory::Utility);
    EXPECT_EQ(descriptors[4].category, EditorPaneCategory::Utility);
    EXPECT_FLOAT_EQ(descriptors[0].sizeContract.ideal.width, 320.0F);
    EXPECT_FLOAT_EQ(descriptors[0].sizeContract.ideal.height, 320.0F);
    EXPECT_FLOAT_EQ(descriptors[1].sizeContract.usableMinimum.width, 280.0F);
    EXPECT_FLOAT_EQ(descriptors[1].sizeContract.usableMinimum.height, 260.0F);
    EXPECT_FLOAT_EQ(descriptors[2].sizeContract.usableMinimum.width, 360.0F);
    EXPECT_FLOAT_EQ(descriptors[2].sizeContract.emergencyMinimum.width, 300.0F);
    EXPECT_FLOAT_EQ(descriptors[2].sizeContract.emergencyMinimum.height, 140.0F);
    EXPECT_FLOAT_EQ(descriptors[3].sizeContract.ideal.width, 640.0F);
    EXPECT_FLOAT_EQ(descriptors[3].sizeContract.ideal.height, 260.0F);
    EXPECT_FLOAT_EQ(descriptors[3].sizeContract.usableMinimum.width, 280.0F);
    EXPECT_FLOAT_EQ(descriptors[4].sizeContract.usableMinimum.width, 280.0F);
    EXPECT_FLOAT_EQ(descriptors[4].sizeContract.usableMinimum.height, 160.0F);
}

TEST(EditorScenePaneProviders, UtilityPaneContractsAllowTwoColumnsInCompactDockRegion) {
    EditorScenePaneFrameContext frameContext;
    EditorPaneRegistry registry;

    auto paneKeys = RegisterEditorScenePanes(registry, frameContext);
    ASSERT_TRUE(paneKeys.IsOk()) << paneKeys.GetError().Message();
    auto frozen = registry.Freeze();
    ASSERT_TRUE(frozen.IsOk()) << frozen.GetError().Message();
    const auto& keys = paneKeys.Unwrap();
    const auto& paneRegistry = frozen.Unwrap();
    auto assetBrowser = paneRegistry.Find(keys.assetBrowser);
    auto console = paneRegistry.Find(keys.console);
    auto outputLog = paneRegistry.Find(keys.output);
    ASSERT_TRUE(assetBrowser.IsOk()) << assetBrowser.GetError().Message();
    ASSERT_TRUE(console.IsOk()) << console.GetError().Message();
    ASSERT_TRUE(outputLog.IsOk()) << outputLog.GetError().Message();

    constexpr float kCompactDockRegionWidth = 668.0F;
    constexpr float kSplitterThickness = 4.0F;
    const auto& assetBrowserSize = assetBrowser.Unwrap().get().sizeContract;
    const auto& consoleSize = console.Unwrap().get().sizeContract;
    const auto& outputLogSize = outputLog.Unwrap().get().sizeContract;

    EXPECT_LE(assetBrowserSize.usableMinimum.width + consoleSize.usableMinimum.width +
                  kSplitterThickness,
              kCompactDockRegionWidth);
    EXPECT_LE(assetBrowserSize.usableMinimum.width + outputLogSize.usableMinimum.width +
                  kSplitterThickness,
              kCompactDockRegionWidth);
}

TEST(EditorScenePaneProviders, ReportsUnavailableWhenFrameHasNoTypedPaneSlot) {
    EditorScenePaneFrameContext frameContext;
    EditorPaneRegistry registry;
    auto paneKeys = std::move(RegisterEditorScenePanes(registry, frameContext)).Unwrap();
    auto frozen = std::move(registry.Freeze()).Unwrap();
    EditorScenePaneIntentCollector intents;
    const EditorScenePaneFrame frame{.frameSerial = 7U, .intents = intents};
    ASSERT_TRUE(frameContext.BeginFrame(frame).IsOk());
    auto descriptor = frozen.Find(paneKeys.hierarchy);
    ASSERT_TRUE(descriptor.IsOk()) << descriptor.GetError().Message();

    auto availability =
        descriptor.Unwrap().get().provider->EvaluateAvailability({.frameSerial = 7U});

    ASSERT_TRUE(availability.IsOk()) << availability.GetError().Message();
    EXPECT_EQ(availability.Unwrap().state, EditorSurfaceAvailabilityState::Unavailable);
    EXPECT_FALSE(availability.Unwrap().reason.empty());
    EXPECT_TRUE(frameContext.FinishFrame(7U).IsOk());
}

TEST(EditorScenePaneProviders, AbortsFrameAndDiscardsCollectedPaneIntents) {
    EditorScenePaneFrameContext frameContext;
    EditorScenePaneIntentCollector intents;
    const EditorScenePaneFrame frame{.frameSerial = 11U, .intents = intents};
    ASSERT_TRUE(frameContext.BeginFrame(frame).IsOk());
    intents.hierarchy.emplace_back(EditorSetSceneHierarchyFilterIntent{.filter = "camera"});
    intents.console.emplace_back(EditorClearConsoleIntent{});

    auto aborted = frameContext.AbortFrame(11U);

    ASSERT_TRUE(aborted.IsOk()) << aborted.GetError().Message();
    EXPECT_TRUE(intents.Empty());
    EXPECT_FALSE(frameContext.HasActiveFrame());
}

TEST(EditorScenePaneProviders, RejectsOverlappingProductFrames) {
    EditorScenePaneFrameContext frameContext;
    EditorScenePaneIntentCollector firstIntents;
    EditorScenePaneIntentCollector secondIntents;
    const EditorScenePaneFrame first{.frameSerial = 1U, .intents = firstIntents};
    const EditorScenePaneFrame second{.frameSerial = 2U, .intents = secondIntents};
    ASSERT_TRUE(frameContext.BeginFrame(first).IsOk());

    auto overlapping = frameContext.BeginFrame(second);

    EXPECT_TRUE(overlapping.IsErr());
    EXPECT_TRUE(frameContext.FinishFrame(1U).IsOk());
}

} // namespace
