#include "editor-app/app/product/development/editor_asset_browser_visual_review.h"
#include "editor-app/app/product/development/editor_console_visual_review.h"
#include "editor-app/app/product/development/editor_scene_visual_review.h"
#include "editor-app/app/product/diagnostics/editor_output_log_store.h"
#include "editor-app/app/product/dispatch/editor_asset_browser_intent_dispatcher.h"
#include "editor-app/app/product/dispatch/editor_inspector_intent_route.h"
#include "editor-app/app/product/dispatch/editor_output_log_intent_dispatcher.h"
#include "editor-app/app/product/editor_asset_browser_name_edit.h"
#include "editor-app/app/product/editor_project_assets.h"
#include "editor-app/app/product/projection/editor_asset_browser_projector.h"
#include "editor-app/app/product/projection/editor_output_log_projector.h"
#include "engine/core/config/project_config.h"
#include "engine/core/identity/asset_id.h"
#include "engine/core/identity/guid.h"
#include "engine/core/identity/project_id.h"
#include "engine/jobs/job_system.h"
#include "engine/resource/asset_manifest.h"

#include "tests/shared/temp_dir.h"
#include "tests/support/ui_layout_scale_test_support.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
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
                           std::string message) -> log::RecentEntry {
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
        asset_database::QueryAssets({project.projectRoot, project.contentRoot}, cancelled);
    ASSERT_TRUE(queried.IsOk()) << queried.GetError().Message();
    auto scanned = AssetBrowserCatalog::FromCatalog(queried.Unwrap());
    ASSERT_TRUE(scanned.IsOk()) << scanned.GetError().Message();
    auto catalog = std::move(scanned).Unwrap();
    ASSERT_EQ(catalog.Folders().size(), 4U);
    ASSERT_EQ(catalog.Assets().size(), 3U);
    EXPECT_TRUE(std::ranges::any_of(catalog.Folders(), [](const auto& folder) {
        return folder.stableId == kProjectTrashRootId && !folder.contentFolder;
    }));

    AssetBrowserProductState state;
    auto root = AssetBrowserProjection::Project(catalog, state);
    ASSERT_TRUE(root.IsOk()) << root.GetError().Message();
    auto projection = std::move(root).Unwrap();
    auto idle = asset_browser::ProjectAssets(projection.Model());
    ASSERT_TRUE(idle.IsOk()) << idle.GetError().Message();
    ASSERT_EQ(idle.Unwrap().size(), 1U);
    EXPECT_EQ(projection.Model().assets[idle.Unwrap().front()].type, "Scene");
    EXPECT_TRUE(projection.Model().assets[idle.Unwrap().front()].status.empty());
    EXPECT_TRUE(projection.Capabilities().importAssets);
    EXPECT_TRUE(projection.Capabilities().createFolder);
    const auto idleCaps =
        OverlayAssetBrowserSessionCapabilities(projection.Capabilities(), true, false, false);
    EXPECT_FALSE(idleCaps.importAssets);
    EXPECT_TRUE(idleCaps.createFolder);
    EXPECT_TRUE(idleCaps.beginRename);
    EXPECT_FALSE(idleCaps.completeRename);

    const std::array<asset_browser::Intent, 1> navigate{
        asset_browser::NavigateFolderIntent{.stableId = "content:/Meshes"}};
    ASSERT_TRUE(
        DispatchAssetBrowserIntents(state, projection, navigate, projection.Capabilities()).IsOk());
    auto meshes = AssetBrowserProjection::Project(catalog, state);
    ASSERT_TRUE(meshes.IsOk()) << meshes.GetError().Message();
    auto meshProjection = std::move(meshes).Unwrap();
    auto meshContent = asset_browser::ProjectAssets(meshProjection.Model());
    ASSERT_TRUE(meshContent.IsOk()) << meshContent.GetError().Message();
    ASSERT_EQ(meshContent.Unwrap().size(), 1U);
    EXPECT_EQ(meshProjection.Model().assets[meshContent.Unwrap().front()].type, "Static Mesh");
    EXPECT_EQ(meshProjection.Model().assets[meshContent.Unwrap().front()].stableId,
              "source:28:Content/Meshes/wall.ductmesh::content:");

    const auto before = state.currentFolderId;
    const std::array<asset_browser::Intent, 1> unavailable{
        asset_browser::RequestActionIntent{.action = asset_browser::Action::Import}};
    EXPECT_TRUE(DispatchAssetBrowserIntents(state, meshProjection, unavailable,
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
        asset_database::QueryAssets({project.projectRoot, project.contentRoot}, cancelled);
    ASSERT_TRUE(queried.IsOk()) << queried.GetError().Message();
    auto scanned = AssetBrowserCatalog::FromCatalog(queried.Unwrap());
    ASSERT_TRUE(scanned.IsOk()) << scanned.GetError().Message();
    auto catalog = std::move(scanned).Unwrap();
    AssetBrowserProductState state;
    auto root = AssetBrowserProjection::Project(catalog, state);
    ASSERT_TRUE(root.IsOk()) << root.GetError().Message();
    const auto loose =
        std::ranges::find(root.Unwrap().Model().assets, "loose", &asset_browser::AssetModel::label);
    ASSERT_NE(loose, root.Unwrap().Model().assets.end());
    state.selectedAssetId = std::string(loose->stableId);
    auto selected = AssetBrowserProjection::Project(catalog, state);
    ASSERT_TRUE(selected.IsOk()) << selected.GetError().Message();
    auto projection = std::move(selected).Unwrap();
    const auto capabilities =
        OverlayAssetBrowserSessionCapabilities(projection.Capabilities(), true, true, false);
    EXPECT_FALSE(capabilities.reimport);
    EXPECT_FALSE(capabilities.trashAssets);

    AssetBrowserDispatchResult dispatched;
    const std::array<asset_browser::Intent, 1> reimport{
        asset_browser::RequestActionIntent{.action = asset_browser::Action::Reimport}};
    EXPECT_TRUE(DispatchAssetBrowserIntents(state, projection, reimport, capabilities, nullptr,
                                            nullptr, &dispatched)
                    .IsErr());
    EXPECT_TRUE(dispatched.composition.empty());
    const std::array<asset_browser::Intent, 1> trash{
        asset_browser::RequestActionIntent{.action = asset_browser::Action::Trash}};
    EXPECT_TRUE(DispatchAssetBrowserIntents(state, projection, trash, capabilities, nullptr,
                                            nullptr, &dispatched)
                    .IsErr());
    const auto scanning =
        OverlayAssetBrowserSessionCapabilities(projection.Capabilities(), false, false, false);
    const std::array<asset_browser::Intent, 1> create{
        asset_browser::RequestActionIntent{.action = asset_browser::Action::NewFolder}};
    EXPECT_TRUE(DispatchAssetBrowserIntents(state, projection, create, scanning, nullptr, nullptr,
                                            &dispatched)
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
        asset_database::QueryAssets({project.projectRoot, project.contentRoot}, cancelled);
    ASSERT_TRUE(queried.IsOk()) << queried.GetError().Message();
    auto scanned = AssetBrowserCatalog::FromCatalog(queried.Unwrap());
    ASSERT_TRUE(scanned.IsOk()) << scanned.GetError().Message();
    auto catalog = std::move(scanned).Unwrap();
    AssetBrowserProductState state;
    auto root = AssetBrowserProjection::Project(catalog, state);
    ASSERT_TRUE(root.IsOk()) << root.GetError().Message();
    auto projection = std::move(root).Unwrap();
    asset_browser::Capabilities capabilities = projection.Capabilities();
    capabilities.createFolder = true;
    capabilities.trashAssets = true;
    capabilities.beginRename = true;
    capabilities.moveAssets = true;

    const std::array<asset_browser::Intent, 1> missingOwner{
        asset_browser::NewFolderIntent{.parentFolderId = "content:/Meshes"}};
    EXPECT_TRUE(DispatchAssetBrowserIntents(state, projection, missingOwner, capabilities).IsErr());

    AssetBrowserDispatchResult dispatched;
    const std::array<asset_browser::Intent, 2> folderCommands{
        asset_browser::NavigateFolderIntent{.stableId = "content:/Meshes"},
        asset_browser::TrashFolderIntent{.stableId = "content:/Meshes"}};
    ASSERT_TRUE(DispatchAssetBrowserIntents(state, projection, folderCommands, capabilities,
                                            nullptr, nullptr, &dispatched)
                    .IsOk());
    EXPECT_EQ(state.currentFolderId, "content:/Meshes");
    ASSERT_EQ(dispatched.composition.size(), 1U);
    EXPECT_EQ(dispatched.composition.front().kind, AssetBrowserCompositionKind::TrashFolder);
    EXPECT_EQ(dispatched.composition.front().stableId, "content:/Meshes");

    dispatched = {};
    const std::array<asset_browser::Intent, 1> pathForm{
        asset_browser::RequestActionIntent{.action = asset_browser::Action::Move}};
    ASSERT_TRUE(DispatchAssetBrowserIntents(state, projection, pathForm, capabilities, nullptr,
                                            nullptr, &dispatched)
                    .IsOk());
    ASSERT_EQ(dispatched.composition.size(), 1U);
    EXPECT_EQ(dispatched.composition.front().kind, AssetBrowserCompositionKind::OpenAssetPathForm);
    EXPECT_EQ(dispatched.composition.front().action, asset_browser::Action::Move);

    const std::array<asset_browser::Intent, 1> illegal{
        asset_browser::RequestActionIntent{.action = asset_browser::Action::Rename}};
    EXPECT_TRUE(DispatchAssetBrowserIntents(state, projection, illegal, capabilities, nullptr,
                                            nullptr, &dispatched)
                    .IsErr());
}

TEST(EditorUtilityPaneIntegration, AssetBrowserVisualReviewOwnsOverflowAndScrollState) {
    auto created = AssetBrowserVisualReview::Create();
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto review = std::move(created).Unwrap();

    const auto& model = review.Model();
    auto validModel = asset_browser::ValidateModel(model);
    ASSERT_TRUE(validModel.IsOk()) << validModel.GetError().Message();
    EXPECT_GE(model.folders.size(), 33U);
    EXPECT_GE(model.assets.size(), 64U);
    const auto layoutScale = duct::test::MakeLayoutScale();
    auto sourceLayout =
        asset_browser::ComputeSourceLayout(232.0F, 200.0F, model.folders.size(), layoutScale);
    ASSERT_TRUE(sourceLayout.IsOk()) << sourceLayout.GetError().Message();
    EXPECT_TRUE(sourceLayout.Unwrap().scrollbarVisible);
    auto contentLayout = asset_browser::ComputeContentLayout(
        500.0F, 200.0F, model.assets.size(), model.viewMode, model.thumbnailSize, layoutScale);
    ASSERT_TRUE(contentLayout.IsOk()) << contentLayout.GetError().Message();
    EXPECT_TRUE(contentLayout.Unwrap().scrollbarVisible);
    EXPECT_FALSE(review.Capabilities().importAssets);
    EXPECT_FALSE(review.Capabilities().createFolder);

    const std::array<asset_browser::Intent, 2> scrolls{
        asset_browser::SetSourceScrollIntent{.offset = 47.0F},
        asset_browser::SetContentScrollIntent{.offset = 83.0F},
    };
    auto appliedScrolls = review.Apply(scrolls);
    ASSERT_TRUE(appliedScrolls.IsOk()) << appliedScrolls.GetError().Message();
    EXPECT_FLOAT_EQ(review.UiState().sourceScroll, 47.0F);
    EXPECT_FLOAT_EQ(review.UiState().contentScroll, 83.0F);

    const std::array<asset_browser::Intent, 1> ioAction{
        asset_browser::RequestActionIntent{.action = asset_browser::Action::Import}};
    EXPECT_TRUE(review.Apply(ioAction).IsErr());
    EXPECT_FLOAT_EQ(review.UiState().sourceScroll, 47.0F);
    EXPECT_FLOAT_EQ(review.UiState().contentScroll, 83.0F);
}

TEST(EditorUtilityPaneIntegration, OutputLogProjectsRealEntriesAndPreservesPauseClearState) {
    log::RecentSnapshot source{
        .entries = {MakeLog(1, log::Level::Info, "Editor", "opened scene"),
                    MakeLog(2, log::Level::Warn, "Resource", "missing thumbnail")},
        .capacity = 8,
        .nextSequence = 3,
    };
    OutputLogUiState state;
    OutputLogStore store;
    auto projected = store.ApplySnapshot(source, state, true);
    ASSERT_TRUE(projected.IsOk()) << projected.GetError().Message();
    const auto& projection = store.Projection();
    ASSERT_EQ(projection.Model().entries.size(), 2U);
    EXPECT_EQ(projection.Model().counts.warnings, 1U);
    EXPECT_EQ(projection.Model().channels.size(), 3U);
    EXPECT_EQ(projection.Model().entries.front().action, OutputLogEntryAction::None);
    EXPECT_EQ(projection.Model().entries.front().channelLabel, "Editor");

    const std::string selectedChannel{projection.Model().channels[1].stableId};
    const std::array<OutputLogIntent, 1> selectChannel{
        SetOutputLogChannelIntent{.stableId = selectedChannel}};
    ASSERT_TRUE(DispatchOutputLogIntents(state, projection, selectChannel).IsOk());
    EXPECT_EQ(state.activeChannelId, selectedChannel);

    const std::array<OutputLogIntent, 1> pause{SetOutputLogPausedIntent{.paused = true}};
    ASSERT_TRUE(DispatchOutputLogIntents(state, projection, pause).IsOk());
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
    const std::array<OutputLogIntent, 2> rejectedBatch{
        SetOutputLogSearchIntent{.search = "device"},
        ToggleOutputLogEntryIntent{.stableId = "output:/entry/1"},
    };
    EXPECT_TRUE(DispatchOutputLogIntents(state, pausedProjection, rejectedBatch).IsErr());
    EXPECT_EQ(state.search, searchBefore);

    const std::array<OutputLogIntent, 1> clear{ClearOutputLogIntent{}};
    ASSERT_TRUE(DispatchOutputLogIntents(state, pausedProjection, clear).IsOk());
    EXPECT_EQ(state.clearedThroughSequence, 3U);
}

TEST(EditorUtilityPaneIntegration, ConsoleVisualReviewOwnsFixtureInteractionsOnly) {
    auto created = ConsoleVisualReview::Create();
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto review = std::move(created).Unwrap();

    auto initialTranscript = review.BuildTranscriptModel();
    auto initial = review.Model(initialTranscript);
    ASSERT_TRUE(ValidateConsoleModel(initial).IsOk());
    EXPECT_EQ(initial.activeContextId, "editor");
    EXPECT_FALSE(initial.transcript.empty());

    const std::array<ConsoleIntent, 4> interactions{
        SetConsoleContextIntent{.stableId = "render"},
        SetConsoleDraftIntent{.draft = "reload.shaders"},
        ExecuteConsoleCommandIntent{},
        SetConsolePausedIntent{.paused = true},
    };
    ASSERT_TRUE(review.Apply(interactions).IsOk());

    auto updatedTranscript = review.BuildTranscriptModel();
    auto updated = review.Model(updatedTranscript);
    ASSERT_TRUE(ValidateConsoleModel(updated).IsOk());
    EXPECT_EQ(updated.activeContextId, "render");
    EXPECT_TRUE(updated.paused);
    EXPECT_TRUE(updated.draft.empty());
    ASSERT_FALSE(updated.transcript.empty());
    EXPECT_EQ(updated.transcript.back().context, "Render");
    EXPECT_EQ(updated.transcript.back().command, "reload.shaders");

    const std::array<ConsoleIntent, 1> invalid{
        SetConsoleContextIntent{.stableId = "missing"},
    };
    EXPECT_TRUE(review.Apply(invalid).IsErr());
    auto afterRejectedTranscript = review.BuildTranscriptModel();
    EXPECT_EQ(review.Model(afterRejectedTranscript).activeContextId, "render");
}

TEST(EditorUtilityPaneIntegration, SceneVisualReviewOwnsFixtureInteractionsOnly) {
    auto created = SceneVisualReview::Create();
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto review = std::move(created).Unwrap();

    const auto initial = review.Model();
    ASSERT_TRUE(hierarchy::ValidateModel(initial).IsOk());
    ASSERT_EQ(initial.activeTab, hierarchy::Tab::Scene);
    ASSERT_GT(initial.rows.size(), 12U);
    EXPECT_TRUE(initial.rows[6].selected);
    EXPECT_FALSE(initial.rows[8].visible);
    const UiKey selectedHierarchyKey = initial.rows[11].key;
    const UiKey expandedHierarchyKey = initial.rows[1].key;
    const UiKey visibleHierarchyKey = initial.rows[8].key;

    const auto inspector = review.InspectorModel();
    const auto inspectorValid = inspector::ValidateModel(inspector);
    ASSERT_TRUE(inspectorValid.IsOk()) << inspectorValid.GetError().Message();
    EXPECT_EQ(inspector.identity.name, "Main Hall");
    ASSERT_GE(inspector.sections.size(), 2U);
    EXPECT_FALSE(inspector.sections.front().rows.empty());

    const std::array<inspector::Intent, 2> inspectorInteractions{
        inspector::SetSectionExpandedIntent{.key = inspector.sections.front().key,
                                            .expanded = false},
        inspector::SetScrollIntent{.offset = 12.0F},
    };
    ASSERT_TRUE(review.ApplyInspector(inspectorInteractions).IsOk());
    const auto updatedInspector = review.InspectorModel();
    EXPECT_FALSE(updatedInspector.sections.front().expanded);
    EXPECT_EQ(updatedInspector.scrollOffset, 12.0F);

    const std::array<inspector::Intent, 1> invalidInspectorInteraction{
        inspector::EditPropertyIntent{.key = UiKey{1000},
                                      .phase = inspector::PropertyEditPhase::Begin},
    };
    EXPECT_TRUE(review.ApplyInspector(invalidInspectorInteraction).IsErr());

    const std::array<hierarchy::Intent, 5> interactions{
        hierarchy::SelectRowIntent{.key = selectedHierarchyKey},
        hierarchy::SetRowExpandedIntent{.key = expandedHierarchyKey, .expanded = false},
        hierarchy::SetRowVisibleIntent{.key = visibleHierarchyKey, .visible = true},
        hierarchy::SetRowLockedIntent{.key = selectedHierarchyKey, .locked = true},
        hierarchy::SetFilterIntent{.filter = "camera"},
    };
    const auto hierarchyApplied = review.Apply(interactions);
    ASSERT_TRUE(hierarchyApplied.IsOk()) << hierarchyApplied.GetError().Message();

    const auto updated = review.Model();
    ASSERT_TRUE(hierarchy::ValidateModel(updated).IsOk());
    EXPECT_FALSE(updated.rows[6].selected);
    EXPECT_TRUE(updated.rows[11].selected);
    EXPECT_FALSE(updated.rows[1].expanded);
    EXPECT_TRUE(updated.rows[8].visible);
    EXPECT_TRUE(updated.rows[11].locked);
    EXPECT_EQ(updated.filter, "camera");

    const std::array<hierarchy::Intent, 1> invalid{
        hierarchy::SelectRowIntent{.key = UiKey{999999}},
    };
    EXPECT_TRUE(review.Apply(invalid).IsErr());
    EXPECT_TRUE(review.Model().rows[11].selected);
}

TEST(EditorUtilityPaneIntegration, SceneVisualReviewRoutesInspectorIntentsAwayFromProductState) {
    auto created = SceneVisualReview::Create();
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto review = std::move(created).Unwrap();
    const auto inspector = review.InspectorModel();
    ASSERT_FALSE(inspector.sections.empty());
    const std::array<inspector::Intent, 1> collapse{
        inspector::SetSectionExpandedIntent{.key = inspector.sections.front().key,
                                            .expanded = false},
    };

    const auto routed = RouteInspectorIntents({.visualReview = &review, .intents = collapse});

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
    ProjectAssets assets;
    ASSERT_TRUE(assets.Open(project, jobs).IsOk());
    auto pump = [&] {
        ASSERT_TRUE(jobs.PumpMainThreadJobs().IsOk());
        auto polled = assets.Poll();
        ASSERT_TRUE(polled.IsOk()) << polled.GetError().Message();
        ASSERT_FALSE(assets.IsScanning());
    };
    pump();

    auto scanned = AssetBrowserCatalog::FromCatalog(assets.Snapshot()->catalog);
    ASSERT_TRUE(scanned.IsOk()) << scanned.GetError().Message();
    auto catalog = std::move(scanned).Unwrap();
    AssetBrowserProductState state;
    auto root = AssetBrowserProjection::Project(catalog, state);
    ASSERT_TRUE(root.IsOk()) << root.GetError().Message();
    auto projection = std::move(root).Unwrap();
    const auto editing =
        OverlayAssetBrowserSessionCapabilities(projection.Capabilities(), true, true, true);
    EXPECT_FALSE(editing.createFolder);
    EXPECT_FALSE(editing.beginRename);
    EXPECT_TRUE(editing.completeRename);

    AssetBrowserDispatchResult dispatched;
    const std::array<asset_browser::Intent, 1> commit{asset_browser::CommitRenameIntent{}};
    ASSERT_TRUE(DispatchAssetBrowserIntents(state, projection, commit, editing, &assets, nullptr,
                                            &dispatched)
                    .IsOk());
    ASSERT_EQ(dispatched.composition.size(), 1U);
    EXPECT_EQ(dispatched.composition.front().kind, AssetBrowserCompositionKind::CommitRename);
    ASSERT_TRUE(assets.RenameFolder("Meshes", "Models").IsOk());
    pump();
    EXPECT_TRUE(std::filesystem::is_directory(project.contentRoot / "Models"));
    EXPECT_FALSE(std::filesystem::exists(project.contentRoot / "Meshes"));

    dispatched = {};
    const std::array<asset_browser::Intent, 1> blurCommit{asset_browser::CommitRenameIntent{}};
    ASSERT_TRUE(DispatchAssetBrowserIntents(state, projection, blurCommit, editing, &assets,
                                            nullptr, &dispatched)
                    .IsOk());
    EXPECT_EQ(dispatched.composition.front().kind, AssetBrowserCompositionKind::CommitRename);

    dispatched = {};
    const std::array<asset_browser::Intent, 1> create{
        asset_browser::RequestActionIntent{.action = asset_browser::Action::NewFolder}};
    EXPECT_TRUE(DispatchAssetBrowserIntents(state, projection, create, editing, &assets, nullptr,
                                            &dispatched)
                    .IsErr());
    dispatched = {};
    const std::array<asset_browser::Intent, 1> beginAnother{
        asset_browser::BeginRenameIntent{.stableId = "content:/Meshes"}};
    EXPECT_TRUE(DispatchAssetBrowserIntents(state, projection, beginAnother, editing, &assets,
                                            nullptr, &dispatched)
                    .IsErr());
    EXPECT_TRUE(std::filesystem::is_directory(project.contentRoot / "Models"));

    const auto idle =
        OverlayAssetBrowserSessionCapabilities(projection.Capabilities(), true, true, false);
    dispatched = {};
    auto noEdit =
        DispatchAssetBrowserIntents(state, projection, commit, idle, &assets, nullptr, &dispatched);
    ASSERT_TRUE(noEdit.IsErr());
    EXPECT_NE(std::string(noEdit.GetError().Message()).find("active rename"), std::string::npos);

    ASSERT_TRUE(assets.CreateFolder("BusyHold").IsOk());
    EXPECT_TRUE(assets.IsScanning());
    const auto busy =
        OverlayAssetBrowserSessionCapabilities(projection.Capabilities(), false, true, true);
    dispatched = {};
    auto busyCommit =
        DispatchAssetBrowserIntents(state, projection, commit, busy, &assets, nullptr, &dispatched);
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
    ProjectAssets assets;
    ASSERT_TRUE(assets.Open(project, jobs).IsOk());
    auto pump = [&] {
        ASSERT_TRUE(jobs.PumpMainThreadJobs().IsOk());
        auto polled = assets.Poll();
        ASSERT_TRUE(polled.IsOk()) << polled.GetError().Message();
        ASSERT_FALSE(assets.IsScanning());
    };
    pump();
    auto scanned = AssetBrowserCatalog::FromCatalog(assets.Snapshot()->catalog);
    ASSERT_TRUE(scanned.IsOk()) << scanned.GetError().Message();
    AssetBrowserProductState state;
    auto root = AssetBrowserProjection::Project(scanned.Unwrap(), state);
    ASSERT_TRUE(root.IsOk()) << root.GetError().Message();
    auto projection = std::move(root).Unwrap();
    const auto editing =
        OverlayAssetBrowserSessionCapabilities(projection.Capabilities(), true, true, true);
    AssetBrowserDispatchResult dispatched;
    const std::array<asset_browser::Intent, 1> cancel{asset_browser::CancelRenameIntent{}};
    ASSERT_TRUE(DispatchAssetBrowserIntents(state, projection, cancel, editing, &assets, nullptr,
                                            &dispatched)
                    .IsOk());
    ASSERT_EQ(dispatched.composition.size(), 1U);
    EXPECT_EQ(dispatched.composition.front().kind, AssetBrowserCompositionKind::CancelRename);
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
    ProjectAssets assets;
    ASSERT_TRUE(assets.Open(project, jobs).IsOk());
    auto pump = [&] {
        ASSERT_TRUE(jobs.PumpMainThreadJobs().IsOk());
        auto polled = assets.Poll();
        ASSERT_TRUE(polled.IsOk()) << polled.GetError().Message();
        ASSERT_FALSE(assets.IsScanning());
    };
    pump();
    auto scanned = AssetBrowserCatalog::FromCatalog(assets.Snapshot()->catalog);
    ASSERT_TRUE(scanned.IsOk()) << scanned.GetError().Message();
    AssetBrowserProductState state;
    auto root = AssetBrowserProjection::Project(scanned.Unwrap(), state);
    ASSERT_TRUE(root.IsOk()) << root.GetError().Message();
    auto projection = std::move(root).Unwrap();
    const auto idle =
        OverlayAssetBrowserSessionCapabilities(projection.Capabilities(), true, true, false);
    AssetBrowserDispatchResult dispatched;
    const std::array<asset_browser::Intent, 1> create{
        asset_browser::NewFolderIntent{.parentFolderId = std::string(kProjectContentRootId)}};
    ASSERT_TRUE(
        DispatchAssetBrowserIntents(state, projection, create, idle, &assets, nullptr, &dispatched)
            .IsOk());
    EXPECT_EQ(dispatched.composition.front().kind, AssetBrowserCompositionKind::CreateFolder);
    const auto label = NextNewFolderLabel({});
    ASSERT_TRUE(assets.CreateFolder(label).IsOk());
    pump();
    auto afterCreate = AssetBrowserCatalog::FromCatalog(assets.Snapshot()->catalog);
    ASSERT_TRUE(afterCreate.IsOk()) << afterCreate.GetError().Message();
    auto createdProjection = AssetBrowserProjection::Project(afterCreate.Unwrap(), state);
    ASSERT_TRUE(createdProjection.IsOk()) << createdProjection.GetError().Message();
    projection = std::move(createdProjection).Unwrap();
    const auto editing =
        OverlayAssetBrowserSessionCapabilities(projection.Capabilities(), true, true, true);
    EXPECT_FALSE(editing.createFolder);
    EXPECT_FALSE(editing.beginRename);
    EXPECT_TRUE(editing.completeRename);
    dispatched = {};
    const std::array<asset_browser::Intent, 1> commit{asset_browser::CommitRenameIntent{}};
    ASSERT_TRUE(DispatchAssetBrowserIntents(state, projection, commit, editing, &assets, nullptr,
                                            &dispatched)
                    .IsOk());
    EXPECT_EQ(dispatched.composition.front().kind, AssetBrowserCompositionKind::CommitRename);
    ASSERT_TRUE(assets.RenameFolder(label, "Props").IsOk());
    pump();
    EXPECT_TRUE(std::filesystem::is_directory(project.contentRoot / "Props"));
    EXPECT_FALSE(std::filesystem::exists(project.contentRoot / label));

    ASSERT_TRUE(assets.CreateFolder("Meshes").IsOk());
    pump();
    auto afterExisting = AssetBrowserCatalog::FromCatalog(assets.Snapshot()->catalog);
    ASSERT_TRUE(afterExisting.IsOk()) << afterExisting.GetError().Message();
    auto existingProjection = AssetBrowserProjection::Project(afterExisting.Unwrap(), state);
    ASSERT_TRUE(existingProjection.IsOk()) << existingProjection.GetError().Message();
    projection = std::move(existingProjection).Unwrap();
    const auto existingEdit =
        OverlayAssetBrowserSessionCapabilities(projection.Capabilities(), true, true, true);
    dispatched = {};
    ASSERT_TRUE(DispatchAssetBrowserIntents(state, projection, commit, existingEdit, &assets,
                                            nullptr, &dispatched)
                    .IsOk());
    ASSERT_TRUE(assets.RenameFolder("Meshes", "Models").IsOk());
    pump();
    EXPECT_TRUE(std::filesystem::is_directory(project.contentRoot / "Models"));
    EXPECT_FALSE(std::filesystem::exists(project.contentRoot / "Meshes"));
    assets.Close();
    ASSERT_TRUE(jobs.Shutdown().IsOk());
}

[[nodiscard]] auto MakeHelmetCatalog() -> asset_database::Catalog {
    asset_database::Catalog source;
    source.projectRoot = "C:/duct/project";
    source.contentRoot = "C:/duct/project/Content";
    source.folders = {"", "Scenes"};
    const auto meshId = core::GenerateAssetIdV4();
    source.assets.push_back({
        .sourcePath = "Content/Scenes/DamagedHelmet.glb",
        .assetId = meshId,
        .sourceAssetId = meshId,
        .identity = asset_database::AssetIdentityState::Valid,
        .artifactState = asset_database::AssetArtifactState::Recorded,
        .artifact =
            asset_database::AssetDatabaseEntry{.assetId = meshId,
                                               .sourcePath = "Content/Scenes/DamagedHelmet.glb",
                                               .kind = resource::ManifestAssetKind::Mesh},
    });
    source.assets.push_back({
        .sourcePath = "Content/loose.glb",
        .identity = asset_database::AssetIdentityState::Untracked,
    });
    return source;
}

TEST(EditorUtilityPaneIntegration, TrashViewSelectsProjectedAssetsAndRejectsUnknownIds) {
    auto source = MakeHelmetCatalog();
    const auto trashedId = core::GenerateAssetIdV4();
    source.assets.push_back({
        .sourcePath = "Content/Scenes/OldHelmet.glb",
        .assetId = trashedId,
        .presence = asset_database::AssetSourcePresence::Trashed,
        .identity = asset_database::AssetIdentityState::Valid,
        .artifactState = asset_database::AssetArtifactState::Recorded,
        .artifact = asset_database::AssetDatabaseEntry{.assetId = trashedId,
                                                       .sourcePath = "Content/Scenes/OldHelmet.glb",
                                                       .kind = resource::ManifestAssetKind::Mesh},
    });
    auto catalog = AssetBrowserCatalog::FromCatalog(source);
    ASSERT_TRUE(catalog.IsOk()) << catalog.GetError().Message();
    AssetBrowserProductState trash;
    trash.currentFolderId = std::string(kProjectTrashRootId);
    trash.history = {std::string(kProjectContentRootId), std::string(kProjectTrashRootId)};
    trash.historyIndex = 1;
    auto projected = AssetBrowserProjection::Project(catalog.Unwrap(), trash);
    ASSERT_TRUE(projected.IsOk()) << projected.GetError().Message();
    const auto oldHelmet = std::ranges::find(projected.Unwrap().Model().assets, "OldHelmet",
                                             &asset_browser::AssetModel::label);
    ASSERT_NE(oldHelmet, projected.Unwrap().Model().assets.end());
    EXPECT_TRUE(projected.Unwrap().HasAsset(oldHelmet->stableId));

    const std::array<asset_browser::Intent, 1> select{
        asset_browser::SelectAssetIntent{.stableId = std::string(oldHelmet->stableId)}};
    ASSERT_TRUE(DispatchAssetBrowserIntents(trash, projected.Unwrap(), select,
                                            projected.Unwrap().Capabilities())
                    .IsOk());
    EXPECT_EQ(trash.selectedAssetId, oldHelmet->stableId);
    EXPECT_TRUE(trash.selectedFolderId.empty());
    EXPECT_EQ(trash.currentFolderId, kProjectTrashRootId);
    auto selected = AssetBrowserProjection::Project(catalog.Unwrap(), trash);
    ASSERT_TRUE(selected.IsOk()) << selected.GetError().Message();

    const auto before = trash.selectedAssetId;
    const std::array<asset_browser::Intent, 1> unknown{
        asset_browser::SelectAssetIntent{.stableId = "asset:missing"}};
    EXPECT_TRUE(DispatchAssetBrowserIntents(trash, selected.Unwrap(), unknown,
                                            selected.Unwrap().Capabilities())
                    .IsErr());
    EXPECT_EQ(trash.selectedAssetId, before);
}

TEST(EditorUtilityPaneIntegration, SelectingATreeAssetRevealsItsParentFolder) {
    auto catalog = AssetBrowserCatalog::FromCatalog(MakeHelmetCatalog());
    ASSERT_TRUE(catalog.IsOk()) << catalog.GetError().Message();
    AssetBrowserProductState scenes;
    scenes.currentFolderId = "content:/Scenes";
    scenes.history = {std::string(kProjectContentRootId), "content:/Scenes"};
    scenes.historyIndex = 1;
    auto projected = AssetBrowserProjection::Project(catalog.Unwrap(), scenes);
    ASSERT_TRUE(projected.IsOk()) << projected.GetError().Message();
    const auto loose = std::ranges::find(projected.Unwrap().Model().assets, "loose",
                                         &asset_browser::AssetModel::label);
    ASSERT_NE(loose, projected.Unwrap().Model().assets.end());
    EXPECT_EQ(loose->parentFolderId, kProjectContentRootId);

    const std::array<asset_browser::Intent, 1> select{
        asset_browser::SelectAssetIntent{.stableId = std::string(loose->stableId)}};
    ASSERT_TRUE(DispatchAssetBrowserIntents(scenes, projected.Unwrap(), select,
                                            projected.Unwrap().Capabilities())
                    .IsOk());
    EXPECT_EQ(scenes.currentFolderId, kProjectContentRootId);
    EXPECT_EQ(scenes.selectedAssetId, loose->stableId);
    EXPECT_TRUE(scenes.selectedFolderId.empty());
    EXPECT_EQ(scenes.history.size(), 3U);
    EXPECT_EQ(scenes.history.back(), kProjectContentRootId);
    auto revealed = AssetBrowserProjection::Project(catalog.Unwrap(), scenes);
    ASSERT_TRUE(revealed.IsOk()) << revealed.GetError().Message();
}

TEST(EditorUtilityPaneIntegration, SearchHitInsideCurrentSubtreeDoesNotNavigate) {
    auto catalog = AssetBrowserCatalog::FromCatalog(MakeHelmetCatalog());
    ASSERT_TRUE(catalog.IsOk()) << catalog.GetError().Message();
    AssetBrowserProductState state;
    state.search = "Helmet";
    auto projected = AssetBrowserProjection::Project(catalog.Unwrap(), state);
    ASSERT_TRUE(projected.IsOk()) << projected.GetError().Message();
    auto hits = asset_browser::ProjectAssets(projected.Unwrap().Model());
    ASSERT_TRUE(hits.IsOk()) << hits.GetError().Message();
    ASSERT_EQ(hits.Unwrap().size(), 1U);
    const auto& helmet = projected.Unwrap().Model().assets[hits.Unwrap().front()];
    EXPECT_EQ(helmet.parentFolderId, "content:/Scenes");

    const std::array<asset_browser::Intent, 1> select{
        asset_browser::SelectAssetIntent{.stableId = std::string(helmet.stableId)}};
    ASSERT_TRUE(DispatchAssetBrowserIntents(state, projected.Unwrap(), select,
                                            projected.Unwrap().Capabilities())
                    .IsOk());
    EXPECT_EQ(state.currentFolderId, kProjectContentRootId);
    EXPECT_EQ(state.selectedAssetId, helmet.stableId);
}

} // namespace
} // namespace duct::editor
