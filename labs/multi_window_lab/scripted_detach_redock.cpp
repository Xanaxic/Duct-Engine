#include "labs/multi_window_lab/scripted_detach_redock.h"

#include "engine/core/error/error_code.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>

namespace duct::multi_window_lab {

namespace {

constexpr const char* kScriptedWindowId = "Synthetic Inspector";
constexpr const char* kScriptedWindowDockLabel = "Synthetic Inspector###Synthetic Inspector";
constexpr std::uint32_t kWarmupFrames = 12;
constexpr std::uint32_t kStableFrames = 4;
constexpr std::uint32_t kTransitionTimeoutFrames = 240;

static_assert(IMGUI_VERSION_NUM == 19280,
              "The scripted multi-window lab must be revalidated against the locked Dear ImGui "
              "version before its internal docking calls are updated");

[[nodiscard]] auto FindScriptedWindow() noexcept -> ImGuiWindow* {
    return ImGui::FindWindowByID(ImHashStr(kScriptedWindowId));
}

[[nodiscard]] bool HasLiveAuxiliaryViewport(const ImGuiWindow& window) noexcept {
    const ImGuiViewport* mainViewport = ImGui::GetMainViewport();
    return window.Viewport != nullptr && window.Viewport != mainViewport &&
           window.Viewport->PlatformHandle != nullptr;
}

[[nodiscard]] bool IsRedockedToMain(const ImGuiWindow& window) noexcept {
    return window.DockId != 0 && window.Viewport == ImGui::GetMainViewport();
}

} // namespace

void ScriptedDetachRedock::Start(std::uint32_t cycles) noexcept {
    requestedCycles_ = (std::max)(cycles, 1U);
    completedCycles_ = 0;
    Transition(ScriptedScenarioState::Warmup, "waiting for the initial dock layout");
}

void ScriptedDetachRedock::Stop() noexcept {
    requestedCycles_ = 0;
    completedCycles_ = 0;
    Transition(ScriptedScenarioState::Disabled, "manual interaction mode");
}

auto ScriptedDetachRedock::Tick(std::uint32_t dockspaceId, float mainX, float mainY,
                                float mainWidth, float mainHeight) -> Result<void> {
    if (state_ == ScriptedScenarioState::Disabled || state_ == ScriptedScenarioState::Complete ||
        state_ == ScriptedScenarioState::Failed) {
        return Result<void>::Ok();
    }
    ++framesInState_;

    ImGuiWindow* window = FindScriptedWindow();
    if (window == nullptr) {
        if (framesInState_ > kTransitionTimeoutFrames) {
            Transition(ScriptedScenarioState::Failed,
                       "Synthetic Inspector did not enter the Dear ImGui window registry");
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Scripted detach/redock cannot find Synthetic Inspector",
                                     ErrorSubsystem::Editor);
        }
        return Result<void>::Ok();
    }

    switch (state_) {
    case ScriptedScenarioState::Warmup:
        if (framesInState_ >= kWarmupFrames && window->DockId != 0) {
            Transition(ScriptedScenarioState::DetachRequested, "initial dock layout is stable");
        }
        break;
    case ScriptedScenarioState::DetachRequested: {
        ImGui::DockContextProcessUndockWindow(ImGui::GetCurrentContext(), window, true);
        const float horizontalOffset = (std::max)(24.0F, (mainWidth - 420.0F) * 0.65F);
        const float verticalOffset = (std::max)(24.0F, (mainHeight - 560.0F) * 0.18F);
        const ImVec2 detachedPosition{mainX + horizontalOffset, mainY + verticalOffset};
        ImGui::SetWindowPos(window, detachedPosition, ImGuiCond_Always);
        ImGui::SetWindowSize(window, ImVec2{420.0F, 560.0F}, ImGuiCond_Always);
        ImGui::FocusWindow(window);
        Transition(ScriptedScenarioState::WaitingForAuxiliary,
                   "waiting for a native auxiliary viewport and first presentation");
        break;
    }
    case ScriptedScenarioState::WaitingForAuxiliary:
        if (HasLiveAuxiliaryViewport(*window) && framesInState_ >= kStableFrames) {
            Transition(ScriptedScenarioState::RedockRequested,
                       "auxiliary viewport is live; requesting redock");
        } else if (framesInState_ > kTransitionTimeoutFrames) {
            Transition(ScriptedScenarioState::Failed,
                       "timed out waiting for the native auxiliary viewport");
            return Result<void>::Err(
                ErrorCode::InvalidState,
                "Scripted detach/redock timed out waiting for an auxiliary viewport",
                ErrorSubsystem::Editor);
        }
        break;
    case ScriptedScenarioState::RedockRequested:
        ImGui::DockBuilderDockWindow(kScriptedWindowDockLabel, dockspaceId);
        Transition(ScriptedScenarioState::WaitingForRetirement,
                   "waiting for redock and auxiliary viewport retirement");
        break;
    case ScriptedScenarioState::WaitingForRetirement:
        if (IsRedockedToMain(*window) && ImGui::GetPlatformIO().Viewports.Size == 1 &&
            framesInState_ >= kStableFrames) {
            ++completedCycles_;
            if (completedCycles_ >= requestedCycles_) {
                Transition(ScriptedScenarioState::Complete,
                           "all scripted detach/redock cycles completed");
            } else {
                Transition(ScriptedScenarioState::Warmup,
                           "cycle completed; stabilizing before the next detach");
            }
        } else if (framesInState_ > kTransitionTimeoutFrames) {
            Transition(ScriptedScenarioState::Failed,
                       "timed out waiting for auxiliary viewport retirement");
            return Result<void>::Err(
                ErrorCode::InvalidState,
                "Scripted detach/redock timed out waiting for redock retirement",
                ErrorSubsystem::Editor);
        }
        break;
    case ScriptedScenarioState::Disabled:
    case ScriptedScenarioState::Complete:
    case ScriptedScenarioState::Failed:
        break;
    }
    return Result<void>::Ok();
}

auto ScriptedDetachRedock::Snapshot() const noexcept -> ScriptedScenarioSnapshot {
    return ScriptedScenarioSnapshot{
        .state = state_,
        .completedCycles = completedCycles_,
        .requestedCycles = requestedCycles_,
        .framesInState = framesInState_,
        .diagnostic = diagnostic_,
    };
}

bool ScriptedDetachRedock::IsComplete() const noexcept {
    return state_ == ScriptedScenarioState::Complete;
}

bool ScriptedDetachRedock::IsFailed() const noexcept {
    return state_ == ScriptedScenarioState::Failed;
}

void ScriptedDetachRedock::Transition(ScriptedScenarioState state,
                                      std::string_view diagnostic) noexcept {
    state_ = state;
    framesInState_ = 0;
    diagnostic_ = diagnostic;
}

auto ScriptedScenarioStateName(ScriptedScenarioState state) noexcept -> const char* {
    switch (state) {
    case ScriptedScenarioState::Disabled:
        return "disabled";
    case ScriptedScenarioState::Warmup:
        return "warmup";
    case ScriptedScenarioState::DetachRequested:
        return "detach-requested";
    case ScriptedScenarioState::WaitingForAuxiliary:
        return "waiting-for-auxiliary";
    case ScriptedScenarioState::RedockRequested:
        return "redock-requested";
    case ScriptedScenarioState::WaitingForRetirement:
        return "waiting-for-retirement";
    case ScriptedScenarioState::Complete:
        return "complete";
    case ScriptedScenarioState::Failed:
        return "failed";
    }
    return "unknown";
}

} // namespace duct::multi_window_lab
