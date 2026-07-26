#pragma once

#include "engine/platform/startup_presentation/startup_window_animation.h"
#include "engine/platform/startup_presentation/startup_window_internal.h"

#if defined(DUCT_PLATFORM_WINDOWS)

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <exception>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>

namespace duct::startup_presentation::detail::win32 {

inline constexpr wchar_t kStartupWindowClassName[] = L"Duct.StartupPresentation.Window.v1";
inline constexpr wchar_t kStartupWindowTitle[] = L"Duct Engine Startup";
inline constexpr UINT kSnapshotAvailableMessage = WM_APP + 0x150U;
inline constexpr UINT kResponsivenessProbeMessage = WM_APP + 0x151U;
inline constexpr UINT kRequestUserCloseTestMessage = WM_APP + 0x152U;
inline constexpr UINT kInjectAsyncFailureTestMessage = WM_APP + 0x153U;
inline constexpr UINT kInjectEndDrawRecreateTestMessage = WM_APP + 0x154U;
inline constexpr UINT kRequestDpiChangeTestMessage = WM_APP + 0x155U;
inline constexpr UINT kRequestHitTestTestMessage = WM_APP + 0x156U;
inline constexpr UINT kRequestCompletedMoveTestMessage = WM_APP + 0x157U;

struct StartupDpiChangeRequest final {
    HMONITOR monitor = nullptr;
    StartupMonitorWorkArea workArea{};
    std::uint32_t dpi = 0;
    bool verifyNativeDpi = true;
};

struct InjectedStartupDpiChangeRequest final {
    StartupMonitorWorkArea workArea{};
    std::uint32_t dpi = 0;
};

struct InjectedStartupHitTestRequest final {
    std::uint64_t requestId = 0;
    std::int32_t clientX = 0;
    std::int32_t clientY = 0;
};

struct InjectedStartupMoveRequest final {
    std::int32_t windowLeft = 0;
    std::int32_t windowTop = 0;
};

class StartupWindowCompositor;

[[nodiscard]] auto MakeWin32Error(std::string_view operation, DWORD nativeCode) -> Error;
[[nodiscard]] auto MakeHResultError(std::string_view operation, HRESULT nativeCode) -> Error;
[[nodiscard]] auto MakeStateError(std::string message) -> Error;
[[nodiscard]] auto MakeThreadExceptionError(std::string_view prefix,
                                            const std::exception* exception = nullptr) -> Error;
[[nodiscard]] auto HasPerMonitorV2Awareness() noexcept -> bool;

// Shared target-private state. Product/main-thread fields and native-thread-only fields are kept
// in distinct groups; cross-thread communication is restricted to the explicit synchronized
// mailboxes, atomics, handshake, and probe seam below.
class NativeStartupWindowState {
  public:
    NativeStartupWindowState(StartupSplashSpec startupSpec,
                             std::shared_ptr<IStartupWindowEventSink> startupEventSink,
                             std::thread::id owner);
    ~NativeStartupWindowState();

    NativeStartupWindowState(const NativeStartupWindowState&) = delete;
    auto operator=(const NativeStartupWindowState&) -> NativeStartupWindowState& = delete;

    void CompleteHandshake(std::optional<Error> error);
    [[nodiscard]] auto WaitForHandshake() -> Result<void>;
    [[nodiscard]] auto ValidateOwnerThread(std::string_view operation) const -> Result<void>;
    [[nodiscard]] auto PostThreadCommand(UINT message, std::string_view operation) const
        -> Result<void>;
    void RequestCloseNoThrow() noexcept;

    StartupSplashSpec spec;
    std::shared_ptr<IStartupWindowEventSink> eventSink;
    LatestStartupSnapshotMailbox snapshots;
    StartupWindowTerminalMailbox terminal;
    const std::thread::id ownerThread;

    HANDLE closeEvent = nullptr;
    std::thread thread;
    std::atomic<DWORD> nativeThreadId{0};
    std::atomic<bool> closeRequested{false};
    bool joined = false;

    std::mutex handshakeMutex;
    std::condition_variable handshakeCondition;
    bool handshakeComplete = false;
    std::optional<Error> handshakeError;

    std::mutex responsivenessMutex;
    std::condition_variable responsivenessCondition;
    std::uint64_t requestedProbe = 0;
    std::uint64_t completedProbe = 0;

    std::mutex injectedFailureMutex;
    std::optional<Error> pendingInjectedFailure;
    std::optional<InjectedStartupWindowInitializationFailure> initializationFailure;

    std::mutex compositorTestMutex;
    std::optional<std::uint32_t> pendingEndDrawRecreateFailures;
    std::optional<std::uint32_t> initialDpiOverride;

    std::mutex dpiChangeTestMutex;
    std::optional<InjectedStartupDpiChangeRequest> pendingInjectedDpiChange;

    std::mutex hitTestMutex;
    std::uint64_t requestedInjectedHitTest = 0;
    std::uint64_t completedInjectedHitTestId = 0;
    std::optional<InjectedStartupHitTestRequest> pendingInjectedHitTest;
    std::optional<std::int64_t> completedInjectedHitTest;
    std::optional<Error> completedInjectedHitTestError;

    std::mutex moveTestMutex;
    std::optional<InjectedStartupMoveRequest> pendingInjectedMove;

    std::mutex physicalLayoutMutex;
    std::optional<StartupPhysicalLayout> physicalLayout;

    std::mutex revealMutex;
    std::condition_variable revealCondition;
    StartupWindowRevealState revealState = StartupWindowRevealState::Waiting;
    bool suppressRevealForTest = false;

    std::mutex animationTestMutex;
    std::condition_variable animationTestCondition;
    std::uint64_t scheduledAnimationDraws = 0;

    // Native-thread-owned after the Create handshake starts.
    HWND window = nullptr;
    HMONITOR monitor = nullptr;
    std::uint32_t currentDpi = 0;
    bool dpiReconfigurationActive = false;
    std::optional<StartupDpiChangeRequest> deferredDpiChange;
    std::uint64_t revealDeadlineTicks = 0;
    bool comInitialized = false;
    std::optional<StartupSplashSnapshot> currentSnapshot;
    std::optional<StartupWindowAnimation> animation;
    std::uint64_t nextAnimationDeadlineTicks = 0;
    std::unique_ptr<StartupWindowCompositor> compositor;
};

void NativeThreadMain(NativeStartupWindowState& state) noexcept;

} // namespace duct::startup_presentation::detail::win32

#endif
