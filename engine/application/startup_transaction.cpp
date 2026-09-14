#include "engine/application/startup_transaction.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/log/log.h"

#include <algorithm>
#include <limits>
#include <thread>
#include <utility>

namespace duct::app {

namespace detail {

struct StartupTransactionControl final {
    struct ActiveGate final {
        std::size_t planIndex;
        std::uint64_t writerToken;
        std::string detail;
        std::optional<StartupGateProgress> visibleLocalProgress;
    };

    struct SegmentClaim final {
        std::uint64_t token;
        std::size_t begin;
        std::size_t end;
    };

    std::vector<StartupGateSpec> plan;
    std::vector<bool> claimedGates;
    std::vector<SegmentClaim> segmentClaims;
    std::shared_ptr<StartupAbortSignal> abortSignal;
    std::shared_ptr<IStartupProgressObserver> observer;
    std::optional<Error> observerFailure;
    std::vector<StartupRecoveredDiagnostic> recoveredDiagnostics;
    std::optional<Error> terminalFailure;
    std::optional<StartupAbortReason> abortReason;
    std::string abortDetail;
    std::optional<StartupCompletionReport> completionReport;
    std::optional<ActiveGate> activeGate;
    StartupTransactionState state = StartupTransactionState::Planned;
    std::uint64_t sequence = 0;
    std::uint64_t nextWriterToken = 1;
    std::uint32_t completedGates = 0;
    std::thread::id ownerThread;
    bool notifyingObserver = false;
};

} // namespace detail

namespace {

constexpr std::size_t kMaximumStartupGateIdBytes = 96;
constexpr log::Category kLogCategory{"StartupTransaction"};

[[nodiscard]] auto IsAsciiLower(char value) noexcept -> bool {
    return value >= 'a' && value <= 'z';
}

[[nodiscard]] auto IsAsciiDigit(char value) noexcept -> bool {
    return value >= '0' && value <= '9';
}

[[nodiscard]] auto IsValidGateId(std::string_view text) noexcept -> bool {
    if (text.empty() || text.size() > kMaximumStartupGateIdBytes) {
        return false;
    }

    std::size_t segmentCount = 1;
    bool atSegmentStart = true;
    bool previousWasUnderscore = false;
    for (const char value : text) {
        const auto byte = static_cast<unsigned char>(value);
        if (byte > 0x7fU) {
            return false;
        }
        if (value == '.') {
            if (atSegmentStart || previousWasUnderscore) {
                return false;
            }
            ++segmentCount;
            atSegmentStart = true;
            previousWasUnderscore = false;
            continue;
        }
        if (atSegmentStart) {
            if (!IsAsciiLower(value)) {
                return false;
            }
            atSegmentStart = false;
            previousWasUnderscore = false;
            continue;
        }
        if (value == '_') {
            if (previousWasUnderscore) {
                return false;
            }
            previousWasUnderscore = true;
            continue;
        }
        if (!IsAsciiLower(value) && !IsAsciiDigit(value)) {
            return false;
        }
        previousWasUnderscore = false;
    }
    return segmentCount >= 2 && !atSegmentStart && !previousWasUnderscore;
}

[[nodiscard]] auto IsTerminal(StartupTransactionState state) noexcept -> bool {
    return state == StartupTransactionState::Ready || state == StartupTransactionState::Failed ||
           state == StartupTransactionState::Aborted;
}

[[nodiscard]] auto IsValidAbortReason(StartupAbortReason reason) noexcept -> bool {
    switch (reason) {
    case StartupAbortReason::UserQuit:
    case StartupAbortReason::OperatingSystemShutdown:
        return true;
    }
    return false;
}

[[nodiscard]] auto ValidateMutationContext(const detail::StartupTransactionControl& control)
    -> Result<void> {
    if (std::this_thread::get_id() != control.ownerThread) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Startup transaction mutation must run on its owner thread",
                                 ErrorSubsystem::Application);
    }
    if (control.notifyingObserver) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Startup transaction cannot be mutated from an observer callback",
                                 ErrorSubsystem::Application);
    }
    if (IsTerminal(control.state)) {
        return Result<void>::Err(ErrorCode::InvalidState, "Startup transaction is already terminal",
                                 ErrorSubsystem::Application);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto CheckAbortRequested(const detail::StartupTransactionControl& control)
    -> Result<void> {
    if (control.abortSignal != nullptr && control.abortSignal->RequestedReason().has_value()) {
        return Result<void>::Err(ErrorCode::OperationCancelled,
                                 "Startup cancellation was requested", ErrorSubsystem::Application);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ReserveSequence(const detail::StartupTransactionControl& control)
    -> Result<std::uint64_t> {
    if (control.sequence == std::numeric_limits<std::uint64_t>::max()) {
        return Result<std::uint64_t>::Err(ErrorCode::PoolExhausted,
                                          "Startup snapshot sequence is exhausted",
                                          ErrorSubsystem::Application);
    }
    return Result<std::uint64_t>::Ok(control.sequence + 1);
}

[[nodiscard]] auto BuildSnapshot(const detail::StartupTransactionControl& control)
    -> StartupProgressSnapshot {
    std::optional<StartupActiveGateSnapshot> activeGate;
    if (control.activeGate.has_value()) {
        const auto& active = *control.activeGate;
        activeGate.emplace(StartupActiveGateSnapshot{
            .id = control.plan[active.planIndex].id,
            .detail = active.detail,
            .localProgress = active.visibleLocalProgress,
        });
    }
    return StartupProgressSnapshot{
        .sequence = control.sequence,
        .transactionState = control.state,
        .completedGates = control.completedGates,
        .totalGates = static_cast<std::uint32_t>(control.plan.size()),
        .activeGate = std::move(activeGate),
    };
}

void RecordObserverFailure(detail::StartupTransactionControl& control, Error error) {
    if (!control.observerFailure.has_value()) {
        control.observerFailure.emplace(std::move(error));
    }
}

void EmitProgress(detail::StartupTransactionControl& control, std::uint64_t sequence) {
    control.sequence = sequence;
    if (control.observer == nullptr) {
        return;
    }

    const StartupProgressSnapshot snapshot = BuildSnapshot(control);
    control.notifyingObserver = true;
    auto result = control.observer->OnStartupProgress(snapshot);
    control.notifyingObserver = false;
    if (result.IsErr()) {
        RecordObserverFailure(control, std::move(result).TakeError());
        control.observer.reset();
    }
}

void EmitTerminal(detail::StartupTransactionControl& control, std::uint64_t sequence) {
    control.sequence = sequence;
    std::optional<StartupAbortReport> abort;
    if (control.abortReason.has_value()) {
        abort.emplace(StartupAbortReport{
            .reason = *control.abortReason,
            .detail = control.abortDetail,
        });
    }
    control.completionReport.emplace(StartupCompletionReport{
        .finalProgress = BuildSnapshot(control),
        .recoveredDiagnostics = control.recoveredDiagnostics,
        .terminalFailure = control.terminalFailure,
        .abort = std::move(abort),
    });
    for (const auto& recovered : control.completionReport->recoveredDiagnostics) {
        const std::string formatted = FormatError(recovered.diagnostic);
        DUCT_LOG_WARN(kLogCategory, "Startup terminal report retained recovered gate '%s': %s",
                      std::string(recovered.gateId.Value()).c_str(), formatted.c_str());
    }
    if (control.observer == nullptr) {
        return;
    }

    auto observer = std::move(control.observer);
    control.notifyingObserver = true;
    auto result = observer->OnStartupTerminal(*control.completionReport);
    control.notifyingObserver = false;
    if (result.IsErr()) {
        RecordObserverFailure(control, std::move(result).TakeError());
    }
}

// Exact comparison without cross multiplication, so uint64_t owner-local totals cannot overflow.
[[nodiscard]] auto CompareFractions(StartupGateProgress left, StartupGateProgress right) noexcept
    -> int {
    int direction = 1;
    while (true) {
        const std::uint64_t leftQuotient = left.completed / left.total;
        const std::uint64_t rightQuotient = right.completed / right.total;
        if (leftQuotient != rightQuotient) {
            return (leftQuotient < rightQuotient ? -1 : 1) * direction;
        }

        const std::uint64_t leftRemainder = left.completed % left.total;
        const std::uint64_t rightRemainder = right.completed % right.total;
        if (leftRemainder == 0 || rightRemainder == 0) {
            if (leftRemainder == rightRemainder) {
                return 0;
            }
            return (leftRemainder == 0 ? -1 : 1) * direction;
        }

        left = StartupGateProgress{.completed = left.total, .total = leftRemainder};
        right = StartupGateProgress{.completed = right.total, .total = rightRemainder};
        direction = -direction;
    }
}

[[nodiscard]] auto FindClaim(const detail::StartupTransactionControl& control, std::uint64_t token)
    -> const detail::StartupTransactionControl::SegmentClaim* {
    const auto claim =
        std::find_if(control.segmentClaims.begin(), control.segmentClaims.end(),
                     [token](const detail::StartupTransactionControl::SegmentClaim& candidate) {
                         return candidate.token == token;
                     });
    return claim == control.segmentClaims.end() ? nullptr : &*claim;
}

} // namespace

auto StartupGateId::Parse(std::string_view text) -> Result<StartupGateId> {
    if (!IsValidGateId(text)) {
        return Result<StartupGateId>::Err(
            ErrorCode::InvalidData,
            "Startup gate ID must be an ASCII lower-snake dotted identity of 2 or more segments "
            "and at most 96 bytes",
            ErrorSubsystem::Application);
    }
    return Result<StartupGateId>::Ok(StartupGateId(std::string(text)));
}

void StartupAbortSignal::RequestUserQuit() noexcept {
    Request(StartupAbortReason::UserQuit);
}

void StartupAbortSignal::RequestOperatingSystemShutdown() noexcept {
    Request(StartupAbortReason::OperatingSystemShutdown);
}

auto StartupAbortSignal::RequestedReason() const noexcept -> std::optional<StartupAbortReason> {
    const std::uint8_t encoded = requestedReason_.load(std::memory_order_acquire);
    if (encoded == 0) {
        return std::nullopt;
    }
    return static_cast<StartupAbortReason>(encoded - 1);
}

void StartupAbortSignal::Request(StartupAbortReason reason) noexcept {
    const auto encoded =
        static_cast<std::uint8_t>(static_cast<std::uint8_t>(reason) + std::uint8_t{1});
    std::uint8_t expected = 0;
    (void)requestedReason_.compare_exchange_strong(expected, encoded, std::memory_order_release,
                                                   std::memory_order_relaxed);
}

StartupGateWriter::StartupGateWriter(std::weak_ptr<detail::StartupTransactionControl> control,
                                     std::uint64_t token, std::size_t segmentBegin,
                                     std::size_t segmentEnd) noexcept
    : control_(std::move(control)), token_(token), segmentBegin_(segmentBegin),
      segmentEnd_(segmentEnd), nextGateIndex_(segmentBegin) {}

auto StartupGateWriter::LockControl() const
    -> Result<std::shared_ptr<detail::StartupTransactionControl>> {
    auto control = control_.lock();
    if (control == nullptr) {
        return Result<std::shared_ptr<detail::StartupTransactionControl>>::Err(
            ErrorCode::InvalidState, "Startup gate writer is moved-from or its transaction expired",
            ErrorSubsystem::Application);
    }
    auto mutationContext = ValidateMutationContext(*control);
    if (mutationContext.IsErr()) {
        return Result<std::shared_ptr<detail::StartupTransactionControl>>::Err(
            std::move(mutationContext).TakeError());
    }
    auto abortRequested = CheckAbortRequested(*control);
    if (abortRequested.IsErr()) {
        return Result<std::shared_ptr<detail::StartupTransactionControl>>::Err(
            std::move(abortRequested).TakeError());
    }
    const auto* claim = FindClaim(*control, token_);
    if (claim == nullptr || claim->begin != segmentBegin_ || claim->end != segmentEnd_) {
        return Result<std::shared_ptr<detail::StartupTransactionControl>>::Err(
            ErrorCode::InvalidState, "Startup gate writer capability token is invalid",
            ErrorSubsystem::Application);
    }
    return Result<std::shared_ptr<detail::StartupTransactionControl>>::Ok(std::move(control));
}

auto StartupGateWriter::BeginGate(const StartupGateId& id, std::string_view detail)
    -> Result<void> {
    DUCT_TRY_ASSIGN(auto control, LockControl());
    if (nextGateIndex_ >= segmentEnd_) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Startup gate writer segment is exhausted",
                                 ErrorSubsystem::Application);
    }
    if (control->activeGate.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState, "A startup gate is already active",
                                 ErrorSubsystem::Application);
    }
    if (control->completedGates != nextGateIndex_) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Startup gate writer segment is not next in the frozen plan",
                                 ErrorSubsystem::Application);
    }
    if (control->plan[nextGateIndex_].id != id) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "Startup gate begin is out of frozen plan order or outside the writer segment",
            ErrorSubsystem::Application);
    }
    auto sequence = ReserveSequence(*control);
    if (sequence.IsErr()) {
        return Result<void>::Err(std::move(sequence).TakeError());
    }

    if (control->state == StartupTransactionState::Planned) {
        control->state = StartupTransactionState::Running;
    }
    control->activeGate.emplace(detail::StartupTransactionControl::ActiveGate{
        .planIndex = nextGateIndex_,
        .writerToken = token_,
        .detail = std::string(detail),
        .visibleLocalProgress = std::nullopt,
    });
    EmitProgress(*control, sequence.Unwrap());
    return CheckAbortRequested(*control);
}

auto StartupGateWriter::UpdateGateDetail(std::string_view detail) -> Result<void> {
    DUCT_TRY_ASSIGN(auto control, LockControl());
    if (!control->activeGate.has_value() || control->activeGate->writerToken != token_ ||
        control->activeGate->planIndex != nextGateIndex_) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Startup gate writer does not own the active gate",
                                 ErrorSubsystem::Application);
    }
    auto sequence = ReserveSequence(*control);
    if (sequence.IsErr()) {
        return Result<void>::Err(std::move(sequence).TakeError());
    }

    control->activeGate->detail = std::string(detail);
    EmitProgress(*control, sequence.Unwrap());
    return CheckAbortRequested(*control);
}

auto StartupGateWriter::UpdateGate(StartupGateProgress progress, std::string_view detail)
    -> Result<void> {
    DUCT_TRY_ASSIGN(auto control, LockControl());
    if (!control->activeGate.has_value() || control->activeGate->writerToken != token_ ||
        control->activeGate->planIndex != nextGateIndex_) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Startup gate writer does not own the active gate",
                                 ErrorSubsystem::Application);
    }
    if (progress.total == 0 || progress.completed > progress.total) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Startup gate progress must satisfy 0 <= completed <= total and total > 0",
            ErrorSubsystem::Application);
    }
    auto sequence = ReserveSequence(*control);
    if (sequence.IsErr()) {
        return Result<void>::Err(std::move(sequence).TakeError());
    }

    auto& visibleProgress = control->activeGate->visibleLocalProgress;
    if (!visibleProgress.has_value() || CompareFractions(progress, *visibleProgress) > 0) {
        visibleProgress = progress;
    }
    control->activeGate->detail = std::string(detail);
    EmitProgress(*control, sequence.Unwrap());
    return CheckAbortRequested(*control);
}

auto StartupGateWriter::FinishActiveGate(const Error* recoveredDiagnostic) -> Result<void> {
    DUCT_TRY_ASSIGN(auto control, LockControl());
    if (!control->activeGate.has_value() || control->activeGate->writerToken != token_ ||
        control->activeGate->planIndex != nextGateIndex_) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Startup gate writer does not own an active gate to finish",
                                 ErrorSubsystem::Application);
    }
    auto sequence = ReserveSequence(*control);
    if (sequence.IsErr()) {
        return Result<void>::Err(std::move(sequence).TakeError());
    }

    if (recoveredDiagnostic != nullptr) {
        control->recoveredDiagnostics.push_back(StartupRecoveredDiagnostic{
            .gateId = control->plan[control->activeGate->planIndex].id,
            .diagnostic = *recoveredDiagnostic,
        });
    }
    control->activeGate.reset();
    ++control->completedGates;
    ++nextGateIndex_;
    EmitProgress(*control, sequence.Unwrap());
    return CheckAbortRequested(*control);
}

auto StartupGateWriter::CompleteGate() -> Result<void> {
    return FinishActiveGate(nullptr);
}

auto StartupGateWriter::RecoverGate(const Error& diagnostic) -> Result<void> {
    return FinishActiveGate(&diagnostic);
}

auto StartupTransaction::Create(std::vector<StartupGateSpec> plan,
                                std::shared_ptr<IStartupProgressObserver> observer,
                                std::shared_ptr<StartupAbortSignal> abortSignal)
    -> Result<std::shared_ptr<StartupTransaction>> {
    if (plan.empty()) {
        return Result<std::shared_ptr<StartupTransaction>>::Err(
            ErrorCode::InvalidData, "Startup transaction plan cannot be empty",
            ErrorSubsystem::Application);
    }
    if (plan.size() > std::numeric_limits<std::uint32_t>::max()) {
        return Result<std::shared_ptr<StartupTransaction>>::Err(
            ErrorCode::InvalidData, "Startup transaction plan exceeds snapshot gate capacity",
            ErrorSubsystem::Application);
    }
    for (std::size_t index = 0; index < plan.size(); ++index) {
        if (!IsValidGateId(plan[index].id.Value())) {
            return Result<std::shared_ptr<StartupTransaction>>::Err(
                ErrorCode::InvalidData, "Startup transaction plan contains an invalid gate ID",
                ErrorSubsystem::Application);
        }
        for (std::size_t previous = 0; previous < index; ++previous) {
            if (plan[previous].id == plan[index].id) {
                return Result<std::shared_ptr<StartupTransaction>>::Err(
                    ErrorCode::InvalidData, "Startup transaction plan contains a duplicate gate ID",
                    ErrorSubsystem::Application);
            }
        }
    }

    auto control = std::make_shared<detail::StartupTransactionControl>();
    if (abortSignal == nullptr) {
        abortSignal = std::make_shared<StartupAbortSignal>();
    }
    control->plan = std::move(plan);
    control->claimedGates.resize(control->plan.size(), false);
    control->abortSignal = std::move(abortSignal);
    control->observer = std::move(observer);
    control->ownerThread = std::this_thread::get_id();
    EmitProgress(*control, 1);
    return Result<std::shared_ptr<StartupTransaction>>::Ok(
        std::shared_ptr<StartupTransaction>(new StartupTransaction(std::move(control))));
}

void StartupTransaction::RequestUserQuit() noexcept {
    control_->abortSignal->RequestUserQuit();
}

void StartupTransaction::RequestOperatingSystemShutdown() noexcept {
    control_->abortSignal->RequestOperatingSystemShutdown();
}

auto StartupTransaction::PendingAbortReason() const noexcept -> std::optional<StartupAbortReason> {
    return control_->abortSignal->RequestedReason();
}

auto StartupTransaction::CreateGateWriter(std::span<const StartupGateSpec> orderedOwnerSegment)
    -> Result<StartupGateWriter> {
    DUCT_TRY(ValidateMutationContext(*control_));
    DUCT_TRY(CheckAbortRequested(*control_));
    if (orderedOwnerSegment.empty()) {
        return Result<StartupGateWriter>::Err(ErrorCode::InvalidData,
                                              "Startup gate writer segment cannot be empty",
                                              ErrorSubsystem::Application);
    }

    const auto first = std::find_if(control_->plan.begin(), control_->plan.end(),
                                    [&](const StartupGateSpec& candidate) {
                                        return candidate.id == orderedOwnerSegment[0].id;
                                    });
    if (first == control_->plan.end()) {
        return Result<StartupGateWriter>::Err(
            ErrorCode::InvalidData, "Startup gate writer segment is not in the frozen plan",
            ErrorSubsystem::Application);
    }
    const std::size_t begin = static_cast<std::size_t>(first - control_->plan.begin());
    const std::size_t end = begin + orderedOwnerSegment.size();
    if (end > control_->plan.size()) {
        return Result<StartupGateWriter>::Err(
            ErrorCode::InvalidData, "Startup gate writer segment extends past the frozen plan",
            ErrorSubsystem::Application);
    }
    for (std::size_t offset = 0; offset < orderedOwnerSegment.size(); ++offset) {
        if (control_->plan[begin + offset].id != orderedOwnerSegment[offset].id) {
            return Result<StartupGateWriter>::Err(
                ErrorCode::InvalidData,
                "Startup gate writer segment must match a contiguous frozen plan range",
                ErrorSubsystem::Application);
        }
        if (control_->claimedGates[begin + offset]) {
            return Result<StartupGateWriter>::Err(
                ErrorCode::AlreadyExists,
                "Startup gate writer segment overlaps an already-issued capability",
                ErrorSubsystem::Application);
        }
    }
    if (control_->nextWriterToken == 0 ||
        control_->nextWriterToken == std::numeric_limits<std::uint64_t>::max()) {
        return Result<StartupGateWriter>::Err(ErrorCode::PoolExhausted,
                                              "Startup gate writer token space is exhausted",
                                              ErrorSubsystem::Application);
    }

    const std::uint64_t token = control_->nextWriterToken++;
    for (std::size_t index = begin; index < end; ++index) {
        control_->claimedGates[index] = true;
    }
    control_->segmentClaims.push_back(detail::StartupTransactionControl::SegmentClaim{
        .token = token, .begin = begin, .end = end});
    return Result<StartupGateWriter>::Ok(StartupGateWriter(control_, token, begin, end));
}

auto StartupTransaction::ValidateGateSegmentCompleted(
    std::span<const StartupGateSpec> orderedOwnerSegment) const -> Result<void> {
    auto mutationContext = ValidateMutationContext(*control_);
    if (mutationContext.IsErr()) {
        return mutationContext;
    }
    auto abortRequested = CheckAbortRequested(*control_);
    if (abortRequested.IsErr()) {
        return abortRequested;
    }
    if (orderedOwnerSegment.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Completed startup gate segment cannot be empty",
                                 ErrorSubsystem::Application);
    }

    const auto first = std::find_if(control_->plan.begin(), control_->plan.end(),
                                    [&](const StartupGateSpec& candidate) {
                                        return candidate.id == orderedOwnerSegment[0].id;
                                    });
    if (first == control_->plan.end()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Completed startup gate segment is not in the frozen plan",
                                 ErrorSubsystem::Application);
    }
    const std::size_t begin = static_cast<std::size_t>(first - control_->plan.begin());
    const std::size_t end = begin + orderedOwnerSegment.size();
    if (end > control_->plan.size()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Completed startup gate segment extends past the frozen plan",
                                 ErrorSubsystem::Application);
    }
    for (std::size_t offset = 0; offset < orderedOwnerSegment.size(); ++offset) {
        if (control_->plan[begin + offset].id != orderedOwnerSegment[offset].id) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Completed startup gate segment must match a contiguous frozen plan range",
                ErrorSubsystem::Application);
        }
    }

    const bool exactClaimExists =
        std::any_of(control_->segmentClaims.begin(), control_->segmentClaims.end(),
                    [begin, end](const detail::StartupTransactionControl::SegmentClaim& claim) {
                        return claim.begin == begin && claim.end == end;
                    });
    if (!exactClaimExists) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "Completed startup gate segment was not issued as one owner capability",
            ErrorSubsystem::Application);
    }
    if (control_->completedGates < end) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Startup gate owner returned before exhausting its segment",
                                 ErrorSubsystem::Application);
    }
    return Result<void>::Ok();
}

auto StartupTransaction::Fail(const Error& cause) -> Result<void> {
    auto mutationContext = ValidateMutationContext(*control_);
    if (mutationContext.IsErr()) {
        return mutationContext;
    }
    if (control_->state != StartupTransactionState::Running || !control_->activeGate.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Startup transaction Fail requires an active running gate",
                                 ErrorSubsystem::Application);
    }
    auto sequence = ReserveSequence(*control_);
    if (sequence.IsErr()) {
        return Result<void>::Err(std::move(sequence).TakeError());
    }

    control_->terminalFailure = cause;
    control_->state = StartupTransactionState::Failed;
    EmitTerminal(*control_, sequence.Unwrap());
    return Result<void>::Ok();
}

auto StartupTransaction::Abort(StartupAbortReason reason, std::string_view detail) -> Result<void> {
    auto mutationContext = ValidateMutationContext(*control_);
    if (mutationContext.IsErr()) {
        return mutationContext;
    }
    if (!IsValidAbortReason(reason)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Startup transaction received an unknown abort reason",
                                 ErrorSubsystem::Application);
    }
    auto sequence = ReserveSequence(*control_);
    if (sequence.IsErr()) {
        return Result<void>::Err(std::move(sequence).TakeError());
    }

    control_->abortReason = reason;
    control_->abortDetail = std::string(detail);
    if (control_->activeGate.has_value() && !detail.empty()) {
        control_->activeGate->detail = std::string(detail);
    }
    control_->state = StartupTransactionState::Aborted;
    EmitTerminal(*control_, sequence.Unwrap());
    return Result<void>::Ok();
}

auto StartupTransaction::MarkReady() -> Result<void> {
    auto mutationContext = ValidateMutationContext(*control_);
    if (mutationContext.IsErr()) {
        return mutationContext;
    }
    auto abortRequested = CheckAbortRequested(*control_);
    if (abortRequested.IsErr()) {
        return abortRequested;
    }
    if (control_->state != StartupTransactionState::Running || control_->activeGate.has_value() ||
        control_->completedGates != control_->plan.size()) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "Startup transaction Ready requires every frozen-plan gate to be completed",
            ErrorSubsystem::Application);
    }
    auto sequence = ReserveSequence(*control_);
    if (sequence.IsErr()) {
        return Result<void>::Err(std::move(sequence).TakeError());
    }

    control_->state = StartupTransactionState::Ready;
    EmitTerminal(*control_, sequence.Unwrap());
    return Result<void>::Ok();
}

auto StartupTransaction::State() const noexcept -> StartupTransactionState {
    return control_->state;
}

auto StartupTransaction::ActiveGateId() const -> std::optional<StartupGateId> {
    if (!control_->activeGate.has_value()) {
        return std::nullopt;
    }
    return control_->plan[control_->activeGate->planIndex].id;
}

auto StartupTransaction::GetCompletionReport() const -> Result<StartupCompletionReport> {
    if (!control_->completionReport.has_value()) {
        return Result<StartupCompletionReport>::Err(
            ErrorCode::InvalidState,
            "Startup completion report is unavailable before terminal state",
            ErrorSubsystem::Application);
    }
    return Result<StartupCompletionReport>::Ok(*control_->completionReport);
}

auto StartupTransaction::TakeObserverFailure() -> std::optional<Error> {
    if (!control_->observerFailure.has_value()) {
        return std::nullopt;
    }
    auto failure = std::move(control_->observerFailure);
    control_->observerFailure.reset();
    return failure;
}

} // namespace duct::app
