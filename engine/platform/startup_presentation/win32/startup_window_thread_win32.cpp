#include "engine/platform/startup_presentation/win32/startup_window_win32_internal.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/log/log.h"
#include "engine/platform/startup_presentation/win32/startup_window_compositor_win32.h"
#include "engine/platform/startup_presentation/win32/startup_window_monitor_win32.h"

#if defined(DUCT_PLATFORM_WINDOWS)

#include <objbase.h>
#include <windowsx.h>

#include <exception>
#include <limits>
#include <new>
#include <string>
#include <utility>

namespace duct::startup_presentation::detail::win32 {

auto MakeWin32Error(std::string_view operation, DWORD nativeCode) -> Error {
    return Error(ErrorCode::PlatformFailure,
                 std::string(operation) + " failed with Win32 error " + std::to_string(nativeCode),
                 ErrorSubsystem::Platform,
                 NativeErrorCode{.domain = NativeErrorDomain::Win32,
                                 .value = static_cast<std::int64_t>(nativeCode)});
}

auto MakeHResultError(std::string_view operation, HRESULT nativeCode) -> Error {
    return Error(ErrorCode::PlatformFailure,
                 std::string(operation) + " failed with HRESULT " +
                     std::to_string(static_cast<std::int64_t>(nativeCode)),
                 ErrorSubsystem::Platform,
                 NativeErrorCode{.domain = NativeErrorDomain::HResult,
                                 .value = static_cast<std::int64_t>(nativeCode)});
}

auto MakeThreadExceptionError(std::string_view prefix, const std::exception* exception) -> Error {
    std::string message(prefix);
    if (exception != nullptr) {
        message += ": ";
        message += exception->what();
    }
    return Error(ErrorCode::PlatformFailure, std::move(message), ErrorSubsystem::Platform);
}

auto HasPerMonitorV2Awareness() noexcept -> bool {
    const DPI_AWARENESS_CONTEXT context = GetThreadDpiAwarenessContext();
    return context != nullptr &&
           AreDpiAwarenessContextsEqual(context, DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
}

NativeStartupWindowState::NativeStartupWindowState(
    SplashSpec startupSpec, std::shared_ptr<IStartupWindowEventSink> startupEventSink,
    std::thread::id owner)
    : spec(std::move(startupSpec)), eventSink(std::move(startupEventSink)), ownerThread(owner) {
    const std::uint64_t now = GetTickCount64();
    const std::int64_t requestedDelay = spec.revealDelay.count();
    const std::uint64_t delay = requestedDelay > 0 ? static_cast<std::uint64_t>(requestedDelay) : 0;
    const std::uint64_t remaining = std::numeric_limits<std::uint64_t>::max() - now;
    revealDeadlineTicks =
        delay > remaining ? std::numeric_limits<std::uint64_t>::max() : now + delay;
}

NativeStartupWindowState::~NativeStartupWindowState() {
    closeRequested.store(true, std::memory_order_release);
    if (closeEvent != nullptr) {
        (void)SetEvent(closeEvent);
    }
    if (thread.joinable()) {
        thread.join();
    }
    if (closeEvent != nullptr) {
        (void)CloseHandle(closeEvent);
        closeEvent = nullptr;
    }
}

void NativeStartupWindowState::CompleteHandshake(std::optional<Error> error) {
    {
        std::scoped_lock lock(handshakeMutex);
        handshakeError = std::move(error);
        handshakeComplete = true;
    }
    handshakeCondition.notify_one();
}

auto NativeStartupWindowState::WaitForHandshake() -> Result<void> {
    std::unique_lock lock(handshakeMutex);
    handshakeCondition.wait(lock, [this] { return handshakeComplete; });
    if (handshakeError.has_value()) {
        return Result<void>::Err(std::move(*handshakeError));
    }
    return Result<void>::Ok();
}

auto NativeStartupWindowState::ValidateOwnerThread(std::string_view operation) const
    -> Result<void> {
    if (std::this_thread::get_id() != ownerThread) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 std::string(operation) +
                                     " must run on the StartupWindow creator thread",
                                 ErrorSubsystem::Platform);
    }
    return Result<void>::Ok();
}

auto NativeStartupWindowState::PostThreadCommand(UINT message, std::string_view operation) const
    -> Result<void> {
    const DWORD targetThread = nativeThreadId.load(std::memory_order_acquire);
    if (targetThread == 0) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 std::string(operation) + ": native startup thread is unavailable",
                                 ErrorSubsystem::Platform);
    }
    if (!PostThreadMessageW(targetThread, message, 0, 0)) {
        return Result<void>::Err(MakeWin32Error(operation, GetLastError()));
    }
    return Result<void>::Ok();
}

void NativeStartupWindowState::RequestCloseNoThrow() noexcept {
    closeRequested.store(true, std::memory_order_release);
    if (closeEvent != nullptr) {
        (void)SetEvent(closeEvent);
    }
}

namespace {

constexpr log::Category kLogCategory{"StartupPresentation"};

[[nodiscard]] auto RegisterStartupWindowClass(HINSTANCE instance) -> Result<void>;
void ClosePresentationForFailure(NativeStartupWindowState& state, Error error);
[[nodiscard]] auto ProcessDpiChange(NativeStartupWindowState& state,
                                    StartupDpiChangeRequest request) -> Result<void>;
[[nodiscard]] auto NormalizeCompletedNativeMove(NativeStartupWindowState& state) -> Result<void>;
[[nodiscard]] auto DrawCurrentPresentation(NativeStartupWindowState& state,
                                           StartupRedrawScope scope,
                                           std::uint64_t monotonicMilliseconds) -> Result<void>;

[[nodiscard]] auto ResolveNativeHitRegion(NativeStartupWindowState& state, HWND window,
                                          LPARAM lParam) -> Result<ClientHitRegion> {
    std::optional<PhysicalLayout> layout;
    {
        std::scoped_lock lock(state.physicalLayoutMutex);
        layout = state.physicalLayout;
    }
    if (!layout.has_value()) {
        return Result<ClientHitRegion>::Ok(ClientHitRegion::OutsideClient);
    }

    POINT clientPoint{.x = GET_X_LPARAM(lParam), .y = GET_Y_LPARAM(lParam)};
    if (!ScreenToClient(window, &clientPoint)) {
        return Result<ClientHitRegion>::Err(
            MakeWin32Error("ScreenToClient(startup hit-test)", GetLastError()));
    }
    return Result<ClientHitRegion>::Ok(
        ResolveClientHitRegion(state.spec.layout, *layout, clientPoint.x, clientPoint.y));
}

[[nodiscard]] auto MakeDpiChangeRequest(WPARAM wParam, LPARAM lParam)
    -> Result<StartupDpiChangeRequest> {
    const std::uint32_t dpiX = LOWORD(wParam);
    const std::uint32_t dpiY = HIWORD(wParam);
    if (dpiX == 0 || dpiY == 0 || dpiX != dpiY) {
        return Result<StartupDpiChangeRequest>::Err(ErrorCode::InvalidData,
                                                    "WM_DPICHANGED supplied an invalid startup DPI",
                                                    ErrorSubsystem::Platform);
    }
    if (lParam == 0) {
        return Result<StartupDpiChangeRequest>::Err(
            ErrorCode::InvalidData, "WM_DPICHANGED omitted suggested startup bounds",
            ErrorSubsystem::Platform);
    }

    const auto* suggestedBounds = reinterpret_cast<const RECT*>(lParam);
    auto selectedMonitor = SelectMonitorForSuggestedBounds(*suggestedBounds);
    if (selectedMonitor.IsErr()) {
        return Result<StartupDpiChangeRequest>::Err(std::move(selectedMonitor).TakeError());
    }
    const MonitorSelection& selection = selectedMonitor.Unwrap();
    return Result<StartupDpiChangeRequest>::Ok(StartupDpiChangeRequest{
        .monitor = selection.monitor,
        .workArea = selection.workArea,
        .dpi = dpiX,
        .verifyNativeDpi = true,
    });
}

LRESULT CALLBACK StartupWindowProcedure(HWND window, UINT message, WPARAM wParam,
                                        LPARAM lParam) noexcept {
    auto* state =
        reinterpret_cast<NativeStartupWindowState*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        state = static_cast<NativeStartupWindowState*>(create->lpCreateParams);
        SetLastError(ERROR_SUCCESS);
        const LONG_PTR previous =
            SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
        if (previous == 0 && GetLastError() != ERROR_SUCCESS) {
            return FALSE;
        }
    }

    switch (message) {
    case WM_NCHITTEST: {
        if (state == nullptr) {
            return DefWindowProcW(window, message, wParam, lParam);
        }
        auto region = ResolveNativeHitRegion(*state, window, lParam);
        if (region.IsErr()) {
            ClosePresentationForFailure(*state, std::move(region).TakeError());
            return HTNOWHERE;
        }
        switch (region.Unwrap()) {
        case ClientHitRegion::BackgroundDrag:
            return HTCAPTION;
        case ClientHitRegion::Overlay:
            return HTCLIENT;
        case ClientHitRegion::OutsideClient:
            return DefWindowProcW(window, message, wParam, lParam);
        }
        return HTNOWHERE;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        const HDC deviceContext = BeginPaint(window, &paint);
        std::optional<Error> paintError;
        if (deviceContext == nullptr) {
            paintError = MakeWin32Error("BeginPaint(startup compositor)", GetLastError());
        } else {
            if (state != nullptr && state->compositor != nullptr &&
                state->currentSnapshot.has_value()) {
                auto draw =
                    DrawCurrentPresentation(*state, StartupRedrawScope::Full, GetTickCount64());
                if (draw.IsErr()) {
                    paintError = std::move(draw).TakeError();
                }
            }
            if (!EndPaint(window, &paint)) {
                Error endPaintError =
                    MakeWin32Error("EndPaint(startup compositor)", GetLastError());
                if (paintError.has_value()) {
                    paintError = std::move(*paintError).WithRelated(std::move(endPaintError));
                } else {
                    paintError = std::move(endPaintError);
                }
            }
        }
        if (state != nullptr && paintError.has_value()) {
            ClosePresentationForFailure(*state, std::move(*paintError));
        }
        return 0;
    }
    case WM_DPICHANGED: {
        if (state == nullptr) {
            return DefWindowProcW(window, message, wParam, lParam);
        }
        auto request = MakeDpiChangeRequest(wParam, lParam);
        if (request.IsErr()) {
            ClosePresentationForFailure(*state, std::move(request).TakeError());
            return 0;
        }
        auto changed = ProcessDpiChange(*state, std::move(request).Unwrap());
        if (changed.IsErr()) {
            ClosePresentationForFailure(*state, std::move(changed).TakeError());
        }
        return 0;
    }
    case WM_EXITSIZEMOVE: {
        if (state == nullptr) {
            return DefWindowProcW(window, message, wParam, lParam);
        }
        auto normalized = NormalizeCompletedNativeMove(*state);
        if (normalized.IsErr()) {
            ClosePresentationForFailure(*state, std::move(normalized).TakeError());
        }
        return 0;
    }
    case WM_CLOSE:
        if (state == nullptr) {
            return DefWindowProcW(window, message, wParam, lParam);
        }
        if (!state->closeRequested.load(std::memory_order_acquire)) {
            if (state->eventSink != nullptr) {
                state->eventSink->OnUserExitRequested();
            }
            return 0;
        }
        state->compositor.reset();
        if (!DestroyWindow(window)) {
            state->terminal.ReportFailure(
                MakeWin32Error("DestroyWindow(startup close)", GetLastError()));
            PostQuitMessage(0);
            return 0;
        }
        return 0;
    case WM_DESTROY:
        if (state != nullptr) {
            state->compositor.reset();
            state->window = nullptr;
        }
        PostQuitMessage(0);
        return 0;
    default:
        return DefWindowProcW(window, message, wParam, lParam);
    }
}

auto RegisterStartupWindowClass(HINSTANCE instance) -> Result<void> {
    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.lpfnWndProc = StartupWindowProcedure;
    windowClass.hInstance = instance;
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.lpszClassName = kStartupWindowClassName;
    if (windowClass.hCursor == nullptr) {
        return Result<void>::Err(MakeWin32Error("LoadCursorW", GetLastError()));
    }

    if (RegisterClassExW(&windowClass) != 0) {
        return Result<void>::Ok();
    }

    const DWORD nativeCode = GetLastError();
    if (nativeCode != ERROR_CLASS_ALREADY_EXISTS) {
        return Result<void>::Err(MakeWin32Error("RegisterClassExW", nativeCode));
    }

    WNDCLASSEXW existingClass{};
    existingClass.cbSize = sizeof(existingClass);
    if (!GetClassInfoExW(instance, kStartupWindowClassName, &existingClass)) {
        return Result<void>::Err(MakeWin32Error("GetClassInfoExW", GetLastError()));
    }
    if (existingClass.lpfnWndProc != StartupWindowProcedure) {
        return Result<void>::Err(ErrorCode::AlreadyExists,
                                 "Startup window class name is owned by a different procedure",
                                 ErrorSubsystem::Platform);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto InitializeNativeWindow(NativeStartupWindowState& state) -> Result<void> {
    const HRESULT comResult = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(comResult)) {
        return Result<void>::Err(MakeHResultError("CoInitializeEx", comResult));
    }
    state.comInitialized = true;

    if (!HasPerMonitorV2Awareness()) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "Startup native thread requires the executable Per-Monitor V2 manifest contract",
            ErrorSubsystem::Platform);
    }

    const HINSTANCE instance = GetModuleHandleW(nullptr);
    if (instance == nullptr) {
        return Result<void>::Err(MakeWin32Error("GetModuleHandleW", GetLastError()));
    }
    auto classResult = RegisterStartupWindowClass(instance);
    if (classResult.IsErr()) {
        return classResult;
    }

    auto selectedMonitor = SelectInitialMonitor(state.spec.placement);
    if (selectedMonitor.IsErr()) {
        return Result<void>::Err(std::move(selectedMonitor).TakeError());
    }
    MonitorSelection monitorSelection = std::move(selectedMonitor).Unwrap();
    if (monitorSelection.fallbackDiagnostic.has_value()) {
        log::WriteError(log::Level::Warn, kLogCategory, *monitorSelection.fallbackDiagnostic);
    }
    state.monitor = monitorSelection.monitor;

    state.window =
        CreateWindowExW(WS_EX_TOOLWINDOW, kStartupWindowClassName, kStartupWindowTitle, WS_POPUP,
                        monitorSelection.provisionalOrigin.x, monitorSelection.provisionalOrigin.y,
                        1, 1, nullptr, nullptr, instance, &state);
    if (state.window == nullptr) {
        return Result<void>::Err(MakeWin32Error("CreateWindowExW", GetLastError()));
    }

    auto physicalLayout = ApplyInitialPhysicalLayout(state.window, state.spec, monitorSelection,
                                                     state.initialDpiOverride);
    if (physicalLayout.IsErr()) {
        return Result<void>::Err(std::move(physicalLayout).TakeError());
    }
    const AppliedWindowLayout appliedLayout = physicalLayout.Unwrap();
    const PhysicalLayout layout = appliedLayout.layout;
    state.currentDpi = appliedLayout.dpi;
    {
        std::scoped_lock lock(state.physicalLayoutMutex);
        state.physicalLayout = layout;
    }

    auto initialSnapshot = state.snapshots.TakeLatest();
    if (!initialSnapshot.has_value()) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "Startup native thread did not receive the validated bootstrap snapshot",
            ErrorSubsystem::Platform);
    }
    state.currentSnapshot = std::move(initialSnapshot);

    if (state.initializationFailure.has_value()) {
        return Result<void>::Err(std::move(state.initializationFailure->error));
    }

    auto animation = StartupWindowAnimation::Create(*state.currentSnapshot, GetTickCount64());
    if (animation.IsErr()) {
        return Result<void>::Err(std::move(animation).TakeError());
    }
    state.animation = std::move(animation).Unwrap();

    auto compositor = StartupWindowCompositor::Create(state.window, state.spec, layout);
    if (compositor.IsErr()) {
        return Result<void>::Err(std::move(compositor).TakeError());
    }
    state.compositor = std::move(compositor).Unwrap();
    auto initialDraw = DrawCurrentPresentation(state, StartupRedrawScope::Full, GetTickCount64());
    if (initialDraw.IsErr()) {
        return initialDraw;
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto CleanupNativeWindow(NativeStartupWindowState& state) -> Result<void> {
    std::optional<Error> cleanupError;
    state.compositor.reset();
    state.monitor = nullptr;
    state.currentDpi = 0;
    state.deferredDpiChange.reset();
    state.animation.reset();
    state.nextAnimationDeadlineTicks = 0;
    {
        std::scoped_lock lock(state.physicalLayoutMutex);
        state.physicalLayout.reset();
    }
    if (state.window != nullptr) {
        if (!DestroyWindow(state.window)) {
            cleanupError = MakeWin32Error("DestroyWindow(cleanup)", GetLastError());
        }
        state.window = nullptr;
    }
    if (state.comInitialized) {
        CoUninitialize();
        state.comInitialized = false;
    }
    if (cleanupError.has_value()) {
        return Result<void>::Err(std::move(*cleanupError));
    }
    return Result<void>::Ok();
}

void CompleteResponsivenessProbe(NativeStartupWindowState& state) {
    {
        std::scoped_lock lock(state.responsivenessMutex);
        state.completedProbe = state.requestedProbe;
    }
    state.responsivenessCondition.notify_all();
}

[[nodiscard]] auto SaturatingDeadline(std::uint64_t now, std::uint32_t delay) noexcept
    -> std::uint64_t {
    const std::uint64_t remaining = std::numeric_limits<std::uint64_t>::max() - now;
    return delay > remaining ? std::numeric_limits<std::uint64_t>::max() : now + delay;
}

void ScheduleNextAnimation(NativeStartupWindowState& state, std::uint64_t now,
                           const StartupAnimationFrame& frame) noexcept {
    state.nextAnimationDeadlineTicks = SaturatingDeadline(now, frame.nextTickMilliseconds);
}

[[nodiscard]] auto DrawCurrentPresentation(NativeStartupWindowState& state,
                                           StartupRedrawScope scope,
                                           std::uint64_t monotonicMilliseconds) -> Result<void> {
    if (state.compositor == nullptr || !state.currentSnapshot.has_value() ||
        !state.animation.has_value()) {
        return Result<void>::Err(
            Error(ErrorCode::InvalidState,
                  "Startup draw requires live snapshot, animation, and compositor owners",
                  ErrorSubsystem::Platform));
    }
    auto frame = state.animation->Sample(monotonicMilliseconds);
    if (frame.IsErr()) {
        return Result<void>::Err(std::move(frame).TakeError());
    }
    auto drawn = state.compositor->Draw(*state.currentSnapshot, frame.Unwrap(), scope);
    if (drawn.IsErr()) {
        return drawn;
    }
    ScheduleNextAnimation(state, monotonicMilliseconds, frame.Unwrap());
    return Result<void>::Ok();
}

[[nodiscard]] auto ComputeDeadlineWaitTimeout(std::uint64_t deadline, std::uint64_t now) noexcept
    -> DWORD {
    if (now >= deadline) {
        return 0;
    }
    constexpr std::uint64_t kMaxFiniteWait = static_cast<std::uint64_t>(INFINITE) - 1U;
    const std::uint64_t remaining = deadline - now;
    return static_cast<DWORD>(remaining > kMaxFiniteWait ? kMaxFiniteWait : remaining);
}

[[nodiscard]] auto ComputePresentationWaitTimeout(NativeStartupWindowState& state) -> DWORD {
    bool waitingForReveal = false;
    {
        std::scoped_lock lock(state.revealMutex);
        waitingForReveal = state.revealState == StartupWindowRevealState::Waiting;
    }
    const std::uint64_t now = GetTickCount64();
    if (waitingForReveal) {
        return ComputeDeadlineWaitTimeout(state.revealDeadlineTicks, now);
    }
    if (state.nextAnimationDeadlineTicks == 0) {
        return INFINITE;
    }
    return ComputeDeadlineWaitTimeout(state.nextAnimationDeadlineTicks, now);
}

void PublishRevealState(NativeStartupWindowState& state, StartupWindowRevealState revealState) {
    {
        std::scoped_lock lock(state.revealMutex);
        state.revealState = revealState;
    }
    state.revealCondition.notify_all();
}

[[nodiscard]] auto RevealStartupWindow(NativeStartupWindowState& state) -> Result<void> {
    if (state.window == nullptr || state.compositor == nullptr ||
        !state.currentSnapshot.has_value()) {
        return Result<void>::Err(Error(ErrorCode::InvalidState,
                                       "Startup reveal requires a live native presentation",
                                       ErrorSubsystem::Platform));
    }
    {
        std::scoped_lock lock(state.revealMutex);
        if (state.revealState != StartupWindowRevealState::Waiting) {
            return Result<void>::Ok();
        }
    }

    auto drawn = DrawCurrentPresentation(state, StartupRedrawScope::Full, GetTickCount64());
    if (drawn.IsErr()) {
        return drawn;
    }

    if (state.suppressRevealForTest) {
        PublishRevealState(state, StartupWindowRevealState::SuppressedForTest);
        return Result<void>::Ok();
    }

    (void)ShowWindow(state.window, SW_SHOWNOACTIVATE);
    if (!IsWindowVisible(state.window)) {
        return Result<void>::Err(ErrorCode::PlatformFailure,
                                 "ShowWindow did not reveal the startup presentation",
                                 ErrorSubsystem::Platform);
    }
    PublishRevealState(state, StartupWindowRevealState::Visible);
    return Result<void>::Ok();
}

[[nodiscard]] auto ConsumeLatestSnapshot(NativeStartupWindowState& state) -> Result<void> {
    auto latest = state.snapshots.TakeLatest();
    if (!latest.has_value()) {
        return Result<void>::Ok();
    }
    if (state.compositor == nullptr || !state.animation.has_value()) {
        return Result<void>::Err(
            Error(ErrorCode::InvalidState,
                  "Startup snapshot arrived without active animation/compositor owners",
                  ErrorSubsystem::Platform));
    }
    const std::uint64_t now = GetTickCount64();
    auto animated = state.animation->Update(*latest, now);
    if (animated.IsErr()) {
        return animated;
    }
    state.currentSnapshot = std::move(latest);
    return DrawCurrentPresentation(state, StartupRedrawScope::Overlay, now);
}

class ScopedDpiReconfiguration final {
  public:
    explicit ScopedDpiReconfiguration(bool& active) noexcept : active_(active) { active_ = true; }
    ~ScopedDpiReconfiguration() noexcept { active_ = false; }

    ScopedDpiReconfiguration(const ScopedDpiReconfiguration&) = delete;
    auto operator=(const ScopedDpiReconfiguration&) -> ScopedDpiReconfiguration& = delete;

  private:
    bool& active_;
};

[[nodiscard]] auto ApplySingleDpiChange(NativeStartupWindowState& state,
                                        const StartupDpiChangeRequest& request) -> Result<void> {
    if (state.window == nullptr || state.compositor == nullptr ||
        !state.currentSnapshot.has_value() || !state.animation.has_value() ||
        request.monitor == nullptr || request.dpi == 0) {
        return Result<void>::Err(Error(ErrorCode::InvalidState,
                                       "Startup DPI change requires a live native presentation",
                                       ErrorSubsystem::Platform));
    }

    auto resolved = ResolvePhysicalLayout(state.spec, request.workArea, request.dpi);
    if (resolved.IsErr()) {
        return Result<void>::Err(std::move(resolved).TakeError());
    }
    const PhysicalLayout nextLayout = resolved.Unwrap();

    std::optional<PhysicalLayout> currentLayout;
    {
        std::scoped_lock lock(state.physicalLayoutMutex);
        currentLayout = state.physicalLayout;
    }
    if (!currentLayout.has_value()) {
        return Result<void>::Err(Error(ErrorCode::InvalidState,
                                       "Startup DPI change lost the current physical layout",
                                       ErrorSubsystem::Platform));
    }
    if (state.monitor == request.monitor && state.currentDpi == request.dpi &&
        *currentLayout == nextLayout) {
        return Result<void>::Ok();
    }

    DUCT_TRY_ASSIGN(auto reconfiguration, state.compositor->PrepareReconfiguration(nextLayout));

    const std::uint64_t animationTime = GetTickCount64();
    auto animationFrame = state.animation->Sample(animationTime);
    if (animationFrame.IsErr()) {
        return Result<void>::Err(std::move(animationFrame).TakeError());
    }

    auto applied = ApplyPhysicalLayout(
        state.window, nextLayout, request.monitor,
        request.verifyNativeDpi ? std::optional<std::uint32_t>{request.dpi} : std::nullopt);
    if (applied.IsErr()) {
        return applied;
    }

    auto committed = state.compositor->CommitReconfiguration(
        std::move(reconfiguration), *state.currentSnapshot, animationFrame.Unwrap());
    if (committed.IsErr()) {
        return committed;
    }

    state.monitor = request.monitor;
    state.currentDpi = request.dpi;
    {
        std::scoped_lock lock(state.physicalLayoutMutex);
        state.physicalLayout = nextLayout;
    }
    ScheduleNextAnimation(state, animationTime, animationFrame.Unwrap());
    return Result<void>::Ok();
}

auto ProcessDpiChange(NativeStartupWindowState& state, StartupDpiChangeRequest request)
    -> Result<void> {
    if (state.dpiReconfigurationActive) {
        state.deferredDpiChange = std::move(request);
        return Result<void>::Ok();
    }

    ScopedDpiReconfiguration reconfigurationScope(state.dpiReconfigurationActive);
    std::optional<StartupDpiChangeRequest> current = std::move(request);
    while (current.has_value()) {
        state.deferredDpiChange.reset();
        auto applied = ApplySingleDpiChange(state, *current);
        if (applied.IsErr()) {
            return applied;
        }
        current = std::exchange(state.deferredDpiChange, std::nullopt);
    }
    return Result<void>::Ok();
}

auto NormalizeCompletedNativeMove(NativeStartupWindowState& state) -> Result<void> {
    if (state.window == nullptr || state.compositor == nullptr || state.monitor == nullptr ||
        state.currentDpi == 0) {
        return Result<void>::Err(Error(ErrorCode::InvalidState,
                                       "Startup completed move requires a live native presentation",
                                       ErrorSubsystem::Platform));
    }

    auto selectedMonitor = SelectMonitorForWindow(state.window);
    if (selectedMonitor.IsErr()) {
        return Result<void>::Err(std::move(selectedMonitor).TakeError());
    }
    auto windowDpi = QueryWindowDpi(state.window);
    if (windowDpi.IsErr()) {
        return Result<void>::Err(std::move(windowDpi).TakeError());
    }
    const MonitorSelection& selection = selectedMonitor.Unwrap();
    const std::uint32_t dpi = windowDpi.Unwrap();

    auto targetPolicy = ResolvePhysicalLayout(state.spec, selection.workArea, dpi);
    if (targetPolicy.IsErr()) {
        return Result<void>::Err(std::move(targetPolicy).TakeError());
    }

    RECT windowBounds{};
    RECT clientBounds{};
    if (!GetWindowRect(state.window, &windowBounds)) {
        return Result<void>::Err(
            MakeWin32Error("GetWindowRect(startup completed move)", GetLastError()));
    }
    if (!GetClientRect(state.window, &clientBounds)) {
        return Result<void>::Err(
            MakeWin32Error("GetClientRect(startup completed move)", GetLastError()));
    }
    const LONG clientWidth = clientBounds.right - clientBounds.left;
    const LONG clientHeight = clientBounds.bottom - clientBounds.top;
    if (clientWidth <= 0 || clientHeight <= 0) {
        return Result<void>::Err(Error(ErrorCode::InvalidState,
                                       "Startup completed move observed an empty native client",
                                       ErrorSubsystem::Platform));
    }

    std::optional<PhysicalLayout> currentLayout;
    {
        std::scoped_lock lock(state.physicalLayoutMutex);
        currentLayout = state.physicalLayout;
    }
    if (!currentLayout.has_value()) {
        return Result<void>::Err(Error(ErrorCode::InvalidState,
                                       "Startup completed move lost the current physical layout",
                                       ErrorSubsystem::Platform));
    }

    auto decision = ResolveMovedLayout(
        *currentLayout, targetPolicy.Unwrap(), windowBounds.left, windowBounds.top,
        PixelSize{.width = static_cast<std::uint32_t>(clientWidth),
                  .height = static_cast<std::uint32_t>(clientHeight)});
    if (decision.IsErr()) {
        return Result<void>::Err(std::move(decision).TakeError());
    }
    const MovedLayoutDecision& moved = decision.Unwrap();
    if (moved.action == MovedLayoutAction::Reconfigure) {
        return ProcessDpiChange(state, StartupDpiChangeRequest{.monitor = selection.monitor,
                                                               .workArea = selection.workArea,
                                                               .dpi = dpi,
                                                               .verifyNativeDpi = true});
    }

    state.monitor = selection.monitor;
    state.currentDpi = dpi;
    {
        std::scoped_lock lock(state.physicalLayoutMutex);
        state.physicalLayout = moved.layout;
    }
    return Result<void>::Ok();
}

void ConsumeInjectedDpiChange(NativeStartupWindowState& state) {
    std::optional<InjectedStartupDpiChangeRequest> injected;
    {
        std::scoped_lock lock(state.dpiChangeTestMutex);
        injected = std::move(state.pendingInjectedDpiChange);
        state.pendingInjectedDpiChange.reset();
    }
    if (!injected.has_value() || state.monitor == nullptr) {
        ClosePresentationForFailure(state,
                                    Error(ErrorCode::InvalidState,
                                          "Startup DPI-change injection lost its native request",
                                          ErrorSubsystem::Platform));
        return;
    }

    auto changed = ProcessDpiChange(state, StartupDpiChangeRequest{.monitor = state.monitor,
                                                                   .workArea = injected->workArea,
                                                                   .dpi = injected->dpi,
                                                                   .verifyNativeDpi = false});
    if (changed.IsErr()) {
        ClosePresentationForFailure(state, std::move(changed).TakeError());
    }
}

void ConsumeInjectedHitTest(NativeStartupWindowState& state) {
    std::optional<InjectedStartupHitTestRequest> request;
    {
        std::scoped_lock lock(state.hitTestMutex);
        request = std::move(state.pendingInjectedHitTest);
        state.pendingInjectedHitTest.reset();
    }

    std::optional<std::int64_t> result;
    std::optional<Error> error;
    if (!request.has_value() || state.window == nullptr) {
        error = Error(ErrorCode::InvalidState, "Startup native hit-test injection lost its request",
                      ErrorSubsystem::Platform);
    } else {
        POINT screenPoint{.x = request->clientX, .y = request->clientY};
        if (!ClientToScreen(state.window, &screenPoint)) {
            error = MakeWin32Error("ClientToScreen(startup hit-test test)", GetLastError());
        } else {
            result = static_cast<std::int64_t>(SendMessageW(
                state.window, WM_NCHITTEST, 0, MAKELPARAM(screenPoint.x, screenPoint.y)));
        }
    }

    std::scoped_lock lock(state.hitTestMutex);
    state.completedInjectedHitTestId = request.has_value() ? request->requestId : 0;
    state.completedInjectedHitTest = result;
    state.completedInjectedHitTestError = std::move(error);
}

void ConsumeInjectedCompletedMove(NativeStartupWindowState& state) {
    std::optional<InjectedStartupMoveRequest> request;
    {
        std::scoped_lock lock(state.moveTestMutex);
        request = std::move(state.pendingInjectedMove);
        state.pendingInjectedMove.reset();
    }
    if (!request.has_value() || state.window == nullptr) {
        ClosePresentationForFailure(
            state, Error(ErrorCode::InvalidState,
                         "Startup completed-move injection lost its native request",
                         ErrorSubsystem::Platform));
        return;
    }
    if (!SetWindowPos(state.window, nullptr, request->windowLeft, request->windowTop, 0, 0,
                      SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_NOSIZE | SWP_NOZORDER)) {
        ClosePresentationForFailure(
            state, MakeWin32Error("SetWindowPos(startup completed-move test)", GetLastError()));
        return;
    }
    (void)SendMessageW(state.window, WM_EXITSIZEMOVE, 0, 0);
}

void ClosePresentationForFailure(NativeStartupWindowState& state, Error error) {
    state.terminal.ReportFailure(std::move(error));
    state.compositor.reset();
    if (state.window != nullptr) {
        if (!DestroyWindow(state.window)) {
            state.terminal.ReportFailure(
                MakeWin32Error("DestroyWindow(compositor failure)", GetLastError()));
            PostQuitMessage(0);
        }
    } else {
        PostQuitMessage(0);
    }
}

void ConsumeInjectedFailure(NativeStartupWindowState& state) {
    std::optional<Error> failure;
    {
        std::scoped_lock lock(state.injectedFailureMutex);
        failure = std::move(state.pendingInjectedFailure);
        state.pendingInjectedFailure.reset();
    }
    if (failure.has_value()) {
        ClosePresentationForFailure(state, std::move(*failure));
    }
}

void ConsumeEndDrawRecreateInjection(NativeStartupWindowState& state) {
    std::optional<std::uint32_t> count;
    {
        std::scoped_lock lock(state.compositorTestMutex);
        count = state.pendingEndDrawRecreateFailures;
        state.pendingEndDrawRecreateFailures.reset();
    }
    if (!count.has_value()) {
        ClosePresentationForFailure(state,
                                    Error(ErrorCode::InvalidState,
                                          "Startup EndDraw recreation injection lost its request",
                                          ErrorSubsystem::Platform));
        return;
    }
    if (state.compositor == nullptr || !state.currentSnapshot.has_value() ||
        !state.animation.has_value()) {
        ClosePresentationForFailure(state,
                                    Error(ErrorCode::InvalidState,
                                          "Startup EndDraw recreation injection has no compositor",
                                          ErrorSubsystem::Platform));
        return;
    }
    state.compositor->InjectEndDrawRecreateFailuresForTest(*count);
    auto draw = DrawCurrentPresentation(state, StartupRedrawScope::Full, GetTickCount64());
    if (draw.IsErr()) {
        ClosePresentationForFailure(state, std::move(draw).TakeError());
    }
}

void PublishScheduledAnimationDraw(NativeStartupWindowState& state) {
    {
        std::scoped_lock lock(state.animationTestMutex);
        if (state.scheduledAnimationDraws != std::numeric_limits<std::uint64_t>::max()) {
            ++state.scheduledAnimationDraws;
        }
    }
    state.animationTestCondition.notify_all();
}

[[nodiscard]] auto ProcessPresentationDeadline(NativeStartupWindowState& state) -> Result<void> {
    bool waitingForReveal = false;
    {
        std::scoped_lock lock(state.revealMutex);
        waitingForReveal = state.revealState == StartupWindowRevealState::Waiting;
    }
    const std::uint64_t now = GetTickCount64();
    if (waitingForReveal) {
        if (now < state.revealDeadlineTicks) {
            return Result<void>::Ok();
        }
        return RevealStartupWindow(state);
    }
    if (state.nextAnimationDeadlineTicks == 0 || now < state.nextAnimationDeadlineTicks) {
        return Result<void>::Ok();
    }

    auto drawn = DrawCurrentPresentation(state, StartupRedrawScope::Overlay, now);
    if (drawn.IsErr()) {
        return drawn;
    }
    PublishScheduledAnimationDraw(state);
    return Result<void>::Ok();
}

[[nodiscard]] auto RunNativeMessageLoop(NativeStartupWindowState& state) -> Result<void> {
    HANDLE waitHandles[] = {state.closeEvent};
    bool running = true;
    while (running) {
        const DWORD waitResult =
            MsgWaitForMultipleObjectsEx(1, waitHandles, ComputePresentationWaitTimeout(state),
                                        QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        if (waitResult == WAIT_OBJECT_0) {
            break;
        }
        if (waitResult == WAIT_TIMEOUT) {
            auto deadline = ProcessPresentationDeadline(state);
            if (deadline.IsErr()) {
                return deadline;
            }
            continue;
        }
        if (waitResult == WAIT_FAILED) {
            return Result<void>::Err(MakeWin32Error("MsgWaitForMultipleObjectsEx", GetLastError()));
        }
        if (waitResult != WAIT_OBJECT_0 + 1) {
            return Result<void>::Err(ErrorCode::PlatformFailure,
                                     "Startup native message wait returned an unknown state",
                                     ErrorSubsystem::Platform);
        }

        MSG message{};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            if (message.message == WM_QUIT) {
                running = false;
                break;
            }
            if (message.hwnd == nullptr) {
                switch (message.message) {
                case kSnapshotAvailableMessage:
                    if (auto consume = ConsumeLatestSnapshot(state); consume.IsErr()) {
                        ClosePresentationForFailure(state, std::move(consume).TakeError());
                    }
                    continue;
                case kResponsivenessProbeMessage:
                    CompleteResponsivenessProbe(state);
                    continue;
                case kRequestUserCloseTestMessage:
                    if (state.window != nullptr) {
                        (void)SendMessageW(state.window, WM_CLOSE, 0, 0);
                    }
                    continue;
                case kInjectAsyncFailureTestMessage:
                    ConsumeInjectedFailure(state);
                    continue;
                case kInjectEndDrawRecreateTestMessage:
                    ConsumeEndDrawRecreateInjection(state);
                    continue;
                case kRequestDpiChangeTestMessage:
                    ConsumeInjectedDpiChange(state);
                    continue;
                case kRequestHitTestTestMessage:
                    ConsumeInjectedHitTest(state);
                    continue;
                case kRequestCompletedMoveTestMessage:
                    ConsumeInjectedCompletedMove(state);
                    continue;
                default:
                    break;
                }
            }
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
    return Result<void>::Ok();
}

} // namespace

void NativeThreadMain(NativeStartupWindowState& state) noexcept {
    state.nativeThreadId.store(GetCurrentThreadId(), std::memory_order_release);
    bool handshakeCompleted = false;
    try {
        auto initialize = InitializeNativeWindow(state);
        if (initialize.IsErr()) {
            Error error = std::move(initialize).TakeError();
            auto cleanup = CleanupNativeWindow(state);
            if (cleanup.IsErr()) {
                error = std::move(error).WithRelated(std::move(cleanup).TakeError());
            }
            state.nativeThreadId.store(0, std::memory_order_release);
            state.CompleteHandshake(std::move(error));
            return;
        }

        state.CompleteHandshake(std::nullopt);
        handshakeCompleted = true;

        auto loop = RunNativeMessageLoop(state);
        auto cleanup = CleanupNativeWindow(state);
        if (loop.IsErr()) {
            Error error = std::move(loop).TakeError();
            if (cleanup.IsErr()) {
                error = std::move(error).WithRelated(std::move(cleanup).TakeError());
            }
            state.terminal.ReportFailure(std::move(error));
        } else if (cleanup.IsErr()) {
            state.terminal.ReportFailure(std::move(cleanup).TakeError());
        }
    } catch (const std::bad_alloc&) {
        Error error(ErrorCode::OutOfMemory, "Startup native thread ran out of memory",
                    ErrorSubsystem::Platform);
        auto cleanup = CleanupNativeWindow(state);
        if (cleanup.IsErr()) {
            error = std::move(error).WithRelated(std::move(cleanup).TakeError());
        }
        if (handshakeCompleted) {
            state.terminal.ReportFailure(std::move(error));
        } else {
            state.CompleteHandshake(std::move(error));
        }
    } catch (const std::exception& exception) {
        Error error =
            MakeThreadExceptionError("Startup native thread threw an exception", &exception);
        auto cleanup = CleanupNativeWindow(state);
        if (cleanup.IsErr()) {
            error = std::move(error).WithRelated(std::move(cleanup).TakeError());
        }
        if (handshakeCompleted) {
            state.terminal.ReportFailure(std::move(error));
        } else {
            state.CompleteHandshake(std::move(error));
        }
    } catch (...) {
        Error error =
            MakeThreadExceptionError("Startup native thread threw a non-standard exception");
        auto cleanup = CleanupNativeWindow(state);
        if (cleanup.IsErr()) {
            error = std::move(error).WithRelated(std::move(cleanup).TakeError());
        }
        if (handshakeCompleted) {
            state.terminal.ReportFailure(std::move(error));
        } else {
            state.CompleteHandshake(std::move(error));
        }
    }
    state.nativeThreadId.store(0, std::memory_order_release);
}

} // namespace duct::startup_presentation::detail::win32

#endif
