#include "engine/platform/startup_presentation/win32/startup_window_win32_internal.h"

#include "engine/core/error/error_code.h"

#if defined(DUCT_PLATFORM_WINDOWS)

#include <atomic>
#include <chrono>
#include <cstdint>
#include <limits>
#include <memory>
#include <mutex>
#include <new>
#include <optional>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <variant>

namespace duct::startup_presentation {
namespace {

using detail::win32::HasPerMonitorV2Awareness;
using detail::win32::kInjectAsyncFailureTestMessage;
using detail::win32::kInjectEndDrawRecreateTestMessage;
using detail::win32::kRequestCompletedMoveTestMessage;
using detail::win32::kRequestDpiChangeTestMessage;
using detail::win32::kRequestHitTestTestMessage;
using detail::win32::kRequestUserCloseTestMessage;
using detail::win32::kResponsivenessProbeMessage;
using detail::win32::kSnapshotAvailableMessage;
using detail::win32::MakeStateError;
using detail::win32::MakeThreadExceptionError;
using detail::win32::MakeWin32Error;
using detail::win32::NativeStartupWindowState;
using detail::win32::NativeThreadMain;

[[nodiscard]] auto TakeTerminalForUpdate(NativeStartupWindowState& state)
    -> std::optional<Result<StartupWindowUpdateOutcome>> {
    auto terminal = state.terminal.Take();
    if (!terminal.has_value()) {
        if (state.terminal.IsTerminal()) {
            return Result<StartupWindowUpdateOutcome>::Err(
                ErrorCode::InvalidState, "Startup presentation is already terminal",
                ErrorSubsystem::Platform);
        }
        return std::nullopt;
    }

    if (terminal->kind == detail::StartupWindowTerminalKind::ClosedByUser) {
        return Result<StartupWindowUpdateOutcome>::Ok(StartupWindowUpdateOutcome::ClosedByUser);
    }
    if (!terminal->failure.has_value()) {
        return Result<StartupWindowUpdateOutcome>::Err(
            ErrorCode::InvalidState, "Startup presentation failure lost its diagnostic",
            ErrorSubsystem::Platform);
    }
    return Result<StartupWindowUpdateOutcome>::Err(std::move(*terminal->failure));
}

} // namespace

struct StartupWindow::State final : NativeStartupWindowState {
    using NativeStartupWindowState::NativeStartupWindowState;
};

StartupWindow::StartupWindow(std::unique_ptr<State> state) noexcept : state_(std::move(state)) {}

StartupWindow::StartupWindow(StartupWindow&&) noexcept = default;

auto StartupWindow::operator=(StartupWindow&&) noexcept -> StartupWindow& = default;

StartupWindow::~StartupWindow() = default;

auto StartupWindow::QueryCapability() -> StartupWindowCapability {
    if (!HasPerMonitorV2Awareness()) {
        return StartupWindowUnavailable{
            .diagnostic = MakeStateError("Startup presentation requires an executable "
                                         "Per-Monitor V2 process manifest")};
    }
    return StartupWindowAvailable{};
}

auto StartupWindow::Create(StartupSplashSpec spec, StartupSplashSnapshot snapshot)
    -> Result<StartupWindow> {
    return detail::StartupWindowFactory::Create(std::move(spec), std::move(snapshot));
}

auto StartupWindow::Update(StartupSplashSnapshot snapshot) -> Result<StartupWindowUpdateOutcome> {
    if (state_ == nullptr) {
        return Result<StartupWindowUpdateOutcome>::Err(
            ErrorCode::InvalidState, "StartupWindow is moved-from", ErrorSubsystem::Platform);
    }
    auto owner = state_->ValidateOwnerThread("StartupWindow::Update");
    if (owner.IsErr()) {
        return Result<StartupWindowUpdateOutcome>::Err(std::move(owner).TakeError());
    }
    if (state_->closeRequested.load(std::memory_order_acquire) || state_->joined) {
        return Result<StartupWindowUpdateOutcome>::Err(
            ErrorCode::InvalidState, "Startup presentation is closed", ErrorSubsystem::Platform);
    }
    if (auto terminal = TakeTerminalForUpdate(*state_); terminal.has_value()) {
        return std::move(*terminal);
    }

    auto publish = state_->snapshots.Publish(std::move(snapshot));
    if (publish.IsErr()) {
        return Result<StartupWindowUpdateOutcome>::Err(std::move(publish).TakeError());
    }
    auto post = state_->PostThreadCommand(kSnapshotAvailableMessage,
                                          "PostThreadMessageW(startup snapshot)");
    if (post.IsErr()) {
        if (auto terminal = TakeTerminalForUpdate(*state_); terminal.has_value()) {
            return std::move(*terminal);
        }
        state_->RequestCloseNoThrow();
        return Result<StartupWindowUpdateOutcome>::Err(std::move(post).TakeError());
    }
    return Result<StartupWindowUpdateOutcome>::Ok(StartupWindowUpdateOutcome::Applied);
}

auto StartupWindow::Close() -> Result<void> {
    if (state_ == nullptr) {
        return Result<void>::Ok();
    }
    auto owner = state_->ValidateOwnerThread("StartupWindow::Close");
    if (owner.IsErr()) {
        return owner;
    }
    if (state_->joined) {
        return Result<void>::Ok();
    }

    state_->closeRequested.store(true, std::memory_order_release);
    std::optional<Error> closeError;
    if (state_->closeEvent == nullptr || !SetEvent(state_->closeEvent)) {
        closeError = state_->closeEvent == nullptr
                         ? MakeStateError("Startup presentation close event is unavailable")
                         : MakeWin32Error("SetEvent(startup close)", GetLastError());
    }

    try {
        if (state_->thread.joinable()) {
            state_->thread.join();
        }
        state_->joined = true;
    } catch (const std::system_error& exception) {
        Error joinError = MakeThreadExceptionError("Startup native thread join failed", &exception);
        if (closeError.has_value()) {
            joinError = std::move(joinError).WithRelated(std::move(*closeError));
        }
        return Result<void>::Err(std::move(joinError));
    }

    auto terminal = state_->terminal.Take();
    if (terminal.has_value() && terminal->kind == detail::StartupWindowTerminalKind::Failed) {
        if (!terminal->failure.has_value()) {
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Startup presentation failure lost its diagnostic",
                                     ErrorSubsystem::Platform);
        }
        Error error = std::move(*terminal->failure);
        if (closeError.has_value()) {
            error = std::move(error).WithRelated(std::move(*closeError));
        }
        return Result<void>::Err(std::move(error));
    }
    if (closeError.has_value()) {
        return Result<void>::Err(std::move(*closeError));
    }
    return Result<void>::Ok();
}

namespace detail {

auto StartupWindowFactory::Create(
    StartupSplashSpec spec, StartupSplashSnapshot snapshot,
    std::optional<InjectedStartupWindowInitializationFailure> injectedFailure,
    std::optional<std::uint32_t> initialDpiOverride, bool suppressRevealForTest)
    -> Result<StartupWindow> {
    auto specValidation = ValidateStartupSplashSpec(spec);
    if (specValidation.IsErr()) {
        return Result<StartupWindow>::Err(std::move(specValidation).TakeError());
    }

    StartupWindowCapability capability = StartupWindow::QueryCapability();
    if (auto* unavailable = std::get_if<StartupWindowUnavailable>(&capability)) {
        return Result<StartupWindow>::Err(std::move(unavailable->diagnostic));
    }

    std::unique_ptr<StartupWindow::State> state;
    try {
        state = std::make_unique<StartupWindow::State>(std::move(spec), std::this_thread::get_id());
    } catch (const std::bad_alloc&) {
        return Result<StartupWindow>::Err(ErrorCode::OutOfMemory,
                                          "Unable to allocate StartupWindow state",
                                          ErrorSubsystem::Platform);
    }

    auto initialPublish = state->snapshots.Publish(std::move(snapshot));
    if (initialPublish.IsErr()) {
        return Result<StartupWindow>::Err(std::move(initialPublish).TakeError());
    }
    state->initializationFailure = std::move(injectedFailure);
    state->initialDpiOverride = initialDpiOverride;
    state->suppressRevealForTest = suppressRevealForTest;
    state->closeEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (state->closeEvent == nullptr) {
        return Result<StartupWindow>::Err(
            MakeWin32Error("CreateEventW(startup close)", GetLastError()));
    }

    try {
        NativeStartupWindowState* statePointer = state.get();
        state->thread = std::thread([statePointer] { NativeThreadMain(*statePointer); });
    } catch (const std::bad_alloc&) {
        return Result<StartupWindow>::Err(ErrorCode::OutOfMemory,
                                          "Unable to allocate the startup native thread",
                                          ErrorSubsystem::Platform);
    } catch (const std::system_error& exception) {
        return Result<StartupWindow>::Err(
            ErrorCode::PlatformFailure,
            std::string("Unable to create the startup native thread: ") + exception.what(),
            ErrorSubsystem::Platform);
    }

    auto handshake = state->WaitForHandshake();
    if (handshake.IsErr()) {
        state->RequestCloseNoThrow();
        if (state->thread.joinable()) {
            state->thread.join();
        }
        state->joined = true;
        return Result<StartupWindow>::Err(std::move(handshake).TakeError());
    }
    return Result<StartupWindow>::Ok(StartupWindow{std::move(state)});
}

auto StartupWindowTestAccess::CreateHidden(StartupSplashSpec spec, StartupSplashSnapshot snapshot)
    -> Result<StartupWindow> {
    return StartupWindowFactory::Create(std::move(spec), std::move(snapshot), std::nullopt,
                                        std::nullopt, true);
}

auto StartupWindowTestAccess::CreateWithInitializationFailure(StartupSplashSpec spec,
                                                              StartupSplashSnapshot snapshot,
                                                              Error error)
    -> Result<StartupWindow> {
    return StartupWindowFactory::Create(
        std::move(spec), std::move(snapshot),
        InjectedStartupWindowInitializationFailure{.error = std::move(error)}, std::nullopt, true);
}

auto StartupWindowTestAccess::CreateWithInitialDpi(StartupSplashSpec spec,
                                                   StartupSplashSnapshot snapshot,
                                                   std::uint32_t dpi) -> Result<StartupWindow> {
    if (dpi == 0) {
        return Result<StartupWindow>::Err(ErrorCode::InvalidData,
                                          "Startup test DPI override must be non-zero",
                                          ErrorSubsystem::Platform);
    }
    return StartupWindowFactory::Create(std::move(spec), std::move(snapshot), std::nullopt, dpi,
                                        true);
}

auto StartupWindowTestAccess::CurrentPhysicalLayout(StartupWindow& window)
    -> Result<StartupPhysicalLayout> {
    if (window.state_ == nullptr) {
        return Result<StartupPhysicalLayout>::Err(
            ErrorCode::InvalidState, "StartupWindow is moved-from", ErrorSubsystem::Platform);
    }
    auto owner = window.state_->ValidateOwnerThread("StartupWindow physical-layout query");
    if (owner.IsErr()) {
        return Result<StartupPhysicalLayout>::Err(std::move(owner).TakeError());
    }
    std::scoped_lock lock(window.state_->physicalLayoutMutex);
    if (!window.state_->physicalLayout.has_value()) {
        return Result<StartupPhysicalLayout>::Err(
            ErrorCode::InvalidState, "Startup native thread has no resolved physical layout",
            ErrorSubsystem::Platform);
    }
    return Result<StartupPhysicalLayout>::Ok(*window.state_->physicalLayout);
}

auto StartupWindowTestAccess::CurrentRevealState(StartupWindow& window)
    -> Result<StartupWindowRevealState> {
    if (window.state_ == nullptr) {
        return Result<StartupWindowRevealState>::Err(
            ErrorCode::InvalidState, "StartupWindow is moved-from", ErrorSubsystem::Platform);
    }
    auto owner = window.state_->ValidateOwnerThread("StartupWindow reveal-state query");
    if (owner.IsErr()) {
        return Result<StartupWindowRevealState>::Err(std::move(owner).TakeError());
    }
    std::scoped_lock lock(window.state_->revealMutex);
    return Result<StartupWindowRevealState>::Ok(window.state_->revealState);
}

auto StartupWindowTestAccess::WaitForRevealState(StartupWindow& window,
                                                 std::chrono::milliseconds timeout)
    -> Result<StartupWindowRevealState> {
    if (window.state_ == nullptr) {
        return Result<StartupWindowRevealState>::Err(
            ErrorCode::InvalidState, "StartupWindow is moved-from", ErrorSubsystem::Platform);
    }
    auto owner = window.state_->ValidateOwnerThread("StartupWindow reveal-state wait");
    if (owner.IsErr()) {
        return Result<StartupWindowRevealState>::Err(std::move(owner).TakeError());
    }
    if (timeout.count() < 0) {
        return Result<StartupWindowRevealState>::Err(
            ErrorCode::InvalidData, "StartupWindow reveal-state timeout must not be negative",
            ErrorSubsystem::Platform);
    }

    std::unique_lock lock(window.state_->revealMutex);
    const bool completed = window.state_->revealCondition.wait_for(lock, timeout, [&window] {
        return window.state_->revealState != StartupWindowRevealState::Waiting;
    });
    if (!completed) {
        return Result<StartupWindowRevealState>::Err(
            ErrorCode::PlatformFailure, "Startup native thread did not reach its reveal deadline",
            ErrorSubsystem::Platform);
    }
    return Result<StartupWindowRevealState>::Ok(window.state_->revealState);
}

auto StartupWindowTestAccess::WaitForAnimationDraws(StartupWindow& window,
                                                    std::uint32_t additionalDraws,
                                                    std::chrono::milliseconds timeout)
    -> Result<void> {
    if (window.state_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState, "StartupWindow is moved-from",
                                 ErrorSubsystem::Platform);
    }
    auto owner = window.state_->ValidateOwnerThread("StartupWindow animation-draw wait");
    if (owner.IsErr()) {
        return owner;
    }
    if (additionalDraws == 0 || timeout.count() < 0) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Startup animation-draw wait requires a positive count and non-negative timeout",
            ErrorSubsystem::Platform);
    }

    std::unique_lock lock(window.state_->animationTestMutex);
    if (window.state_->scheduledAnimationDraws >
        std::numeric_limits<std::uint64_t>::max() - additionalDraws) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Startup animation-draw counter is exhausted",
                                 ErrorSubsystem::Platform);
    }
    const std::uint64_t target = window.state_->scheduledAnimationDraws + additionalDraws;
    const bool completed =
        window.state_->animationTestCondition.wait_for(lock, timeout, [&window, target] {
            return window.state_->scheduledAnimationDraws >= target;
        });
    if (!completed) {
        return Result<void>::Err(ErrorCode::PlatformFailure,
                                 "Startup presentation did not produce scheduled animation draws",
                                 ErrorSubsystem::Platform);
    }
    return Result<void>::Ok();
}

auto StartupWindowTestAccess::QueryNativeHitTestForTest(StartupWindow& window, std::int32_t clientX,
                                                        std::int32_t clientY,
                                                        std::chrono::milliseconds timeout)
    -> Result<std::int64_t> {
    if (window.state_ == nullptr) {
        return Result<std::int64_t>::Err(ErrorCode::InvalidState, "StartupWindow is moved-from",
                                         ErrorSubsystem::Platform);
    }
    auto owner = window.state_->ValidateOwnerThread("StartupWindow native hit-test query");
    if (owner.IsErr()) {
        return Result<std::int64_t>::Err(std::move(owner).TakeError());
    }
    if (timeout.count() < 0) {
        return Result<std::int64_t>::Err(ErrorCode::InvalidData,
                                         "Startup native hit-test timeout must not be negative",
                                         ErrorSubsystem::Platform);
    }
    std::uint64_t requestId = 0;
    {
        std::scoped_lock lock(window.state_->hitTestMutex);
        if (window.state_->pendingInjectedHitTest.has_value()) {
            return Result<std::int64_t>::Err(ErrorCode::InvalidState,
                                             "A startup native hit-test request is already pending",
                                             ErrorSubsystem::Platform);
        }
        requestId = ++window.state_->requestedInjectedHitTest;
        window.state_->pendingInjectedHitTest = detail::win32::InjectedStartupHitTestRequest{
            .requestId = requestId,
            .clientX = clientX,
            .clientY = clientY,
        };
        window.state_->completedInjectedHitTest.reset();
        window.state_->completedInjectedHitTestError.reset();
    }
    auto post = window.state_->PostThreadCommand(kRequestHitTestTestMessage,
                                                 "PostThreadMessageW(native hit-test test)");
    if (post.IsErr()) {
        std::scoped_lock lock(window.state_->hitTestMutex);
        window.state_->pendingInjectedHitTest.reset();
        return Result<std::int64_t>::Err(std::move(post).TakeError());
    }
    auto fence = ProbeResponsive(window, timeout);
    if (fence.IsErr()) {
        return Result<std::int64_t>::Err(std::move(fence).TakeError());
    }

    std::scoped_lock lock(window.state_->hitTestMutex);
    if (window.state_->completedInjectedHitTestError.has_value()) {
        Error error = std::move(*window.state_->completedInjectedHitTestError);
        window.state_->completedInjectedHitTestError.reset();
        return Result<std::int64_t>::Err(std::move(error));
    }
    if (window.state_->completedInjectedHitTestId != requestId ||
        !window.state_->completedInjectedHitTest.has_value()) {
        return Result<std::int64_t>::Err(ErrorCode::InvalidState,
                                         "Startup native hit-test request lost its result",
                                         ErrorSubsystem::Platform);
    }
    const std::int64_t result = *window.state_->completedInjectedHitTest;
    window.state_->completedInjectedHitTest.reset();
    return Result<std::int64_t>::Ok(result);
}

auto StartupWindowTestAccess::RequestCompletedMoveForTest(StartupWindow& window,
                                                          std::int32_t windowLeft,
                                                          std::int32_t windowTop) -> Result<void> {
    if (window.state_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState, "StartupWindow is moved-from",
                                 ErrorSubsystem::Platform);
    }
    auto owner = window.state_->ValidateOwnerThread("StartupWindow completed-move test request");
    if (owner.IsErr()) {
        return owner;
    }
    {
        std::scoped_lock lock(window.state_->moveTestMutex);
        if (window.state_->pendingInjectedMove.has_value()) {
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "A startup completed-move test request is already pending",
                                     ErrorSubsystem::Platform);
        }
        window.state_->pendingInjectedMove = detail::win32::InjectedStartupMoveRequest{
            .windowLeft = windowLeft,
            .windowTop = windowTop,
        };
    }
    auto post = window.state_->PostThreadCommand(kRequestCompletedMoveTestMessage,
                                                 "PostThreadMessageW(completed-move test)");
    if (post.IsErr()) {
        std::scoped_lock lock(window.state_->moveTestMutex);
        window.state_->pendingInjectedMove.reset();
    }
    return post;
}

auto StartupWindowTestAccess::RequestDpiChangeForTest(StartupWindow& window, std::uint32_t dpi,
                                                      StartupMonitorWorkArea workArea)
    -> Result<void> {
    if (window.state_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState, "StartupWindow is moved-from",
                                 ErrorSubsystem::Platform);
    }
    auto owner = window.state_->ValidateOwnerThread("StartupWindow DPI-change test request");
    if (owner.IsErr()) {
        return owner;
    }
    auto validated = ResolveStartupPhysicalLayout(window.state_->spec, workArea, dpi);
    if (validated.IsErr()) {
        return Result<void>::Err(std::move(validated).TakeError());
    }
    {
        std::scoped_lock lock(window.state_->dpiChangeTestMutex);
        if (window.state_->pendingInjectedDpiChange.has_value()) {
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "A startup DPI-change test request is already pending",
                                     ErrorSubsystem::Platform);
        }
        window.state_->pendingInjectedDpiChange =
            detail::win32::InjectedStartupDpiChangeRequest{.workArea = workArea, .dpi = dpi};
    }
    auto post = window.state_->PostThreadCommand(kRequestDpiChangeTestMessage,
                                                 "PostThreadMessageW(DPI-change test)");
    if (post.IsErr()) {
        std::scoped_lock lock(window.state_->dpiChangeTestMutex);
        window.state_->pendingInjectedDpiChange.reset();
    }
    return post;
}

auto StartupWindowTestAccess::ProbeResponsive(StartupWindow& window,
                                              std::chrono::milliseconds timeout) -> Result<void> {
    if (window.state_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState, "StartupWindow is moved-from",
                                 ErrorSubsystem::Platform);
    }
    auto owner = window.state_->ValidateOwnerThread("StartupWindow responsiveness probe");
    if (owner.IsErr()) {
        return owner;
    }
    if (timeout.count() < 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "StartupWindow responsiveness timeout must not be negative",
                                 ErrorSubsystem::Platform);
    }

    std::uint64_t targetProbe = 0;
    {
        std::scoped_lock lock(window.state_->responsivenessMutex);
        targetProbe = ++window.state_->requestedProbe;
    }
    auto post = window.state_->PostThreadCommand(kResponsivenessProbeMessage,
                                                 "PostThreadMessageW(responsiveness probe)");
    if (post.IsErr()) {
        return post;
    }

    std::unique_lock lock(window.state_->responsivenessMutex);
    const bool completed =
        window.state_->responsivenessCondition.wait_for(lock, timeout, [&window, targetProbe] {
            return window.state_->completedProbe >= targetProbe;
        });
    if (!completed) {
        return Result<void>::Err(ErrorCode::PlatformFailure,
                                 "Startup native thread did not answer the responsiveness probe",
                                 ErrorSubsystem::Platform);
    }
    return Result<void>::Ok();
}

auto StartupWindowTestAccess::RequestUserClose(StartupWindow& window) -> Result<void> {
    if (window.state_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState, "StartupWindow is moved-from",
                                 ErrorSubsystem::Platform);
    }
    auto owner = window.state_->ValidateOwnerThread("StartupWindow user-close test request");
    if (owner.IsErr()) {
        return owner;
    }
    return window.state_->PostThreadCommand(kRequestUserCloseTestMessage,
                                            "PostThreadMessageW(user-close test)");
}

auto StartupWindowTestAccess::InjectAsyncFailure(StartupWindow& window, Error error)
    -> Result<void> {
    if (window.state_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState, "StartupWindow is moved-from",
                                 ErrorSubsystem::Platform);
    }
    auto owner = window.state_->ValidateOwnerThread("StartupWindow async-failure injection");
    if (owner.IsErr()) {
        return owner;
    }
    {
        std::scoped_lock lock(window.state_->injectedFailureMutex);
        if (window.state_->pendingInjectedFailure.has_value()) {
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "A startup async-failure injection is already pending",
                                     ErrorSubsystem::Platform);
        }
        window.state_->pendingInjectedFailure = std::move(error);
    }
    return window.state_->PostThreadCommand(kInjectAsyncFailureTestMessage,
                                            "PostThreadMessageW(async-failure test)");
}

auto StartupWindowTestAccess::InjectEndDrawRecreateFailures(StartupWindow& window,
                                                            std::uint32_t count) -> Result<void> {
    if (window.state_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState, "StartupWindow is moved-from",
                                 ErrorSubsystem::Platform);
    }
    auto owner = window.state_->ValidateOwnerThread("StartupWindow EndDraw recreation injection");
    if (owner.IsErr()) {
        return owner;
    }
    if (count == 0 || count > 2) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "StartupWindow EndDraw recreation injection count must be one or two",
            ErrorSubsystem::Platform);
    }
    {
        std::scoped_lock lock(window.state_->compositorTestMutex);
        if (window.state_->pendingEndDrawRecreateFailures.has_value()) {
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "A startup EndDraw recreation injection is already pending",
                                     ErrorSubsystem::Platform);
        }
        window.state_->pendingEndDrawRecreateFailures = count;
    }
    auto post = window.state_->PostThreadCommand(kInjectEndDrawRecreateTestMessage,
                                                 "PostThreadMessageW(EndDraw recreation test)");
    if (post.IsErr()) {
        std::scoped_lock lock(window.state_->compositorTestMutex);
        window.state_->pendingEndDrawRecreateFailures.reset();
    }
    return post;
}

auto StartupWindowTestAccess::WaitForTerminal(StartupWindow& window,
                                              std::chrono::milliseconds timeout) -> Result<void> {
    if (window.state_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState, "StartupWindow is moved-from",
                                 ErrorSubsystem::Platform);
    }
    auto owner = window.state_->ValidateOwnerThread("StartupWindow terminal test wait");
    if (owner.IsErr()) {
        return owner;
    }
    if (timeout.count() < 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "StartupWindow terminal wait must not be negative",
                                 ErrorSubsystem::Platform);
    }

    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (!window.state_->terminal.IsTerminal()) {
        if (std::chrono::steady_clock::now() >= deadline) {
            return Result<void>::Err(ErrorCode::PlatformFailure,
                                     "Startup native thread did not reach a terminal state",
                                     ErrorSubsystem::Platform);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds{1});
    }
    return Result<void>::Ok();
}

} // namespace detail
} // namespace duct::startup_presentation

#endif
