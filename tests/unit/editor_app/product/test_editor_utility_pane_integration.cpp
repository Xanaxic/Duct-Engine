#include "editor-app/app/product/development/editor_asset_browser_visual_review.h"
#include "editor-app/app/product/development/editor_scene_visual_review.h"
#include "editor-app/app/product/diagnostics/editor_console_session.h"
#include "editor-app/app/product/diagnostics/editor_output_log_store.h"
#include "editor-app/app/product/dispatch/editor_asset_browser_session.h"
#include "editor-app/app/product/dispatch/editor_inspector_intent_route.h"
#include "editor-app/app/product/dispatch/editor_output_log_intent_dispatcher.h"
#include "editor-app/app/product/editor_domain_session.h"
#include "editor-app/app/product/editor_product_surface.h"
#include "editor-app/app/product/editor_project_assets.h"
#include "editor-app/app/product/projection/editor_asset_browser_projector.h"
#include "editor-app/app/product/projection/editor_output_log_projector.h"
#include "editor-app/app/workbench/viewport/editor_viewport_controller.h"
#include "engine/core/config/project_config.h"
#include "engine/core/identity/asset_id.h"
#include "engine/core/identity/guid.h"
#include "engine/core/identity/project_id.h"
#include "engine/jobs/job_system.h"
#include "engine/resource/asset_manifest.h"
#include "engine/ui/editor_surfaces/editor_status_bar_surface.h"

#include "tests/shared/temp_dir.h"
#include "tests/support/ui_layout_scale_test_support.h"
#include "tests/unit/editor_app/product/editor_product_path_fixture.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <ranges>
#include <span>
#include <string>
#include <utility>

namespace duct::editor {
namespace {

void WriteFile(const std::filesystem::path& path, std::string_view contents) {
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    ASSERT_TRUE(stream.is_open());
    stream.write(contents.data(), static_cast<std::streamsize>(contents.size()));
    ASSERT_TRUE(stream.good());
}

class AssetBrowserSessionTest : public testing::Test {
  protected:
    void SetUp() override {
        auto created = tests::TempDir::Create("asset_browser_session");
        ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
        directory_.emplace(std::move(created).Unwrap());
        project_.id = core::GenerateProjectIdV4();
        project_.name = "Test";
        project_.projectRoot = directory_->Path();
        project_.contentRoot = directory_->Subpath("Content");
        ASSERT_TRUE(std::filesystem::create_directories(project_.contentRoot / "Meshes"));
        ASSERT_TRUE(jobs_.Initialize({.singleThread = true}).IsOk());
        ASSERT_TRUE(assets_.Open(project_, jobs_).IsOk());
        Complete();
    }

    void TearDown() override {
        assets_.Close();
        EXPECT_TRUE(jobs_.Shutdown().IsOk());
    }

    void Complete(bool expectOperationFailure = false) {
        ASSERT_TRUE(jobs_.PumpMainThreadJobs().IsOk());
        auto polled = assets_.Poll();
        if (expectOperationFailure) {
            ASSERT_TRUE(polled.IsErr());
            EXPECT_EQ(polled.GetError().Code(), ErrorCode::AlreadyExists);
        } else {
            ASSERT_TRUE(polled.IsOk()) << polled.GetError().Message();
        }
        ASSERT_FALSE(assets_.IsScanning());
        auto applied = session_.Poll(state_, assets_);
        ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();
        auto catalog = AssetBrowserCatalog::FromCatalog(assets_.Snapshot()->catalog);
        ASSERT_TRUE(catalog.IsOk()) << catalog.GetError().Message();
        catalog_.emplace(std::move(catalog).Unwrap());
        ReconcileAssetBrowserState(*catalog_, state_);
        Project();
    }

    void Project() {
        auto projected = AssetBrowserProjection::Project(*catalog_, state_);
        ASSERT_TRUE(projected.IsOk()) << projected.GetError().Message();
        projection_.emplace(std::move(projected).Unwrap());
    }

    auto Capabilities() const -> asset_browser::Capabilities {
        return OverlayAssetBrowserSessionCapabilities(projection_->Capabilities(),
                                                      !assets_.IsScanning(), assets_.CanImport(),
                                                      session_.NameEdit().has_value());
    }

    auto Apply(std::span<const asset_browser::Intent> intents, bool accept = true) -> Result<void> {
        auto candidate = state_;
        auto applied = session_.Apply(candidate, *projection_, intents, Capabilities(),
                                      {.assets = &assets_, .catalog = &*catalog_});
        if (applied.IsOk() && accept) {
            state_ = std::move(candidate);
            Project();
        }
        return applied;
    }

    auto Apply(std::initializer_list<asset_browser::Intent> intents) -> Result<void> {
        return Apply(std::span{intents.begin(), intents.size()});
    }

    std::optional<tests::TempDir> directory_{};
    config::Project project_{};
    jobs::JobSystem jobs_{};
    ProjectAssets assets_{};
    AssetBrowserSession session_{};
    AssetBrowserProductState state_{};
    std::optional<AssetBrowserCatalog> catalog_{};
    std::optional<AssetBrowserProjection> projection_{};
};

TEST_F(AssetBrowserSessionTest, PaneRenameUsesSelectionAndPreservesInitiatingPresentation) {
    ASSERT_TRUE(Apply({asset_browser::SelectFolderIntent{"content:/Meshes"}}).IsOk());
    std::vector<asset_browser::Intent> intents;
    session_.QueuePaneAction("duct.action.edit.rename", *projection_, Capabilities(), intents);
    ASSERT_EQ(intents.size(), 1U);
    const auto expected =
        asset_browser::RenamePresentationForFolder(projection_->Model(), "content:/Meshes");
    ASSERT_TRUE(Apply(intents).IsOk());
    ASSERT_TRUE(session_.NameEdit());
    EXPECT_EQ(session_.NameEdit()->itemId, "content:/Meshes");
    EXPECT_EQ(session_.NameEdit()->presentation, expected);
    intents.clear();
    session_.QueuePaneAction("duct.action.edit.delete", *projection_, Capabilities(), intents);
    EXPECT_TRUE(intents.empty());
    ASSERT_TRUE(
        Apply({asset_browser::SetRenameDraftIntent{"Models"}, asset_browser::CommitRenameIntent{}})
            .IsOk());
    ASSERT_TRUE(session_.NameEdit());
    EXPECT_TRUE(session_.NameEdit()->awaitingCatalog);
    Complete();
    EXPECT_FALSE(session_.NameEdit());
    EXPECT_EQ(state_.selectedFolderId, "content:/Models");
    EXPECT_TRUE(std::filesystem::is_directory(project_.contentRoot / "Models"));
    EXPECT_FALSE(std::filesystem::exists(project_.contentRoot / "Meshes"));
}

TEST_F(AssetBrowserSessionTest, EscapeDiscardsDraftAndDoesNotWrite) {
    ASSERT_TRUE(Apply({asset_browser::BeginRenameIntent{.stableId = "content:/Meshes"},
                       asset_browser::SetRenameDraftIntent{"Models"}})
                    .IsOk());
    ASSERT_TRUE(session_.NameEdit());
    ASSERT_TRUE(Apply({asset_browser::CancelRenameIntent{}}).IsOk());
    EXPECT_FALSE(session_.NameEdit());
    EXPECT_FALSE(assets_.IsScanning());
    EXPECT_TRUE(std::filesystem::is_directory(project_.contentRoot / "Meshes"));
    EXPECT_FALSE(std::filesystem::exists(project_.contentRoot / "Models"));
}

TEST_F(AssetBrowserSessionTest, PaneImportRequiresContentFolderAndImportCapability) {
    for (const auto folder : {"content:/Meshes", "trash:/"}) {
        ASSERT_TRUE(Apply({asset_browser::NavigateFolderIntent{folder}}).IsOk());
        for (const bool enabled : {false, true}) {
            auto capabilities = Capabilities();
            // Isolate the folder guard from the projector's own Content capability gate.
            capabilities.importAssets = enabled;
            std::vector<asset_browser::Intent> intents;
            session_.QueuePaneAction("duct.action.file.import_asset", *projection_, capabilities,
                                     intents);
            if (std::string_view(folder) == "content:/Meshes" && enabled) {
                ASSERT_EQ(intents.size(), 1U);
                const auto* request =
                    std::get_if<asset_browser::RequestActionIntent>(&intents.front());
                ASSERT_NE(request, nullptr);
                EXPECT_EQ(request->action, asset_browser::Action::Import);
            } else {
                EXPECT_TRUE(intents.empty()) << folder << ", import enabled=" << enabled;
            }
        }
    }
}

TEST_F(AssetBrowserSessionTest, PaneImportDoesNotInterruptNameEdit) {
    ASSERT_TRUE(Apply({asset_browser::NavigateFolderIntent{"content:/Meshes"},
                       asset_browser::BeginRenameIntent{.stableId = "content:/Meshes"}})
                    .IsOk());
    ASSERT_TRUE(session_.NameEdit());
    auto capabilities = Capabilities();
    capabilities.importAssets = true;
    std::vector<asset_browser::Intent> intents;
    session_.QueuePaneAction("duct.action.file.import_asset", *projection_, capabilities, intents);
    EXPECT_TRUE(intents.empty());
}

TEST_F(AssetBrowserSessionTest, NewFolderRevealsParentAndRenamesAfterCatalogPublication) {
    ASSERT_TRUE(Apply({asset_browser::NewFolderIntent{"content:/Meshes"}}).IsOk());
    EXPECT_EQ(state_.currentFolderId, "content:/Meshes");
    EXPECT_EQ(state_.history.size(), 2U);
    ASSERT_TRUE(session_.NameEdit());
    EXPECT_TRUE(session_.NameEdit()->awaitingCatalog);
    Complete();
    ASSERT_TRUE(session_.NameEdit());
    EXPECT_FALSE(session_.NameEdit()->awaitingCatalog);
    EXPECT_TRUE(session_.NameEdit()->focusRequested);
    ASSERT_TRUE(
        Apply({asset_browser::SetRenameDraftIntent{"Props"}, asset_browser::CommitRenameIntent{}})
            .IsOk());
    Complete();
    EXPECT_FALSE(session_.NameEdit());
    EXPECT_EQ(state_.selectedFolderId, "content:/Meshes/Props");
    EXPECT_TRUE(std::filesystem::is_directory(project_.contentRoot / "Meshes" / "Props"));
}

TEST_F(AssetBrowserSessionTest, DiscardedFrameCandidatePreservesSubmittedOperationWait) {
    const std::array<asset_browser::Intent, 1> create{
        asset_browser::NewFolderIntent{"content:/Meshes"}};
    ASSERT_TRUE(Apply(create, false).IsOk());
    EXPECT_EQ(state_.currentFolderId, kProjectContentRootId);
    ASSERT_TRUE(session_.NameEdit());
    EXPECT_TRUE(session_.NameEdit()->awaitingCatalog);
    Complete();
    ASSERT_TRUE(session_.NameEdit());
    EXPECT_FALSE(session_.NameEdit()->awaitingCatalog);
    EXPECT_TRUE(session_.NameEdit()->focusRequested);
    EXPECT_EQ(state_.currentFolderId, "content:/Meshes");
    EXPECT_EQ(state_.selectedFolderId, "content:/Meshes/New Folder");
    EXPECT_EQ(state_.history.size(), 2U);
    EXPECT_TRUE(std::filesystem::is_directory(project_.contentRoot / "Meshes" / "New Folder"));
}

TEST_F(AssetBrowserSessionTest, InvalidNameKeepsDraftAndMissingEditRejectsCommit) {
    auto missing = Apply({asset_browser::CommitRenameIntent{}});
    ASSERT_TRUE(missing.IsErr());
    EXPECT_EQ(missing.GetError().Code(), ErrorCode::InvalidState);
    ASSERT_TRUE(Apply({asset_browser::BeginRenameIntent{.stableId = "content:/Meshes"}}).IsOk());
    ASSERT_TRUE(
        Apply({asset_browser::SetRenameDraftIntent{".."}, asset_browser::CommitRenameIntent{}})
            .IsOk());
    ASSERT_TRUE(session_.NameEdit());
    EXPECT_EQ(session_.NameEdit()->draft, "..");
    EXPECT_TRUE(session_.NameEdit()->focusRequested);
    EXPECT_FALSE(session_.NameEdit()->awaitingCatalog);
    EXPECT_FALSE(session_.Feedback().empty());
    EXPECT_FALSE(assets_.IsScanning());
}

TEST_F(AssetBrowserSessionTest, FolderNamesAvoidExistingSiblingsAndEscapeKeepsCreatedFolder) {
    ASSERT_TRUE(assets_.CreateFolder("New Folder").IsOk());
    Complete();
    ASSERT_TRUE(assets_.CreateFolder("New Folder (2)").IsOk());
    Complete();
    ASSERT_TRUE(Apply({asset_browser::NewFolderIntent{}}).IsOk());
    Complete();
    ASSERT_TRUE(session_.NameEdit());
    EXPECT_EQ(session_.NameEdit()->draft, "New Folder (3)");
    ASSERT_TRUE(Apply({asset_browser::CancelRenameIntent{}}).IsOk());
    EXPECT_FALSE(session_.NameEdit());
    EXPECT_TRUE(std::filesystem::is_directory(project_.contentRoot / "New Folder (3)"));
}

TEST_F(AssetBrowserSessionTest, RootAndMissingFolderAreRejectedWithoutStartingWrites) {
    ASSERT_TRUE(
        Apply({asset_browser::BeginRenameIntent{.stableId = std::string(kProjectContentRootId)}})
            .IsOk());
    EXPECT_FALSE(session_.NameEdit());
    EXPECT_EQ(session_.Feedback(), "Content root cannot be renamed");
    ASSERT_TRUE(Apply({asset_browser::NewFolderIntent{"content:/Missing"}}).IsOk());
    EXPECT_FALSE(session_.NameEdit());
    EXPECT_EQ(session_.Feedback(), "Folder creation target does not exist");
    EXPECT_FALSE(assets_.IsScanning());
}

TEST_F(AssetBrowserSessionTest, SessionChangeClearsWaitingEditWithoutSelectingItsTarget) {
    ASSERT_TRUE(Apply({asset_browser::NewFolderIntent{"content:/Meshes"}}).IsOk());
    ASSERT_TRUE(session_.NameEdit());
    EXPECT_TRUE(session_.NameEdit()->awaitingCatalog);
    auto commit = Apply({asset_browser::CommitRenameIntent{}});
    ASSERT_TRUE(commit.IsErr());
    EXPECT_EQ(commit.GetError().Code(), ErrorCode::InvalidState);
    assets_.Close();
    const auto selected = state_.selectedFolderId;
    ASSERT_TRUE(session_.Poll(state_, assets_).IsOk());
    EXPECT_FALSE(session_.NameEdit());
    EXPECT_EQ(state_.selectedFolderId, selected);
    EXPECT_EQ(session_.Feedback(), "Asset project session changed");
}

TEST_F(AssetBrowserSessionTest, RenameCollisionPreservesDraftAndExistingDirectories) {
    ASSERT_TRUE(assets_.CreateFolder("Models").IsOk());
    Complete();
    ASSERT_TRUE(Apply({asset_browser::BeginRenameIntent{.stableId = "content:/Meshes"}}).IsOk());
    ASSERT_TRUE(
        Apply({asset_browser::SetRenameDraftIntent{"Models"}, asset_browser::CommitRenameIntent{}})
            .IsOk());
    Complete(true);
    ASSERT_TRUE(session_.NameEdit());
    EXPECT_EQ(session_.NameEdit()->draft, "Models");
    EXPECT_TRUE(session_.NameEdit()->focusRequested);
    EXPECT_FALSE(session_.NameEdit()->awaitingCatalog);
    EXPECT_FALSE(session_.Feedback().empty());
    EXPECT_TRUE(std::filesystem::is_directory(project_.contentRoot / "Models"));
    EXPECT_TRUE(std::filesystem::is_directory(project_.contentRoot / "Meshes"));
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
    ASSERT_EQ(idle.size(), 1U);
    EXPECT_EQ(projection.Model().assets[idle.front()].type, "Scene");
    EXPECT_TRUE(projection.Model().assets[idle.front()].status.empty());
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
        AssetBrowserSession{}.Apply(state, projection, navigate, projection.Capabilities()).IsOk());
    auto meshes = AssetBrowserProjection::Project(catalog, state);
    ASSERT_TRUE(meshes.IsOk()) << meshes.GetError().Message();
    auto meshProjection = std::move(meshes).Unwrap();
    auto meshContent = asset_browser::ProjectAssets(meshProjection.Model());
    ASSERT_EQ(meshContent.size(), 1U);
    EXPECT_EQ(meshProjection.Model().assets[meshContent.front()].type, "Static Mesh");
    EXPECT_EQ(meshProjection.Model().assets[meshContent.front()].stableId,
              "source:28:Content/Meshes/wall.ductmesh::content:");

    const auto before = state.currentFolderId;
    const std::array<asset_browser::Intent, 1> unavailable{
        asset_browser::RequestActionIntent{.action = asset_browser::Action::Import}};
    EXPECT_TRUE(AssetBrowserSession{}
                    .Apply(state, meshProjection, unavailable, meshProjection.Capabilities())
                    .IsErr());
    EXPECT_EQ(state.currentFolderId, before);
}

TEST(EditorUtilityPaneIntegration, SessionRejectsIllegalWriterActions) {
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

    const std::array<asset_browser::Intent, 1> reimport{
        asset_browser::RequestActionIntent{.action = asset_browser::Action::Reimport}};
    EXPECT_TRUE(AssetBrowserSession{}.Apply(state, projection, reimport, capabilities).IsErr());
    const std::array<asset_browser::Intent, 1> trash{
        asset_browser::RequestActionIntent{.action = asset_browser::Action::Trash}};
    EXPECT_TRUE(AssetBrowserSession{}.Apply(state, projection, trash, capabilities).IsErr());
    const auto scanning =
        OverlayAssetBrowserSessionCapabilities(projection.Capabilities(), false, false, false);
    const std::array<asset_browser::Intent, 1> create{
        asset_browser::RequestActionIntent{.action = asset_browser::Action::NewFolder}};
    EXPECT_TRUE(AssetBrowserSession{}.Apply(state, projection, create, scanning).IsErr());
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

    const std::array<OutputLogIntent, 1> selectEntry{
        SelectOutputLogEntryIntent{.stableId = "output:/entry/1"}};
    ASSERT_TRUE(DispatchOutputLogIntents(state, pausedProjection, selectEntry).IsOk());
    EXPECT_EQ(state.selectedEntrySequence, 1U);
    const auto searchBefore = state.search;
    const std::array<OutputLogIntent, 2> rejectedBatch{
        SetOutputLogSearchIntent{.search = "device"},
        SelectOutputLogEntryIntent{.stableId = "output:/entry/2"},
    };
    EXPECT_TRUE(DispatchOutputLogIntents(state, pausedProjection, rejectedBatch).IsErr());
    EXPECT_EQ(state.search, searchBefore);

    const std::array<OutputLogIntent, 1> clear{ClearOutputLogIntent{}};
    ASSERT_TRUE(DispatchOutputLogIntents(state, pausedProjection, clear).IsOk());
    EXPECT_EQ(state.clearedThroughSequence, 3U);
    EXPECT_FALSE(state.selectedEntrySequence.has_value());
}

TEST(EditorUtilityPaneIntegration, ConsoleExecutesLiteralInputAndRelaxesConflictingFilters) {
    ConsoleService service;
    ConsoleUiState state;
    bool statsOverlay = true;
    const ConsoleExecutionContext context{.statsOverlay = &statsOverlay};
    const auto send = [&](ConsoleIntent intent) {
        ApplyConsoleIntents(state, service, context, nullptr, {&intent, 1});
    };
    send(SetConsoleScopeIntent{.scope = ConsolePaneScope::Scene});
    send(SetConsoleSearchIntent{.search = "unmatched"});
    send(ToggleConsoleErrorsIntent{});
    send(SetConsoleDraftIntent{.draft = "view.stats "});
    EXPECT_EQ(state.popup, ConsolePopupMode::Completion);
    send(ConsoleKeyIntent{ConsoleKey::Enter});
    ASSERT_EQ(service.Transcript().size(), 1U);
    EXPECT_EQ(service.Transcript().back().command, "view.stats");
    EXPECT_TRUE(statsOverlay);
    EXPECT_EQ(state.scope, ConsolePaneScope::All);
    EXPECT_FALSE(state.errorsOnly);
    EXPECT_TRUE(state.search.empty());

    send(ConsoleKeyIntent{ConsoleKey::Tab});
    ConsolePaneProjection projection;
    EXPECT_GT(projection.Build(state, service, context).candidates.size(), 1U);
    send(ConsoleKeyIntent{ConsoleKey::Escape});
    send(SetConsoleDraftIntent{.draft = "draft"});
    send(ConsoleKeyIntent{ConsoleKey::Up});
    EXPECT_EQ(state.draft, "view.stats ");
    send(ConsoleKeyIntent{ConsoleKey::Down});
    EXPECT_EQ(state.draft, "draft");
    send(ConsoleKeyIntent{ConsoleKey::Reverse});
    send(SetConsoleDraftIntent{.draft = "stats"});
    EXPECT_EQ(projection.Build(state, service, context).candidates.size(), 1U);
    send(ConsoleKeyIntent{ConsoleKey::Escape});
    EXPECT_EQ(state.draft, "draft");
    send(ClearConsoleIntent{});
    EXPECT_TRUE(service.Transcript().empty());
    EXPECT_EQ(service.History().size(), 1U);

    send(SetConsoleDraftIntent{.draft = "view.stats "});
    send(ConsoleKeyIntent{ConsoleKey::Up});
    ASSERT_TRUE(state.popupNavigated);
    send(ConsoleKeyIntent{ConsoleKey::Enter});
    EXPECT_EQ(state.draft, "view.stats true");
    EXPECT_FALSE(state.popupNavigated);
    EXPECT_TRUE(service.Transcript().empty());
}

using product_test::EditorWorkbenchProductPathTest;

TEST_F(EditorWorkbenchProductPathTest, ViewportRightDragNavigatesWhileConsoleHasADraft) {
    using K = platform::KeyCode;
    const auto tap = [&](K key) {
        Key(key, true);
        RunFrame(true);
        Key(key, false);
        RunFrame(true);
    };
    RunFrame(true);
    tap(static_cast<K>(0x60));
    ASSERT_GT(ContentRect("scene.console").Width(), 0.0F);
    Text("cam.fov ");
    SettleInput();
    ASSERT_TRUE(nativeInput.WantTextInput());
    workbench.SetInputCaptureState(
        {.imguiInitialized = true, .wantTextInput = nativeInput.WantTextInput()});
    const auto before = workbench.Domain().Viewport().ActiveCamera();
    Navigate(true);
    SettleInput();
    platform::Event motion;
    motion.type = platform::EventType::MouseMove;
    motion.data.mouseMove.dx = 30.0F;
    Queue(motion);
    Key(K::W, true);
    SettleInput();
    const auto moving = workbench.Domain().Viewport().ActiveCamera();
    EXPECT_NE(moving.yawRadians, before.yawRadians);
    EXPECT_NE(moving.position, before.position);
    Key(K::W, false);
    Navigate(false);
    SettleInput();
    Text("75");
    RunFrame(true);
    tap(K::Return);
    EXPECT_NEAR(
        math::RadiansToDegrees(workbench.Domain().Viewport().ActiveCamera().horizontalFovRadians),
        75.0F, .001F);
}

TEST_F(EditorWorkbenchProductPathTest, ConsoleGraveOpensRealServiceAndExecutesInTheDomainFrame) {
    constexpr auto grave = static_cast<platform::KeyCode>(0x60);
    using K = platform::KeyCode;
    const auto tap = [&](K key) {
        Key(key, true);
        RunFrame(true);
        Key(key, false);
        RunFrame(true);
    };
    const auto entity = sceneWorld.CreateEntity().Unwrap();
    selectionToInstall = {*sceneWorld.GetSceneId(entity)};
    RunFrame(true);
    tap(grave);
    const auto pane = ContentRect("scene.console");
    ASSERT_GT(pane.Width(), 0.0F);
    RunFrame(true);
    Text("cam.fov 75");
    RunFrame(true);
    tap(K::Return);
    EXPECT_NEAR(
        math::RadiansToDegrees(workbench.Domain().Viewport().ActiveCamera().horizontalFovRadians),
        75.0F, .001F);
    Click({pane.min.x + 40.0F, pane.max.y - 50.0F});
    SettleInput();
    tap(K::Delete);
    EXPECT_TRUE(sceneWorld.GetSceneId(entity).has_value());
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

TEST(EditorUtilityPaneIntegration, SceneVisualReviewSampleIconsMatchInspector) {
    auto created = SceneVisualReview::Create();
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto review = std::move(created).Unwrap();
    using Role = ui_theme::EditorIconRole;
    const std::array samples{
        std::pair{"Player Start", Role::EditorPlayerStart},
        std::pair{"HUD Anchor", Role::EditorHudAnchor},
        std::pair{"Ambience", Role::EditorAmbience},
    };
    for (const auto& [name, icon] : samples) {
        SCOPED_TRACE(name);
        const auto rows = review.Model().rows;
        const auto row = std::ranges::find(rows, name, &hierarchy::RowModel::label);
        ASSERT_NE(row, rows.end());
        EXPECT_EQ(row->kind, hierarchy::RowKind::Object);
        EXPECT_EQ(hierarchy::IconForRow(*row), icon);
        const std::array<hierarchy::Intent, 1> select{hierarchy::SelectRowIntent{.key = row->key}};
        ASSERT_TRUE(review.Apply(select).IsOk());
        const auto identity = review.InspectorModel().identity;
        EXPECT_EQ(identity.name, name);
        EXPECT_EQ(identity.icon, icon);
    }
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
                                               .kind = duct::resource::asset_kind_ids::kMesh},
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
        .artifact =
            asset_database::AssetDatabaseEntry{.assetId = trashedId,
                                               .sourcePath = "Content/Scenes/OldHelmet.glb",
                                               .kind = duct::resource::asset_kind_ids::kMesh},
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
    ASSERT_TRUE(AssetBrowserSession{}
                    .Apply(trash, projected.Unwrap(), select, projected.Unwrap().Capabilities())
                    .IsOk());
    EXPECT_EQ(trash.selectedAssetId, oldHelmet->stableId);
    EXPECT_TRUE(trash.selectedFolderId.empty());
    EXPECT_EQ(trash.currentFolderId, kProjectTrashRootId);
    auto selected = AssetBrowserProjection::Project(catalog.Unwrap(), trash);
    ASSERT_TRUE(selected.IsOk()) << selected.GetError().Message();

    const auto before = trash.selectedAssetId;
    const std::array<asset_browser::Intent, 1> unknown{
        asset_browser::SelectAssetIntent{.stableId = "asset:missing"}};
    EXPECT_TRUE(AssetBrowserSession{}
                    .Apply(trash, selected.Unwrap(), unknown, selected.Unwrap().Capabilities())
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
    ASSERT_TRUE(AssetBrowserSession{}
                    .Apply(scenes, projected.Unwrap(), select, projected.Unwrap().Capabilities())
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
    ASSERT_EQ(hits.size(), 1U);
    const auto& helmet = projected.Unwrap().Model().assets[hits.front()];
    EXPECT_EQ(helmet.parentFolderId, "content:/Scenes");

    const std::array<asset_browser::Intent, 1> select{
        asset_browser::SelectAssetIntent{.stableId = std::string(helmet.stableId)}};
    ASSERT_TRUE(AssetBrowserSession{}
                    .Apply(state, projected.Unwrap(), select, projected.Unwrap().Capabilities())
                    .IsOk());
    EXPECT_EQ(state.currentFolderId, kProjectContentRootId);
    EXPECT_EQ(state.selectedAssetId, helmet.stableId);
}

TEST(EditorUtilityPaneIntegration, StatusBarModelBorrowsOperationFeedbackBeforeAssetDiagnostic) {
    const std::string feedback = "Asset import published.";
    const std::string diagnostic = "Asset catalog is unavailable.";
    const std::array right{StatusBarSegmentModel{"document", "Main", StatusBarTextTone::Standard}};
    const StatusBarModel base{.rightSegments = right, .readinessLabel = "Editor Ready"};
    const auto completed = ProjectStatusBarFeedback(base, feedback, diagnostic);
    EXPECT_EQ(completed.message, feedback);
    EXPECT_EQ(completed.message.data(), feedback.data());
    EXPECT_EQ(completed.rightSegments.data(), right.data());
    EXPECT_EQ(completed.readinessLabel, "Editor Ready");
    const auto unavailable = ProjectStatusBarFeedback(base, {}, diagnostic);
    EXPECT_EQ(unavailable.message, diagnostic);
    EXPECT_EQ(unavailable.message.data(), diagnostic.data());
    EXPECT_TRUE(ProjectStatusBarFeedback(base, {}, {}).message.empty());
}

} // namespace
} // namespace duct::editor
