#include "editor-app/app/product/development/editor_asset_browser_visual_review.h"
#include "editor-app/app/product/development/editor_console_visual_review.h"
#include "editor-app/app/product/development/editor_scene_visual_review.h"
#include "editor-app/app/product/dispatch/editor_asset_browser_intent_dispatcher.h"
#include "editor-app/app/product/dispatch/editor_inspector_intent_route.h"
#include "editor-app/app/product/dispatch/editor_output_log_intent_dispatcher.h"
#include "editor-app/app/product/editor_product_surface.h"
#include "editor-app/app/product/panes/editor_pane_context.h"
#include "editor-app/app/product/panes/editor_scene_pane_providers.h"
#include "editor-app/app/product/projection/editor_asset_browser_projector.h"
#include "editor-app/app/product/projection/editor_output_log_projector.h"
#include "editor-app/app/product/projection/editor_pane_service_projector.h"
#include "editor-app/app/workspace/editor_pane_identity.h"
#include "editor-app/app/workspace/editor_pane_provider.h"
#include "editor-app/app/workspace/editor_pane_registry.h"

#include "tests/shared/temp_dir.h"
#include "tests/unit/editor_app/editor_formal_pane_registry_test_support.h"

#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <ranges>
#include <string>

namespace duct::editor {
namespace {

using test_support::CreateFormalFrozenEditorPaneRegistry;

void WriteFile(const std::filesystem::path& path, std::string_view contents) {
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    ASSERT_TRUE(stream.is_open());
    stream.write(contents.data(), static_cast<std::streamsize>(contents.size()));
    ASSERT_TRUE(stream.good());
}

[[nodiscard]] auto MakeLog(std::uint64_t sequence, log::Level level, std::string category,
                           std::string message) -> log::RecentLogEntry {
    return {.sequence = sequence,
            .entry = {.level = level,
                      .category = std::move(category),
                      .message = std::move(message),
                      .timestamp = std::chrono::system_clock::time_point{std::chrono::milliseconds{
                          sequence * 1000}},
                      .file = "source.cpp",
                      .line = static_cast<int>(sequence)}};
}

TEST(EditorUtilityPaneIntegration, AssetBrowserScansRealContentAndRejectsMissingActions) {
    auto temp = tests::TempDir::Create("editor_asset_browser_product");
    ASSERT_TRUE(temp.IsOk()) << temp.GetError().Message();
    auto directory = std::move(temp).Unwrap();
    const auto content = directory.Subpath("Content");
    ASSERT_TRUE(std::filesystem::create_directories(content / "Meshes"));
    ASSERT_TRUE(std::filesystem::create_directories(content / "Materials"));
    WriteFile(content / "Meshes" / "wall.ductmesh", "mesh");
    WriteFile(content / "Materials" / "wall.ductmaterial", "material");
    WriteFile(content / "Main.ductscene", "scene");

    config::Project project{.name = "Test",
                            .projectPath = {},
                            .projectRoot = {},
                            .contentRoot = content,
                            .defaultScene = {},
                            .engineConfigPath = {}};
    auto scanned = EditorProjectContentCatalog::Scan(project);
    ASSERT_TRUE(scanned.IsOk()) << scanned.GetError().Message();
    auto catalog = std::move(scanned).Unwrap();
    ASSERT_EQ(catalog.Folders().size(), 3U);
    ASSERT_EQ(catalog.Assets().size(), 3U);

    EditorAssetBrowserProductState state;
    auto root = EditorAssetBrowserProjection::Project(catalog, state);
    ASSERT_TRUE(root.IsOk()) << root.GetError().Message();
    auto projection = std::move(root).Unwrap();
    ASSERT_EQ(projection.Model().assets.size(), 1U);
    EXPECT_EQ(projection.Model().assets.front().type, "Scene");
    EXPECT_FALSE(projection.Capabilities().importAssets);

    const std::array<EditorAssetBrowserIntent, 1> navigate{
        EditorNavigateAssetBrowserFolderIntent{.stableId = "content:/Meshes"}};
    ASSERT_TRUE(
        DispatchEditorAssetBrowserIntents(state, projection, navigate, projection.Capabilities())
            .IsOk());
    auto meshes = EditorAssetBrowserProjection::Project(catalog, state);
    ASSERT_TRUE(meshes.IsOk()) << meshes.GetError().Message();
    auto meshProjection = std::move(meshes).Unwrap();
    ASSERT_EQ(meshProjection.Model().assets.size(), 1U);
    EXPECT_EQ(meshProjection.Model().assets.front().type, "Static Mesh");
    EXPECT_EQ(meshProjection.Model().assets.front().stableId, "content:/Meshes/wall.ductmesh");

    const auto before = state.currentFolderId;
    const std::array<EditorAssetBrowserIntent, 1> unavailable{
        EditorRequestAssetBrowserActionIntent{.action = EditorAssetBrowserAction::Import}};
    EXPECT_TRUE(DispatchEditorAssetBrowserIntents(state, meshProjection, unavailable,
                                                  meshProjection.Capabilities())
                    .IsErr());
    EXPECT_EQ(state.currentFolderId, before);
}

TEST(EditorUtilityPaneIntegration, AssetBrowserVisualReviewOwnsOverflowAndScrollState) {
    auto created = EditorAssetBrowserVisualReview::Create();
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto review = std::move(created).Unwrap();

    const auto& model = review.Model();
    auto validModel = ValidateEditorAssetBrowserModel(model);
    ASSERT_TRUE(validModel.IsOk()) << validModel.GetError().Message();
    EXPECT_GE(model.folders.size(), 33U);
    EXPECT_GE(model.assets.size(), 64U);
    auto sourceLayout = ComputeEditorAssetBrowserSourceLayout(232.0F, 200.0F, model.folders.size());
    ASSERT_TRUE(sourceLayout.IsOk()) << sourceLayout.GetError().Message();
    EXPECT_TRUE(sourceLayout.Unwrap().scrollbarVisible);
    auto contentLayout = ComputeEditorAssetBrowserContentLayout(
        500.0F, 200.0F, model.assets.size(), model.viewMode, model.thumbnailSize);
    ASSERT_TRUE(contentLayout.IsOk()) << contentLayout.GetError().Message();
    EXPECT_TRUE(contentLayout.Unwrap().scrollbarVisible);
    EXPECT_FALSE(review.Capabilities().importAssets);
    EXPECT_FALSE(review.Capabilities().createFolder);

    const std::array<EditorAssetBrowserIntent, 2> scrolls{
        EditorSetAssetBrowserSourceScrollIntent{.offset = 47.0F},
        EditorSetAssetBrowserContentScrollIntent{.offset = 83.0F},
    };
    auto appliedScrolls = review.Apply(scrolls);
    ASSERT_TRUE(appliedScrolls.IsOk()) << appliedScrolls.GetError().Message();
    EXPECT_FLOAT_EQ(review.UiState().sourceScroll, 47.0F);
    EXPECT_FLOAT_EQ(review.UiState().contentScroll, 83.0F);

    const std::array<EditorAssetBrowserIntent, 1> ioAction{
        EditorRequestAssetBrowserActionIntent{.action = EditorAssetBrowserAction::Import}};
    EXPECT_TRUE(review.Apply(ioAction).IsErr());
    EXPECT_FLOAT_EQ(review.UiState().sourceScroll, 47.0F);
    EXPECT_FLOAT_EQ(review.UiState().contentScroll, 83.0F);
}

TEST(EditorUtilityPaneIntegration, AssetBrowserVisualReviewDoesNotInjectIntoFormalPath) {
    auto formal = EditorProductSurface::Create(
        {.paneRegistry = std::move(CreateFormalFrozenEditorPaneRegistry()).Unwrap(),
         .project = nullptr});
    ASSERT_TRUE(formal.IsOk()) << formal.GetError().Message();
    auto formalSurface = std::move(formal).Unwrap();
    auto formalInputs = formalSurface.PaneFrameInputs();
    ASSERT_TRUE(formalInputs.IsOk()) << formalInputs.GetError().Message();
    const auto formalAsset = std::ranges::find_if(formalInputs.Unwrap(), [](const auto& input) {
        return input.stableKey.View() == kEditorAssetBrowserStableKey;
    });
    ASSERT_NE(formalAsset, formalInputs.Unwrap().end());
    EXPECT_EQ(formalAsset->availability, EditorProductPaneAvailability::Unavailable);

    auto review = EditorProductSurface::Create(
        {.paneRegistry = std::move(CreateFormalFrozenEditorPaneRegistry()).Unwrap(),
         .project = nullptr,
         .assetBrowserVisualReview = true});
    ASSERT_TRUE(review.IsOk()) << review.GetError().Message();
    auto reviewSurface = std::move(review).Unwrap();
    auto reviewInputs = reviewSurface.PaneFrameInputs();
    ASSERT_TRUE(reviewInputs.IsOk()) << reviewInputs.GetError().Message();
    const auto reviewAsset = std::ranges::find_if(reviewInputs.Unwrap(), [](const auto& input) {
        return input.stableKey.View() == kEditorAssetBrowserStableKey;
    });
    ASSERT_NE(reviewAsset, reviewInputs.Unwrap().end());
    EXPECT_EQ(reviewAsset->availability, EditorProductPaneAvailability::Ready);
}

TEST(EditorUtilityPaneIntegration, OutputLogProjectsRealEntriesAndPreservesPauseClearState) {
    log::RecentLogSnapshot source{
        .entries = {MakeLog(1, log::Level::Info, "Editor", "opened scene"),
                    MakeLog(2, log::Level::Warn, "Resource", "missing thumbnail")},
        .capacity = 8,
        .nextSequence = 3,
    };
    EditorOutputLogUiState state;
    auto projected = EditorOutputLogProjection::Project(source, state);
    ASSERT_TRUE(projected.IsOk()) << projected.GetError().Message();
    auto projection = std::move(projected).Unwrap();
    ASSERT_EQ(projection.Model().entries.size(), 2U);
    EXPECT_EQ(projection.Model().counts.warnings, 1U);
    EXPECT_EQ(projection.Model().channels.size(), 3U);
    EXPECT_EQ(projection.Model().entries.front().action, EditorOutputLogEntryAction::None);

    const std::string selectedChannel{projection.Model().channels[1].stableId};
    const std::array<EditorOutputLogIntent, 1> selectChannel{
        EditorSetOutputLogChannelIntent{.stableId = selectedChannel}};
    ASSERT_TRUE(DispatchEditorOutputLogIntents(state, projection, selectChannel).IsOk());
    EXPECT_EQ(state.activeChannelId, selectedChannel);

    const std::array<EditorOutputLogIntent, 1> pause{
        EditorSetOutputLogPausedIntent{.paused = true}};
    ASSERT_TRUE(DispatchEditorOutputLogIntents(state, projection, pause).IsOk());
    ASSERT_TRUE(state.pauseAfterSequence.has_value());
    EXPECT_EQ(*state.pauseAfterSequence, 2U);

    source.entries.push_back(MakeLog(3, log::Level::Error, "Rendering", "device warning"));
    source.nextSequence = 4;
    auto paused = EditorOutputLogProjection::Project(source, state);
    ASSERT_TRUE(paused.IsOk()) << paused.GetError().Message();
    auto pausedProjection = std::move(paused).Unwrap();
    EXPECT_EQ(pausedProjection.Model().entries.size(), 2U);

    const auto searchBefore = state.search;
    const std::array<EditorOutputLogIntent, 2> rejectedBatch{
        EditorSetOutputLogSearchIntent{.search = "device"},
        EditorToggleOutputLogEntryIntent{.stableId = "output:/entry/1"},
    };
    EXPECT_TRUE(DispatchEditorOutputLogIntents(state, pausedProjection, rejectedBatch).IsErr());
    EXPECT_EQ(state.search, searchBefore);

    const std::array<EditorOutputLogIntent, 1> clear{EditorClearOutputLogIntent{}};
    ASSERT_TRUE(DispatchEditorOutputLogIntents(state, pausedProjection, clear).IsOk());
    EXPECT_EQ(state.clearedThroughSequence, 3U);
}

TEST(EditorUtilityPaneIntegration, PaneProvidersAreRealOrExplicitlyUnavailable) {
    auto frozen = CreateFormalFrozenEditorPaneRegistry();
    ASSERT_TRUE(frozen.IsOk()) << frozen.GetError().Message();
    const auto& registry = frozen.Unwrap();
    EditorPaneAvailabilityContext readyContext{.assetBrowserReady = true, .outputLogReady = true};
    auto assets = registry.Resolve(MakeEditorPaneStableKey(kEditorAssetBrowserStableKey))
                      .Unwrap()
                      .provider->Availability(readyContext);
    auto output = registry.Resolve(MakeEditorPaneStableKey(kEditorOutputLogStableKey))
                      .Unwrap()
                      .provider->Availability(readyContext);
    auto console = registry.Resolve(MakeEditorPaneStableKey(kEditorConsoleStableKey))
                       .Unwrap()
                       .provider->Availability(readyContext);
    ASSERT_TRUE(assets.IsOk() && output.IsOk() && console.IsOk());
    EXPECT_EQ(assets.Unwrap().state, EditorSurfaceAvailabilityState::Ready);
    EXPECT_EQ(output.Unwrap().state, EditorSurfaceAvailabilityState::Ready);
    EXPECT_EQ(console.Unwrap().state, EditorSurfaceAvailabilityState::Unavailable);
    EXPECT_FALSE(console.Unwrap().reason.empty());
    EXPECT_TRUE(registry.Resolve(MakeEditorPaneStableKey("materials.graph")).IsErr());
    EXPECT_TRUE(registry.Resolve(MakeEditorPaneStableKey("animation.timeline")).IsErr());
    EXPECT_TRUE(registry.Resolve(MakeEditorPaneStableKey("profiler.frame_graph")).IsErr());
}

TEST(EditorUtilityPaneIntegration, ConsoleVisualReviewOwnsFixtureInteractionsOnly) {
    auto created = EditorConsoleVisualReview::Create();
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto review = std::move(created).Unwrap();

    auto initialTranscript = review.BuildTranscriptModel();
    auto initial = review.Model(initialTranscript);
    ASSERT_TRUE(ValidateEditorConsoleModel(initial).IsOk());
    EXPECT_EQ(initial.activeContextId, "editor");
    EXPECT_FALSE(initial.transcript.empty());

    const std::array<EditorConsoleIntent, 4> interactions{
        EditorSetConsoleContextIntent{.stableId = "render"},
        EditorSetConsoleDraftIntent{.draft = "reload.shaders"},
        EditorExecuteConsoleCommandIntent{},
        EditorSetConsolePausedIntent{.paused = true},
    };
    ASSERT_TRUE(review.Apply(interactions).IsOk());

    auto updatedTranscript = review.BuildTranscriptModel();
    auto updated = review.Model(updatedTranscript);
    ASSERT_TRUE(ValidateEditorConsoleModel(updated).IsOk());
    EXPECT_EQ(updated.activeContextId, "render");
    EXPECT_TRUE(updated.paused);
    EXPECT_TRUE(updated.draft.empty());
    ASSERT_FALSE(updated.transcript.empty());
    EXPECT_EQ(updated.transcript.back().context, "Render");
    EXPECT_EQ(updated.transcript.back().command, "reload.shaders");

    const std::array<EditorConsoleIntent, 1> invalid{
        EditorSetConsoleContextIntent{.stableId = "missing"},
    };
    EXPECT_TRUE(review.Apply(invalid).IsErr());
    auto afterRejectedTranscript = review.BuildTranscriptModel();
    EXPECT_EQ(review.Model(afterRejectedTranscript).activeContextId, "render");
}

TEST(EditorUtilityPaneIntegration, SceneVisualReviewOwnsFixtureInteractionsOnly) {
    auto created = EditorSceneVisualReview::Create();
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto review = std::move(created).Unwrap();

    const auto initial = review.Model();
    ASSERT_TRUE(ValidateEditorSceneHierarchyModel(initial).IsOk());
    ASSERT_EQ(initial.activeTab, EditorSceneHierarchyTab::Scene);
    ASSERT_GT(initial.rows.size(), 12U);
    EXPECT_TRUE(initial.rows[6].selected);
    EXPECT_FALSE(initial.rows[8].visible);
    const EditorUiKey selectedHierarchyKey = initial.rows[11].key;
    const EditorUiKey expandedHierarchyKey = initial.rows[1].key;
    const EditorUiKey visibleHierarchyKey = initial.rows[8].key;

    const auto inspector = review.InspectorModel();
    const auto inspectorValid = ValidateEditorInspectorModel(inspector);
    ASSERT_TRUE(inspectorValid.IsOk()) << inspectorValid.GetError().Message();
    EXPECT_EQ(inspector.identity.name, "Main Hall");
    ASSERT_GE(inspector.sections.size(), 2U);
    EXPECT_FALSE(inspector.sections.front().rows.empty());

    const std::array<EditorInspectorIntent, 2> inspectorInteractions{
        EditorSetInspectorSectionExpandedIntent{.key = inspector.sections.front().key,
                                                .expanded = false},
        EditorSetInspectorScrollIntent{.offset = 12.0F},
    };
    ASSERT_TRUE(review.ApplyInspector(inspectorInteractions).IsOk());
    const auto updatedInspector = review.InspectorModel();
    EXPECT_FALSE(updatedInspector.sections.front().expanded);
    EXPECT_EQ(updatedInspector.scrollOffset, 12.0F);

    const std::array<EditorInspectorIntent, 1> invalidInspectorInteraction{
        EditorEditInspectorPropertyIntent{.key = EditorUiKey{1000},
                                          .phase = EditorPropertyEditPhase::Begin},
    };
    EXPECT_TRUE(review.ApplyInspector(invalidInspectorInteraction).IsErr());

    const std::array<EditorSceneHierarchyIntent, 5> interactions{
        EditorSelectSceneHierarchyRowIntent{.key = selectedHierarchyKey},
        EditorSetSceneHierarchyRowExpandedIntent{.key = expandedHierarchyKey, .expanded = false},
        EditorSetSceneHierarchyRowVisibleIntent{.key = visibleHierarchyKey, .visible = true},
        EditorSetSceneHierarchyRowLockedIntent{.key = selectedHierarchyKey, .locked = true},
        EditorSetSceneHierarchyFilterIntent{.filter = "camera"},
    };
    const auto hierarchyApplied = review.Apply(interactions);
    ASSERT_TRUE(hierarchyApplied.IsOk()) << hierarchyApplied.GetError().Message();

    const auto updated = review.Model();
    ASSERT_TRUE(ValidateEditorSceneHierarchyModel(updated).IsOk());
    EXPECT_FALSE(updated.rows[6].selected);
    EXPECT_TRUE(updated.rows[11].selected);
    EXPECT_FALSE(updated.rows[1].expanded);
    EXPECT_TRUE(updated.rows[8].visible);
    EXPECT_TRUE(updated.rows[11].locked);
    EXPECT_EQ(updated.filter, "camera");

    const std::array<EditorSceneHierarchyIntent, 1> invalid{
        EditorSelectSceneHierarchyRowIntent{.key = EditorUiKey{999999}},
    };
    EXPECT_TRUE(review.Apply(invalid).IsErr());
    EXPECT_TRUE(review.Model().rows[11].selected);
}

TEST(EditorUtilityPaneIntegration, SceneVisualReviewRoutesInspectorIntentsAwayFromProductState) {
    auto created = EditorSceneVisualReview::Create();
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto review = std::move(created).Unwrap();
    const auto inspector = review.InspectorModel();
    ASSERT_FALSE(inspector.sections.empty());
    const std::array<EditorInspectorIntent, 1> collapse{
        EditorSetInspectorSectionExpandedIntent{.key = inspector.sections.front().key,
                                                .expanded = false},
    };

    const auto routed = RouteEditorInspectorIntents({.visualReview = &review, .intents = collapse});

    ASSERT_TRUE(routed.IsOk()) << routed.GetError().Message();
    EXPECT_FALSE(review.InspectorModel().sections.front().expanded);
}

} // namespace
} // namespace duct::editor
