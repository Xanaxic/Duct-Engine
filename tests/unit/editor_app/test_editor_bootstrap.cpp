#include "editor-app/app/bootstrap/editor_app.h"
#include "editor-app/app/bootstrap/editor_bootstrap.h"
#include "editor-app/app/render/editor_ui_scale_policy.h"
#include "editor-app/app/startup/editor_startup_session_internal.h"

#include "engine/application/startup_gates.h"
#include "engine/application/startup_transaction.h"
#include "engine/core/config/project_config.h"
#include "engine/tools/editor_project/project_template.h"
#include "tests/shared/temp_dir.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace {

TEST(EditorUiScalePolicy, WindowMinimumTracksUserScale) {
    const auto scale100 =
        duct::editor::ResolveEditorWindowSizeConstraints(duct::ui_runtime::UserScale::Percent100);
    const auto scale125 =
        duct::editor::ResolveEditorWindowSizeConstraints(duct::ui_runtime::UserScale::Percent125);
    const auto scale150 =
        duct::editor::ResolveEditorWindowSizeConstraints(duct::ui_runtime::UserScale::Percent150);

    ASSERT_TRUE(scale100.IsOk()) << scale100.GetError().Message();
    ASSERT_TRUE(scale125.IsOk()) << scale125.GetError().Message();
    ASSERT_TRUE(scale150.IsOk()) << scale150.GetError().Message();
    EXPECT_EQ(scale100.Unwrap().minimumWidth, 960U);
    EXPECT_EQ(scale100.Unwrap().minimumHeight, 680U);
    EXPECT_EQ(scale125.Unwrap().minimumWidth, 1200U);
    EXPECT_EQ(scale125.Unwrap().minimumHeight, 850U);
    EXPECT_EQ(scale150.Unwrap().minimumWidth, 1440U);
    EXPECT_EQ(scale150.Unwrap().minimumHeight, 1020U);
    EXPECT_EQ(scale100.Unwrap().workAreaPolicy,
              duct::platform::WindowWorkAreaPolicy::KeepAccessible);

    const auto manager125 = duct::editor::ResolveProjectManagerWindowSizeConstraints(
        duct::ui_runtime::UserScale::Percent125);
    ASSERT_TRUE(manager125.IsOk()) << manager125.GetError().Message();
    EXPECT_EQ(manager125.Unwrap().minimumWidth, 950U);
    EXPECT_EQ(manager125.Unwrap().minimumHeight, 780U);
}

TEST(EditorUiScalePolicy, WindowMinimumRejectsInvalidChoice) {
    const auto invalid = duct::editor::ResolveEditorWindowSizeConstraints(
        static_cast<duct::ui_runtime::UserScale>(255));
    EXPECT_TRUE(invalid.IsErr());
}

auto CreateValidProject(duct::tests::TempDir& temp) -> std::filesystem::path {
    duct::editor_project::ProjectCreateDesc desc{
        .projectName = "BootstrapProject",
        .targetParentDir = temp.Path(),
    };
    auto result = duct::editor_project::CreateProjectFromTemplate(desc);
    EXPECT_TRUE(result.IsOk()) << result.GetError().Message();
    return result.Unwrap().projectPath;
}

void WriteTextFile(const std::filesystem::path& path, std::string_view text) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    ASSERT_TRUE(output.good()) << path;
    output << text;
}

auto WorkspaceUserExitResult() -> duct::Result<duct::editor::WorkspaceRunOutcome> {
    return duct::Result<duct::editor::WorkspaceRunOutcome>::Ok(duct::editor::WorkspaceUserExit{});
}

auto CreateHeadlessStartupSession(std::vector<duct::app::StartupGateSpec> productPlan,
                                  duct::editor::StartupLaunchSource launchSource)
    -> duct::Result<duct::editor::StartupSession> {
    const duct::editor::detail::StartupPresentationFactory unavailablePresentation =
        [](duct::startup_presentation::SplashSpec, duct::startup_presentation::SplashSnapshot,
           std::shared_ptr<duct::startup_presentation::IStartupWindowEventSink>)
        -> duct::Result<std::unique_ptr<duct::editor::detail::IStartupPresentation>> {
        return duct::Result<std::unique_ptr<duct::editor::detail::IStartupPresentation>>::Err(
            duct::ErrorCode::InvalidState, "test intentionally runs the startup session headless",
            duct::ErrorSubsystem::Platform);
    };
    return duct::editor::detail::StartupSessionFactory::CreateWithFactory(
        std::move(productPlan), duct::startup_presentation::SplashSpec{}, launchSource,
        unavailablePresentation);
}

struct BootstrapPresentationState final {
    std::optional<duct::startup_presentation::SplashSnapshot> initialSnapshot;
    std::vector<duct::startup_presentation::SplashSnapshot> updates;
    std::size_t closeCalls = 0;
};

class BootstrapRecordingPresentation final : public duct::editor::detail::IStartupPresentation {
  public:
    explicit BootstrapRecordingPresentation(std::shared_ptr<BootstrapPresentationState> state)
        : state_(std::move(state)) {}

    auto Update(duct::startup_presentation::SplashSnapshot snapshot)
        -> duct::Result<void> override {
        state_->updates.push_back(std::move(snapshot));
        return duct::Result<void>::Ok();
    }

    auto Close() -> duct::Result<void> override {
        ++state_->closeCalls;
        return duct::Result<void>::Ok();
    }

  private:
    std::shared_ptr<BootstrapPresentationState> state_;
};

auto CreateRecordingStartupSession(std::vector<duct::app::StartupGateSpec> productPlan,
                                   duct::editor::StartupLaunchSource launchSource,
                                   const std::shared_ptr<BootstrapPresentationState>& state)
    -> duct::Result<duct::editor::StartupSession> {
    const duct::editor::detail::StartupPresentationFactory recordingPresentation =
        [state](duct::startup_presentation::SplashSpec,
                duct::startup_presentation::SplashSnapshot initialSnapshot,
                std::shared_ptr<duct::startup_presentation::IStartupWindowEventSink>)
        -> duct::Result<std::unique_ptr<duct::editor::detail::IStartupPresentation>> {
        state->initialSnapshot.emplace(std::move(initialSnapshot));
        std::unique_ptr<duct::editor::detail::IStartupPresentation> presentation =
            std::make_unique<BootstrapRecordingPresentation>(state);
        return duct::Result<std::unique_ptr<duct::editor::detail::IStartupPresentation>>::Ok(
            std::move(presentation));
    };
    return duct::editor::detail::StartupSessionFactory::CreateWithFactory(
        std::move(productPlan), duct::startup_presentation::SplashSpec{}, launchSource,
        recordingPresentation);
}

auto WorkspaceStartupFailureResult(const duct::editor::WorkspaceLaunchDesc& desc,
                                   std::size_t applicationGateIndex, duct::Error failure)
    -> duct::Result<duct::editor::WorkspaceRunOutcome> {
    if (desc.startupTransaction == nullptr) {
        return duct::Result<duct::editor::WorkspaceRunOutcome>::Err(
            duct::ErrorCode::InvalidState, "startup transaction was not handed to RunEditor",
            duct::ErrorSubsystem::Editor);
    }
    const auto gates = duct::app::CreateStartupGates();
    if (applicationGateIndex >= gates.size()) {
        return duct::Result<duct::editor::WorkspaceRunOutcome>::Err(
            duct::ErrorCode::InvalidData, "startup failure gate index is invalid",
            duct::ErrorSubsystem::Editor);
    }
    auto writerResult = desc.startupTransaction->CreateGateWriter(gates);
    if (writerResult.IsErr()) {
        return duct::Result<duct::editor::WorkspaceRunOutcome>::Err(
            std::move(writerResult).TakeError());
    }
    auto writer = std::move(writerResult).Unwrap();
    for (std::size_t index = 0; index < applicationGateIndex; ++index) {
        auto begin = writer.BeginGate(gates[index].id);
        if (begin.IsErr()) {
            return duct::Result<duct::editor::WorkspaceRunOutcome>::Err(
                std::move(begin).TakeError());
        }
        auto complete = writer.CompleteGate();
        if (complete.IsErr()) {
            return duct::Result<duct::editor::WorkspaceRunOutcome>::Err(
                std::move(complete).TakeError());
        }
    }
    auto begin = writer.BeginGate(gates[applicationGateIndex].id);
    if (begin.IsErr()) {
        return duct::Result<duct::editor::WorkspaceRunOutcome>::Err(std::move(begin).TakeError());
    }
    return duct::Result<duct::editor::WorkspaceRunOutcome>::Ok(duct::editor::WorkspaceStartupFailed{
        .gateId = gates[applicationGateIndex].id,
        .failure = std::move(failure),
    });
}
} // namespace

TEST(EditorProductResourceRoot, ResolvesDefaultProductConfigBeforeApplicationHandoff) {
    auto temp = duct::tests::TempDir::Create("editor_product_resource_root").Unwrap();
    const auto configPath = temp.Subpath("config/engine.toml");
    const auto resourceRoot = temp.Subpath("resources/engine");
    ASSERT_TRUE(std::filesystem::create_directories(resourceRoot));
    WriteTextFile(configPath, "[resources]\n"
                              "engine_resource_dir = \"../resources/engine\"\n");

    auto result = duct::editor::ResolveProductResourceRoot(std::nullopt, configPath);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(result.Unwrap(), std::filesystem::weakly_canonical(resourceRoot));
}

TEST(EditorProductResourceRoot, DefaultConfigDoesNotDependOnWorkingDirectory) {
    auto temp = duct::tests::TempDir::Create("editor_product_working_directory").Unwrap();
    const auto originalDirectory = std::filesystem::current_path();
    std::filesystem::current_path(temp.Path());

    auto result = duct::editor::ResolveProductResourceRoot();
    const auto directoryAfterResolution = std::filesystem::current_path();
    std::filesystem::current_path(originalDirectory);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(result.Unwrap(), std::filesystem::weakly_canonical(DUCT_ENGINE_RESOURCE_DIR));
    EXPECT_EQ(directoryAfterResolution, temp.Path());
}

TEST(EditorProductResourceRoot, ExplicitRelativeConfigUsesWorkingDirectory) {
    auto temp = duct::tests::TempDir::Create("editor_product_relative_config").Unwrap();
    const auto resourceRoot = temp.Subpath("custom_resources");
    ASSERT_TRUE(std::filesystem::create_directories(resourceRoot));
    WriteTextFile(temp.Subpath("config/product.toml"),
                  "[resources]\nengine_resource_dir = \"../custom_resources\"\n");
    const auto originalDirectory = std::filesystem::current_path();
    std::filesystem::current_path(temp.Path());

    auto result = duct::editor::ResolveProductResourceRoot(std::nullopt, "config/product.toml");
    std::filesystem::current_path(originalDirectory);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(result.Unwrap(), std::filesystem::weakly_canonical(resourceRoot));
}

TEST(EditorBootstrap, NoProjectOpensProjectManager) {
    const duct::editor::BootstrapDesc desc{};

    auto result = duct::editor::ResolveBootstrap(desc);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto& plan = result.Unwrap();
    EXPECT_EQ(plan.mode, duct::editor::BootstrapMode::ProjectManager);
    EXPECT_FALSE(plan.workspaceCandidate.has_value());
    EXPECT_FALSE(plan.managerStartupError.has_value());
}

TEST(EditorBootstrap, ValidProjectLaunchesWorkspace) {
    auto temp = duct::tests::TempDir::Create("editor_bootstrap_valid_project").Unwrap();
    const auto projectPath = CreateValidProject(temp);

    duct::editor::BootstrapDesc desc;
    desc.projectPath = projectPath;

    auto result = duct::editor::ResolveBootstrap(desc);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto& plan = result.Unwrap();
    EXPECT_EQ(plan.mode, duct::editor::BootstrapMode::Workspace);
    ASSERT_TRUE(plan.workspaceCandidate.has_value());
    EXPECT_EQ(plan.workspaceCandidate->projectPath, projectPath);
    EXPECT_FALSE(plan.workspaceCandidate->expectedProjectId.has_value());
    EXPECT_FALSE(plan.workspaceCandidate->projectManagerOrigin.has_value());
    EXPECT_EQ(plan.workspaceCandidate->startupLaunchSource,
              duct::editor::StartupLaunchSource::CommandLine);
}

TEST(EditorBootstrap, MissingProjectRemainsUnvalidatedUntilWorkspaceCoordinator) {
    auto temp = duct::tests::TempDir::Create("editor_bootstrap_invalid_project").Unwrap();
    const auto missingPath = temp.Subpath("missing.ductproj");

    duct::editor::BootstrapDesc desc;
    desc.projectPath = missingPath;

    auto result = duct::editor::ResolveBootstrap(desc);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto& plan = result.Unwrap();
    EXPECT_EQ(plan.mode, duct::editor::BootstrapMode::Workspace);
    ASSERT_TRUE(plan.workspaceCandidate.has_value());
    EXPECT_EQ(plan.workspaceCandidate->projectPath, missingPath);
    EXPECT_FALSE(plan.managerStartupError.has_value());
}

TEST(EditorBootstrapCoordinator, CliPublishesValidatedManifestNameThroughStartupSession) {
    auto temp = duct::tests::TempDir::Create("editor_bootstrap_cli_startup_session").Unwrap();
    const auto projectPath = CreateValidProject(temp);
    duct::editor::BootstrapDesc desc;
    desc.projectPath = projectPath;
    auto presentationState = std::make_shared<BootstrapPresentationState>();
    std::optional<duct::editor::StartupLaunchSource> launchSource;
    int managerCalls = 0;
    int workspaceCalls = 0;
    duct::editor::detail::BootstrapOperations operations{
        .runProjectManager =
            [&](const auto&) {
                ++managerCalls;
                return duct::Result<duct::editor::ProjectManagerRunResult>::Ok(
                    duct::editor::ProjectManagerUserExit{});
            },
        .runEditor =
            [&](const duct::editor::WorkspaceLaunchDesc& editorDesc) {
                ++workspaceCalls;
                EXPECT_NE(editorDesc.startupTransaction, nullptr);
                EXPECT_TRUE(presentationState->initialSnapshot.has_value());
                if (!presentationState->initialSnapshot.has_value()) {
                    return duct::Result<duct::editor::WorkspaceRunOutcome>::Err(
                        duct::ErrorCode::InvalidState,
                        "startup session did not produce its bootstrap snapshot",
                        duct::ErrorSubsystem::Editor);
                }
                EXPECT_EQ(presentationState->initialSnapshot->action, "STARTING EDITOR");
                EXPECT_EQ(presentationState->updates.size(), 3U);
                if (presentationState->updates.size() != 3U) {
                    return duct::Result<duct::editor::WorkspaceRunOutcome>::Err(
                        duct::ErrorCode::InvalidState,
                        "startup session did not publish validation completion",
                        duct::ErrorSubsystem::Editor);
                }
                const auto& validated = presentationState->updates.back();
                EXPECT_EQ(validated.sequence, 3U);
                EXPECT_EQ(validated.subject, "BootstrapProject");
                EXPECT_EQ(validated.status, "Loading project manifest");
                EXPECT_EQ(validated.progressNumerator, 1U);
                EXPECT_EQ(validated.progressDenominator, 18U);
                return WorkspaceUserExitResult();
            },
        .createStartupSession =
            [&](std::vector<duct::app::StartupGateSpec> productPlan,
                duct::editor::StartupLaunchSource source) {
                launchSource = source;
                return CreateRecordingStartupSession(std::move(productPlan), source,
                                                     presentationState);
            },
    };

    auto result = duct::editor::detail::RunBootstrapCoordinator(desc, operations);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(managerCalls, 0);
    EXPECT_EQ(workspaceCalls, 1);
    ASSERT_TRUE(launchSource.has_value());
    EXPECT_EQ(*launchSource, duct::editor::StartupLaunchSource::CommandLine);
}

TEST(EditorBootstrapCoordinator, StartupCancellationAbortsAndExitsWithoutOpeningWorkspace) {
    auto temp = duct::tests::TempDir::Create("editor_bootstrap_startup_cancel").Unwrap();
    const auto projectPath = CreateValidProject(temp);
    auto presentationState = std::make_shared<BootstrapPresentationState>();
    std::shared_ptr<duct::app::StartupTransaction> transaction;
    int managerCalls = 0;
    int workspaceCalls = 0;

    duct::editor::BootstrapDesc desc;
    desc.projectPath = projectPath;
    duct::editor::detail::BootstrapOperations operations{
        .runProjectManager =
            [&](const auto&) {
                ++managerCalls;
                return duct::Result<duct::editor::ProjectManagerRunResult>::Ok(
                    duct::editor::ProjectManagerUserExit{});
            },
        .runEditor =
            [&](const auto&) {
                ++workspaceCalls;
                return WorkspaceUserExitResult();
            },
        .createStartupSession = [&](std::vector<duct::app::StartupGateSpec> productPlan,
                                    duct::editor::StartupLaunchSource source)
            -> duct::Result<duct::editor::StartupSession> {
            auto created =
                CreateRecordingStartupSession(std::move(productPlan), source, presentationState);
            if (created.IsErr()) {
                return duct::Result<duct::editor::StartupSession>::Err(
                    std::move(created).TakeError());
            }
            auto session = std::move(created).Unwrap();
            transaction = session.ShareTransaction();
            transaction->RequestUserQuit();
            return duct::Result<duct::editor::StartupSession>::Ok(std::move(session));
        },
    };

    auto result = duct::editor::detail::RunBootstrapCoordinator(desc, operations);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    ASSERT_NE(transaction, nullptr);
    EXPECT_EQ(transaction->State(), duct::app::StartupTransactionState::Aborted);
    EXPECT_EQ(managerCalls, 0);
    EXPECT_EQ(workspaceCalls, 0);
    EXPECT_EQ(presentationState->closeCalls, 1U);
}

TEST(EditorBootstrapCoordinator, CorruptedCliProjectReturnsToManagerWithoutFakeRecovery) {
    auto temp = duct::tests::TempDir::Create("editor_bootstrap_corrupted_project").Unwrap();
    const auto projectPath = temp.Subpath("corrupted.ductproj");
    {
        std::ofstream file(projectPath);
        ASSERT_TRUE(file.is_open());
        file << "[project\n";
    }

    duct::editor::BootstrapDesc desc;
    const auto projectPathText = projectPath.string();
    desc.projectPath = projectPath;

    int managerCalls = 0;
    int workspaceCalls = 0;
    auto presentationState = std::make_shared<BootstrapPresentationState>();
    duct::editor::detail::BootstrapOperations operations{
        .runProjectManager = [&](const duct::editor::ProjectManagerLaunchDesc& managerDesc)
            -> duct::Result<duct::editor::ProjectManagerRunResult> {
            ++managerCalls;
            EXPECT_TRUE(managerDesc.startupError.has_value());
            if (managerDesc.startupError.has_value()) {
                EXPECT_EQ(managerDesc.startupError->summary, "The project file is invalid.");
                EXPECT_NE(managerDesc.startupError->detail.find("Invalid section header"),
                          std::string::npos);
                EXPECT_NE(managerDesc.startupError->detail.find(projectPathText),
                          std::string::npos);
            }
            EXPECT_FALSE(managerDesc.workspaceRecovery.has_value());
            return duct::Result<duct::editor::ProjectManagerRunResult>::Ok(
                duct::editor::ProjectManagerUserExit{});
        },
        .runEditor =
            [&](const auto&) {
                ++workspaceCalls;
                return WorkspaceUserExitResult();
            },
        .createStartupSession =
            [presentationState](std::vector<duct::app::StartupGateSpec> productPlan,
                                duct::editor::StartupLaunchSource launchSource) {
                return CreateRecordingStartupSession(std::move(productPlan), launchSource,
                                                     presentationState);
            },
    };

    auto result = duct::editor::detail::RunBootstrapCoordinator(desc, operations);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(managerCalls, 1);
    EXPECT_EQ(workspaceCalls, 0);
    ASSERT_TRUE(presentationState->initialSnapshot.has_value());
    EXPECT_EQ(presentationState->initialSnapshot->action, "STARTING EDITOR");
    ASSERT_EQ(presentationState->updates.size(), 3U);
    EXPECT_EQ(presentationState->updates.back().sequence, 3U);
    EXPECT_EQ(presentationState->updates.back().subject, "Resolving project");
    EXPECT_EQ(presentationState->updates.back().progressNumerator, 0U);
    EXPECT_EQ(presentationState->updates.back().progressDenominator, 18U);
    EXPECT_TRUE(presentationState->updates.back().activityWithinCurrentGate);
    EXPECT_EQ(presentationState->closeCalls, 1U);
}

TEST(EditorBootstrap, ReleaseVisualPreviewUsesTypedStartupError) {
    duct::editor::BootstrapDesc desc;
    desc.pmVisualPreview = true;
    desc.buildKind = duct::editor::BuildKind::Release;

    auto result = duct::editor::ResolveBootstrap(desc);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto& plan = result.Unwrap();
    EXPECT_EQ(plan.mode, duct::editor::BootstrapMode::ProjectManager);
    ASSERT_TRUE(plan.managerStartupError.has_value());
    EXPECT_EQ(plan.managerStartupError->summary,
              "Visual preview is unavailable in release editor builds.");
    EXPECT_TRUE(plan.managerStartupError->detail.empty());
}

TEST(EditorBootstrap, ConsoleVisualReviewRequiresDirectDevelopmentWorkspace) {
    duct::editor::BootstrapDesc desc;
    desc.consoleVisualReview = true;

    auto missingProject = duct::editor::ResolveBootstrap(desc);
    ASSERT_TRUE(missingProject.IsErr());
    EXPECT_EQ(missingProject.GetError().Code(), duct::ErrorCode::InvalidData);

    desc.projectPath = "ConsoleReview.ductproj";
    desc.pmVisualPreview = true;
    auto mixedPreviews = duct::editor::ResolveBootstrap(desc);
    ASSERT_TRUE(mixedPreviews.IsErr());
    EXPECT_EQ(mixedPreviews.GetError().Code(), duct::ErrorCode::InvalidData);

    desc.pmVisualPreview = false;
    desc.buildKind = duct::editor::BuildKind::Release;
    auto release = duct::editor::ResolveBootstrap(desc);
    ASSERT_TRUE(release.IsErr());
    EXPECT_EQ(release.GetError().Code(), duct::ErrorCode::InvalidData);

    desc.buildKind = duct::editor::BuildKind::Development;
    auto development = duct::editor::ResolveBootstrap(desc);
    ASSERT_TRUE(development.IsOk()) << development.GetError().Message();
    EXPECT_EQ(development.Unwrap().mode, duct::editor::BootstrapMode::Workspace);
}

TEST(EditorBootstrap, SceneVisualReviewRequiresDirectDevelopmentWorkspace) {
    duct::editor::BootstrapDesc desc;
    desc.sceneVisualReview = true;

    auto missingProject = duct::editor::ResolveBootstrap(desc);
    ASSERT_TRUE(missingProject.IsErr());
    EXPECT_EQ(missingProject.GetError().Code(), duct::ErrorCode::InvalidData);

    desc.projectPath = "SceneReview.ductproj";
    desc.pmVisualPreview = true;
    auto mixedPreviews = duct::editor::ResolveBootstrap(desc);
    ASSERT_TRUE(mixedPreviews.IsErr());
    EXPECT_EQ(mixedPreviews.GetError().Code(), duct::ErrorCode::InvalidData);

    desc.pmVisualPreview = false;
    desc.buildKind = duct::editor::BuildKind::Release;
    auto release = duct::editor::ResolveBootstrap(desc);
    ASSERT_TRUE(release.IsErr());
    EXPECT_EQ(release.GetError().Code(), duct::ErrorCode::InvalidData);

    desc.buildKind = duct::editor::BuildKind::Development;
    auto development = duct::editor::ResolveBootstrap(desc);
    ASSERT_TRUE(development.IsOk()) << development.GetError().Message();
    EXPECT_EQ(development.Unwrap().mode, duct::editor::BootstrapMode::Workspace);
}

TEST(EditorBootstrap, AssetBrowserVisualReviewRequiresDirectDevelopmentWorkspace) {
    duct::editor::BootstrapDesc desc;
    desc.assetBrowserVisualReview = true;

    auto missingProject = duct::editor::ResolveBootstrap(desc);
    ASSERT_TRUE(missingProject.IsErr());
    EXPECT_EQ(missingProject.GetError().Code(), duct::ErrorCode::InvalidData);

    desc.projectPath = "AssetBrowserReview.ductproj";
    desc.pmVisualPreview = true;
    auto mixedPreviews = duct::editor::ResolveBootstrap(desc);
    ASSERT_TRUE(mixedPreviews.IsErr());
    EXPECT_EQ(mixedPreviews.GetError().Code(), duct::ErrorCode::InvalidData);

    desc.pmVisualPreview = false;
    desc.buildKind = duct::editor::BuildKind::Release;
    auto release = duct::editor::ResolveBootstrap(desc);
    ASSERT_TRUE(release.IsErr());
    EXPECT_EQ(release.GetError().Code(), duct::ErrorCode::InvalidData);

    desc.buildKind = duct::editor::BuildKind::Development;
    auto development = duct::editor::ResolveBootstrap(desc);
    ASSERT_TRUE(development.IsOk()) << development.GetError().Message();
    EXPECT_EQ(development.Unwrap().mode, duct::editor::BootstrapMode::Workspace);
}

TEST(EditorBootstrap, CaptureSyncRequiresProtectedVisualPreview) {
    duct::editor::BootstrapDesc desc;
    desc.pmVisualPreviewCaptureSync = true;

    auto result = duct::editor::ResolveBootstrap(desc);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(EditorBootstrap, VisualTargetRequiresCaptureSync) {
    duct::editor::BootstrapDesc desc;
    desc.pmVisualPreview = true;
    desc.pmVisualPreviewTarget = duct::editor::project_manager::VisualTarget::ChromeMaximize;

    auto result = duct::editor::ResolveBootstrap(desc);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(ProjectManagerLaunchRequestSink, EmptySinkProducesUserExit) {
    duct::editor::ProjectManagerLaunchRequestSink sink;

    auto result = sink.TakeRunResult();

    EXPECT_TRUE(std::holds_alternative<duct::editor::ProjectManagerUserExit>(result));
}

TEST(ProjectManagerLaunchRequestSink, OwnsRequestedWorkspacePath) {
    auto temp = duct::tests::TempDir::Create("project_manager_launch_sink_owned_path").Unwrap();
    const auto projectPath = temp.Subpath("OwnedProject.ductproj");
    duct::editor::ProjectManagerLaunchRequestSink sink;

    ASSERT_TRUE(sink.RequestWorkspace(projectPath).IsOk());
    std::filesystem::remove_all(temp.Path());
    auto result = sink.TakeRunResult();

    const auto* workspace = std::get_if<duct::editor::ProjectManagerOpenWorkspace>(&result);
    ASSERT_NE(workspace, nullptr);
    EXPECT_EQ(workspace->projectPath, projectPath);
}

TEST(ProjectManagerLaunchRequestSink, OwnsTypedWorkspaceIdentityPathAndOrigin) {
    auto temp = duct::tests::TempDir::Create("project_manager_launch_sink_typed").Unwrap();
    const auto projectPath = CreateValidProject(temp);
    const auto project = duct::config::LoadProject(projectPath).Unwrap();
    duct::editor::ProjectManagerLaunchRequestSink sink;

    ASSERT_TRUE(
        sink
            .RequestWorkspace(duct::editor::ProjectManagerWorkspaceLaunchRequest{
                .projectId = project.id,
                .canonicalProjectPath = project.projectPath,
                .origin = duct::editor::ProjectManagerWorkspaceLaunchOrigin::RecentProjectOpen,
            })
            .IsOk());
    auto result = sink.TakeRunResult();

    const auto* request = std::get_if<duct::editor::ProjectManagerWorkspaceLaunchRequest>(&result);
    ASSERT_NE(request, nullptr);
    EXPECT_EQ(request->projectId, project.id);
    EXPECT_EQ(request->canonicalProjectPath, project.projectPath);
    EXPECT_EQ(request->origin,
              duct::editor::ProjectManagerWorkspaceLaunchOrigin::RecentProjectOpen);
}

TEST(ProjectManagerLaunchRequestSink, TypedRequestRejectsNullProjectIdentity) {
    duct::editor::ProjectManagerLaunchRequestSink sink;

    auto result = sink.RequestWorkspace(duct::editor::ProjectManagerWorkspaceLaunchRequest{
        .projectId = duct::core::ProjectId::Null(),
        .canonicalProjectPath = "D:/Projects/Invalid.ductproj",
        .origin = duct::editor::ProjectManagerWorkspaceLaunchOrigin::RecentProjectOpen,
    });

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_TRUE(std::holds_alternative<duct::editor::ProjectManagerUserExit>(sink.TakeRunResult()));
}

TEST(ProjectManagerLaunchRequestSink, RejectsEmptyAndSecondRequests) {
    duct::editor::ProjectManagerLaunchRequestSink sink;
    EXPECT_TRUE(sink.ValidateWorkspaceRequestAvailability().IsOk());

    auto empty = sink.RequestWorkspace(std::filesystem::path{});
    ASSERT_TRUE(empty.IsErr());
    EXPECT_EQ(empty.GetError().Code(), duct::ErrorCode::InvalidPath);

    ASSERT_TRUE(sink.RequestWorkspace("D:/Projects/First.ductproj").IsOk());
    auto unavailable = sink.ValidateWorkspaceRequestAvailability();
    ASSERT_TRUE(unavailable.IsErr());
    EXPECT_EQ(unavailable.GetError().Code(), duct::ErrorCode::InvalidState);
    auto duplicate = sink.RequestWorkspace("D:/Projects/Second.ductproj");
    ASSERT_TRUE(duplicate.IsErr());
    EXPECT_EQ(duplicate.GetError().Code(), duct::ErrorCode::InvalidState);
}

TEST(EditorBootstrapCoordinator, RevalidatesManagerSelectionBeforeStartingWorkspace) {
    auto temp = duct::tests::TempDir::Create("editor_bootstrap_handoff_valid").Unwrap();
    const auto projectPath = CreateValidProject(temp);
    const auto project = duct::config::LoadProject(projectPath).Unwrap();
    bool managerReturned = false;
    std::filesystem::path startedWorkspacePath;
    duct::core::ProjectId startedWorkspaceId = duct::core::ProjectId::Null();
    std::optional<duct::editor::StartupLaunchSource> startupLaunchSource;
    int managerCalls = 0;
    int workspaceCalls = 0;
    duct::editor::detail::BootstrapOperations operations{
        .runProjectManager =
            [&](const auto&) {
                ++managerCalls;
                managerReturned = true;
                return duct::Result<duct::editor::ProjectManagerRunResult>::Ok(
                    duct::editor::ProjectManagerWorkspaceLaunchRequest{
                        .projectId = project.id,
                        .canonicalProjectPath = project.projectPath,
                        .origin =
                            duct::editor::ProjectManagerWorkspaceLaunchOrigin::RecentProjectOpen,
                    });
            },
        .runEditor =
            [&](const duct::editor::WorkspaceLaunchDesc& desc) {
                ++workspaceCalls;
                EXPECT_TRUE(managerReturned);
                EXPECT_TRUE(desc.projectPath.has_value());
                if (desc.projectPath.has_value()) {
                    startedWorkspacePath = *desc.projectPath;
                }
                startedWorkspaceId = desc.expectedProjectId;
                return WorkspaceUserExitResult();
            },
        .createStartupSession =
            [&](std::vector<duct::app::StartupGateSpec> productPlan,
                duct::editor::StartupLaunchSource source) {
                startupLaunchSource = source;
                return CreateHeadlessStartupSession(std::move(productPlan), source);
            },
    };

    auto result = duct::editor::detail::RunBootstrapCoordinator({}, operations);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(managerCalls, 1);
    EXPECT_EQ(workspaceCalls, 1);
    EXPECT_EQ(startedWorkspacePath, std::filesystem::weakly_canonical(projectPath));
    EXPECT_EQ(startedWorkspaceId, project.id);
    ASSERT_TRUE(startupLaunchSource.has_value());
    EXPECT_EQ(*startupLaunchSource, duct::editor::StartupLaunchSource::ProjectManager);
}

TEST(EditorBootstrapCoordinator, InvalidatedHandoffReturnsToManagerWithStartupError) {
    auto temp = duct::tests::TempDir::Create("editor_bootstrap_handoff_invalidated").Unwrap();
    const auto projectPath = CreateValidProject(temp);
    const auto project = duct::config::LoadProject(projectPath).Unwrap();
    int managerCalls = 0;
    int workspaceCalls = 0;
    duct::editor::detail::BootstrapOperations operations{
        .runProjectManager =
            [&](const duct::editor::ProjectManagerLaunchDesc& desc) {
                ++managerCalls;
                if (managerCalls == 1) {
                    EXPECT_FALSE(desc.startupError.has_value());
                    EXPECT_TRUE(std::filesystem::remove(projectPath));
                    return duct::Result<duct::editor::ProjectManagerRunResult>::Ok(
                        duct::editor::ProjectManagerWorkspaceLaunchRequest{
                            .projectId = project.id,
                            .canonicalProjectPath = project.projectPath,
                            .origin = duct::editor::ProjectManagerWorkspaceLaunchOrigin::
                                RecentProjectOpen,
                        });
                }
                EXPECT_TRUE(desc.startupError.has_value());
                if (desc.startupError.has_value()) {
                    EXPECT_EQ(desc.startupError->summary, "The project file could not be found.");
                }
                EXPECT_TRUE(desc.workspaceRecovery.has_value());
                if (desc.workspaceRecovery.has_value()) {
                    EXPECT_EQ(desc.workspaceRecovery->projectId, project.id);
                    EXPECT_EQ(desc.workspaceRecovery->origin,
                              duct::editor::ProjectManagerWorkspaceLaunchOrigin::RecentProjectOpen);
                    EXPECT_EQ(desc.workspaceRecovery->failure.Code(),
                              duct::ErrorCode::FileNotFound);
                }
                return duct::Result<duct::editor::ProjectManagerRunResult>::Ok(
                    duct::editor::ProjectManagerUserExit{});
            },
        .runEditor =
            [&](const auto&) {
                ++workspaceCalls;
                return WorkspaceUserExitResult();
            },
        .createStartupSession = CreateHeadlessStartupSession,
    };

    auto result = duct::editor::detail::RunBootstrapCoordinator({}, operations);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(managerCalls, 2);
    EXPECT_EQ(workspaceCalls, 0);
}

TEST(EditorBootstrapCoordinator, ReplacedManifestIdentityReturnsToOriginalProjectRecovery) {
    auto firstTemp = duct::tests::TempDir::Create("editor_bootstrap_identity_first").Unwrap();
    auto secondTemp = duct::tests::TempDir::Create("editor_bootstrap_identity_second").Unwrap();
    const auto first = duct::config::LoadProject(CreateValidProject(firstTemp)).Unwrap();
    const auto second = duct::config::LoadProject(CreateValidProject(secondTemp)).Unwrap();
    int managerCalls = 0;
    int workspaceCalls = 0;
    duct::editor::detail::BootstrapOperations operations{
        .runProjectManager =
            [&](const duct::editor::ProjectManagerLaunchDesc& desc) {
                ++managerCalls;
                if (managerCalls == 1) {
                    return duct::Result<duct::editor::ProjectManagerRunResult>::Ok(
                        duct::editor::ProjectManagerWorkspaceLaunchRequest{
                            .projectId = first.id,
                            .canonicalProjectPath = second.projectPath,
                            .origin = duct::editor::ProjectManagerWorkspaceLaunchOrigin::
                                RecentProjectOpen,
                        });
                }
                EXPECT_TRUE(desc.startupError.has_value());
                EXPECT_TRUE(desc.workspaceRecovery.has_value());
                if (desc.workspaceRecovery.has_value()) {
                    EXPECT_EQ(desc.workspaceRecovery->projectId, first.id);
                    EXPECT_EQ(desc.workspaceRecovery->failure.Code(), duct::ErrorCode::InvalidData);
                }
                return duct::Result<duct::editor::ProjectManagerRunResult>::Ok(
                    duct::editor::ProjectManagerUserExit{});
            },
        .runEditor =
            [&](const auto&) {
                ++workspaceCalls;
                return WorkspaceUserExitResult();
            },
        .createStartupSession = CreateHeadlessStartupSession,
    };

    auto result = duct::editor::detail::RunBootstrapCoordinator({}, operations);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(managerCalls, 2);
    EXPECT_EQ(workspaceCalls, 0);
}

TEST(EditorBootstrapCoordinator, WorkspaceFatalErrorPropagatesWithoutManagerFallback) {
    auto temp = duct::tests::TempDir::Create("editor_bootstrap_handoff_workspace_fatal").Unwrap();
    const auto projectPath = CreateValidProject(temp);
    int managerCalls = 0;
    duct::editor::detail::BootstrapOperations operations{
        .runProjectManager =
            [&](const auto&) {
                ++managerCalls;
                return duct::Result<duct::editor::ProjectManagerRunResult>::Ok(
                    duct::editor::ProjectManagerOpenWorkspace{.projectPath = projectPath});
            },
        .runEditor =
            [&](const auto&) {
                return duct::Result<duct::editor::WorkspaceRunOutcome>::Err(
                    duct::ErrorCode::BackendFailure, "workspace runtime failed",
                    duct::ErrorSubsystem::Editor);
            },
        .createStartupSession = CreateHeadlessStartupSession,
    };

    auto result = duct::editor::detail::RunBootstrapCoordinator({}, operations);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::BackendFailure);
    EXPECT_EQ(managerCalls, 1);
}

TEST(EditorBootstrapCoordinator, WorkspaceStartupFailureReturnsToManagerOnceWithRecovery) {
    auto temp = duct::tests::TempDir::Create("editor_bootstrap_workspace_startup_failure").Unwrap();
    const auto projectPath = CreateValidProject(temp);
    const auto project = duct::config::LoadProject(projectPath).Unwrap();
    const auto gateId = duct::app::LoadProjectSnapshotGate().id;
    const auto expectedFailure =
        duct::Error(duct::ErrorCode::BackendFailure, "initial present failed",
                    duct::ErrorSubsystem::Rendering)
            .WithContext("workspace startup handoff");
    int managerCalls = 0;
    int workspaceCalls = 0;
    duct::editor::detail::BootstrapOperations operations{
        .runProjectManager =
            [&](const duct::editor::ProjectManagerLaunchDesc& desc) {
                ++managerCalls;
                if (managerCalls == 1) {
                    EXPECT_FALSE(desc.startupError.has_value());
                    EXPECT_FALSE(desc.workspaceRecovery.has_value());
                    return duct::Result<duct::editor::ProjectManagerRunResult>::Ok(
                        duct::editor::ProjectManagerWorkspaceLaunchRequest{
                            .projectId = project.id,
                            .canonicalProjectPath = project.projectPath,
                            .origin = duct::editor::ProjectManagerWorkspaceLaunchOrigin::
                                RecentProjectOpen,
                        });
                }

                EXPECT_TRUE(desc.startupError.has_value());
                if (desc.startupError.has_value()) {
                    EXPECT_NE(desc.startupError->detail.find("Startup gate: " +
                                                             std::string(gateId.Value())),
                              std::string::npos);
                    EXPECT_NE(desc.startupError->detail.find(duct::FormatError(expectedFailure)),
                              std::string::npos);
                }
                EXPECT_TRUE(desc.workspaceRecovery.has_value());
                if (desc.workspaceRecovery.has_value()) {
                    EXPECT_EQ(desc.workspaceRecovery->projectId, project.id);
                    EXPECT_EQ(desc.workspaceRecovery->origin,
                              duct::editor::ProjectManagerWorkspaceLaunchOrigin::RecentProjectOpen);
                    EXPECT_EQ(desc.workspaceRecovery->failure.Code(),
                              duct::ErrorCode::BackendFailure);
                    EXPECT_EQ(duct::FormatError(desc.workspaceRecovery->failure),
                              duct::FormatError(expectedFailure));
                }
                return duct::Result<duct::editor::ProjectManagerRunResult>::Ok(
                    duct::editor::ProjectManagerUserExit{});
            },
        .runEditor =
            [&](const duct::editor::WorkspaceLaunchDesc& desc) {
                ++workspaceCalls;
                return WorkspaceStartupFailureResult(desc, 0, expectedFailure);
            },
        .createStartupSession = CreateHeadlessStartupSession,
    };

    auto result = duct::editor::detail::RunBootstrapCoordinator({}, operations);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(managerCalls, 2);
    EXPECT_EQ(workspaceCalls, 1);
}

TEST(EditorBootstrapCoordinator, CliWorkspaceStartupFailureReturnsWithoutFakeRecovery) {
    auto temp = duct::tests::TempDir::Create("editor_bootstrap_cli_startup_failure").Unwrap();
    const auto projectPath = CreateValidProject(temp);
    const auto gateId = duct::app::LoadProjectSnapshotGate().id;
    duct::editor::BootstrapDesc desc;
    desc.projectPath = projectPath;
    int managerCalls = 0;
    int workspaceCalls = 0;
    duct::editor::detail::BootstrapOperations operations{
        .runProjectManager =
            [&](const duct::editor::ProjectManagerLaunchDesc& managerDesc) {
                ++managerCalls;
                EXPECT_TRUE(managerDesc.startupError.has_value());
                if (managerDesc.startupError.has_value()) {
                    EXPECT_NE(managerDesc.startupError->detail.find(gateId.Value()),
                              std::string::npos);
                }
                EXPECT_FALSE(managerDesc.workspaceRecovery.has_value());
                return duct::Result<duct::editor::ProjectManagerRunResult>::Ok(
                    duct::editor::ProjectManagerUserExit{});
            },
        .runEditor =
            [&](const duct::editor::WorkspaceLaunchDesc& editorDesc) {
                ++workspaceCalls;
                return WorkspaceStartupFailureResult(editorDesc, 0,
                                                     duct::Error(duct::ErrorCode::BackendFailure,
                                                                 "CLI startup failed",
                                                                 duct::ErrorSubsystem::Rendering));
            },
        .createStartupSession = CreateHeadlessStartupSession,
    };

    auto result = duct::editor::detail::RunBootstrapCoordinator(desc, operations);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(managerCalls, 1);
    EXPECT_EQ(workspaceCalls, 1);
}

TEST(EditorBootstrapCoordinator, RepeatedStartupFailuresReplaceRecoveryWithoutStaleState) {
    auto firstTemp = duct::tests::TempDir::Create("editor_bootstrap_repeat_first").Unwrap();
    auto secondTemp = duct::tests::TempDir::Create("editor_bootstrap_repeat_second").Unwrap();
    const auto first = duct::config::LoadProject(CreateValidProject(firstTemp)).Unwrap();
    const auto second = duct::config::LoadProject(CreateValidProject(secondTemp)).Unwrap();
    const auto firstGate = duct::app::LoadProjectSnapshotGate().id;
    const auto secondGate = duct::app::LoadEngineConfigGate().id;
    int managerCalls = 0;
    int workspaceCalls = 0;
    duct::editor::detail::BootstrapOperations operations{
        .runProjectManager =
            [&](const duct::editor::ProjectManagerLaunchDesc& desc) {
                ++managerCalls;
                if (managerCalls == 1) {
                    return duct::Result<duct::editor::ProjectManagerRunResult>::Ok(
                        duct::editor::ProjectManagerWorkspaceLaunchRequest{
                            .projectId = first.id,
                            .canonicalProjectPath = first.projectPath,
                            .origin = duct::editor::ProjectManagerWorkspaceLaunchOrigin::
                                RecentProjectOpen,
                        });
                }
                EXPECT_TRUE(desc.startupError.has_value());
                EXPECT_TRUE(desc.workspaceRecovery.has_value());
                if (managerCalls == 2) {
                    if (desc.startupError.has_value()) {
                        EXPECT_NE(desc.startupError->detail.find(firstGate.Value()),
                                  std::string::npos);
                    }
                    if (desc.workspaceRecovery.has_value()) {
                        EXPECT_EQ(desc.workspaceRecovery->projectId, first.id);
                    }
                    return duct::Result<duct::editor::ProjectManagerRunResult>::Ok(
                        duct::editor::ProjectManagerWorkspaceLaunchRequest{
                            .projectId = second.id,
                            .canonicalProjectPath = second.projectPath,
                            .origin =
                                duct::editor::ProjectManagerWorkspaceLaunchOrigin::ProjectCreation,
                        });
                }
                if (desc.startupError.has_value()) {
                    EXPECT_NE(desc.startupError->detail.find(secondGate.Value()),
                              std::string::npos);
                    EXPECT_EQ(desc.startupError->detail.find(firstGate.Value()), std::string::npos);
                }
                if (desc.workspaceRecovery.has_value()) {
                    EXPECT_EQ(desc.workspaceRecovery->projectId, second.id);
                    EXPECT_EQ(desc.workspaceRecovery->origin,
                              duct::editor::ProjectManagerWorkspaceLaunchOrigin::ProjectCreation);
                }
                return duct::Result<duct::editor::ProjectManagerRunResult>::Ok(
                    duct::editor::ProjectManagerUserExit{});
            },
        .runEditor =
            [&](const duct::editor::WorkspaceLaunchDesc& desc) {
                ++workspaceCalls;
                const char* message =
                    workspaceCalls == 1 ? "first startup failed" : "second startup failed";
                return WorkspaceStartupFailureResult(desc, workspaceCalls == 1 ? 0U : 1U,
                                                     duct::Error(duct::ErrorCode::BackendFailure,
                                                                 message,
                                                                 duct::ErrorSubsystem::Rendering));
            },
        .createStartupSession = CreateHeadlessStartupSession,
    };

    auto result = duct::editor::detail::RunBootstrapCoordinator({}, operations);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(managerCalls, 3);
    EXPECT_EQ(workspaceCalls, 2);
}

TEST(EditorBootstrapCoordinator, UnicodeNativePathSurvivesManagerToApplicationHandoff) {
    auto temp = duct::tests::TempDir::Create("editor_bootstrap_unicode_handoff").Unwrap();
    const auto unicodeParent = temp.Path() / std::filesystem::path{std::u8string{u8"项目🚀"}};
    ASSERT_TRUE(std::filesystem::create_directories(unicodeParent));
    duct::editor_project::ProjectCreateDesc createDesc{
        .projectName = "UnicodeHandoff",
        .targetParentDir = unicodeParent,
    };
    auto created = duct::editor_project::CreateProjectFromTemplate(createDesc);
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    const auto projectPath = created.Unwrap().projectPath;
    std::filesystem::path applicationPath;
    duct::core::ProjectId applicationProjectId = duct::core::ProjectId::Null();

    duct::editor::detail::BootstrapOperations operations{
        .runProjectManager =
            [&](const auto&) {
                return duct::Result<duct::editor::ProjectManagerRunResult>::Ok(
                    duct::editor::ProjectManagerOpenWorkspace{.projectPath = projectPath});
            },
        .runEditor =
            [&](const duct::editor::WorkspaceLaunchDesc& desc) {
                EXPECT_TRUE(desc.projectPath.has_value());
                if (desc.projectPath.has_value()) {
                    applicationPath = *desc.projectPath;
                }
                applicationProjectId = desc.expectedProjectId;
                return WorkspaceUserExitResult();
            },
        .createStartupSession = CreateHeadlessStartupSession,
    };

    auto result = duct::editor::detail::RunBootstrapCoordinator({}, operations);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(applicationPath, std::filesystem::weakly_canonical(projectPath));
    EXPECT_FALSE(applicationProjectId.IsNull());
}
