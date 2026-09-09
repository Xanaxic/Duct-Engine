#include "editor-app/app/bootstrap/editor_app_internal.h"

#include <gtest/gtest.h>

#include <memory>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace {

struct StartupFixture final {
    std::shared_ptr<duct::app::StartupTransaction> transaction;
    std::vector<duct::app::StartupGateSpec> plan;
};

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
