#include "engine/application/startup_transaction.h"

#include <gtest/gtest.h>

#include <concepts>
#include <cstdint>
#include <limits>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

using duct::Error;
using duct::ErrorCode;
using duct::ErrorSubsystem;
using duct::Result;
using duct::app::IStartupProgressObserver;
using duct::app::StartupAbortReason;
using duct::app::StartupAbortSignal;
using duct::app::StartupCompletionReport;
using duct::app::StartupGateId;
using duct::app::StartupGateProgress;
using duct::app::StartupGateSpec;
using duct::app::StartupGateWriter;
using duct::app::StartupProgressSnapshot;
using duct::app::StartupTransaction;
using duct::app::StartupTransactionState;

template <typename Writer>
concept HasFailAuthority = requires(Writer& writer, const Error& error) { writer.Fail(error); };

template <typename Writer>
concept HasAbortAuthority =
    requires(Writer& writer) { writer.Abort(StartupAbortReason::UserQuit); };

template <typename Writer>
concept HasReadyAuthority = requires(Writer& writer) { writer.MarkReady(); };

static_assert(!std::copy_constructible<StartupGateWriter>);
static_assert(!std::is_copy_assignable_v<StartupGateWriter>);
static_assert(std::move_constructible<StartupGateWriter>);
static_assert(std::is_move_assignable_v<StartupGateWriter>);
static_assert(!HasFailAuthority<StartupGateWriter>);
static_assert(!HasAbortAuthority<StartupGateWriter>);
static_assert(!HasReadyAuthority<StartupGateWriter>);

[[nodiscard]] auto Gate(std::string_view text) -> StartupGateId {
    auto result = StartupGateId::Parse(text);
    EXPECT_TRUE(result.IsOk()) << result.GetError().Message();
    return std::move(result).Unwrap();
}

[[nodiscard]] auto Plan(std::initializer_list<std::string_view> ids)
    -> std::vector<StartupGateSpec> {
    std::vector<StartupGateSpec> plan;
    plan.reserve(ids.size());
    for (const std::string_view id : ids) {
        plan.push_back(StartupGateSpec{.id = Gate(id)});
    }
    return plan;
}

class RecordingObserver final : public IStartupProgressObserver {
  public:
    auto OnStartupProgress(const StartupProgressSnapshot& snapshot) -> Result<void> override {
        progressSnapshots.push_back(snapshot);
        if (failProgress) {
            return Result<void>::Err(ErrorCode::PlatformFailure, "progress observer failed",
                                     ErrorSubsystem::Platform);
        }
        return Result<void>::Ok();
    }

    auto OnStartupTerminal(const StartupCompletionReport& report) -> Result<void> override {
        terminalReports.push_back(report);
        if (failTerminal) {
            return Result<void>::Err(ErrorCode::PlatformFailure, "terminal observer failed",
                                     ErrorSubsystem::Platform);
        }
        return Result<void>::Ok();
    }

    bool failProgress = false;
    bool failTerminal = false;
    std::vector<StartupProgressSnapshot> progressSnapshots;
    std::vector<StartupCompletionReport> terminalReports;
};

class ReentrantObserver final : public IStartupProgressObserver {
  public:
    auto OnStartupProgress(const StartupProgressSnapshot&) -> Result<void> override {
        if (auto lockedTransaction = transaction.lock()) {
            attemptedMutation = true;
            auto result = lockedTransaction->Abort(StartupAbortReason::UserQuit,
                                                   "observer must not mutate transaction");
            if (result.IsErr()) {
                mutationError = result.GetError().Code();
            }
        }
        return Result<void>::Ok();
    }

    auto OnStartupTerminal(const StartupCompletionReport&) -> Result<void> override {
        return Result<void>::Ok();
    }

    std::weak_ptr<StartupTransaction> transaction;
    bool attemptedMutation = false;
    ErrorCode mutationError = ErrorCode::Unknown;
};

class CancellingObserver final : public IStartupProgressObserver {
  public:
    explicit CancellingObserver(std::shared_ptr<StartupAbortSignal> signal)
        : signal_(std::move(signal)) {}

    auto OnStartupProgress(const StartupProgressSnapshot& snapshot) -> Result<void> override {
        if (snapshot.transactionState == StartupTransactionState::Running) {
            signal_->RequestUserQuit();
        }
        return Result<void>::Ok();
    }

    auto OnStartupTerminal(const StartupCompletionReport&) -> Result<void> override {
        return Result<void>::Ok();
    }

  private:
    std::shared_ptr<StartupAbortSignal> signal_;
};

[[nodiscard]] auto CreateTransaction(const std::vector<StartupGateSpec>& plan,
                                     const std::shared_ptr<RecordingObserver>& observer)
    -> std::shared_ptr<StartupTransaction> {
    auto result = StartupTransaction::Create(plan, observer);
    EXPECT_TRUE(result.IsOk()) << result.GetError().Message();
    return std::move(result).Unwrap();
}

[[nodiscard]] auto CreateWriter(const std::shared_ptr<StartupTransaction>& transaction,
                                std::span<const StartupGateSpec> segment) -> StartupGateWriter {
    auto result = transaction->CreateGateWriter(segment);
    EXPECT_TRUE(result.IsOk()) << result.GetError().Message();
    return std::move(result).Unwrap();
}

TEST(StartupGateIdTest, AcceptsBoundedAsciiLowerSnakeDottedIdentity) {
    EXPECT_TRUE(StartupGateId::Parse("app.load_engine_config").IsOk());
    EXPECT_TRUE(StartupGateId::Parse("a.b").IsOk());
    EXPECT_TRUE(StartupGateId::Parse("app2.load_2d_assets").IsOk());

    const std::string maximumLength = "a." + std::string(94, 'b');
    ASSERT_EQ(maximumLength.size(), 96U);
    EXPECT_TRUE(StartupGateId::Parse(maximumLength).IsOk());
}

TEST(StartupGateIdTest, RejectsEmptyNonAsciiAndNonCanonicalIdentity) {
    const std::vector<std::string> invalidIds = {
        "",
        "single_segment",
        ".app",
        "app.",
        "app..load",
        "App.load",
        "app.Load",
        "app.load-assets",
        "app._load",
        "app.load_",
        "app.load__assets",
        "2app.load",
        "app.2load",
        "app.\xE5\x8A\xA0\xE8\xBD\xBD",
        "a." + std::string(95, 'b'),
    };

    for (const std::string& id : invalidIds) {
        auto result = StartupGateId::Parse(id);
        EXPECT_TRUE(result.IsErr()) << id;
        if (result.IsErr()) {
            EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData) << id;
        }
    }
}

TEST(StartupTransactionTest, RejectsEmptyAndDuplicatePlans) {
    auto empty = StartupTransaction::Create({}, nullptr);
    ASSERT_TRUE(empty.IsErr());
    EXPECT_EQ(empty.GetError().Code(), ErrorCode::InvalidData);

    auto duplicatePlan = Plan({"app.first", "app.first"});
    auto duplicate = StartupTransaction::Create(std::move(duplicatePlan), nullptr);
    ASSERT_TRUE(duplicate.IsErr());
    EXPECT_EQ(duplicate.GetError().Code(), ErrorCode::InvalidData);
}

TEST(StartupTransactionTest, EmitsOwnedMonotonicSnapshotsFromPlannedThroughReady) {
    auto plan = Plan({"app.first", "app.second"});
    auto observer = std::make_shared<RecordingObserver>();
    auto transaction = CreateTransaction(plan, observer);
    auto writer = CreateWriter(transaction, plan);

    ASSERT_EQ(observer->progressSnapshots.size(), 1U);
    EXPECT_EQ(observer->progressSnapshots[0].sequence, 1U);
    EXPECT_EQ(observer->progressSnapshots[0].transactionState, StartupTransactionState::Planned);
    EXPECT_EQ(observer->progressSnapshots[0].completedGates, 0U);
    EXPECT_EQ(observer->progressSnapshots[0].totalGates, 2U);
    EXPECT_FALSE(observer->progressSnapshots[0].activeGate.has_value());

    std::string detail = "caller-owned detail";
    ASSERT_TRUE(writer.BeginGate(plan[0].id, detail).IsOk());
    detail.assign("mutated after callback");
    ASSERT_EQ(observer->progressSnapshots.size(), 2U);
    ASSERT_TRUE(observer->progressSnapshots.back().activeGate.has_value());
    EXPECT_EQ(observer->progressSnapshots.back().activeGate->detail, "caller-owned detail");
    EXPECT_FALSE(observer->progressSnapshots.back().activeGate->localProgress.has_value());

    ASSERT_TRUE(writer.UpdateGate(StartupGateProgress{.completed = 3, .total = 4}, "three quarters")
                    .IsOk());
    ASSERT_TRUE(
        writer.UpdateGate(StartupGateProgress{.completed = 1, .total = 2}, "lower owner sample")
            .IsOk());
    const auto& monotonicSnapshot = observer->progressSnapshots.back();
    ASSERT_TRUE(monotonicSnapshot.activeGate->localProgress.has_value());
    EXPECT_EQ(monotonicSnapshot.activeGate->localProgress->completed, 3U);
    EXPECT_EQ(monotonicSnapshot.activeGate->localProgress->total, 4U);
    EXPECT_EQ(monotonicSnapshot.activeGate->detail, "lower owner sample");

    const std::uint64_t maximum = std::numeric_limits<std::uint64_t>::max();
    ASSERT_TRUE(writer
                    .UpdateGate(StartupGateProgress{.completed = maximum - 1, .total = maximum},
                                "near complete")
                    .IsOk());
    ASSERT_TRUE(writer
                    .UpdateGate(StartupGateProgress{.completed = maximum - 2, .total = maximum},
                                "slightly lower sample")
                    .IsOk());
    const auto& extremeSnapshot = observer->progressSnapshots.back();
    ASSERT_TRUE(extremeSnapshot.activeGate->localProgress.has_value());
    EXPECT_EQ(extremeSnapshot.activeGate->localProgress->completed, maximum - 1);
    EXPECT_EQ(extremeSnapshot.activeGate->localProgress->total, maximum);

    ASSERT_TRUE(writer.CompleteGate().IsOk());
    EXPECT_EQ(observer->progressSnapshots.back().completedGates, 1U);
    EXPECT_FALSE(observer->progressSnapshots.back().activeGate.has_value());
    EXPECT_LT(observer->progressSnapshots.back().completedGates,
              observer->progressSnapshots.back().totalGates);

    ASSERT_TRUE(writer.BeginGate(plan[1].id).IsOk());
    ASSERT_TRUE(writer.CompleteGate().IsOk());
    EXPECT_EQ(observer->progressSnapshots.back().completedGates, 2U);
    EXPECT_EQ(observer->progressSnapshots.back().transactionState,
              StartupTransactionState::Running);
    EXPECT_TRUE(transaction->MarkReady().IsOk());

    ASSERT_EQ(observer->terminalReports.size(), 1U);
    EXPECT_EQ(observer->terminalReports[0].finalProgress.transactionState,
              StartupTransactionState::Ready);
    EXPECT_EQ(observer->terminalReports[0].finalProgress.completedGates, 2U);
    EXPECT_FALSE(observer->terminalReports[0].finalProgress.activeGate.has_value());
    EXPECT_EQ(observer->terminalReports[0].finalProgress.sequence,
              observer->progressSnapshots.back().sequence + 1U);
    EXPECT_TRUE(observer->terminalReports[0].recoveredDiagnostics.empty());
    EXPECT_FALSE(observer->terminalReports[0].terminalFailure.has_value());
    EXPECT_FALSE(observer->terminalReports[0].abort.has_value());

    auto completion = transaction->GetCompletionReport();
    ASSERT_TRUE(completion.IsOk()) << completion.GetError().Message();
    EXPECT_EQ(completion.Unwrap().finalProgress.sequence,
              observer->terminalReports[0].finalProgress.sequence);

    std::uint64_t previousSequence = 0;
    for (const auto& snapshot : observer->progressSnapshots) {
        EXPECT_GT(snapshot.sequence, previousSequence);
        previousSequence = snapshot.sequence;
    }
}

TEST(StartupTransactionTest, RejectsOutOfOrderAndInvalidGateMutation) {
    auto plan = Plan({"app.first", "app.second"});
    auto observer = std::make_shared<RecordingObserver>();
    auto transaction = CreateTransaction(plan, observer);
    auto writer = CreateWriter(transaction, plan);

    auto updateWithoutActive = writer.UpdateGateDetail("invalid");
    ASSERT_TRUE(updateWithoutActive.IsErr());
    EXPECT_EQ(updateWithoutActive.GetError().Code(), ErrorCode::InvalidState);

    auto outOfOrder = writer.BeginGate(plan[1].id);
    ASSERT_TRUE(outOfOrder.IsErr());
    EXPECT_EQ(outOfOrder.GetError().Code(), ErrorCode::InvalidState);

    const StartupGateId unknown = Gate("app.unknown");
    EXPECT_TRUE(writer.BeginGate(unknown).IsErr());
    ASSERT_TRUE(writer.BeginGate(plan[0].id).IsOk());
    EXPECT_TRUE(writer.BeginGate(plan[0].id).IsErr());

    auto zeroTotal = writer.UpdateGate(StartupGateProgress{.completed = 0, .total = 0});
    ASSERT_TRUE(zeroTotal.IsErr());
    EXPECT_EQ(zeroTotal.GetError().Code(), ErrorCode::InvalidData);

    auto overTotal = writer.UpdateGate(StartupGateProgress{.completed = 2, .total = 1});
    ASSERT_TRUE(overTotal.IsErr());
    EXPECT_EQ(overTotal.GetError().Code(), ErrorCode::InvalidData);

    ASSERT_TRUE(writer.CompleteGate().IsOk());
    EXPECT_TRUE(writer.CompleteGate().IsErr());
    ASSERT_TRUE(writer.BeginGate(plan[1].id).IsOk());
    ASSERT_TRUE(writer.CompleteGate().IsOk());
    EXPECT_TRUE(writer.BeginGate(plan[1].id).IsErr());
    EXPECT_TRUE(writer.UpdateGateDetail("exhausted").IsErr());
}

TEST(StartupTransactionTest, RecoveredGateAdvancesWithoutTerminalizing) {
    auto plan = Plan({"app.profiler", "editor.load_scene"});
    auto observer = std::make_shared<RecordingObserver>();
    auto transaction = CreateTransaction(plan, observer);
    auto writer = CreateWriter(transaction, plan);
    const Error profilerDiagnostic(ErrorCode::PlatformFailure, "profiler unavailable",
                                   ErrorSubsystem::Application);
    const Error sceneDiagnostic(ErrorCode::FileNotFound, "startup scene unavailable",
                                ErrorSubsystem::Editor);

    EXPECT_TRUE(transaction->GetCompletionReport().IsErr());
    EXPECT_TRUE(writer.RecoverGate(profilerDiagnostic).IsErr());
    ASSERT_TRUE(writer.BeginGate(plan[0].id).IsOk());
    ASSERT_TRUE(writer.RecoverGate(profilerDiagnostic).IsOk());
    ASSERT_TRUE(writer.BeginGate(plan[1].id).IsOk());
    ASSERT_TRUE(writer.RecoverGate(sceneDiagnostic).IsOk());
    EXPECT_EQ(transaction->State(), StartupTransactionState::Running);
    EXPECT_EQ(observer->progressSnapshots.back().completedGates, 2U);
    EXPECT_FALSE(observer->progressSnapshots.back().activeGate.has_value());
    ASSERT_TRUE(transaction->MarkReady().IsOk());

    ASSERT_EQ(observer->terminalReports.size(), 1U);
    ASSERT_EQ(observer->terminalReports[0].recoveredDiagnostics.size(), 2U);
    const auto& profilerRecovery = observer->terminalReports[0].recoveredDiagnostics[0];
    EXPECT_EQ(profilerRecovery.gateId, plan[0].id);
    EXPECT_EQ(profilerRecovery.diagnostic.Code(), profilerDiagnostic.Code());
    EXPECT_EQ(profilerRecovery.diagnostic.Message(), profilerDiagnostic.Message());
    EXPECT_EQ(profilerRecovery.diagnostic.Subsystem(), profilerDiagnostic.Subsystem());
    const auto& sceneRecovery = observer->terminalReports[0].recoveredDiagnostics[1];
    EXPECT_EQ(sceneRecovery.gateId, plan[1].id);
    EXPECT_EQ(sceneRecovery.diagnostic.Code(), sceneDiagnostic.Code());
    EXPECT_EQ(sceneRecovery.diagnostic.Message(), sceneDiagnostic.Message());
    EXPECT_EQ(sceneRecovery.diagnostic.Subsystem(), sceneDiagnostic.Subsystem());

    auto completion = transaction->GetCompletionReport();
    ASSERT_TRUE(completion.IsOk()) << completion.GetError().Message();
    ASSERT_EQ(completion.Unwrap().recoveredDiagnostics.size(), 2U);
    completion.Unwrap().recoveredDiagnostics.clear();
    auto freshCompletion = transaction->GetCompletionReport();
    ASSERT_TRUE(freshCompletion.IsOk()) << freshCompletion.GetError().Message();
    ASSERT_EQ(freshCompletion.Unwrap().recoveredDiagnostics.size(), 2U);
    EXPECT_EQ(freshCompletion.Unwrap().recoveredDiagnostics[0].gateId, plan[0].id);
    EXPECT_EQ(freshCompletion.Unwrap().recoveredDiagnostics[1].gateId, plan[1].id);
}

TEST(StartupTransactionTest, SegmentIssuanceRejectsUnknownNonContiguousOverlapAndDuplicate) {
    auto plan = Plan({"app.first", "app.second", "editor.first", "editor.second"});
    auto observer = std::make_shared<RecordingObserver>();
    auto transaction = CreateTransaction(plan, observer);

    auto empty = transaction->CreateGateWriter(std::span<const StartupGateSpec>{});
    ASSERT_TRUE(empty.IsErr());
    EXPECT_EQ(empty.GetError().Code(), ErrorCode::InvalidData);

    auto unknownSegment = Plan({"unknown.gate"});
    EXPECT_TRUE(transaction->CreateGateWriter(unknownSegment).IsErr());

    std::vector<StartupGateSpec> nonContiguous = {plan[0], plan[2]};
    EXPECT_TRUE(transaction->CreateGateWriter(nonContiguous).IsErr());

    auto firstOwner = CreateWriter(transaction, std::span(plan).first(2));
    static_cast<void>(firstOwner);
    EXPECT_TRUE(transaction->CreateGateWriter(std::span(plan).first(2)).IsErr());
    EXPECT_TRUE(transaction->CreateGateWriter(std::span(plan).subspan(1, 2)).IsErr());

    auto secondOwner = transaction->CreateGateWriter(std::span(plan).subspan(2, 2));
    EXPECT_TRUE(secondOwner.IsOk());
}

TEST(StartupTransactionTest, CompletedSegmentValidationRejectsPartialOwnerWork) {
    auto plan = Plan({"editor.first", "editor.second"});
    auto transaction = CreateTransaction(plan, nullptr);
    auto writer = CreateWriter(transaction, plan);

    auto beforeStart = transaction->ValidateGateSegmentCompleted(plan);
    ASSERT_TRUE(beforeStart.IsErr());
    EXPECT_EQ(beforeStart.GetError().Code(), ErrorCode::InvalidState);

    ASSERT_TRUE(writer.BeginGate(plan[0].id).IsOk());
    ASSERT_TRUE(writer.CompleteGate().IsOk());

    auto partial = transaction->ValidateGateSegmentCompleted(plan);
    ASSERT_TRUE(partial.IsErr());
    EXPECT_EQ(partial.GetError().Code(), ErrorCode::InvalidState);

    ASSERT_TRUE(writer.BeginGate(plan[1].id).IsOk());
    ASSERT_TRUE(writer.CompleteGate().IsOk());
    EXPECT_TRUE(transaction->ValidateGateSegmentCompleted(plan).IsOk());
}

TEST(StartupTransactionTest, CompletedSegmentValidationRequiresOneExactOwnerCapability) {
    auto plan = Plan({"editor.first", "editor.second"});
    auto transaction = CreateTransaction(plan, nullptr);
    auto firstWriter = CreateWriter(transaction, std::span(plan).first(1));
    auto secondWriter = CreateWriter(transaction, std::span(plan).last(1));

    ASSERT_TRUE(firstWriter.BeginGate(plan[0].id).IsOk());
    ASSERT_TRUE(firstWriter.CompleteGate().IsOk());
    ASSERT_TRUE(secondWriter.BeginGate(plan[1].id).IsOk());
    ASSERT_TRUE(secondWriter.CompleteGate().IsOk());

    auto validation = transaction->ValidateGateSegmentCompleted(plan);
    ASSERT_TRUE(validation.IsErr());
    EXPECT_EQ(validation.GetError().Code(), ErrorCode::InvalidState);
}

TEST(StartupTransactionTest, WritersCannotCrossSegmentsOrMutateForeignActiveGate) {
    auto plan = Plan({"app.first", "app.second", "editor.first", "editor.second"});
    auto observer = std::make_shared<RecordingObserver>();
    auto transaction = CreateTransaction(plan, observer);
    auto appWriter = CreateWriter(transaction, std::span(plan).first(2));
    auto editorWriter = CreateWriter(transaction, std::span(plan).subspan(2, 2));

    EXPECT_TRUE(editorWriter.BeginGate(plan[2].id).IsErr());
    EXPECT_TRUE(appWriter.BeginGate(plan[2].id).IsErr());
    ASSERT_TRUE(appWriter.BeginGate(plan[0].id).IsOk());
    EXPECT_TRUE(editorWriter.UpdateGateDetail("foreign mutation").IsErr());
    EXPECT_TRUE(editorWriter.CompleteGate().IsErr());
    ASSERT_TRUE(appWriter.CompleteGate().IsOk());
    ASSERT_TRUE(appWriter.BeginGate(plan[1].id).IsOk());
    ASSERT_TRUE(appWriter.CompleteGate().IsOk());
    EXPECT_TRUE(appWriter.BeginGate(plan[2].id).IsErr());
    ASSERT_TRUE(editorWriter.BeginGate(plan[2].id).IsOk());
}

TEST(StartupTransactionTest, WriterMoveInvalidatesSourceCapability) {
    auto plan = Plan({"app.first"});
    auto observer = std::make_shared<RecordingObserver>();
    auto transaction = CreateTransaction(plan, observer);
    auto source = CreateWriter(transaction, plan);
    auto destination = std::move(source);

    auto movedFrom = source.BeginGate(plan[0].id);
    ASSERT_TRUE(movedFrom.IsErr());
    EXPECT_EQ(movedFrom.GetError().Code(), ErrorCode::InvalidState);
    EXPECT_TRUE(destination.BeginGate(plan[0].id).IsOk());
}

TEST(StartupTransactionTest, WriterRejectsMutationFromForeignThread) {
    auto plan = Plan({"app.first"});
    auto observer = std::make_shared<RecordingObserver>();
    auto transaction = CreateTransaction(plan, observer);
    auto writer = CreateWriter(transaction, plan);
    ErrorCode observedCode = ErrorCode::Unknown;

    std::thread foreignThread([&] {
        auto result = writer.BeginGate(plan[0].id);
        if (result.IsErr()) {
            observedCode = result.GetError().Code();
        }
    });
    foreignThread.join();

    EXPECT_EQ(observedCode, ErrorCode::InvalidState);
    EXPECT_EQ(transaction->State(), StartupTransactionState::Planned);
    EXPECT_TRUE(writer.BeginGate(plan[0].id).IsOk());
}

TEST(StartupTransactionTest, ReadyIsOneShotAndRequiresEveryGateCompleted) {
    auto plan = Plan({"app.first"});
    auto observer = std::make_shared<RecordingObserver>();
    auto transaction = CreateTransaction(plan, observer);
    auto writer = CreateWriter(transaction, plan);
    const Error cause(ErrorCode::BackendFailure, "failure", ErrorSubsystem::Application);

    EXPECT_TRUE(transaction->MarkReady().IsErr());
    ASSERT_TRUE(writer.BeginGate(plan[0].id).IsOk());
    EXPECT_TRUE(transaction->MarkReady().IsErr());
    ASSERT_TRUE(writer.CompleteGate().IsOk());
    ASSERT_TRUE(transaction->MarkReady().IsOk());
    EXPECT_EQ(transaction->State(), StartupTransactionState::Ready);
    EXPECT_TRUE(transaction->MarkReady().IsErr());
    EXPECT_TRUE(transaction->Fail(cause).IsErr());
    EXPECT_TRUE(transaction->Abort(StartupAbortReason::UserQuit).IsErr());
    EXPECT_TRUE(writer.UpdateGateDetail("terminal mutation").IsErr());
    EXPECT_TRUE(transaction->CreateGateWriter(plan).IsErr());
    EXPECT_EQ(observer->terminalReports.size(), 1U);
}

TEST(StartupTransactionTest, FailRequiresActiveGateAndDoesNotAdvanceProgress) {
    auto plan = Plan({"app.first", "app.second"});
    auto observer = std::make_shared<RecordingObserver>();
    auto transaction = CreateTransaction(plan, observer);
    auto writer = CreateWriter(transaction, plan);
    const Error cause(ErrorCode::BackendFailure, "device creation failed",
                      ErrorSubsystem::Rendering);

    EXPECT_TRUE(transaction->Fail(cause).IsErr());
    ASSERT_TRUE(writer.BeginGate(plan[0].id, "creating device").IsOk());
    ASSERT_TRUE(transaction->Fail(cause).IsOk());
    EXPECT_EQ(transaction->State(), StartupTransactionState::Failed);
    ASSERT_EQ(observer->terminalReports.size(), 1U);
    EXPECT_EQ(observer->terminalReports[0].finalProgress.completedGates, 0U);
    ASSERT_TRUE(observer->terminalReports[0].finalProgress.activeGate.has_value());
    EXPECT_EQ(observer->terminalReports[0].finalProgress.activeGate->id, plan[0].id);
    ASSERT_TRUE(observer->terminalReports[0].terminalFailure.has_value());
    EXPECT_EQ(observer->terminalReports[0].terminalFailure->Code(), cause.Code());
    EXPECT_EQ(observer->terminalReports[0].terminalFailure->Message(), cause.Message());
    EXPECT_FALSE(observer->terminalReports[0].abort.has_value());
    EXPECT_TRUE(transaction->Fail(cause).IsErr());
    EXPECT_TRUE(writer.CompleteGate().IsErr());
}

TEST(StartupTransactionTest, AbortIsOneShotFromPlannedOrRunning) {
    auto plannedPlan = Plan({"bootstrap.validate"});
    auto plannedObserver = std::make_shared<RecordingObserver>();
    auto planned = CreateTransaction(plannedPlan, plannedObserver);

    auto invalidReason =
        planned->Abort(static_cast<StartupAbortReason>(255), "invalid abort reason");
    ASSERT_TRUE(invalidReason.IsErr());
    EXPECT_EQ(invalidReason.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(planned->State(), StartupTransactionState::Planned);
    ASSERT_TRUE(planned->Abort(StartupAbortReason::OperatingSystemShutdown).IsOk());
    EXPECT_EQ(planned->State(), StartupTransactionState::Aborted);
    ASSERT_EQ(plannedObserver->terminalReports.size(), 1U);
    ASSERT_TRUE(plannedObserver->terminalReports[0].abort.has_value());
    EXPECT_EQ(plannedObserver->terminalReports[0].abort->reason,
              StartupAbortReason::OperatingSystemShutdown);
    EXPECT_TRUE(plannedObserver->terminalReports[0].abort->detail.empty());
    EXPECT_FALSE(plannedObserver->terminalReports[0].terminalFailure.has_value());
    EXPECT_TRUE(planned->Abort(StartupAbortReason::UserQuit).IsErr());

    auto runningPlan = Plan({"bootstrap.validate"});
    auto runningObserver = std::make_shared<RecordingObserver>();
    auto running = CreateTransaction(runningPlan, runningObserver);
    auto writer = CreateWriter(running, runningPlan);
    ASSERT_TRUE(writer.BeginGate(runningPlan[0].id).IsOk());
    ASSERT_TRUE(running->Abort(StartupAbortReason::UserQuit, "window closed").IsOk());
    ASSERT_TRUE(runningObserver->terminalReports[0].finalProgress.activeGate.has_value());
    EXPECT_EQ(runningObserver->terminalReports[0].finalProgress.activeGate->detail,
              "window closed");
    ASSERT_TRUE(runningObserver->terminalReports[0].abort.has_value());
    EXPECT_EQ(runningObserver->terminalReports[0].abort->reason, StartupAbortReason::UserQuit);
    EXPECT_EQ(runningObserver->terminalReports[0].abort->detail, "window closed");
}

TEST(StartupTransactionTest, AbortSignalIsThreadSafeFirstWinsAndDoesNotTerminalize) {
    auto signal = std::make_shared<StartupAbortSignal>();
    auto plan = Plan({"bootstrap.validate"});
    auto transactionResult = StartupTransaction::Create(plan, nullptr, signal);
    ASSERT_TRUE(transactionResult.IsOk()) << transactionResult.GetError().Message();
    auto transaction = std::move(transactionResult).Unwrap();

    std::thread requester([signal] { signal->RequestUserQuit(); });
    requester.join();
    signal->RequestOperatingSystemShutdown();

    ASSERT_EQ(signal->RequestedReason(), StartupAbortReason::UserQuit);
    ASSERT_EQ(transaction->PendingAbortReason(), StartupAbortReason::UserQuit);
    EXPECT_EQ(transaction->State(), StartupTransactionState::Planned);

    auto writer = transaction->CreateGateWriter(plan);
    ASSERT_TRUE(writer.IsErr());
    EXPECT_EQ(writer.GetError().Code(), ErrorCode::OperationCancelled);
    EXPECT_EQ(transaction->State(), StartupTransactionState::Planned);

    EXPECT_TRUE(
        transaction->Abort(*transaction->PendingAbortReason(), "user requested exit").IsOk());
    EXPECT_EQ(transaction->State(), StartupTransactionState::Aborted);
}

TEST(StartupTransactionTest, CancellationRequestedDuringObserverCallbackStopsWriterAfterPublish) {
    auto signal = std::make_shared<StartupAbortSignal>();
    auto observer = std::make_shared<CancellingObserver>(signal);
    auto plan = Plan({"bootstrap.validate"});
    auto transactionResult = StartupTransaction::Create(plan, observer, signal);
    ASSERT_TRUE(transactionResult.IsOk()) << transactionResult.GetError().Message();
    auto transaction = std::move(transactionResult).Unwrap();
    auto writer = CreateWriter(transaction, plan);

    auto begin = writer.BeginGate(plan[0].id, "validating");
    ASSERT_TRUE(begin.IsErr());
    EXPECT_EQ(begin.GetError().Code(), ErrorCode::OperationCancelled);
    EXPECT_EQ(transaction->State(), StartupTransactionState::Running);
    EXPECT_EQ(transaction->PendingAbortReason(), StartupAbortReason::UserQuit);

    ASSERT_TRUE(transaction->Abort(StartupAbortReason::UserQuit, "user requested exit").IsOk());
    EXPECT_EQ(transaction->State(), StartupTransactionState::Aborted);
}

TEST(StartupTransactionTest, PendingCancellationWinsOverReadyTransition) {
    auto plan = Plan({"bootstrap.validate"});
    auto transaction = CreateTransaction(plan, nullptr);
    auto writer = CreateWriter(transaction, plan);

    ASSERT_TRUE(writer.BeginGate(plan[0].id).IsOk());
    ASSERT_TRUE(writer.CompleteGate().IsOk());
    transaction->RequestOperatingSystemShutdown();

    auto ready = transaction->MarkReady();
    ASSERT_TRUE(ready.IsErr());
    EXPECT_EQ(ready.GetError().Code(), ErrorCode::OperationCancelled);
    EXPECT_EQ(transaction->State(), StartupTransactionState::Running);
    EXPECT_EQ(transaction->PendingAbortReason(), StartupAbortReason::OperatingSystemShutdown);
}

TEST(StartupTransactionTest, ObserverProgressFailureIsCapturedAndDetached) {
    auto plan = Plan({"app.first"});
    auto observer = std::make_shared<RecordingObserver>();
    observer->failProgress = true;
    std::weak_ptr<RecordingObserver> observerLifetime = observer;

    auto transaction = CreateTransaction(plan, observer);
    auto writer = CreateWriter(transaction, plan);
    observer.reset();
    EXPECT_TRUE(observerLifetime.expired());

    ASSERT_TRUE(writer.BeginGate(plan[0].id).IsOk());
    ASSERT_TRUE(writer.CompleteGate().IsOk());
    ASSERT_TRUE(transaction->MarkReady().IsOk());

    auto failure = transaction->TakeObserverFailure();
    ASSERT_TRUE(failure.has_value());
    EXPECT_EQ(failure->Code(), ErrorCode::PlatformFailure);
    EXPECT_FALSE(transaction->TakeObserverFailure().has_value());
    auto completion = transaction->GetCompletionReport();
    ASSERT_TRUE(completion.IsOk()) << completion.GetError().Message();
    EXPECT_EQ(completion.Unwrap().finalProgress.transactionState, StartupTransactionState::Ready);
}

TEST(StartupTransactionTest, TerminalCallbackRunsOnceThenDetachesObserver) {
    auto plan = Plan({"app.first"});
    auto observer = std::make_shared<RecordingObserver>();
    observer->failTerminal = true;
    std::weak_ptr<RecordingObserver> observerLifetime = observer;
    auto transaction = CreateTransaction(plan, observer);
    auto writer = CreateWriter(transaction, plan);

    ASSERT_TRUE(writer.BeginGate(plan[0].id).IsOk());
    ASSERT_TRUE(writer.CompleteGate().IsOk());
    ASSERT_TRUE(transaction->MarkReady().IsOk());
    EXPECT_EQ(observer->terminalReports.size(), 1U);
    observer.reset();
    EXPECT_TRUE(observerLifetime.expired());

    auto failure = transaction->TakeObserverFailure();
    ASSERT_TRUE(failure.has_value());
    EXPECT_EQ(failure->Message(), "terminal observer failed");
    EXPECT_TRUE(transaction->MarkReady().IsErr());
}

TEST(StartupTransactionTest, ObserverCannotReenterTransactionMutation) {
    auto plan = Plan({"app.first"});
    auto observer = std::make_shared<ReentrantObserver>();
    auto transactionResult = StartupTransaction::Create(plan, observer);
    ASSERT_TRUE(transactionResult.IsOk()) << transactionResult.GetError().Message();
    auto transaction = std::move(transactionResult).Unwrap();
    observer->transaction = transaction;
    auto writer = CreateWriter(transaction, plan);

    ASSERT_TRUE(writer.BeginGate(plan[0].id).IsOk());
    EXPECT_TRUE(observer->attemptedMutation);
    EXPECT_EQ(observer->mutationError, ErrorCode::InvalidState);
    EXPECT_EQ(transaction->State(), StartupTransactionState::Running);
    ASSERT_TRUE(writer.CompleteGate().IsOk());
    EXPECT_TRUE(transaction->MarkReady().IsOk());
}

TEST(StartupTransactionTest, SharedTransactionOwnsObserverButWriterDoesNot) {
    auto plan = Plan({"app.first"});
    auto observer = std::make_shared<RecordingObserver>();
    std::weak_ptr<RecordingObserver> observerLifetime = observer;
    auto firstOwner = CreateTransaction(plan, observer);
    auto secondOwner = firstOwner;
    auto writer = CreateWriter(firstOwner, plan);
    observer.reset();
    firstOwner.reset();

    EXPECT_FALSE(observerLifetime.expired());
    EXPECT_TRUE(writer.BeginGate(plan[0].id).IsOk());
    secondOwner.reset();
    EXPECT_TRUE(observerLifetime.expired());

    auto expired = writer.UpdateGateDetail("must fail closed");
    ASSERT_TRUE(expired.IsErr());
    EXPECT_EQ(expired.GetError().Code(), ErrorCode::InvalidState);
}

TEST(StartupTransactionTest, NullObserverPreservesCompleteHeadlessStateMachine) {
    auto plan = Plan({"app.first"});
    auto transactionResult = StartupTransaction::Create(plan, nullptr);
    ASSERT_TRUE(transactionResult.IsOk()) << transactionResult.GetError().Message();
    auto transaction = std::move(transactionResult).Unwrap();
    auto writer = CreateWriter(transaction, plan);

    ASSERT_TRUE(writer.BeginGate(plan[0].id).IsOk());
    EXPECT_EQ(transaction->ActiveGateId(), plan[0].id);
    ASSERT_TRUE(writer.CompleteGate().IsOk());
    ASSERT_TRUE(transaction->MarkReady().IsOk());
    EXPECT_EQ(transaction->State(), StartupTransactionState::Ready);
    EXPECT_FALSE(transaction->TakeObserverFailure().has_value());
    auto completion = transaction->GetCompletionReport();
    ASSERT_TRUE(completion.IsOk()) << completion.GetError().Message();
    EXPECT_EQ(completion.Unwrap().finalProgress.transactionState, StartupTransactionState::Ready);
}

} // namespace
