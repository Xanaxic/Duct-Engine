#pragma once

#include "engine/core/error/result.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace duct::app {

class StartupGateId final {
  public:
    // Stable in-process identity: ASCII lower-snake dotted namespace, 2+ segments, <= 96 bytes.
    [[nodiscard]] static auto Parse(std::string_view text) -> Result<StartupGateId>;

    [[nodiscard]] auto Value() const noexcept -> std::string_view { return value_; }
    auto operator==(const StartupGateId&) const noexcept -> bool = default;

  private:
    explicit StartupGateId(std::string value) : value_(std::move(value)) {}

    std::string value_;
};

struct StartupGateSpec {
    // Product labels are deliberately owned by the product composition, not Application.
    StartupGateId id;
};

enum class StartupTransactionState : std::uint8_t {
    Planned,
    Running,
    Ready,
    Failed,
    Aborted,
};

enum class StartupAbortReason : std::uint8_t {
    UserQuit,
    OperatingSystemShutdown,
};

class StartupAbortSignal final {
  public:
    void RequestUserQuit() noexcept;
    void RequestOperatingSystemShutdown() noexcept;

    [[nodiscard]] auto RequestedReason() const noexcept -> std::optional<StartupAbortReason>;

  private:
    void Request(StartupAbortReason reason) noexcept;

    // Zero means no request. Non-zero values encode StartupAbortReason plus one.
    std::atomic<std::uint8_t> requestedReason_{0};
};

struct StartupGateProgress {
    // Exact owner-local rational progress. total == 0 and completed > total are invalid.
    std::uint64_t completed;
    std::uint64_t total;
};

struct StartupActiveGateSnapshot {
    StartupGateId id;
    std::string detail;
    std::optional<StartupGateProgress> localProgress;
};

struct StartupProgressSnapshot {
    // Session-local sequence. StartupTransaction::Create emits Planned with sequence 1.
    std::uint64_t sequence;
    StartupTransactionState transactionState;
    std::uint32_t completedGates;
    std::uint32_t totalGates;
    std::optional<StartupActiveGateSnapshot> activeGate;
};

struct StartupRecoveredDiagnostic {
    StartupGateId gateId;
    Error diagnostic;
};

struct StartupAbortReport {
    StartupAbortReason reason;
    std::string detail;
};

struct StartupCompletionReport {
    StartupProgressSnapshot finalProgress;
    std::vector<StartupRecoveredDiagnostic> recoveredDiagnostics;
    std::optional<Error> terminalFailure;
    std::optional<StartupAbortReport> abort;
};

class IStartupProgressObserver {
  public:
    virtual ~IStartupProgressObserver() = default;

    virtual auto OnStartupProgress(const StartupProgressSnapshot& snapshot) -> Result<void> = 0;
    virtual auto OnStartupTerminal(const StartupCompletionReport& report) -> Result<void> = 0;
};

namespace detail {
struct StartupTransactionControl;
}

class StartupTransaction;

class StartupGateWriter final {
  public:
    // Move-only, non-owning capability for one claimed contiguous segment of the frozen plan.
    // It cannot terminalize the transaction and becomes invalid at terminal/destruction.
    StartupGateWriter(StartupGateWriter&&) noexcept = default;
    auto operator=(StartupGateWriter&&) noexcept -> StartupGateWriter& = default;

    StartupGateWriter(const StartupGateWriter&) = delete;
    auto operator=(const StartupGateWriter&) -> StartupGateWriter& = delete;

    [[nodiscard]] auto BeginGate(const StartupGateId& id, std::string_view detail = {})
        -> Result<void>;
    [[nodiscard]] auto UpdateGateDetail(std::string_view detail) -> Result<void>;
    [[nodiscard]] auto UpdateGate(StartupGateProgress progress, std::string_view detail = {})
        -> Result<void>;
    [[nodiscard]] auto CompleteGate() -> Result<void>;
    [[nodiscard]] auto RecoverGate(const Error& diagnostic) -> Result<void>;

  private:
    friend class StartupTransaction;

    StartupGateWriter() = default;
    StartupGateWriter(std::weak_ptr<detail::StartupTransactionControl> control, std::uint64_t token,
                      std::size_t segmentBegin, std::size_t segmentEnd) noexcept;

    [[nodiscard]] auto LockControl() const
        -> Result<std::shared_ptr<detail::StartupTransactionControl>>;
    [[nodiscard]] auto FinishActiveGate(const Error* recoveredDiagnostic) -> Result<void>;

    std::weak_ptr<detail::StartupTransactionControl> control_;
    std::uint64_t token_ = 0;
    std::size_t segmentBegin_ = 0;
    std::size_t segmentEnd_ = 0;
    std::size_t nextGateIndex_ = 0;
};

class StartupTransaction final {
  public:
    // Shared ownership may cross synchronous creation into first-present readiness. Transaction
    // mutation, writer mutation, and observer callbacks remain owner-thread-only contracts.
    [[nodiscard]] static auto Create(std::vector<StartupGateSpec> plan,
                                     std::shared_ptr<IStartupProgressObserver> observer,
                                     std::shared_ptr<StartupAbortSignal> abortSignal = nullptr)
        -> Result<std::shared_ptr<StartupTransaction>>;

    void RequestUserQuit() noexcept;
    void RequestOperatingSystemShutdown() noexcept;
    [[nodiscard]] auto PendingAbortReason() const noexcept -> std::optional<StartupAbortReason>;

    [[nodiscard]] auto CreateGateWriter(std::span<const StartupGateSpec> orderedOwnerSegment)
        -> Result<StartupGateWriter>;
    // Product composition uses this after a synchronous lower-owner factory returns. The segment
    // must have been issued as one exact capability and every gate in it must already be finished.
    [[nodiscard]] auto
    ValidateGateSegmentCompleted(std::span<const StartupGateSpec> orderedOwnerSegment) const
        -> Result<void>;
    [[nodiscard]] auto Fail(const Error& cause) -> Result<void>;
    [[nodiscard]] auto Abort(StartupAbortReason reason, std::string_view detail = {})
        -> Result<void>;
    [[nodiscard]] auto MarkReady() -> Result<void>;

    [[nodiscard]] auto State() const noexcept -> StartupTransactionState;
    [[nodiscard]] auto ActiveGateId() const -> std::optional<StartupGateId>;
    // Returns one immutable owned report after Ready, Failed, or Aborted terminalization.
    [[nodiscard]] auto GetCompletionReport() const -> Result<StartupCompletionReport>;
    // Observer failures never fail real startup work. The first failure is detached and taken once.
    [[nodiscard]] auto TakeObserverFailure() -> std::optional<Error>;

    StartupTransaction(const StartupTransaction&) = delete;
    auto operator=(const StartupTransaction&) -> StartupTransaction& = delete;
    StartupTransaction(StartupTransaction&&) = delete;
    auto operator=(StartupTransaction&&) -> StartupTransaction& = delete;

  private:
    explicit StartupTransaction(std::shared_ptr<detail::StartupTransactionControl> control)
        : control_(std::move(control)) {}

    std::shared_ptr<detail::StartupTransactionControl> control_;
};

} // namespace duct::app
