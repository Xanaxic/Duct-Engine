#include "editor-app/app/product/development/editor_asset_browser_visual_review.h"
#include "editor-app/app/product/development/editor_console_visual_review.h"
#include "editor-app/app/product/development/editor_scene_visual_review.h"
#include "editor-app/app/product/diagnostics/editor_output_log_store.h"
#include "editor-app/app/product/dispatch/editor_asset_browser_intent_dispatcher.h"
#include "editor-app/app/product/dispatch/editor_inspector_intent_route.h"
#include "editor-app/app/product/dispatch/editor_output_log_intent_dispatcher.h"
#include "editor-app/app/product/editor_asset_browser_folder_edit.h"
#include "editor-app/app/product/editor_project_assets.h"
#include "editor-app/app/product/projection/editor_asset_browser_projector.h"
#include "editor-app/app/product/projection/editor_output_log_projector.h"
#include "engine/core/config/project_config.h"
#include "engine/core/identity/project_id.h"
#include "engine/jobs/job_system.h"

#include "tests/shared/temp_dir.h"
#include "tests/support/ui_layout_scale_test_support.h"

#include <gtest/gtest.h>

#include <array>
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <ranges>
#include <span>
#include <string>

namespace duct::editor {
namespace {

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
    WriteFile(content / "Materials" / "wall.ductmat", "material");
    WriteFile(content / "Main.ductscene", "scene");

    config::Project project{.name = "Test",
                            .projectPath = {},
                            .projectRoot = directory.Path(),
                            .contentRoot = content,
                            .defaultScene = {},
                            .engineConfigPath = {}};
    const std::atomic_bool cancelled = false;
    auto queried =
        asset_database::QueryProjectAssets({project.projectRoot, project.contentRoot}, cancelled);
    ASSERT_TRUE(queried.IsOk()) << queried.GetError().Message();
    auto scanned = EditorAssetBrowserCatalog::FromCatalog(queried.Unwrap());
    ASSERT_TRUE(scanned.IsOk()) << scanned.GetError().Message();
    auto catalog = std::move(scanned).Unwrap();
    ASSERT_EQ(catalog.Folders().size(), 4U);
    ASSERT_EQ(catalog.Assets().size(), 3U);
    EXPECT_TRUE(std::ranges::any_of(catalog.Folders(), [](const auto& folder) {
        return folder.stableId == kEditorProjectTrashRootId && !folder.contentFolder;
    }));

    EditorAssetBrowserProductState state;
    auto root = EditorAssetBrowserProjection::Project(catalog, state);
    ASSERT_TRUE(root.IsOk()) << root.GetError().Message();
    auto projection = std::move(root).Unwrap();
    auto idle = ProjectEditorAssetBrowserAssets(projection.Model());
    ASSERT_TRUE(idle.IsOk()) << idle.GetError().Message();
    ASSERT_EQ(idle.Unwrap().size(), 1U);
    EXPECT_EQ(projection.Model().assets[idle.Unwrap().front()].type, "Scene");
    EXPECT_TRUE(projection.Model().assets[idle.Unwrap().front()].status.empty());
    EXPECT_TRUE(projection.Capabilities().importAssets);
    EXPECT_TRUE(projection.Capabilities().createFolder);
    EXPECT_FALSE(projection.Capabilities().createMaterial);
    EXPECT_FALSE(projection.Capabilities().createPrefab);
    const auto idleCaps = OverlayEditorAssetBrowserSessionCapabilities(
        projection.Capabilities(), true, false, false);
    EXPECT_FALSE(idleCaps.importAssets);
    EXPECT_TRUE(idleCaps.createFolder);
    EXPECT_TRUE(idleCaps.beginFolderRename);
    EXPECT_FALSE(idleCaps.completeFolderRename);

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
    EXPECT_EQ(meshProjection.Model().assets.front().stableId,
              "source:28:Content/Meshes/wall.ductmesh::content:");

    const auto before = state.currentFolderId;
    const std::array<EditorAssetBrowserIntent, 1> unavailable{
        EditorRequestAssetBrowserActionIntent{.action = EditorAssetBrowserAction::Import}};
    EXPECT_TRUE(DispatchEditorAssetBrowserIntents(state, meshProjection, unavailable,
                                                  meshProjection.Capabilities())
                    .IsErr());
    EXPECT_EQ(state.currentFolderId, before);
}

TEST(EditorUtilityPaneIntegration, DispatcherRejectsIllegalWriterActions) {
    auto temp = tests::TempDir::Create("editor_asset_browser_illegal_actions");
    ASSERT_TRUE(temp.IsOk()) << temp.GetError().Message();
    auto directory = std::move(temp).Unwrap();
    const auto content = directory.Subpath("Content");
    ASSERT_TRUE(std::filesystem::create_directories(content));
    WriteFile(content / "loose.glb", "glb");
    config::Project project{.name = "Test",
                            .projectPath = {},
                            .projectRoot = directory.Path(),
                            .contentRoot = content,
                            .defaultScene = {},
                            .engineConfigPath = {}};
    const std::atomic_bool cancelled = false;
    auto queried =
        asset_database::QueryProjectAssets({project.projectRoot, project.contentRoot}, cancelled);
    ASSERT_TRUE(queried.IsOk()) << queried.GetError().Message();
    auto scanned = EditorAssetBrowserCatalog::FromCatalog(queried.Unwrap());
    ASSERT_TRUE(scanned.IsOk()) << scanned.GetError().Message();
    auto catalog = std::move(scanned).Unwrap();
    EditorAssetBrowserProductState state;
    auto root = EditorAssetBrowserProjection::Project(catalog, state);
    ASSERT_TRUE(root.IsOk()) << root.GetError().Message();
    const auto loose = std::ranges::find(root.Unwrap().Model().assets, "loose",
                                         &EditorAssetBrowserAssetModel::label);
    ASSERT_NE(loose, root.Unwrap().Model().assets.end());
    state.selectedAssetId = std::string(loose->stableId);
    auto selected = EditorAssetBrowserProjection::Project(catalog, state);
    ASSERT_TRUE(selected.IsOk()) << selected.GetError().Message();
    auto projection = std::move(selected).Unwrap();
    const auto capabilities =
        OverlayEditorAssetBrowserSessionCapabilities(projection.Capabilities(), true, true, false);
    EXPECT_FALSE(capabilities.reimport);
    EXPECT_FALSE(capabilities.trashAssets);

    EditorAssetBrowserDispatchResult dispatched;
    const std::array<EditorAssetBrowserIntent, 1> reimport{
        EditorRequestAssetBrowserActionIntent{.action = EditorAssetBrowserAction::Reimport}};
    EXPECT_TRUE(DispatchEditorAssetBrowserIntents(state, projection, reimport, capabilities, nullptr,
                                                  nullptr, &dispatched)
                    .IsErr());
    EXPECT_TRUE(dispatched.composition.empty());
    const std::array<EditorAssetBrowserIntent, 1> trash{
        EditorRequestAssetBrowserActionIntent{.action = EditorAssetBrowserAction::Trash}};
    EXPECT_TRUE(DispatchEditorAssetBrowserIntents(state, projection, trash, capabilities, nullptr,
                                                  nullptr, &dispatched)
                    .IsErr());
    const auto scanning = OverlayEditorAssetBrowserSessionCapabilities(projection.Capabilities(),
                                                                       false, false, false);
    const std::array<EditorAssetBrowserIntent, 1> create{
        EditorRequestAssetBrowserActionIntent{.action = EditorAssetBrowserAction::NewFolder}};
    EXPECT_TRUE(DispatchEditorAssetBrowserIntents(state, projection, create, scanning, nullptr,
                                                  nullptr, &dispatched)
                    .IsErr());
}

TEST(EditorUtilityPaneIntegration, DispatcherReturnsFolderAndFileCompositionWithoutExecuting) {
    auto temp = tests::TempDir::Create("editor_asset_browser_dispatch_composition");
    ASSERT_TRUE(temp.IsOk()) << temp.GetError().Message();
    auto directory = std::move(temp).Unwrap();
    const auto content = directory.Subpath("Content");
    ASSERT_TRUE(std::filesystem::create_directories(content / "Meshes"));
    config::Project project{.name = "Test",
                            .projectPath = {},
                            .projectRoot = directory.Path(),
                            .contentRoot = content,
                            .defaultScene = {},
                            .engineConfigPath = {}};
    const std::atomic_bool cancelled = false;
    auto queried =
        asset_database::QueryProjectAssets({project.projectRoot, project.contentRoot}, cancelled);
    ASSERT_TRUE(queried.IsOk()) << queried.GetError().Message();
    auto scanned = EditorAssetBrowserCatalog::FromCatalog(queried.Unwrap());
    ASSERT_TRUE(scanned.IsOk()) << scanned.GetError().Message();
    auto catalog = std::move(scanned).Unwrap();
    EditorAssetBrowserProductState state;
    auto root = EditorAssetBrowserProjection::Project(catalog, state);
    ASSERT_TRUE(root.IsOk()) << root.GetError().Message();
    auto projection = std::move(root).Unwrap();
    EditorAssetBrowserCapabilities capabilities = projection.Capabilities();
    capabilities.createFolder = true;
    capabilities.trashAssets = true;
    capabilities.renameAssets = true;

    const std::array<EditorAssetBrowserIntent, 1> missingOwner{
        EditorNewAssetBrowserFolderIntent{.parentFolderId = "content:/Meshes"}};
    EXPECT_TRUE(DispatchEditorAssetBrowserIntents(state, projection, missingOwner, capabilities)
                    .IsErr());

    EditorAssetBrowserDispatchResult dispatched;
    const std::array<EditorAssetBrowserIntent, 2> folderCommands{
        EditorNavigateAssetBrowserFolderIntent{.stableId = "content:/Meshes"},
        EditorTrashAssetBrowserFolderIntent{.stableId = "content:/Meshes"}};
    ASSERT_TRUE(DispatchEditorAssetBrowserIntents(state, projection, folderCommands, capabilities,
                                                  nullptr, nullptr, &dispatched)
                    .IsOk());
    EXPECT_EQ(state.currentFolderId, "content:/Meshes");
    ASSERT_EQ(dispatched.composition.size(), 1U);
    EXPECT_EQ(dispatched.composition.front().kind,
              EditorAssetBrowserCompositionKind::TrashFolder);
    EXPECT_EQ(dispatched.composition.front().folderId, "content:/Meshes");

    dispatched = {};
    const std::array<EditorAssetBrowserIntent, 1> pathForm{
        EditorRequestAssetBrowserActionIntent{.action = EditorAssetBrowserAction::Rename}};
    ASSERT_TRUE(DispatchEditorAssetBrowserIntents(state, projection, pathForm, capabilities,
                                                  nullptr, nullptr, &dispatched)
                    .IsOk());
    ASSERT_EQ(dispatched.composition.size(), 1U);
    EXPECT_EQ(dispatched.composition.front().kind,
              EditorAssetBrowserCompositionKind::OpenAssetPathForm);
    EXPECT_EQ(dispatched.composition.front().action, EditorAssetBrowserAction::Rename);

    capabilities.createMaterial = true;
    const std::array<EditorAssetBrowserIntent, 1> illegal{
        EditorRequestAssetBrowserActionIntent{.action = EditorAssetBrowserAction::NewMaterial}};
    EXPECT_TRUE(DispatchEditorAssetBrowserIntents(state, projection, illegal, capabilities, nullptr,
                                                  nullptr, &dispatched)
                    .IsErr());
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
    const auto layoutScale = duct::test::MakeUiLayoutScale();
    auto sourceLayout =
        ComputeEditorAssetBrowserSourceLayout(232.0F, 200.0F, model.folders.size(), layoutScale);
    ASSERT_TRUE(sourceLayout.IsOk()) << sourceLayout.GetError().Message();
    EXPECT_TRUE(sourceLayout.Unwrap().scrollbarVisible);
    auto contentLayout = ComputeEditorAssetBrowserContentLayout(
        500.0F, 200.0F, model.assets.size(), model.viewMode, model.thumbnailSize, layoutScale);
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

TEST(EditorUtilityPaneIntegration, OutputLogProjectsRealEntriesAndPreservesPauseClearState) {
    log::RecentLogSnapshot source{
        .entries = {MakeLog(1, log::Level::Info, "Editor", "opened scene"),
                    MakeLog(2, log::Level::Warn, "Resource", "missing thumbnail")},
        .capacity = 8,
        .nextSequence = 3,
    };
    EditorOutputLogUiState state;
    EditorOutputLogStore store;
    auto projected = store.ApplySnapshot(source, state, true);
    ASSERT_TRUE(projected.IsOk()) << projected.GetError().Message();
    const auto& projection = store.Projection();
    ASSERT_EQ(projection.Model().entries.size(), 2U);
    EXPECT_EQ(projection.Model().counts.warnings, 1U);
    EXPECT_EQ(projection.Model().channels.size(), 3U);
    EXPECT_EQ(projection.Model().entries.front().action, EditorOutputLogEntryAction::None);
    EXPECT_EQ(projection.Model().entries.front().channelLabel, "Editor");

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
    auto paused = store.ApplySnapshot(source, state, true);
    ASSERT_TRUE(paused.IsOk()) << paused.GetError().Message();
    const auto& pausedProjection = store.Projection();
    EXPECT_EQ(pausedProjection.Model().entries.size(), 1U);
    EXPECT_EQ(pausedProjection.Model().entries.front().channelLabel, "Editor");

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

TEST(EditorUtilityPaneIntegration, ActiveFolderRenameCommitGoesThroughOverlayAndRenames) {
    auto created = tests::TempDir::Create("editor_asset_browser_folder_rename_commit");
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto directory = std::move(created).Unwrap();
    config::Project project;
    project.id = core::GenerateProjectIdV4();
    project.name = "Test";
    project.projectRoot = directory.Path();
    project.contentRoot = directory.Subpath("Content");
    ASSERT_TRUE(std::filesystem::create_directory(project.contentRoot));
    ASSERT_TRUE(std::filesystem::create_directory(project.contentRoot / "Meshes"));
    jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize({.singleThread = true}).IsOk());
    EditorProjectAssets assets;
    ASSERT_TRUE(assets.Open(project, jobs).IsOk());
    auto pump = [&] {
        ASSERT_TRUE(jobs.PumpMainThreadJobs().IsOk());
        auto polled = assets.Poll();
        ASSERT_TRUE(polled.IsOk()) << polled.GetError().Message();
        ASSERT_FALSE(assets.IsScanning());
    };
    pump();

    auto scanned = EditorAssetBrowserCatalog::FromCatalog(assets.Snapshot()->catalog);
    ASSERT_TRUE(scanned.IsOk()) << scanned.GetError().Message();
    auto catalog = std::move(scanned).Unwrap();
    EditorAssetBrowserProductState state;
    auto root = EditorAssetBrowserProjection::Project(catalog, state);
    ASSERT_TRUE(root.IsOk()) << root.GetError().Message();
    auto projection = std::move(root).Unwrap();
    const auto editing = OverlayEditorAssetBrowserSessionCapabilities(
        projection.Capabilities(), true, true, true);
    EXPECT_FALSE(editing.createFolder);
    EXPECT_FALSE(editing.beginFolderRename);
    EXPECT_TRUE(editing.completeFolderRename);

    EditorAssetBrowserDispatchResult dispatched;
    const std::array<EditorAssetBrowserIntent, 1> commit{
        EditorCommitAssetBrowserFolderRenameIntent{}};
    ASSERT_TRUE(DispatchEditorAssetBrowserIntents(state, projection, commit, editing, &assets,
                                                  nullptr, &dispatched)
                    .IsOk());
    ASSERT_EQ(dispatched.composition.size(), 1U);
    EXPECT_EQ(dispatched.composition.front().kind,
              EditorAssetBrowserCompositionKind::CommitFolderRename);
    ASSERT_TRUE(assets.RenameFolder("Meshes", "Models").IsOk());
    pump();
    EXPECT_TRUE(std::filesystem::is_directory(project.contentRoot / "Models"));
    EXPECT_FALSE(std::filesystem::exists(project.contentRoot / "Meshes"));

    dispatched = {};
    const std::array<EditorAssetBrowserIntent, 1> blurCommit{
        EditorCommitAssetBrowserFolderRenameIntent{}};
    ASSERT_TRUE(DispatchEditorAssetBrowserIntents(state, projection, blurCommit, editing, &assets,
                                                  nullptr, &dispatched)
                    .IsOk());
    EXPECT_EQ(dispatched.composition.front().kind,
              EditorAssetBrowserCompositionKind::CommitFolderRename);

    dispatched = {};
    const std::array<EditorAssetBrowserIntent, 1> create{
        EditorRequestAssetBrowserActionIntent{.action = EditorAssetBrowserAction::NewFolder}};
    EXPECT_TRUE(DispatchEditorAssetBrowserIntents(state, projection, create, editing, &assets,
                                                  nullptr, &dispatched)
                    .IsErr());
    dispatched = {};
    const std::array<EditorAssetBrowserIntent, 1> beginAnother{
        EditorBeginAssetBrowserFolderRenameIntent{.stableId = "content:/Meshes"}};
    EXPECT_TRUE(DispatchEditorAssetBrowserIntents(state, projection, beginAnother, editing, &assets,
                                                  nullptr, &dispatched)
                    .IsErr());
    EXPECT_TRUE(std::filesystem::is_directory(project.contentRoot / "Models"));

    const auto idle = OverlayEditorAssetBrowserSessionCapabilities(projection.Capabilities(), true,
                                                                   true, false);
    dispatched = {};
    auto noEdit = DispatchEditorAssetBrowserIntents(state, projection, commit, idle, &assets,
                                                    nullptr, &dispatched);
    ASSERT_TRUE(noEdit.IsErr());
    EXPECT_NE(std::string(noEdit.GetError().Message()).find("active folder rename"),
              std::string::npos);

    ASSERT_TRUE(assets.CreateFolder("BusyHold").IsOk());
    EXPECT_TRUE(assets.IsScanning());
    const auto busy = OverlayEditorAssetBrowserSessionCapabilities(projection.Capabilities(), false,
                                                                   true, true);
    dispatched = {};
    auto busyCommit = DispatchEditorAssetBrowserIntents(state, projection, commit, busy, &assets,
                                                        nullptr, &dispatched);
    ASSERT_TRUE(busyCommit.IsErr());
    EXPECT_NE(std::string(busyCommit.GetError().Message()).find("idle"), std::string::npos);
    pump();

    assets.Close();
    ASSERT_TRUE(jobs.Shutdown().IsOk());
}

TEST(EditorUtilityPaneIntegration, FolderRenameEscapeCancelsWithoutDiskWrite) {
    auto created = tests::TempDir::Create("editor_asset_browser_folder_rename_cancel");
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto directory = std::move(created).Unwrap();
    config::Project project;
    project.id = core::GenerateProjectIdV4();
    project.name = "Test";
    project.projectRoot = directory.Path();
    project.contentRoot = directory.Subpath("Content");
    ASSERT_TRUE(std::filesystem::create_directory(project.contentRoot));
    ASSERT_TRUE(std::filesystem::create_directory(project.contentRoot / "Meshes"));
    jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize({.singleThread = true}).IsOk());
    EditorProjectAssets assets;
    ASSERT_TRUE(assets.Open(project, jobs).IsOk());
    auto pump = [&] {
        ASSERT_TRUE(jobs.PumpMainThreadJobs().IsOk());
        auto polled = assets.Poll();
        ASSERT_TRUE(polled.IsOk()) << polled.GetError().Message();
        ASSERT_FALSE(assets.IsScanning());
    };
    pump();
    auto scanned = EditorAssetBrowserCatalog::FromCatalog(assets.Snapshot()->catalog);
    ASSERT_TRUE(scanned.IsOk()) << scanned.GetError().Message();
    EditorAssetBrowserProductState state;
    auto root = EditorAssetBrowserProjection::Project(scanned.Unwrap(), state);
    ASSERT_TRUE(root.IsOk()) << root.GetError().Message();
    auto projection = std::move(root).Unwrap();
    const auto editing = OverlayEditorAssetBrowserSessionCapabilities(
        projection.Capabilities(), true, true, true);
    EditorAssetBrowserDispatchResult dispatched;
    const std::array<EditorAssetBrowserIntent, 1> cancel{
        EditorCancelAssetBrowserFolderRenameIntent{}};
    ASSERT_TRUE(DispatchEditorAssetBrowserIntents(state, projection, cancel, editing, &assets,
                                                  nullptr, &dispatched)
                    .IsOk());
    ASSERT_EQ(dispatched.composition.size(), 1U);
    EXPECT_EQ(dispatched.composition.front().kind,
              EditorAssetBrowserCompositionKind::CancelFolderRename);
    EXPECT_TRUE(std::filesystem::is_directory(project.contentRoot / "Meshes"));
    assets.Close();
    ASSERT_TRUE(jobs.Shutdown().IsOk());
}

TEST(EditorUtilityPaneIntegration, NewFolderThenInPlaceRenameAndExistingFolderRename) {
    auto created = tests::TempDir::Create("editor_asset_browser_new_folder_then_rename");
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto directory = std::move(created).Unwrap();
    config::Project project;
    project.id = core::GenerateProjectIdV4();
    project.name = "Test";
    project.projectRoot = directory.Path();
    project.contentRoot = directory.Subpath("Content");
    ASSERT_TRUE(std::filesystem::create_directory(project.contentRoot));
    jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize({.singleThread = true}).IsOk());
    EditorProjectAssets assets;
    ASSERT_TRUE(assets.Open(project, jobs).IsOk());
    auto pump = [&] {
        ASSERT_TRUE(jobs.PumpMainThreadJobs().IsOk());
        auto polled = assets.Poll();
        ASSERT_TRUE(polled.IsOk()) << polled.GetError().Message();
        ASSERT_FALSE(assets.IsScanning());
    };
    pump();
    auto scanned = EditorAssetBrowserCatalog::FromCatalog(assets.Snapshot()->catalog);
    ASSERT_TRUE(scanned.IsOk()) << scanned.GetError().Message();
    EditorAssetBrowserProductState state;
    auto root = EditorAssetBrowserProjection::Project(scanned.Unwrap(), state);
    ASSERT_TRUE(root.IsOk()) << root.GetError().Message();
    auto projection = std::move(root).Unwrap();
    const auto idle = OverlayEditorAssetBrowserSessionCapabilities(projection.Capabilities(), true,
                                                                   true, false);
    EditorAssetBrowserDispatchResult dispatched;
    const std::array<EditorAssetBrowserIntent, 1> create{
        EditorNewAssetBrowserFolderIntent{.parentFolderId = std::string(kEditorProjectContentRootId)}};
    ASSERT_TRUE(DispatchEditorAssetBrowserIntents(state, projection, create, idle, &assets, nullptr,
                                                  &dispatched)
                    .IsOk());
    EXPECT_EQ(dispatched.composition.front().kind,
              EditorAssetBrowserCompositionKind::CreateFolder);
    const auto label = NextNewFolderLabel({});
    ASSERT_TRUE(assets.CreateFolder(label).IsOk());
    pump();
    auto afterCreate = EditorAssetBrowserCatalog::FromCatalog(assets.Snapshot()->catalog);
    ASSERT_TRUE(afterCreate.IsOk()) << afterCreate.GetError().Message();
    auto createdProjection =
        EditorAssetBrowserProjection::Project(afterCreate.Unwrap(), state);
    ASSERT_TRUE(createdProjection.IsOk()) << createdProjection.GetError().Message();
    projection = std::move(createdProjection).Unwrap();
    const auto editing = OverlayEditorAssetBrowserSessionCapabilities(
        projection.Capabilities(), true, true, true);
    EXPECT_FALSE(editing.createFolder);
    EXPECT_FALSE(editing.beginFolderRename);
    EXPECT_TRUE(editing.completeFolderRename);
    dispatched = {};
    const std::array<EditorAssetBrowserIntent, 1> commit{
        EditorCommitAssetBrowserFolderRenameIntent{}};
    ASSERT_TRUE(DispatchEditorAssetBrowserIntents(state, projection, commit, editing, &assets,
                                                  nullptr, &dispatched)
                    .IsOk());
    EXPECT_EQ(dispatched.composition.front().kind,
              EditorAssetBrowserCompositionKind::CommitFolderRename);
    ASSERT_TRUE(assets.RenameFolder(label, "Props").IsOk());
    pump();
    EXPECT_TRUE(std::filesystem::is_directory(project.contentRoot / "Props"));
    EXPECT_FALSE(std::filesystem::exists(project.contentRoot / label));

    ASSERT_TRUE(assets.CreateFolder("Meshes").IsOk());
    pump();
    auto afterExisting = EditorAssetBrowserCatalog::FromCatalog(assets.Snapshot()->catalog);
    ASSERT_TRUE(afterExisting.IsOk()) << afterExisting.GetError().Message();
    auto existingProjection =
        EditorAssetBrowserProjection::Project(afterExisting.Unwrap(), state);
    ASSERT_TRUE(existingProjection.IsOk()) << existingProjection.GetError().Message();
    projection = std::move(existingProjection).Unwrap();
    const auto existingEdit = OverlayEditorAssetBrowserSessionCapabilities(
        projection.Capabilities(), true, true, true);
    dispatched = {};
    ASSERT_TRUE(DispatchEditorAssetBrowserIntents(state, projection, commit, existingEdit, &assets,
                                                  nullptr, &dispatched)
                    .IsOk());
    ASSERT_TRUE(assets.RenameFolder("Meshes", "Models").IsOk());
    pump();
    EXPECT_TRUE(std::filesystem::is_directory(project.contentRoot / "Models"));
    EXPECT_FALSE(std::filesystem::exists(project.contentRoot / "Meshes"));
    assets.Close();
    ASSERT_TRUE(jobs.Shutdown().IsOk());
}

} // namespace
} // namespace duct::editor
