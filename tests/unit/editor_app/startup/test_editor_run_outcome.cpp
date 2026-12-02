#include "editor-app/app/bootstrap/editor_app_internal.h"

#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace {

constexpr std::string_view kFailureMessage = "injected application failure";
constexpr std::string_view kFailureContext = "starting editor application";

struct StartupFixture final {
    std::shared_ptr<duct::app::StartupTransaction> transaction;
    std::vector<duct::app::StartupGateSpec> plan;
};

auto MakeFailure(duct::ErrorCode code, duct::ErrorSubsystem subsystem) -> duct::Error {
    return duct::Error(code, std::string(kFailureMessage), subsystem)
        .WithContext(std::string(kFailureContext));
}

auto CreateStartupFixture() -> StartupFixture {
    std::vector<duct::app::StartupGateSpec> plan;
    plan.push_back(duct::app::StartupGateSpec{
        .id = duct::app::StartupGateId::Parse("workspace.complete_startup_handoff").Unwrap(),
    });
    auto transaction = duct::app::StartupTransaction::Create(plan, nullptr).Unwrap();
    return StartupFixture{
        .transaction = std::move(transaction),
        .plan = std::move(plan),
    };
}

void ExpectUserExit(duct::Result<duct::editor::WorkspaceRunOutcome>& result) {
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_TRUE(std::holds_alternative<duct::editor::WorkspaceUserExit>(result.Unwrap()));
}

void ExpectInvariantFailure(duct::Result<duct::editor::WorkspaceRunOutcome>& result,
                            std::string_view stateName) {
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidState);
    EXPECT_EQ(result.GetError().Subsystem(), duct::ErrorSubsystem::Editor);
    EXPECT_NE(result.GetError().Message().find(stateName), std::string_view::npos);
}

void ExpectOriginalFailure(duct::Result<duct::editor::WorkspaceRunOutcome>& result,
                           duct::ErrorCode code, duct::ErrorSubsystem subsystem) {
    ASSERT_TRUE(result.IsErr());
    const auto& error = result.GetError();
    EXPECT_EQ(error.Code(), code);
    EXPECT_EQ(error.Subsystem(), subsystem);
    EXPECT_EQ(error.Message(), kFailureMessage);
    ASSERT_EQ(error.Contexts().size(), 1u);
    EXPECT_EQ(error.Contexts().front().message, kFailureContext);
}

void ExpectStartupFailure(duct::Result<duct::editor::WorkspaceRunOutcome>& result,
                          const duct::app::StartupGateId& gateId, duct::ErrorCode code,
                          duct::ErrorSubsystem subsystem) {
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto* startupFailed = std::get_if<duct::editor::WorkspaceStartupFailed>(&result.Unwrap());
    ASSERT_NE(startupFailed, nullptr);
    EXPECT_EQ(startupFailed->gateId, gateId);
    EXPECT_EQ(startupFailed->failure.Code(), code);
    EXPECT_EQ(startupFailed->failure.Subsystem(), subsystem);
    EXPECT_EQ(startupFailed->failure.Message(), kFailureMessage);
    ASSERT_EQ(startupFailed->failure.Contexts().size(), 1u);
    EXPECT_EQ(startupFailed->failure.Contexts().front().message, kFailureContext);
}

} // namespace

TEST(EditorRunOutcomeTest, UnmanagedSuccessfulRunIsUserExit) {
    std::shared_ptr<duct::app::StartupTransaction> unmanaged;

    auto result = duct::editor::detail::ResolveSuccessfulWorkspaceRunOutcome(unmanaged);

    ExpectUserExit(result);
}

TEST(EditorRunOutcomeTest, ReadySuccessfulRunIsUserExit) {
    auto startup = CreateStartupFixture();
    auto writer = startup.transaction->CreateGateWriter(startup.plan).Unwrap();
    ASSERT_TRUE(writer.BeginGate(startup.plan.front().id).IsOk());
    ASSERT_TRUE(writer.CompleteGate().IsOk());
    ASSERT_TRUE(startup.transaction->MarkReady().IsOk());

    auto result = duct::editor::detail::ResolveSuccessfulWorkspaceRunOutcome(startup.transaction);

    ExpectUserExit(result);
}

TEST(EditorRunOutcomeTest, AbortedSuccessfulRunIsUserExit) {
    auto startup = CreateStartupFixture();
    ASSERT_TRUE(startup.transaction->Abort(duct::app::StartupAbortReason::UserQuit).IsOk());

    auto result = duct::editor::detail::ResolveSuccessfulWorkspaceRunOutcome(startup.transaction);

    ExpectUserExit(result);
}

TEST(EditorRunOutcomeTest, PlannedSuccessfulRunIsInvariantFailure) {
    auto startup = CreateStartupFixture();

    auto result = duct::editor::detail::ResolveSuccessfulWorkspaceRunOutcome(startup.transaction);

    ExpectInvariantFailure(result, "Planned");
}

TEST(EditorRunOutcomeTest, PlannedCancellationIsUserExit) {
    auto startup = CreateStartupFixture();
    startup.transaction->RequestUserQuit();

    auto result = duct::editor::detail::ResolveSuccessfulWorkspaceRunOutcome(startup.transaction);

    ExpectUserExit(result);
}

TEST(EditorRunOutcomeTest, RunningSuccessfulRunIsInvariantFailure) {
    auto startup = CreateStartupFixture();
    auto writer = startup.transaction->CreateGateWriter(startup.plan).Unwrap();
    ASSERT_TRUE(writer.BeginGate(startup.plan.front().id).IsOk());

    auto result = duct::editor::detail::ResolveSuccessfulWorkspaceRunOutcome(startup.transaction);

    ExpectInvariantFailure(result, "Running");
}

TEST(EditorRunOutcomeTest, RunningCancellationIsUserExit) {
    auto startup = CreateStartupFixture();
    auto writer = startup.transaction->CreateGateWriter(startup.plan).Unwrap();
    ASSERT_TRUE(writer.BeginGate(startup.plan.front().id).IsOk());
    startup.transaction->RequestOperatingSystemShutdown();

    auto result = duct::editor::detail::ResolveSuccessfulWorkspaceRunOutcome(startup.transaction);

    ExpectUserExit(result);
}

TEST(EditorRunOutcomeTest, FailedSuccessfulRunIsInvariantFailure) {
    auto startup = CreateStartupFixture();
    auto writer = startup.transaction->CreateGateWriter(startup.plan).Unwrap();
    ASSERT_TRUE(writer.BeginGate(startup.plan.front().id).IsOk());
    const duct::Error cause(duct::ErrorCode::BackendFailure, "injected startup failure",
                            duct::ErrorSubsystem::Rendering);
    ASSERT_TRUE(startup.transaction->Fail(cause).IsOk());

    auto result = duct::editor::detail::ResolveSuccessfulWorkspaceRunOutcome(startup.transaction);

    ExpectInvariantFailure(result, "Failed");
}

TEST(EditorRunOutcomeTest, UnmanagedFailurePropagatesOriginalError) {
    std::shared_ptr<duct::app::StartupTransaction> unmanaged;

    auto result = duct::editor::detail::ResolveFailedWorkspaceRunOutcome(
        MakeFailure(duct::ErrorCode::BackendFailure, duct::ErrorSubsystem::Rendering), unmanaged);

    ExpectOriginalFailure(result, duct::ErrorCode::BackendFailure, duct::ErrorSubsystem::Rendering);
}

TEST(EditorRunOutcomeTest, ManagedFailureWithoutActiveGatePropagatesOriginalError) {
    auto startup = CreateStartupFixture();

    auto result = duct::editor::detail::ResolveFailedWorkspaceRunOutcome(
        MakeFailure(duct::ErrorCode::BackendFailure, duct::ErrorSubsystem::Rendering),
        startup.transaction);

    ExpectOriginalFailure(result, duct::ErrorCode::BackendFailure, duct::ErrorSubsystem::Rendering);
}

TEST(EditorRunOutcomeTest, CancelledFailureWithPendingAbortIsUserExit) {
    auto startup = CreateStartupFixture();
    startup.transaction->RequestUserQuit();

    auto result = duct::editor::detail::ResolveFailedWorkspaceRunOutcome(
        MakeFailure(duct::ErrorCode::OperationCancelled, duct::ErrorSubsystem::Application),
        startup.transaction);

    ExpectUserExit(result);
}

TEST(EditorRunOutcomeTest, CancelledFailureWithoutPendingAbortOrActiveGatePropagatesOriginalError) {
    auto startup = CreateStartupFixture();

    auto result = duct::editor::detail::ResolveFailedWorkspaceRunOutcome(
        MakeFailure(duct::ErrorCode::OperationCancelled, duct::ErrorSubsystem::Application),
        startup.transaction);

    ExpectOriginalFailure(result, duct::ErrorCode::OperationCancelled,
                          duct::ErrorSubsystem::Application);
}

TEST(EditorRunOutcomeTest, CancelledFailureWithoutPendingAbortUsesActiveGate) {
    auto startup = CreateStartupFixture();
    auto writer = startup.transaction->CreateGateWriter(startup.plan).Unwrap();
    ASSERT_TRUE(writer.BeginGate(startup.plan.front().id).IsOk());

    auto result = duct::editor::detail::ResolveFailedWorkspaceRunOutcome(
        MakeFailure(duct::ErrorCode::OperationCancelled, duct::ErrorSubsystem::Application),
        startup.transaction);

    ExpectStartupFailure(result, startup.plan.front().id, duct::ErrorCode::OperationCancelled,
                         duct::ErrorSubsystem::Application);
}

TEST(EditorRunOutcomeTest, ActiveGateFailureUsesStartupFailure) {
    auto startup = CreateStartupFixture();
    auto writer = startup.transaction->CreateGateWriter(startup.plan).Unwrap();
    ASSERT_TRUE(writer.BeginGate(startup.plan.front().id).IsOk());

    auto result = duct::editor::detail::ResolveFailedWorkspaceRunOutcome(
        MakeFailure(duct::ErrorCode::BackendFailure, duct::ErrorSubsystem::Rendering),
        startup.transaction);

    ExpectStartupFailure(result, startup.plan.front().id, duct::ErrorCode::BackendFailure,
                         duct::ErrorSubsystem::Rendering);
}

TEST(EditorRunOutcomeTest, CancellationWithPendingAbortTakesPriorityOverActiveGate) {
    auto startup = CreateStartupFixture();
    auto writer = startup.transaction->CreateGateWriter(startup.plan).Unwrap();
    ASSERT_TRUE(writer.BeginGate(startup.plan.front().id).IsOk());
    startup.transaction->RequestUserQuit();

    auto result = duct::editor::detail::ResolveFailedWorkspaceRunOutcome(
        MakeFailure(duct::ErrorCode::OperationCancelled, duct::ErrorSubsystem::Application),
        startup.transaction);

    ExpectUserExit(result);
}

TEST(EditorRunOutcomeTest, OnlyAnActiveStartupGateOwnsPreviewDeviceLoss) {
    for (const bool duringStartup : {false, true}) {
        auto startup = CreateStartupFixture();
        auto writer = startup.transaction->CreateGateWriter(startup.plan).Unwrap();
        ASSERT_TRUE(writer.BeginGate(startup.plan.front().id).IsOk());
        if (!duringStartup) {
            ASSERT_TRUE(writer.CompleteGate().IsOk());
            ASSERT_TRUE(startup.transaction->MarkReady().IsOk());
        }
        const auto cause =
            duct::Error(duct::ErrorCode::DeviceLost, "native removal",
                        duct::ErrorSubsystem::Rendering,
                        duct::NativeErrorCode{duct::NativeErrorDomain::Vulkan, -4})
                .WithContext("preview environment submission/tracking")
                .WithRelated(duct::Error(duct::ErrorCode::BackendFailure, "cleanup evidence",
                                         duct::ErrorSubsystem::Rendering));
        auto result =
            duct::editor::detail::ResolveFailedWorkspaceRunOutcome(cause, startup.transaction);
        ASSERT_EQ(result.IsOk(), duringStartup);
        if (duringStartup)
            ASSERT_TRUE(
                std::holds_alternative<duct::editor::WorkspaceStartupFailed>(result.Unwrap()));
        const auto& error =
            duringStartup ? std::get<duct::editor::WorkspaceStartupFailed>(result.Unwrap()).failure
                          : result.GetError();
        EXPECT_EQ(duct::FormatError(error), duct::FormatError(cause));
    }
}
