#include "editor-app/app/startup/editor_startup_session_internal.h"

#include "editor-app/app/bootstrap/editor_startup_gates.h"

#include "engine/application/startup_gates.h"
#include "engine/core/core.h"
#include "engine/core/error/error_code.h"

#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <cstddef>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

namespace startup = duct::startup_presentation;

struct RecordingPresentationState final {
    std::vector<startup::StartupSplashSnapshot> updates;
    std::size_t closeCalls = 0;
    std::size_t destructions = 0;
    std::optional<std::size_t> closeByUserOnUpdate;
    std::optional<std::size_t> failOnUpdate;
    bool failClose = false;
};

class RecordingPresentation final : public duct::editor::detail::IEditorStartupPresentation {
  public:
    explicit RecordingPresentation(std::shared_ptr<RecordingPresentationState> state)
        : state_(std::move(state)) {}

    ~RecordingPresentation() override { ++state_->destructions; }

    auto Update(startup::StartupSplashSnapshot snapshot)
        -> duct::Result<startup::StartupWindowUpdateOutcome> override {
        state_->updates.push_back(std::move(snapshot));
        const std::size_t updateNumber = state_->updates.size();
        if (state_->failOnUpdate == updateNumber) {
            return duct::Result<startup::StartupWindowUpdateOutcome>::Err(
                duct::ErrorCode::PlatformFailure, "injected presentation update failure",
                duct::ErrorSubsystem::Platform);
        }
        if (state_->closeByUserOnUpdate == updateNumber) {
            return duct::Result<startup::StartupWindowUpdateOutcome>::Ok(
                startup::StartupWindowUpdateOutcome::ClosedByUser);
        }
        return duct::Result<startup::StartupWindowUpdateOutcome>::Ok(
            startup::StartupWindowUpdateOutcome::Applied);
    }

    auto Close() -> duct::Result<void> override {
        ++state_->closeCalls;
        if (state_->failClose) {
            return duct::Result<void>::Err(duct::ErrorCode::PlatformFailure,
                                           "injected presentation close failure",
                                           duct::ErrorSubsystem::Platform);
        }
        return duct::Result<void>::Ok();
    }

  private:
    std::shared_ptr<RecordingPresentationState> state_;
};

struct RecordingFactoryState final {
    std::size_t calls = 0;
    std::optional<startup::StartupSplashSpec> visualSpec;
    std::optional<startup::StartupSplashSnapshot> initialSnapshot;
    std::shared_ptr<RecordingPresentationState> presentation =
        std::make_shared<RecordingPresentationState>();
    bool failCreation = false;
};

[[nodiscard]] auto MakeFactory(const std::shared_ptr<RecordingFactoryState>& state)
    -> duct::editor::detail::EditorStartupPresentationFactory {
    return [state](startup::StartupSplashSpec visualSpec,
                   startup::StartupSplashSnapshot initialSnapshot)
               -> duct::Result<std::unique_ptr<duct::editor::detail::IEditorStartupPresentation>> {
        ++state->calls;
        state->visualSpec.emplace(std::move(visualSpec));
        state->initialSnapshot.emplace(std::move(initialSnapshot));
        if (state->failCreation) {
            return duct::Result<std::unique_ptr<duct::editor::detail::IEditorStartupPresentation>>::
                Err(duct::ErrorCode::InvalidState, "injected presentation capability unavailable",
                    duct::ErrorSubsystem::Platform);
        }
        std::unique_ptr<duct::editor::detail::IEditorStartupPresentation> presentation =
            std::make_unique<RecordingPresentation>(state->presentation);
        return duct::Result<std::unique_ptr<duct::editor::detail::IEditorStartupPresentation>>::Ok(
            std::move(presentation));
    };
}

[[nodiscard]] auto FullProductPlan() -> std::vector<duct::app::StartupGateSpec> {
    auto result = duct::editor::BuildEditorProductStartupPlan();
    EXPECT_TRUE(result.IsOk()) << result.GetError().Message();
    return std::move(result).Unwrap();
}

[[nodiscard]] auto BootstrapOnlyPlan() -> std::vector<duct::app::StartupGateSpec> {
    return {duct::editor::EditorBootstrapValidationGate()};
}

[[nodiscard]] auto
CreateSession(std::vector<duct::app::StartupGateSpec> plan,
              const duct::editor::detail::EditorStartupPresentationFactory& factory,
              duct::editor::EditorStartupLaunchSource source =
                  duct::editor::EditorStartupLaunchSource::ProjectManager)
    -> duct::Result<duct::editor::EditorStartupSession> {
    return duct::editor::detail::EditorStartupSessionFactory::CreateWithFactory(
        std::move(plan), startup::StartupSplashSpec{}, source, factory);
}

TEST(EditorStartupSessionTest, CreatesBootstrapSequenceZeroBeforePlannedSequenceOne) {
    auto factoryState = std::make_shared<RecordingFactoryState>();
    auto result = CreateSession(FullProductPlan(), MakeFactory(factoryState));
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    auto session = std::move(result).Unwrap();

    ASSERT_EQ(factoryState->calls, 1U);
    ASSERT_TRUE(factoryState->initialSnapshot.has_value());
    const auto& initial = *factoryState->initialSnapshot;
    EXPECT_EQ(initial.sequence, 0U);
    EXPECT_EQ(initial.brand, "DUCT ENGINE");
    EXPECT_EQ(initial.action, "OPENING PROJECT");
    EXPECT_EQ(initial.subject, "Resolving project");
    EXPECT_EQ(initial.status, "Validating project request");
    EXPECT_EQ(initial.version, std::string("DUCT EDITOR ") + duct::core::VersionString());
    EXPECT_EQ(initial.progressNumerator, 0U);
    EXPECT_EQ(initial.progressDenominator, 18U);
    EXPECT_FALSE(initial.activityWithinCurrentGate);

    ASSERT_EQ(factoryState->presentation->updates.size(), 1U);
    const auto& planned = factoryState->presentation->updates[0];
    EXPECT_EQ(planned.sequence, 1U);
    EXPECT_EQ(planned.subject, initial.subject);
    EXPECT_EQ(planned.status, initial.status);
    EXPECT_EQ(planned.progressNumerator, 0U);
    EXPECT_EQ(planned.progressDenominator, 18U);
    EXPECT_EQ(session.ShareTransaction()->State(), duct::app::StartupTransactionState::Planned);
}

TEST(EditorStartupSessionTest, CommandLineUsesItsProductAction) {
    auto factoryState = std::make_shared<RecordingFactoryState>();
    auto result = CreateSession(FullProductPlan(), MakeFactory(factoryState),
                                duct::editor::EditorStartupLaunchSource::CommandLine);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(factoryState->initialSnapshot->action, "STARTING EDITOR");
    ASSERT_EQ(factoryState->presentation->updates.size(), 1U);
    EXPECT_EQ(factoryState->presentation->updates[0].action, "STARTING EDITOR");
}

TEST(EditorStartupSessionTest, ForwardsRevealPolicyToPresentationFactoryUnchanged) {
    auto factoryState = std::make_shared<RecordingFactoryState>();
    startup::StartupSplashSpec visualSpec;
    visualSpec.revealDelay = std::chrono::milliseconds{120};

    auto result = duct::editor::detail::EditorStartupSessionFactory::CreateWithFactory(
        BootstrapOnlyPlan(), std::move(visualSpec),
        duct::editor::EditorStartupLaunchSource::ProjectManager, MakeFactory(factoryState));

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    ASSERT_TRUE(factoryState->visualSpec.has_value());
    EXPECT_EQ(factoryState->visualSpec->revealDelay, std::chrono::milliseconds{120});
}

TEST(EditorStartupSessionTest, ProjectSubjectPublishesOnlyOnNextTransactionEmission) {
    auto factoryState = std::make_shared<RecordingFactoryState>();
    auto result = CreateSession(FullProductPlan(), MakeFactory(factoryState));
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    auto session = std::move(result).Unwrap();
    auto transaction = session.ShareTransaction();
    const std::array segment{duct::editor::EditorBootstrapValidationGate()};
    auto writerResult = transaction->CreateGateWriter(segment);
    ASSERT_TRUE(writerResult.IsOk()) << writerResult.GetError().Message();
    auto writer = std::move(writerResult).Unwrap();

    ASSERT_TRUE(
        writer.BeginGate(duct::editor::EditorBootstrapValidationGate().id, "project manifest")
            .IsOk());
    ASSERT_EQ(factoryState->presentation->updates.size(), 2U);
    EXPECT_EQ(factoryState->presentation->updates.back().subject, "Resolving project");
    EXPECT_EQ(factoryState->presentation->updates.back().status,
              "Validating project request - project manifest");
    EXPECT_TRUE(factoryState->presentation->updates.back().activityWithinCurrentGate);

    ASSERT_TRUE(session.UpdateProjectSubject("锻造工作区 / Forge Workspace").IsOk());
    EXPECT_EQ(factoryState->presentation->updates.size(), 2U);

    ASSERT_TRUE(writer.CompleteGate().IsOk());
    ASSERT_EQ(factoryState->presentation->updates.size(), 3U);
    const auto& completed = factoryState->presentation->updates.back();
    EXPECT_EQ(completed.sequence, 3U);
    EXPECT_EQ(completed.subject, "锻造工作区 / Forge Workspace");
    EXPECT_EQ(completed.status, "Loading project manifest");
    EXPECT_EQ(completed.progressNumerator, 1U);
    EXPECT_EQ(completed.progressDenominator, 18U);
    EXPECT_FALSE(completed.activityWithinCurrentGate);
}

TEST(EditorStartupSessionTest, MapsExactLocalProgressInsideCurrentGate) {
    auto factoryState = std::make_shared<RecordingFactoryState>();
    auto result = CreateSession(FullProductPlan(), MakeFactory(factoryState));
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    auto session = std::move(result).Unwrap();
    const std::array segment{duct::editor::EditorBootstrapValidationGate()};
    auto writerResult = session.ShareTransaction()->CreateGateWriter(segment);
    ASSERT_TRUE(writerResult.IsOk()) << writerResult.GetError().Message();
    auto writer = std::move(writerResult).Unwrap();
    ASSERT_TRUE(writer.BeginGate(duct::editor::EditorBootstrapValidationGate().id).IsOk());
    ASSERT_TRUE(writer.UpdateGate({.completed = 1, .total = 4}, "manifest fields").IsOk());

    const auto& snapshot = factoryState->presentation->updates.back();
    EXPECT_EQ(snapshot.progressNumerator, 1U);
    EXPECT_EQ(snapshot.progressDenominator, 72U);
    EXPECT_FALSE(snapshot.activityWithinCurrentGate);
    EXPECT_EQ(snapshot.status, "Validating project request - manifest fields");
}

TEST(EditorStartupSessionTest, ReducesMaximumLocalFractionBeforeComposingGateProgress) {
    auto factoryState = std::make_shared<RecordingFactoryState>();
    auto result = CreateSession(FullProductPlan(), MakeFactory(factoryState));
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    auto session = std::move(result).Unwrap();
    const std::array segment{duct::editor::EditorBootstrapValidationGate()};
    auto writerResult = session.ShareTransaction()->CreateGateWriter(segment);
    ASSERT_TRUE(writerResult.IsOk()) << writerResult.GetError().Message();
    auto writer = std::move(writerResult).Unwrap();
    ASSERT_TRUE(writer.BeginGate(duct::editor::EditorBootstrapValidationGate().id).IsOk());
    constexpr std::uint64_t kMaximum = std::numeric_limits<std::uint64_t>::max();
    ASSERT_TRUE(writer.UpdateGate({.completed = kMaximum, .total = kMaximum}).IsOk());

    const auto& snapshot = factoryState->presentation->updates.back();
    EXPECT_EQ(snapshot.progressNumerator, 1U);
    EXPECT_EQ(snapshot.progressDenominator, 18U);
    EXPECT_FALSE(session.TakePresentationDiagnostic().has_value());
}

TEST(EditorStartupSessionTest, ComposesWideFractionExactlyAfterCrossGateCancellation) {
    auto factoryState = std::make_shared<RecordingFactoryState>();
    const std::array segment{
        duct::editor::EditorBootstrapValidationGate(),
        duct::app::ApplicationLoadProjectSnapshotGate(),
    };
    std::vector<duct::app::StartupGateSpec> plan(segment.begin(), segment.end());
    auto result = CreateSession(std::move(plan), MakeFactory(factoryState));
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    auto session = std::move(result).Unwrap();
    auto writerResult = session.ShareTransaction()->CreateGateWriter(segment);
    ASSERT_TRUE(writerResult.IsOk()) << writerResult.GetError().Message();
    auto writer = std::move(writerResult).Unwrap();
    ASSERT_TRUE(writer.BeginGate(duct::editor::EditorBootstrapValidationGate().id).IsOk());
    ASSERT_TRUE(writer.CompleteGate().IsOk());
    ASSERT_TRUE(writer.BeginGate(duct::app::ApplicationLoadProjectSnapshotGate().id).IsOk());
    constexpr std::uint64_t kMaximum = std::numeric_limits<std::uint64_t>::max();
    ASSERT_TRUE(writer.UpdateGate({.completed = 1, .total = kMaximum}).IsOk());

    const auto& snapshot = factoryState->presentation->updates.back();
    EXPECT_EQ(snapshot.progressNumerator, std::uint64_t{1} << 63U);
    EXPECT_EQ(snapshot.progressDenominator, kMaximum);
    EXPECT_FALSE(session.TakePresentationDiagnostic().has_value());
}

TEST(EditorStartupSessionTest, UnrepresentableExactFractionDetachesOnlyPresentation) {
    auto factoryState = std::make_shared<RecordingFactoryState>();
    auto result = CreateSession(FullProductPlan(), MakeFactory(factoryState));
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    auto session = std::move(result).Unwrap();
    const std::array segment{duct::editor::EditorBootstrapValidationGate()};
    auto writerResult = session.ShareTransaction()->CreateGateWriter(segment);
    ASSERT_TRUE(writerResult.IsOk()) << writerResult.GetError().Message();
    auto writer = std::move(writerResult).Unwrap();
    ASSERT_TRUE(writer.BeginGate(duct::editor::EditorBootstrapValidationGate().id).IsOk());
    ASSERT_TRUE(
        writer.UpdateGate({.completed = 1, .total = std::numeric_limits<std::uint64_t>::max()})
            .IsOk());

    auto diagnostic = session.TakePresentationDiagnostic();
    ASSERT_TRUE(diagnostic.has_value());
    EXPECT_EQ(diagnostic->Code(), duct::ErrorCode::PoolExhausted);
    EXPECT_EQ(session.ShareTransaction()->State(), duct::app::StartupTransactionState::Running);
    EXPECT_EQ(factoryState->presentation->destructions, 1U);
}

TEST(EditorStartupSessionTest, TerminalSnapshotClosesPresentationExactlyOnce) {
    auto factoryState = std::make_shared<RecordingFactoryState>();
    auto result = CreateSession(BootstrapOnlyPlan(), MakeFactory(factoryState));
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    auto session = std::move(result).Unwrap();
    auto transaction = session.ShareTransaction();
    const std::array segment{duct::editor::EditorBootstrapValidationGate()};
    auto writerResult = transaction->CreateGateWriter(segment);
    ASSERT_TRUE(writerResult.IsOk()) << writerResult.GetError().Message();
    auto writer = std::move(writerResult).Unwrap();
    ASSERT_TRUE(writer.BeginGate(duct::editor::EditorBootstrapValidationGate().id).IsOk());
    ASSERT_TRUE(writer.CompleteGate().IsOk());
    ASSERT_TRUE(transaction->MarkReady().IsOk());

    ASSERT_EQ(factoryState->presentation->updates.size(), 4U);
    const auto& terminal = factoryState->presentation->updates.back();
    EXPECT_EQ(terminal.sequence, 4U);
    EXPECT_EQ(terminal.progressNumerator, 1U);
    EXPECT_EQ(terminal.progressDenominator, 1U);
    EXPECT_FALSE(terminal.activityWithinCurrentGate);
    EXPECT_EQ(factoryState->presentation->closeCalls, 1U);
    EXPECT_EQ(factoryState->presentation->destructions, 1U);
    EXPECT_FALSE(session.TakePresentationDiagnostic().has_value());
}

TEST(EditorStartupSessionTest, FailedTerminalPreservesActiveGateAndClosesPresentation) {
    auto factoryState = std::make_shared<RecordingFactoryState>();
    auto result = CreateSession(BootstrapOnlyPlan(), MakeFactory(factoryState));
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    auto session = std::move(result).Unwrap();
    auto transaction = session.ShareTransaction();
    const std::array segment{duct::editor::EditorBootstrapValidationGate()};
    auto writerResult = transaction->CreateGateWriter(segment);
    ASSERT_TRUE(writerResult.IsOk()) << writerResult.GetError().Message();
    auto writer = std::move(writerResult).Unwrap();
    ASSERT_TRUE(
        writer.BeginGate(duct::editor::EditorBootstrapValidationGate().id, "manifest identity")
            .IsOk());
    const duct::Error failure(duct::ErrorCode::FileCorrupted, "project manifest failed",
                              duct::ErrorSubsystem::Editor);
    ASSERT_TRUE(transaction->Fail(failure).IsOk());

    ASSERT_EQ(factoryState->presentation->updates.size(), 3U);
    const auto& terminal = factoryState->presentation->updates.back();
    EXPECT_EQ(terminal.sequence, 3U);
    EXPECT_EQ(terminal.status, "Validating project request - manifest identity");
    EXPECT_EQ(terminal.progressNumerator, 0U);
    EXPECT_EQ(terminal.progressDenominator, 1U);
    EXPECT_TRUE(terminal.activityWithinCurrentGate);
    EXPECT_EQ(factoryState->presentation->closeCalls, 1U);
    EXPECT_EQ(transaction->State(), duct::app::StartupTransactionState::Failed);
}

TEST(EditorStartupSessionTest, AbortedTerminalFromPlannedClosesPresentation) {
    auto factoryState = std::make_shared<RecordingFactoryState>();
    auto result = CreateSession(BootstrapOnlyPlan(), MakeFactory(factoryState));
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    auto session = std::move(result).Unwrap();
    auto transaction = session.ShareTransaction();
    ASSERT_TRUE(
        transaction->Abort(duct::app::StartupAbortReason::UserQuit, "quit before workspace ready")
            .IsOk());

    ASSERT_EQ(factoryState->presentation->updates.size(), 2U);
    const auto& terminal = factoryState->presentation->updates.back();
    EXPECT_EQ(terminal.sequence, 2U);
    EXPECT_EQ(terminal.status, "Validating project request");
    EXPECT_EQ(terminal.progressNumerator, 0U);
    EXPECT_EQ(terminal.progressDenominator, 1U);
    EXPECT_FALSE(terminal.activityWithinCurrentGate);
    EXPECT_EQ(factoryState->presentation->closeCalls, 1U);
    EXPECT_EQ(transaction->State(), duct::app::StartupTransactionState::Aborted);
}

TEST(EditorStartupSessionTest, UserCloseSwitchesObserverToHeadlessWithoutFailingStartup) {
    auto factoryState = std::make_shared<RecordingFactoryState>();
    factoryState->presentation->closeByUserOnUpdate = 2U;
    auto result = CreateSession(BootstrapOnlyPlan(), MakeFactory(factoryState));
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    auto session = std::move(result).Unwrap();
    auto transaction = session.ShareTransaction();
    const std::array segment{duct::editor::EditorBootstrapValidationGate()};
    auto writerResult = transaction->CreateGateWriter(segment);
    ASSERT_TRUE(writerResult.IsOk()) << writerResult.GetError().Message();
    auto writer = std::move(writerResult).Unwrap();
    ASSERT_TRUE(writer.BeginGate(duct::editor::EditorBootstrapValidationGate().id).IsOk());
    ASSERT_TRUE(writer.CompleteGate().IsOk());
    ASSERT_TRUE(transaction->MarkReady().IsOk());

    EXPECT_EQ(transaction->State(), duct::app::StartupTransactionState::Ready);
    EXPECT_EQ(factoryState->presentation->updates.size(), 2U);
    EXPECT_EQ(factoryState->presentation->closeCalls, 1U);
    EXPECT_EQ(factoryState->presentation->destructions, 1U);
    EXPECT_FALSE(session.TakePresentationDiagnostic().has_value());
}

TEST(EditorStartupSessionTest, ObserverFailureIsDiagnosedOnceAndTransactionContinuesHeadless) {
    auto factoryState = std::make_shared<RecordingFactoryState>();
    factoryState->presentation->failOnUpdate = 2U;
    auto result = CreateSession(BootstrapOnlyPlan(), MakeFactory(factoryState));
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    auto session = std::move(result).Unwrap();
    auto transaction = session.ShareTransaction();
    const std::array segment{duct::editor::EditorBootstrapValidationGate()};
    auto writerResult = transaction->CreateGateWriter(segment);
    ASSERT_TRUE(writerResult.IsOk()) << writerResult.GetError().Message();
    auto writer = std::move(writerResult).Unwrap();
    ASSERT_TRUE(writer.BeginGate(duct::editor::EditorBootstrapValidationGate().id).IsOk());

    auto diagnostic = session.TakePresentationDiagnostic();
    ASSERT_TRUE(diagnostic.has_value());
    EXPECT_EQ(diagnostic->Code(), duct::ErrorCode::PlatformFailure);
    EXPECT_EQ(diagnostic->Message(), "injected presentation update failure");
    EXPECT_FALSE(session.TakePresentationDiagnostic().has_value());
    EXPECT_EQ(factoryState->presentation->destructions, 1U);

    ASSERT_TRUE(writer.CompleteGate().IsOk());
    ASSERT_TRUE(transaction->MarkReady().IsOk());
    EXPECT_EQ(transaction->State(), duct::app::StartupTransactionState::Ready);
    EXPECT_EQ(factoryState->presentation->updates.size(), 2U);
}

TEST(EditorStartupSessionTest, CapabilityFailureCreatesHeadlessSessionWithExplicitDiagnostic) {
    auto factoryState = std::make_shared<RecordingFactoryState>();
    factoryState->failCreation = true;
    auto result = CreateSession(BootstrapOnlyPlan(), MakeFactory(factoryState));
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    auto session = std::move(result).Unwrap();

    EXPECT_EQ(session.ShareTransaction()->State(), duct::app::StartupTransactionState::Planned);
    ASSERT_TRUE(session.UpdateProjectSubject("Headless Project").IsOk());
    auto diagnostic = session.TakePresentationDiagnostic();
    ASSERT_TRUE(diagnostic.has_value());
    EXPECT_EQ(diagnostic->Subsystem(), duct::ErrorSubsystem::Platform);
    EXPECT_EQ(diagnostic->Message(), "injected presentation capability unavailable");
    EXPECT_FALSE(session.TakePresentationDiagnostic().has_value());
}

TEST(EditorStartupSessionTest, InvalidPlanFailsBeforePresentationCreation) {
    auto factoryState = std::make_shared<RecordingFactoryState>();
    auto unknownId = duct::app::StartupGateId::Parse("editor.unmapped_session_gate");
    ASSERT_TRUE(unknownId.IsOk()) << unknownId.GetError().Message();
    std::vector<duct::app::StartupGateSpec> plan;
    plan.push_back({.id = std::move(unknownId).Unwrap()});

    auto result = CreateSession(std::move(plan), MakeFactory(factoryState));
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_EQ(factoryState->calls, 0U);
}

TEST(EditorStartupSessionTest, TerminalCloseFailureIsObserverDiagnosticNotStartupFailure) {
    auto factoryState = std::make_shared<RecordingFactoryState>();
    factoryState->presentation->failClose = true;
    auto result = CreateSession(BootstrapOnlyPlan(), MakeFactory(factoryState));
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    auto session = std::move(result).Unwrap();
    auto transaction = session.ShareTransaction();
    const std::array segment{duct::editor::EditorBootstrapValidationGate()};
    auto writerResult = transaction->CreateGateWriter(segment);
    ASSERT_TRUE(writerResult.IsOk()) << writerResult.GetError().Message();
    auto writer = std::move(writerResult).Unwrap();
    ASSERT_TRUE(writer.BeginGate(duct::editor::EditorBootstrapValidationGate().id).IsOk());
    ASSERT_TRUE(writer.CompleteGate().IsOk());
    ASSERT_TRUE(transaction->MarkReady().IsOk());

    EXPECT_EQ(transaction->State(), duct::app::StartupTransactionState::Ready);
    auto diagnostic = session.TakePresentationDiagnostic();
    ASSERT_TRUE(diagnostic.has_value());
    EXPECT_EQ(diagnostic->Message(), "injected presentation close failure");
    EXPECT_EQ(factoryState->presentation->closeCalls, 1U);
}

TEST(EditorStartupSessionTest, RejectsEmptySubjectWithoutPublishing) {
    auto factoryState = std::make_shared<RecordingFactoryState>();
    auto result = CreateSession(BootstrapOnlyPlan(), MakeFactory(factoryState));
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    auto session = std::move(result).Unwrap();
    const std::size_t updateCount = factoryState->presentation->updates.size();

    auto update = session.UpdateProjectSubject({});
    ASSERT_TRUE(update.IsErr());
    EXPECT_EQ(update.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_EQ(factoryState->presentation->updates.size(), updateCount);
}

TEST(EditorStartupSessionTest, RejectsProductModelMutationFromForeignThread) {
    auto factoryState = std::make_shared<RecordingFactoryState>();
    auto result = CreateSession(BootstrapOnlyPlan(), MakeFactory(factoryState));
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    auto session = std::move(result).Unwrap();
    const std::size_t updateCount = factoryState->presentation->updates.size();
    std::optional<duct::Result<void>> update;

    std::thread worker([&] { update.emplace(session.UpdateProjectSubject("Foreign thread")); });
    worker.join();

    ASSERT_TRUE(update.has_value());
    ASSERT_TRUE(update->IsErr());
    EXPECT_EQ(update->GetError().Code(), duct::ErrorCode::InvalidState);
    EXPECT_EQ(factoryState->presentation->updates.size(), updateCount);
}

} // namespace
