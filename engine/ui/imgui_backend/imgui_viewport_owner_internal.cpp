#include "imgui_viewport_owner_internal.h"

#include "imgui_backend_fault_injection_internal.h"
#include "imgui_platform_input.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/log/log.h"
#include "engine/platform/event.h"
#include "engine/platform/platform.h"
#include "engine/platform/window.h"
#include "engine/rendering/rhi/rhi_device.h"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <exception>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

namespace duct::imgui_backend {

namespace {

constexpr log::Category kLogCategory{"ImGuiViewportBackend"};

[[nodiscard]] bool IsManagedDuctHostViewport(const ImGuiViewport* viewport) noexcept {
    constexpr ImGuiViewportFlags kManagedHostFlags =
        ImGuiViewportFlags_NoAutoMerge | ImGuiViewportFlags_NoDecoration;
    return viewport != nullptr && (viewport->Flags & kManagedHostFlags) == kManagedHostFlags &&
           (viewport->Flags & ImGuiViewportFlags_NoInputs) == 0;
}

[[nodiscard]] auto ChromeModeForViewport(const ImGuiViewport* viewport) noexcept
    -> platform::WindowChromeMode {
    if (IsManagedDuctHostViewport(viewport)) {
        return platform::WindowChromeMode::CustomEditorChrome;
    }
    if (viewport != nullptr && (viewport->Flags & ImGuiViewportFlags_NoDecoration) != 0) {
        return platform::WindowChromeMode::Borderless;
    }
    return platform::WindowChromeMode::NativeDecorated;
}

[[nodiscard]] auto PackWindowId(platform::WindowId id) noexcept -> std::uint64_t {
    return (static_cast<std::uint64_t>(id.generation) << 32U) |
           static_cast<std::uint64_t>(id.index);
}

[[nodiscard]] auto RoundedPositive(float value) noexcept -> std::uint32_t {
    if (!(value > 0.0F)) {
        return 1;
    }
    constexpr float kMax = static_cast<float>((std::numeric_limits<std::int32_t>::max)());
    return static_cast<std::uint32_t>(std::lround((std::min)(value, kMax)));
}

[[nodiscard]] auto RoundedPosition(ImVec2 value) noexcept -> platform::WindowLogicalPosition {
    return platform::WindowLogicalPosition{
        .x = static_cast<std::int32_t>(std::lround(value.x)),
        .y = static_cast<std::int32_t>(std::lround(value.y)),
    };
}

[[nodiscard]] auto ValidateRequiredCapabilities(const platform::MultiWindowCapabilities& caps)
    -> Result<void> {
    if (!caps.topLevelWindows || !caps.absoluteWindowPosition || !caps.globalMousePosition ||
        !caps.hoveredWindowIdentity || !caps.crossWindowPointerCapture ||
        !caps.pointerInputPassthrough || !caps.perWindowDpi || !caps.utilityWindows ||
        !caps.parentWindows || !caps.borderlessWindows) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Required ImGui multi-viewport capability set is incomplete for this window system",
            ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

enum class AuxiliaryViewportPresentationState : std::uint8_t {
    Hidden,
    AwaitingFirstPresent,
    Visible,
    Minimized,
    Retiring,
};

[[nodiscard]] bool IsPresentationEligible(AuxiliaryViewportPresentationState state) noexcept {
    return state == AuxiliaryViewportPresentationState::AwaitingFirstPresent ||
           state == AuxiliaryViewportPresentationState::Visible;
}

} // namespace

struct ImGuiViewportOwner::Impl {
    struct ViewportRecord {
        ImGuiViewportOwner::Impl* owner = nullptr;
        ImGuiViewport* viewport = nullptr;
        platform::Window* borrowedWindow = nullptr;
        std::optional<platform::Window> ownedWindow{};
        rhi::PresentationTargetHandle target{};
        // GPU retirement proof for a released target while the native Window is still alive.
        // DestroyPlatformWindow moves it into RetiringWindow when ImGui hands the Window over;
        // one ticket changes owner there, it is not a second lease.
        std::optional<rhi::PresentationTargetRetirementTicket> retirementTicket{};
        rhi::Format colorFormat = rhi::Format::Undefined;
        platform::WindowLogicalPosition lastPosition{};
        std::uint32_t lastWidth = 1;
        std::uint32_t lastHeight = 1;
        float lastDpiScale = 1.0F;
        float lastFramebufferScaleX = 1.0F;
        float lastFramebufferScaleY = 1.0F;
        ImGuiViewportFlags lastFlags = ImGuiViewportFlags_None;
        ImGuiID lastParentViewportId = 0;
        bool borrowed = false;
        AuxiliaryViewportPresentationState presentationState =
            AuxiliaryViewportPresentationState::Hidden;
        bool textInputEnabled = false;
        bool lastFocused = false;
        bool resizeFailureCloseRequested = false;

        [[nodiscard]] auto WindowRef() noexcept -> platform::Window* {
            return borrowed ? borrowedWindow
                            : (ownedWindow.has_value() ? &ownedWindow.value() : nullptr);
        }
        [[nodiscard]] auto WindowRef() const noexcept -> const platform::Window* {
            return borrowed ? borrowedWindow
                            : (ownedWindow.has_value() ? &ownedWindow.value() : nullptr);
        }
    };

    void RequestAuxiliaryRetirement(ViewportRecord& record) noexcept {
        if (!record.borrowed) {
            record.presentationState = AuxiliaryViewportPresentationState::Retiring;
        }
        if (record.viewport != nullptr) {
            record.viewport->PlatformRequestClose = true;
        }
    }

    struct RetiringWindow {
        platform::Window window;
        rhi::PresentationTargetHandle unreleasedTarget{};
        std::optional<rhi::PresentationTargetRetirementTicket> ticket{};
        bool retirementBegan = false;
        std::optional<platform::WindowId> windowId{};
    };

    struct RendererRoot {
        ImGuiViewportOwner::Impl* owner = nullptr;
    };

    ImGuiContext* context = nullptr;
    detail::ImGuiPlatformBackendUserData* sharedPlatformState = nullptr;
    RendererRoot rendererRoot{};
    MultiViewportPolicy policy = MultiViewportPolicy::Disabled;
    platform::Platform* platform = nullptr;
    rhi::Device* device = nullptr;
    platform::Window* primaryWindow = nullptr;
    rhi::PresentationTargetHandle primaryTarget{};
    platform::WindowSurfaceIntent surfaceIntent = platform::WindowSurfaceIntent::NativeHandleOnly;
    rhi::PresentMode presentMode = rhi::PresentMode::Fifo;
    std::unordered_map<ImGuiID, std::unique_ptr<ViewportRecord>> records{};
    std::unordered_map<std::uint64_t, ImGuiViewport*> viewportByWindow{};
    std::vector<RetiringWindow> retiringWindows{};
    std::vector<SupplementalFault> faults{};
    std::optional<Error> fatalError{};
    std::optional<SupplementalFaultStage> injectedFailure{};
    MultiViewportBudgetDesc budget{};
    std::array<std::optional<platform::WindowId>, 5> mouseButtonWindows{};
    std::optional<platform::WindowId> capturedWindow{};
    std::optional<platform::WindowId> activeTextInputWindow{};
    bool initialized = false;

    void LatchFatal(Error error) {
        if (!fatalError.has_value()) {
            fatalError.emplace(std::move(error));
            return;
        }
        fatalError = std::move(*fatalError).WithRelated(std::move(error));
    }

    void LatchCallbackFailure(Result<void> result, const char* operation) {
        if (result.IsErr()) {
            LatchFatal(std::move(result).TakeError().WithContext(operation));
        }
    }

    void QueueFault(SupplementalFaultStage stage, std::optional<platform::WindowId> windowId,
                    std::optional<rhi::PresentationTargetHandle> target, Error failure) {
        if (faults.size() >= budget.maxQueuedFaults) {
            LatchFatal(
                Error(ErrorCode::PoolExhausted,
                      "ImGui supplemental presentation fault queue exceeded its bounded capacity",
                      ErrorSubsystem::Editor));
            return;
        }
        faults.push_back(SupplementalFault{
            .stage = stage,
            .windowId = windowId,
            .presentationTarget = target,
            .failure = std::move(failure),
        });
    }

    void HandlePlatformWindowFailure(ImGuiViewport* viewport, Error failure,
                                     const char* operation) {
        auto* record = FindRecord(viewport);
        if (record == nullptr || record->borrowed || record->WindowRef() == nullptr) {
            LatchFatal(std::move(failure).WithContext(operation));
            return;
        }

        const std::optional<rhi::PresentationTargetHandle> target =
            record->target.IsValid() ? std::optional<rhi::PresentationTargetHandle>{record->target}
                                     : std::nullopt;
        QueueFault(SupplementalFaultStage::PlatformWindowOperation, record->WindowRef()->Id(),
                   target, std::move(failure).WithContext(operation));
        RequestAuxiliaryRetirement(*record);
    }

    void HandlePlatformWindowOperation(ImGuiViewport* viewport, Result<void> result,
                                       const char* operation) {
        if (ConsumeInjectedFailure(SupplementalFaultStage::PlatformWindowOperation)) {
            Error injected = Error(ErrorCode::PlatformFailure,
                                   "Injected one-shot auxiliary platform Window operation failure",
                                   ErrorSubsystem::Editor);
            if (result.IsErr()) {
                injected = std::move(injected).WithRelated(std::move(result).TakeError());
            }
            HandlePlatformWindowFailure(viewport, std::move(injected), operation);
            return;
        }
        if (result.IsErr()) {
            HandlePlatformWindowFailure(viewport, std::move(result).TakeError(), operation);
        }
    }

    void RevealAfterFirstPresent(ViewportRecord& record) {
        platform::Window* window = record.WindowRef();
        if (window == nullptr) {
            HandlePlatformWindowFailure(record.viewport,
                                        Error(ErrorCode::InvalidState,
                                              "Presented auxiliary viewport lost its Duct window",
                                              ErrorSubsystem::Editor),
                                        "Reveal auxiliary Window after first Presented outcome");
            return;
        }

        auto visible = window->IsVisible();
        if (visible.IsErr()) {
            HandlePlatformWindowFailure(
                record.viewport, std::move(visible).TakeError(),
                "Query auxiliary Window visibility after first Presented outcome");
            return;
        }
        if (visible.Unwrap()) {
            DUCT_LOG_DEBUG(kLogCategory,
                           "Observed auxiliary viewport %u already visible after first Presented "
                           "outcome",
                           record.viewport->ID);
            record.presentationState = AuxiliaryViewportPresentationState::Visible;
            return;
        }

        DUCT_LOG_DEBUG(kLogCategory, "Showing auxiliary viewport %u after first Presented outcome",
                       record.viewport->ID);
        const auto activation =
            (record.viewport->Flags & ImGuiViewportFlags_NoFocusOnAppearing) != 0
                ? platform::WindowShowActivation::NoActivate
                : platform::WindowShowActivation::Activate;
        auto shown = ConsumeInjectedFailure(SupplementalFaultStage::PlatformWindowOperation)
                         ? Result<void>::Err(ErrorCode::PlatformFailure,
                                             "Injected one-shot auxiliary first-show failure",
                                             ErrorSubsystem::Editor)
                         : window->Show(activation);
        if (shown.IsErr()) {
            HandlePlatformWindowFailure(record.viewport, std::move(shown).TakeError(),
                                        "Show auxiliary Window after first Presented outcome");
            return;
        }
        record.presentationState = AuxiliaryViewportPresentationState::Visible;
    }

    [[nodiscard]] auto ManagedAuxiliaryWindowCount() const noexcept -> std::size_t {
        const auto live = std::count_if(records.begin(), records.end(), [](const auto& entry) {
            return entry.second != nullptr && !entry.second->borrowed;
        });
        return static_cast<std::size_t>(live) + retiringWindows.size();
    }

    [[nodiscard]] bool ConsumeInjectedFailure(SupplementalFaultStage stage) noexcept {
        if (injectedFailure != stage) {
            return false;
        }
        injectedFailure.reset();
        return true;
    }

    [[nodiscard]] auto FindRecord(ImGuiViewport* viewport) noexcept -> ViewportRecord* {
        if (viewport == nullptr || viewport->PlatformUserData == nullptr) {
            return nullptr;
        }
        auto* record = static_cast<ViewportRecord*>(viewport->PlatformUserData);
        return record->owner == this ? record : nullptr;
    }

    [[nodiscard]] auto FindRecord(ImGuiID viewportId) noexcept -> ViewportRecord* {
        const auto found = records.find(viewportId);
        return found != records.end() ? found->second.get() : nullptr;
    }

    [[nodiscard]] auto FindRecord(ImGuiID viewportId) const noexcept -> const ViewportRecord* {
        const auto found = records.find(viewportId);
        return found != records.end() ? found->second.get() : nullptr;
    }

    [[nodiscard]] auto FindRecord(platform::WindowId windowId) noexcept -> ViewportRecord* {
        const auto found = viewportByWindow.find(PackWindowId(windowId));
        return found != viewportByWindow.end() ? FindRecord(found->second) : nullptr;
    }

    [[nodiscard]] auto FindRecord(rhi::PresentationTargetHandle target) noexcept
        -> ViewportRecord* {
        for (auto& [id, record] : records) {
            (void)id;
            if (record->target == target) {
                return record.get();
            }
        }
        return nullptr;
    }

    [[nodiscard]] auto WindowForViewport(ImGuiViewport* viewport) noexcept -> platform::Window* {
        auto* record = FindRecord(viewport);
        return record != nullptr ? record->WindowRef() : nullptr;
    }

    [[nodiscard]] auto ParentWindowId(ImGuiViewport* viewport)
        -> Result<std::optional<platform::WindowId>> {
        if (viewport == nullptr || viewport->ParentViewportId == 0) {
            return Result<std::optional<platform::WindowId>>::Ok(std::nullopt);
        }
        auto* parent = FindRecord(viewport->ParentViewportId);
        if (parent == nullptr || parent->WindowRef() == nullptr) {
            return Result<std::optional<platform::WindowId>>::Err(
                ErrorCode::InvalidData, "ImGui viewport parent does not map to a live Duct window",
                ErrorSubsystem::Editor);
        }
        return Result<std::optional<platform::WindowId>>::Ok(parent->WindowRef()->Id());
    }

    [[nodiscard]] auto CreatePlatformWindow(ImGuiViewport* viewport) -> Result<void> {
        if (viewport == nullptr || viewport->ID == 0 || viewport->PlatformUserData != nullptr) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Platform_CreateWindow received invalid viewport state",
                                     ErrorSubsystem::Editor);
        }
        if (ManagedAuxiliaryWindowCount() >= budget.maxManagedAuxiliaryWindows) {
            viewport->PlatformRequestClose = true;
            return Result<void>::Err(ErrorCode::PoolExhausted,
                                     "ImGui auxiliary Window/retirement budget is exhausted",
                                     ErrorSubsystem::Editor);
        }
        auto parent = ParentWindowId(viewport);
        if (parent.IsErr()) {
            return Result<void>::Err(std::move(parent).TakeError());
        }

        platform::WindowDesc desc{};
        desc.title = "Duct Auxiliary Viewport";
        const ImVec2 minimumSize = (viewport->Flags & ImGuiViewportFlags_NoInputs) != 0
                                       ? ImVec2{1.0F, 1.0F}
                                       : ImGui::GetStyle().WindowMinSize;
        desc.sizeConstraints.minimumWidth = RoundedPositive(minimumSize.x);
        desc.sizeConstraints.minimumHeight = RoundedPositive(minimumSize.y);
        desc.width =
            (std::max)(RoundedPositive(viewport->Size.x), desc.sizeConstraints.minimumWidth);
        desc.height =
            (std::max)(RoundedPositive(viewport->Size.y), desc.sizeConstraints.minimumHeight);
        desc.resizable = true;
        desc.highDpi = true;
        desc.surfaceIntent = surfaceIntent;
        desc.transparentFramebuffer = (viewport->Flags & ImGuiViewportFlags_NoInputs) != 0;
        desc.chromeMode = ChromeModeForViewport(viewport);
        desc.initialVisibility = platform::WindowInitialVisibility::Deferred;
        desc.taskbarMode = (viewport->Flags & ImGuiViewportFlags_NoTaskBarIcon) != 0
                               ? platform::WindowTaskbarMode::Utility
                               : platform::WindowTaskbarMode::Normal;
        desc.pointerInputMode = (viewport->Flags & ImGuiViewportFlags_NoInputs) != 0
                                    ? platform::WindowPointerInputMode::Passthrough
                                    : platform::WindowPointerInputMode::Normal;
        desc.parent = std::move(parent).Unwrap();
        desc.initialPosition = RoundedPosition(viewport->Pos);
        desc.alwaysOnTop = (viewport->Flags & ImGuiViewportFlags_TopMost) != 0;

        auto created = platform->CreateWindow(desc);
        if (created.IsErr()) {
            QueueFault(SupplementalFaultStage::PlatformWindowCreate, std::nullopt, std::nullopt,
                       std::move(created).TakeError());
            viewport->PlatformRequestClose = true;
            return Result<void>::Ok();
        }

        auto record = std::make_unique<ViewportRecord>();
        record->owner = this;
        record->viewport = viewport;
        record->ownedWindow.emplace(std::move(created).Unwrap());
        record->lastPosition = RoundedPosition(viewport->Pos);
        record->lastWidth = desc.width;
        record->lastHeight = desc.height;
        record->lastFlags = viewport->Flags;
        record->lastParentViewportId = viewport->ParentViewportId;
        auto dpi = record->ownedWindow->GetDisplayScale();
        if (dpi.IsErr()) {
            auto retirement = record->ownedWindow->BeginRetirement();
            Error failure = std::move(dpi).TakeError();
            if (retirement.IsErr()) {
                failure = std::move(failure).WithRelated(std::move(retirement).TakeError());
                LatchFatal(std::move(failure));
            } else {
                auto report = std::move(retirement).Unwrap();
                if (report.nativeHideFailure.has_value()) {
                    failure = std::move(failure).WithRelated(std::move(*report.nativeHideFailure));
                }
                QueueFault(SupplementalFaultStage::PlatformWindowCreate, record->ownedWindow->Id(),
                           std::nullopt, std::move(failure));
            }
            viewport->PlatformRequestClose = true;
            return Result<void>::Ok();
        }
        record->lastDpiScale = dpi.Unwrap();
        record->lastFramebufferScaleX = record->lastDpiScale;
        record->lastFramebufferScaleY = record->lastDpiScale;
        const platform::WindowId windowId = record->ownedWindow->Id();
        auto* recordPointer = record.get();
        records.emplace(viewport->ID, std::move(record));
        viewportByWindow.emplace(PackWindowId(windowId), viewport);
        viewport->PlatformUserData = recordPointer;
        viewport->PlatformHandle = static_cast<void*>(recordPointer->WindowRef());
        viewport->DpiScale = recordPointer->lastDpiScale;
        return Result<void>::Ok();
    }

    [[nodiscard]] auto DestroyPlatformWindow(ImGuiViewport* viewport) -> Result<void> {
        auto* record = FindRecord(viewport);
        if (record == nullptr) {
            if (viewport != nullptr) {
                viewport->PlatformUserData = nullptr;
                viewport->PlatformHandle = nullptr;
            }
            return Result<void>::Ok();
        }
        if (record->borrowed) {
            const platform::WindowId windowId = record->WindowRef()->Id();
            viewportByWindow.erase(PackWindowId(windowId));
            viewport->PlatformUserData = nullptr;
            viewport->PlatformHandle = nullptr;
            records.erase(viewport->ID);
            return Result<void>::Ok();
        }

        platform::Window* window = record->WindowRef();
        if (window == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Auxiliary viewport lost its owned Duct window",
                                     ErrorSubsystem::Editor);
        }
        record->presentationState = AuxiliaryViewportPresentationState::Retiring;
        const platform::WindowId windowId = window->Id();
        bool retirementBegan = false;
        auto beginRetirement = window->BeginRetirement();
        if (beginRetirement.IsErr()) {
            LatchFatal(std::move(beginRetirement)
                           .TakeError()
                           .WithContext("Platform_DestroyWindow BeginRetirement"));
        } else {
            retirementBegan = true;
            auto report = std::move(beginRetirement).Unwrap();
            if (report.nativeHideFailure.has_value()) {
                const std::optional<rhi::PresentationTargetHandle> target =
                    record->target.IsValid()
                        ? std::optional<rhi::PresentationTargetHandle>{record->target}
                        : std::nullopt;
                QueueFault(SupplementalFaultStage::Retirement, windowId, target,
                           std::move(*report.nativeHideFailure));
            }
        }

        RetiringWindow retiring{
            .window = std::move(record->ownedWindow.value()),
            .unreleasedTarget = record->target,
            .ticket = std::move(record->retirementTicket),
            .retirementBegan = retirementBegan,
            .windowId = windowId,
        };
        viewportByWindow.erase(PackWindowId(windowId));
        viewport->PlatformUserData = nullptr;
        viewport->PlatformHandle = nullptr;
        viewport->RendererUserData = nullptr;
        records.erase(viewport->ID);

        if (!retiring.unreleasedTarget.IsValid() && !retiring.ticket.has_value() &&
            retiring.retirementBegan) {
            return Result<void>::Ok();
        }
        retiringWindows.push_back(std::move(retiring));
        return Result<void>::Ok();
    }

    [[nodiscard]] auto CreateRendererWindow(ImGuiViewport* viewport) -> Result<void> {
        auto* record = FindRecord(viewport);
        if (record == nullptr && viewport != nullptr && viewport->PlatformRequestClose) {
            return Result<void>::Ok();
        }
        if (record == nullptr || record->borrowed || record->target.IsValid()) {
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Renderer_CreateWindow requires a new auxiliary window",
                                     ErrorSubsystem::Editor);
        }
        if (ConsumeInjectedFailure(SupplementalFaultStage::PresentationTargetCreate)) {
            QueueFault(SupplementalFaultStage::PresentationTargetCreate, record->WindowRef()->Id(),
                       std::nullopt,
                       Error(ErrorCode::BackendFailure,
                             "Injected one-shot presentation-target creation failure",
                             ErrorSubsystem::Editor));
            RequestAuxiliaryRetirement(*record);
            return Result<void>::Ok();
        }
        auto created = device->CreatePresentationTarget(
            *record->WindowRef(), rhi::PresentationTargetDesc{
                                      .preferredPresentMode = presentMode,
                                      .pacingRole = rhi::PresentationPacingRole::Follower,
                                      .transferSource = false,
                                      .debugName = "imgui_auxiliary_viewport",
                                  });
        if (created.IsErr()) {
            QueueFault(SupplementalFaultStage::PresentationTargetCreate, record->WindowRef()->Id(),
                       std::nullopt, std::move(created).TakeError());
            RequestAuxiliaryRetirement(*record);
            return Result<void>::Ok();
        }
        record->target = created.Unwrap();
        auto info = device->GetPresentationTargetInfo(record->target);
        if (info.IsErr()) {
            auto release = device->ReleasePresentationTarget(record->target);
            Error failure = std::move(info).TakeError();
            if (release.IsErr()) {
                failure = std::move(failure).WithRelated(std::move(release).TakeError());
                LatchFatal(std::move(failure));
            } else {
                record->retirementTicket = release.Unwrap();
                record->target.Reset();
                QueueFault(SupplementalFaultStage::PresentationTargetCreate,
                           record->WindowRef()->Id(), std::nullopt, std::move(failure));
            }
            RequestAuxiliaryRetirement(*record);
            return Result<void>::Ok();
        }
        if (info.Unwrap().windowId != record->WindowRef()->Id() ||
            info.Unwrap().pacingRole != rhi::PresentationPacingRole::Follower ||
            info.Unwrap().colorFormat == rhi::Format::Undefined) {
            auto release = device->ReleasePresentationTarget(record->target);
            Error failure = Error(
                ErrorCode::InvalidData,
                "Auxiliary presentation target info violates WindowId/follower/format contract",
                ErrorSubsystem::Editor);
            if (release.IsErr()) {
                failure = std::move(failure).WithRelated(std::move(release).TakeError());
                LatchFatal(std::move(failure));
            } else {
                record->retirementTicket = release.Unwrap();
                record->target.Reset();
                QueueFault(SupplementalFaultStage::PresentationTargetCreate,
                           record->WindowRef()->Id(), std::nullopt, std::move(failure));
            }
            RequestAuxiliaryRetirement(*record);
            return Result<void>::Ok();
        }
        record->colorFormat = info.Unwrap().colorFormat;
        viewport->RendererUserData = record;
        return Result<void>::Ok();
    }

    [[nodiscard]] auto DestroyRendererWindow(ImGuiViewport* viewport) -> Result<void> {
        auto* record = FindRecord(viewport);
        if (record == nullptr) {
            if (viewport != nullptr) {
                viewport->RendererUserData = nullptr;
            }
            return Result<void>::Ok();
        }
        if (record->borrowed) {
            viewport->RendererUserData = nullptr;
            return Result<void>::Ok();
        }
        if (record->target.IsValid()) {
            const auto target = record->target;
            std::optional<Error> simulatedFailure;
            if (ConsumeInjectedFailure(SupplementalFaultStage::Retirement)) {
                simulatedFailure.emplace(
                    Error(ErrorCode::BackendFailure,
                          "Injected one-shot presentation-target release failure",
                          ErrorSubsystem::Editor));
            }
            auto released = device->ReleasePresentationTarget(record->target);
            if (released.IsErr()) {
                Error failure = std::move(released).TakeError();
                if (simulatedFailure.has_value()) {
                    failure = std::move(*simulatedFailure).WithRelated(std::move(failure));
                }
                LatchFatal(std::move(failure).WithContext("Renderer_DestroyWindow target release"));
            } else {
                record->retirementTicket = released.Unwrap();
                record->target.Reset();
                if (simulatedFailure.has_value()) {
                    QueueFault(SupplementalFaultStage::Retirement, record->WindowRef()->Id(),
                               target, std::move(*simulatedFailure));
                }
            }
        }
        viewport->RendererUserData = nullptr;
        return Result<void>::Ok();
    }

    [[nodiscard]] auto SetWindowSize(ImGuiViewport* viewport, ImVec2 size) -> Result<void> {
        auto* record = FindRecord(viewport);
        if (record == nullptr || record->WindowRef() == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Platform_SetWindowSize has no live Duct window",
                                     ErrorSubsystem::Editor);
        }
        const std::uint32_t width = RoundedPositive(size.x);
        const std::uint32_t height = RoundedPositive(size.y);
        auto placement = record->WindowRef()->GetPlacement();
        if (placement.IsErr()) {
            return Result<void>::Err(std::move(placement).TakeError());
        }
        auto value = placement.Unwrap();
        value.width = width;
        value.height = height;
        value.maximized = false;
        auto set = record->WindowRef()->SetPlacement(value);
        if (set.IsErr()) {
            return set;
        }
        record->lastWidth = width;
        record->lastHeight = height;
        return Result<void>::Ok();
    }

    [[nodiscard]] auto SetRendererWindowSize(ImGuiViewport* viewport, ImVec2 size) -> Result<void> {
        auto* record = FindRecord(viewport);
        if (record != nullptr && !record->target.IsValid() && viewport->PlatformRequestClose) {
            return Result<void>::Ok();
        }
        if (record == nullptr || !record->target.IsValid()) {
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Renderer_SetWindowSize has no live presentation target",
                                     ErrorSubsystem::Editor);
        }
        if (ConsumeInjectedFailure(SupplementalFaultStage::Resize)) {
            QueueFault(SupplementalFaultStage::Resize, record->WindowRef()->Id(), record->target,
                       Error(ErrorCode::BackendFailure,
                             "Injected one-shot presentation-target resize failure",
                             ErrorSubsystem::Editor));
            record->resizeFailureCloseRequested = true;
            RequestAuxiliaryRetirement(*record);
            return Result<void>::Ok();
        }
        // Renderer_SetWindowSize receives ImGui logical units, while the RHI swapchain, the
        // renderer clip scaling and the acquired target info all work in framebuffer pixels. Use
        // the framebuffer scale published through Platform_GetWindowFramebufferScale, falling back
        // to the last scale observed for this window before ImGui sampled it.
        const float framebufferScaleX = viewport->FramebufferScale.x > 0.0F
                                            ? viewport->FramebufferScale.x
                                            : record->lastFramebufferScaleX;
        const float framebufferScaleY = viewport->FramebufferScale.y > 0.0F
                                            ? viewport->FramebufferScale.y
                                            : record->lastFramebufferScaleY;
        auto resized = device->NotifyPresentationTargetExtentChanged(
            record->target, RoundedPositive(size.x * framebufferScaleX),
            RoundedPositive(size.y * framebufferScaleY));
        if (resized.IsErr()) {
            QueueFault(SupplementalFaultStage::Resize, record->WindowRef()->Id(), record->target,
                       std::move(resized).TakeError());
            record->resizeFailureCloseRequested = true;
            RequestAuxiliaryRetirement(*record);
        }
        return Result<void>::Ok();
    }

    [[nodiscard]] auto UpdateWindowProperties(ImGuiViewport* viewport) -> Result<void> {
        auto* record = FindRecord(viewport);
        if (record == nullptr || record->WindowRef() == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Platform_UpdateWindow has no live Duct window",
                                     ErrorSubsystem::Editor);
        }
        if ((record->lastFlags & ImGuiViewportFlags_TopMost) !=
            (viewport->Flags & ImGuiViewportFlags_TopMost)) {
            auto result = record->WindowRef()->SetAlwaysOnTop(
                (viewport->Flags & ImGuiViewportFlags_TopMost) != 0);
            if (result.IsErr()) {
                return result;
            }
        }
        if ((record->lastFlags & ImGuiViewportFlags_NoInputs) !=
            (viewport->Flags & ImGuiViewportFlags_NoInputs)) {
            auto result = record->WindowRef()->SetPointerInputMode(
                (viewport->Flags & ImGuiViewportFlags_NoInputs) != 0
                    ? platform::WindowPointerInputMode::Passthrough
                    : platform::WindowPointerInputMode::Normal);
            if (result.IsErr()) {
                return result;
            }
        }
        constexpr ImGuiViewportFlags kChromeModeFlags = ImGuiViewportFlags_NoAutoMerge |
                                                        ImGuiViewportFlags_NoDecoration |
                                                        ImGuiViewportFlags_NoInputs;
        if ((record->lastFlags & kChromeModeFlags) != (viewport->Flags & kChromeModeFlags)) {
            auto result = record->WindowRef()->SetChromeMode(ChromeModeForViewport(viewport));
            if (result.IsErr()) {
                return result;
            }
        }
        if (record->lastParentViewportId != viewport->ParentViewportId) {
            auto parent = ParentWindowId(viewport);
            if (parent.IsErr()) {
                return Result<void>::Err(std::move(parent).TakeError());
            }
            auto result = record->WindowRef()->SetParent(std::move(parent).Unwrap());
            if (result.IsErr()) {
                return result;
            }
            record->lastParentViewportId = viewport->ParentViewportId;
        }
        record->lastFlags = viewport->Flags;
        return Result<void>::Ok();
    }

    [[nodiscard]] auto UpdateMonitors() -> Result<void> {
        auto displays = platform->GetDisplays();
        if (displays.IsErr()) {
            return Result<void>::Err(std::move(displays).TakeError());
        }
        ImGuiPlatformIO& platformIo = ImGui::GetPlatformIO();
        platformIo.Monitors.resize(0);
        for (const auto& display : displays.Unwrap()) {
            if (!display.id.IsValid() || display.bounds.width == 0 || display.bounds.height == 0 ||
                display.usableBounds.width == 0 || display.usableBounds.height == 0 ||
                !(display.dpiScale > 0.0F)) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Platform returned an invalid display snapshot",
                                         ErrorSubsystem::Editor);
            }
            ImGuiPlatformMonitor monitor{};
            monitor.MainPos =
                ImVec2(static_cast<float>(display.bounds.x), static_cast<float>(display.bounds.y));
            monitor.MainSize = ImVec2(static_cast<float>(display.bounds.width),
                                      static_cast<float>(display.bounds.height));
            monitor.WorkPos = ImVec2(static_cast<float>(display.usableBounds.x),
                                     static_cast<float>(display.usableBounds.y));
            monitor.WorkSize = ImVec2(static_cast<float>(display.usableBounds.width),
                                      static_cast<float>(display.usableBounds.height));
            monitor.DpiScale = display.dpiScale;
            platformIo.Monitors.push_back(monitor);
        }
        if (platformIo.Monitors.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Required ImGui multi-viewport mode has no displays",
                                     ErrorSubsystem::Editor);
        }
        return Result<void>::Ok();
    }

    [[nodiscard]] auto CheckFatal() const -> Result<void> {
        if (!fatalError.has_value()) {
            return Result<void>::Ok();
        }
        Error copy = *fatalError;
        return Result<void>::Err(std::move(copy));
    }

    void OnPlatformCreateWindow(ImGuiViewport* viewport) {
        LatchCallbackFailure(CreatePlatformWindow(viewport), "Platform_CreateWindow");
    }

    void OnPlatformDestroyWindow(ImGuiViewport* viewport) {
        LatchCallbackFailure(DestroyPlatformWindow(viewport), "Platform_DestroyWindow");
    }

    void OnPlatformShowWindow(ImGuiViewport* viewport) {
        auto* record = FindRecord(viewport);
        if (record == nullptr || record->borrowed) {
            LatchFatal(Error(ErrorCode::InvalidState,
                             "Platform_ShowWindow requires an owned auxiliary viewport",
                             ErrorSubsystem::Editor));
            return;
        }
        switch (record->presentationState) {
        case AuxiliaryViewportPresentationState::Hidden:
            record->presentationState = AuxiliaryViewportPresentationState::AwaitingFirstPresent;
            break;
        case AuxiliaryViewportPresentationState::AwaitingFirstPresent:
            break;
        case AuxiliaryViewportPresentationState::Visible:
        case AuxiliaryViewportPresentationState::Minimized:
        case AuxiliaryViewportPresentationState::Retiring:
            LatchFatal(
                Error(ErrorCode::InvalidState,
                      "Platform_ShowWindow received an auxiliary viewport outside Hidden state",
                      ErrorSubsystem::Editor));
            break;
        }
    }

    void OnPlatformSetWindowPosition(ImGuiViewport* viewport, ImVec2 position) {
        auto* record = FindRecord(viewport);
        if (record == nullptr || record->WindowRef() == nullptr) {
            LatchFatal(Error(ErrorCode::InvalidState,
                             "Platform_SetWindowPos has no live Duct window",
                             ErrorSubsystem::Editor));
            return;
        }
        const auto logical = RoundedPosition(position);
        auto result = record->WindowRef()->SetPosition(logical);
        if (result.IsErr()) {
            HandlePlatformWindowOperation(viewport, std::move(result), "Platform_SetWindowPos");
        } else {
            record->lastPosition = logical;
            HandlePlatformWindowOperation(viewport, Result<void>::Ok(), "Platform_SetWindowPos");
        }
    }

    [[nodiscard]] auto OnPlatformGetWindowPosition(ImGuiViewport* viewport) -> ImVec2 {
        auto* record = FindRecord(viewport);
        if (record == nullptr || record->WindowRef() == nullptr) {
            LatchFatal(Error(ErrorCode::InvalidState,
                             "Platform_GetWindowPos has no live Duct window",
                             ErrorSubsystem::Editor));
            return {};
        }
        auto result = record->WindowRef()->GetPosition();
        if (result.IsErr()) {
            HandlePlatformWindowFailure(viewport, std::move(result).TakeError(),
                                        "Platform_GetWindowPos");
        } else {
            record->lastPosition = result.Unwrap();
        }
        return ImVec2(static_cast<float>(record->lastPosition.x),
                      static_cast<float>(record->lastPosition.y));
    }

    void OnPlatformSetWindowSize(ImGuiViewport* viewport, ImVec2 size) {
        HandlePlatformWindowOperation(viewport, SetWindowSize(viewport, size),
                                      "Platform_SetWindowSize");
    }

    [[nodiscard]] auto OnPlatformGetWindowSize(ImGuiViewport* viewport) -> ImVec2 {
        auto* record = FindRecord(viewport);
        if (record == nullptr || record->WindowRef() == nullptr) {
            LatchFatal(Error(ErrorCode::InvalidState,
                             "Platform_GetWindowSize has no live Duct window",
                             ErrorSubsystem::Editor));
            return {};
        }
        auto result = record->WindowRef()->GetLogicalSize();
        if (result.IsErr()) {
            HandlePlatformWindowFailure(viewport, std::move(result).TakeError(),
                                        "Platform_GetWindowSize");
        } else {
            record->lastWidth = result.Unwrap().first;
            record->lastHeight = result.Unwrap().second;
        }
        return ImVec2(static_cast<float>(record->lastWidth),
                      static_cast<float>(record->lastHeight));
    }

    [[nodiscard]] auto OnPlatformGetFramebufferScale(ImGuiViewport* viewport) -> ImVec2 {
        auto* record = FindRecord(viewport);
        if (record == nullptr || record->WindowRef() == nullptr) {
            LatchFatal(Error(ErrorCode::InvalidState,
                             "Platform_GetWindowFramebufferScale has no live Duct window",
                             ErrorSubsystem::Editor));
            return ImVec2(1.0F, 1.0F);
        }
        auto logical = record->WindowRef()->GetLogicalSize();
        auto framebuffer = record->WindowRef()->GetFramebufferSize();
        if (logical.IsErr()) {
            HandlePlatformWindowFailure(viewport, std::move(logical).TakeError(),
                                        "Platform framebuffer scale logical");
            return ImVec2(record->lastFramebufferScaleX, record->lastFramebufferScaleY);
        }
        if (framebuffer.IsErr()) {
            HandlePlatformWindowFailure(viewport, std::move(framebuffer).TakeError(),
                                        "Platform framebuffer scale framebuffer");
            return ImVec2(record->lastFramebufferScaleX, record->lastFramebufferScaleY);
        }
        const auto [logicalWidth, logicalHeight] = logical.Unwrap();
        const auto [framebufferWidth, framebufferHeight] = framebuffer.Unwrap();
        if (logicalWidth == 0 || logicalHeight == 0) {
            return ImVec2(record->lastFramebufferScaleX, record->lastFramebufferScaleY);
        }
        record->lastFramebufferScaleX =
            static_cast<float>(framebufferWidth) / static_cast<float>(logicalWidth);
        record->lastFramebufferScaleY =
            static_cast<float>(framebufferHeight) / static_cast<float>(logicalHeight);
        return ImVec2(record->lastFramebufferScaleX, record->lastFramebufferScaleY);
    }

    void OnPlatformSetWindowFocus(ImGuiViewport* viewport) {
        auto* window = WindowForViewport(viewport);
        HandlePlatformWindowOperation(
            viewport,
            window != nullptr ? window->Activate()
                              : Result<void>::Err(ErrorCode::InvalidState,
                                                  "Platform_SetWindowFocus has no live Duct window",
                                                  ErrorSubsystem::Editor),
            "Platform_SetWindowFocus");
    }

    [[nodiscard]] bool OnPlatformGetWindowFocus(ImGuiViewport* viewport) {
        auto* record = FindRecord(viewport);
        auto* window = record != nullptr ? record->WindowRef() : nullptr;
        if (record == nullptr || window == nullptr) {
            return false;
        }
        auto result = window->IsFocused();
        if (result.IsErr()) {
            HandlePlatformWindowFailure(viewport, std::move(result).TakeError(),
                                        "Platform_GetWindowFocus");
        } else {
            record->lastFocused = result.Unwrap();
        }
        return record->lastFocused;
    }

    [[nodiscard]] bool OnPlatformGetWindowMinimized(ImGuiViewport* viewport) {
        auto* record = FindRecord(viewport);
        auto* window = record != nullptr ? record->WindowRef() : nullptr;
        if (record == nullptr || window == nullptr) {
            return false;
        }
        auto result = window->IsMinimized();
        if (result.IsErr()) {
            HandlePlatformWindowFailure(viewport, std::move(result).TakeError(),
                                        "Platform_GetWindowMinimized");
            return false;
        }
        return result.Unwrap();
    }

    void OnPlatformSetWindowTitle(ImGuiViewport* viewport, const char* title) {
        auto* window = WindowForViewport(viewport);
        HandlePlatformWindowOperation(
            viewport,
            window != nullptr && title != nullptr
                ? window->SetTitle(title)
                : Result<void>::Err(ErrorCode::InvalidData,
                                    "Platform_SetWindowTitle has invalid input",
                                    ErrorSubsystem::Editor),
            "Platform_SetWindowTitle");
    }

    void OnPlatformSetWindowAlpha(ImGuiViewport* viewport, float alpha) {
        auto* window = WindowForViewport(viewport);
        HandlePlatformWindowOperation(
            viewport,
            window != nullptr ? window->SetOpacity(alpha)
                              : Result<void>::Err(ErrorCode::InvalidState,
                                                  "Platform_SetWindowAlpha has no live Duct window",
                                                  ErrorSubsystem::Editor),
            "Platform_SetWindowAlpha");
    }

    void OnPlatformUpdateWindow(ImGuiViewport* viewport) {
        HandlePlatformWindowOperation(viewport, UpdateWindowProperties(viewport),
                                      "Platform_UpdateWindow");
    }

    [[nodiscard]] float OnPlatformGetWindowDpiScale(ImGuiViewport* viewport) {
        auto* record = FindRecord(viewport);
        if (record == nullptr || record->WindowRef() == nullptr) {
            return 1.0F;
        }
        auto result = record->WindowRef()->GetDisplayScale();
        if (result.IsErr()) {
            HandlePlatformWindowFailure(viewport, std::move(result).TakeError(),
                                        "Platform_GetWindowDpiScale");
        } else {
            record->lastDpiScale = result.Unwrap();
        }
        return record->lastDpiScale;
    }

    void OnRendererCreateWindow(ImGuiViewport* viewport) {
        LatchCallbackFailure(CreateRendererWindow(viewport), "Renderer_CreateWindow");
    }

    void OnRendererDestroyWindow(ImGuiViewport* viewport) {
        LatchCallbackFailure(DestroyRendererWindow(viewport), "Renderer_DestroyWindow");
    }

    void OnRendererSetWindowSize(ImGuiViewport* viewport, ImVec2 size) {
        LatchCallbackFailure(SetRendererWindowSize(viewport, size), "Renderer_SetWindowSize");
    }
};

ImGuiViewportOwner::ImGuiViewportOwner() noexcept : impl_(std::make_unique<Impl>()) {}

ImGuiViewportOwner::~ImGuiViewportOwner() {
    Shutdown();
}

auto ImGuiViewportOwner::SharedPlatformState() noexcept -> detail::ImGuiPlatformBackendUserData* {
    return &platformUserData_;
}

auto ImGuiViewportOwner::Initialize(ImGuiContext* context, const ImGuiBackendDesc& desc)
    -> Result<void> {
    if (impl_->initialized) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "ImGuiViewportBackend already initialized",
                                 ErrorSubsystem::Editor);
    }
    if (context == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ImGuiViewportBackend requires an ImGui context",
                                 ErrorSubsystem::Editor);
    }
    impl_->context = context;
    impl_->policy = desc.multiViewportPolicy;
    impl_->sharedPlatformState = &platformUserData_;
    platformUserData_.viewportOwner = static_cast<detail::ImGuiViewportCallbackOwner*>(this);

    if (desc.multiViewportPolicy == MultiViewportPolicy::Disabled) {
        impl_->initialized = true;
        return Result<void>::Ok();
    }
    if (desc.multiViewportPolicy != MultiViewportPolicy::Required) {
        platformUserData_.viewportOwner = nullptr;
        return Result<void>::Err(ErrorCode::InvalidData, "Unknown ImGui multi-viewport policy",
                                 ErrorSubsystem::Editor);
    }
    if (desc.platform == nullptr || desc.device == nullptr || desc.primaryWindow == nullptr ||
        !desc.primaryPresentationTarget.IsValid()) {
        platformUserData_.viewportOwner = nullptr;
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Required ImGui multi-viewport mode needs Platform, device, primary Window and target",
            ErrorSubsystem::Editor);
    }
    if (desc.multiViewportBudget.maxManagedAuxiliaryWindows == 0 ||
        desc.multiViewportBudget.maxQueuedFaults == 0) {
        platformUserData_.viewportOwner = nullptr;
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Required ImGui multi-viewport budgets must both be non-zero",
                                 ErrorSubsystem::Editor);
    }
    auto requiredSurfaceIntent =
        ResolveRequiredMultiViewportSurfaceIntent(desc.device->GetBackend());
    if (requiredSurfaceIntent.IsErr()) {
        platformUserData_.viewportOwner = nullptr;
        return Result<void>::Err(std::move(requiredSurfaceIntent).TakeError());
    }
    if (desc.supplementalWindowSurfaceIntent != requiredSurfaceIntent.Unwrap()) {
        platformUserData_.viewportOwner = nullptr;
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Supplemental WindowSurfaceIntent does not match the active RHI backend",
            ErrorSubsystem::Editor);
    }
    auto pointerPolicy = desc.platform->GetPointerRoutingPolicy();
    if (pointerPolicy.IsErr()) {
        platformUserData_.viewportOwner = nullptr;
        return Result<void>::Err(std::move(pointerPolicy).TakeError());
    }
    if (pointerPolicy.Unwrap() != platform::PointerRoutingPolicy::CrossWindowDrag) {
        platformUserData_.viewportOwner = nullptr;
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Required ImGui multi-viewport mode needs creation-time CrossWindowDrag routing",
            ErrorSubsystem::Editor);
    }
    auto capabilities = desc.platform->GetMultiWindowCapabilities();
    if (capabilities.IsErr()) {
        platformUserData_.viewportOwner = nullptr;
        return Result<void>::Err(std::move(capabilities).TakeError());
    }
    auto capabilityValidation = ValidateRequiredCapabilities(capabilities.Unwrap());
    if (capabilityValidation.IsErr()) {
        platformUserData_.viewportOwner = nullptr;
        return capabilityValidation;
    }
    auto targetInfo = desc.device->GetPresentationTargetInfo(desc.primaryPresentationTarget);
    if (targetInfo.IsErr()) {
        platformUserData_.viewportOwner = nullptr;
        return Result<void>::Err(std::move(targetInfo).TakeError());
    }
    if (targetInfo.Unwrap().windowId != desc.primaryWindow->Id() ||
        targetInfo.Unwrap().pacingRole != rhi::PresentationPacingRole::PrimaryFramePacer ||
        targetInfo.Unwrap().colorFormat != desc.colorFormat) {
        platformUserData_.viewportOwner = nullptr;
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Primary ImGui viewport WindowId/pacing/format does not match the RHI target",
            ErrorSubsystem::Editor);
    }

    impl_->platform = desc.platform;
    impl_->device = desc.device;
    impl_->primaryWindow = desc.primaryWindow;
    impl_->primaryTarget = desc.primaryPresentationTarget;
    impl_->surfaceIntent = desc.supplementalWindowSurfaceIntent;
    impl_->presentMode = desc.supplementalPresentMode;
    impl_->budget = desc.multiViewportBudget;

    ImGui::SetCurrentContext(context);
    auto* mainViewport = ImGui::GetMainViewport();
    auto mainRecord = std::make_unique<ImGuiViewportOwner::Impl::ViewportRecord>();
    mainRecord->owner = impl_.get();
    mainRecord->viewport = mainViewport;
    mainRecord->borrowedWindow = desc.primaryWindow;
    mainRecord->target = desc.primaryPresentationTarget;
    mainRecord->colorFormat = targetInfo.Unwrap().colorFormat;
    mainRecord->borrowed = true;
    auto position = desc.primaryWindow->GetPosition();
    auto logicalSize = desc.primaryWindow->GetLogicalSize();
    auto dpi = desc.primaryWindow->GetDisplayScale();
    if (position.IsErr() || logicalSize.IsErr() || dpi.IsErr()) {
        platformUserData_.viewportOwner = nullptr;
        if (position.IsErr()) {
            return Result<void>::Err(std::move(position).TakeError());
        }
        if (logicalSize.IsErr()) {
            return Result<void>::Err(std::move(logicalSize).TakeError());
        }
        return Result<void>::Err(std::move(dpi).TakeError());
    }
    mainRecord->lastPosition = position.Unwrap();
    mainRecord->lastWidth = logicalSize.Unwrap().first;
    mainRecord->lastHeight = logicalSize.Unwrap().second;
    mainRecord->lastDpiScale = dpi.Unwrap();
    mainRecord->lastFramebufferScaleX = mainRecord->lastDpiScale;
    mainRecord->lastFramebufferScaleY = mainRecord->lastDpiScale;
    auto* mainRecordPointer = mainRecord.get();
    impl_->records.emplace(mainViewport->ID, std::move(mainRecord));
    impl_->viewportByWindow.emplace(PackWindowId(desc.primaryWindow->Id()), mainViewport);
    mainViewport->PlatformUserData = mainRecordPointer;
    mainViewport->RendererUserData = mainRecordPointer;
    mainViewport->PlatformHandle = static_cast<void*>(desc.primaryWindow);
    mainViewport->Pos = ImVec2(static_cast<float>(mainRecordPointer->lastPosition.x),
                               static_cast<float>(mainRecordPointer->lastPosition.y));
    mainViewport->DpiScale = mainRecordPointer->lastDpiScale;

    detail::InstallImGuiViewportCallbacks();

    auto monitors = impl_->UpdateMonitors();
    if (monitors.IsErr()) {
        detail::ClearImGuiViewportCallbacks();
        mainViewport->PlatformUserData = nullptr;
        mainViewport->RendererUserData = nullptr;
        mainViewport->PlatformHandle = nullptr;
        impl_->records.clear();
        impl_->viewportByWindow.clear();
        platformUserData_.viewportOwner = nullptr;
        return monitors;
    }

    // Advertise only after every callback and main borrowed record exists.
    ImGuiIO& io = ImGui::GetIO();
    impl_->rendererRoot.owner = impl_.get();
    io.BackendRendererUserData = &impl_->rendererRoot;
    io.BackendFlags |= ImGuiBackendFlags_PlatformHasViewports;
    io.BackendFlags |= ImGuiBackendFlags_HasMouseHoveredViewport;
    io.BackendFlags |= ImGuiBackendFlags_HasParentViewport;
    io.BackendFlags |= ImGuiBackendFlags_RendererHasViewports;
    io.ConfigFlags |= ImGuiConfigFlags_ViewportsEnable;
    impl_->initialized = true;
    return Result<void>::Ok();
}

void ImGuiViewportOwner::Shutdown() noexcept {
    if (!impl_->initialized) {
        platformUserData_.viewportOwner = nullptr;
        return;
    }
    ImGui::SetCurrentContext(impl_->context);
    if (impl_->policy == MultiViewportPolicy::Required) {
        auto cancelled = CancelPointerInput();
        if (cancelled.IsErr())
            DUCT_LOG_ERROR_OBJECT(kLogCategory, cancelled.GetError());
        ImGui::DestroyPlatformWindows();

        const bool deviceLost = impl_->device != nullptr && impl_->device->IsDeviceLost();
        const std::size_t retiringAtShutdown = impl_->retiringWindows.size();
        if (!deviceLost) {
            auto drain =
                ServiceRetirements(rhi::PresentationRetirementServiceMode::AllowPresentQueueDrain);
            if (drain.IsErr() || !impl_->retiringWindows.empty()) {
                impl_->device->WaitIdle();
                drain = ServiceRetirements(
                    rhi::PresentationRetirementServiceMode::AllowPresentQueueDrain);
            }
            if (drain.IsErr()) {
                DUCT_LOG_ERROR_OBJECT(kLogCategory, drain.GetError());
            }
            if (!impl_->retiringWindows.empty()) {
                duct::Fatal("ImGuiViewportBackend",
                            "Shutdown could not prove auxiliary presentation retirement before "
                            "native window destruction");
            }
        } else if (!impl_->retiringWindows.empty()) {
            DUCT_LOG_ERROR(kLogCategory,
                           "device lost: abandoning %zu auxiliary presentation retirements without "
                           "GPU retirement proof",
                           impl_->retiringWindows.size());
        }
        DUCT_LOG_INFO(kLogCategory,
                      "auxiliary presentation owner closed: %zu window retirements proven, %zu "
                      "abandoned without GPU proof",
                      retiringAtShutdown - impl_->retiringWindows.size(),
                      impl_->retiringWindows.size());

        const bool hasOwnedViewport =
            std::any_of(impl_->records.begin(), impl_->records.end(), [](const auto& entry) {
                return entry.second != nullptr && !entry.second->borrowed;
            });
        if (hasOwnedViewport) {
            duct::Fatal("ImGuiViewportBackend",
                        "DestroyPlatformWindows left an owned auxiliary viewport alive");
        }

        detail::ClearImGuiViewportCallbacks();
        ImGuiPlatformIO& platformIo = ImGui::GetPlatformIO();
        platformIo.Monitors.resize(0);

        ImGuiIO& io = ImGui::GetIO();
        io.ConfigFlags &= ~ImGuiConfigFlags_ViewportsEnable;
        io.BackendFlags &= ~ImGuiBackendFlags_PlatformHasViewports;
        io.BackendFlags &= ~ImGuiBackendFlags_HasMouseHoveredViewport;
        io.BackendFlags &= ~ImGuiBackendFlags_HasParentViewport;
        io.BackendFlags &= ~ImGuiBackendFlags_RendererHasViewports;
        io.BackendRendererUserData = nullptr;

        auto* mainViewport = ImGui::GetMainViewport();
        mainViewport->PlatformUserData = nullptr;
        mainViewport->RendererUserData = nullptr;
        mainViewport->PlatformHandle = nullptr;
    }
    impl_->records.clear();
    impl_->viewportByWindow.clear();
    // The healthy path above proved retirement before native Window destructors may run; a
    // device-lost close drops any unproven window leases here instead of fabricating proof.
    impl_->retiringWindows.clear();
    impl_->faults.clear();
    impl_->fatalError.reset();
    impl_->injectedFailure.reset();
    impl_->budget = {};
    impl_->rendererRoot.owner = nullptr;
    impl_->context = nullptr;
    impl_->sharedPlatformState = nullptr;
    impl_->platform = nullptr;
    impl_->device = nullptr;
    impl_->primaryWindow = nullptr;
    impl_->primaryTarget.Reset();
    impl_->policy = MultiViewportPolicy::Disabled;
    impl_->initialized = false;
    platformUserData_ = {};
}

bool ImGuiViewportOwner::IsRequired() const noexcept {
    return impl_->initialized && impl_->policy == MultiViewportPolicy::Required;
}

auto ImGuiViewportOwner::QueryPlatformViewport(ImGuiPlatformViewportId viewport) const
    -> Result<ImGuiPlatformViewportInfo> {
    if (!impl_->initialized || impl_->policy != MultiViewportPolicy::Required) {
        return Result<ImGuiPlatformViewportInfo>::Err(
            ErrorCode::InvalidState,
            "Platform viewport query requires initialized Required multi-viewport mode",
            ErrorSubsystem::Editor);
    }
    if (!viewport.IsValid() || viewport.Value() > std::numeric_limits<ImGuiID>::max()) {
        return Result<ImGuiPlatformViewportInfo>::Err(ErrorCode::InvalidData,
                                                      "Platform viewport query identity is invalid",
                                                      ErrorSubsystem::Editor);
    }
    const auto* record = impl_->FindRecord(static_cast<ImGuiID>(viewport.Value()));
    const auto* window = record != nullptr ? record->WindowRef() : nullptr;
    if (record == nullptr || window == nullptr) {
        return Result<ImGuiPlatformViewportInfo>::Err(
            ErrorCode::InvalidData, "Platform viewport does not map to a live Duct Window",
            ErrorSubsystem::Editor);
    }

    auto logicalSize = window->GetLogicalSize();
    if (logicalSize.IsErr()) {
        return Result<ImGuiPlatformViewportInfo>::Err(std::move(logicalSize).TakeError());
    }
    auto dpiScale = window->GetDisplayScale();
    if (dpiScale.IsErr()) {
        return Result<ImGuiPlatformViewportInfo>::Err(std::move(dpiScale).TakeError());
    }
    auto visible = window->IsVisible();
    if (visible.IsErr()) {
        return Result<ImGuiPlatformViewportInfo>::Err(std::move(visible).TakeError());
    }
    auto minimized = window->IsMinimized();
    if (minimized.IsErr()) {
        return Result<ImGuiPlatformViewportInfo>::Err(std::move(minimized).TakeError());
    }
    auto focused = window->IsFocused();
    if (focused.IsErr()) {
        return Result<ImGuiPlatformViewportInfo>::Err(std::move(focused).TakeError());
    }
    auto maximized = window->IsMaximized();
    if (maximized.IsErr()) {
        return Result<ImGuiPlatformViewportInfo>::Err(std::move(maximized).TakeError());
    }

    const bool retiring = !record->borrowed &&
                          record->presentationState == AuxiliaryViewportPresentationState::Retiring;
    return Result<ImGuiPlatformViewportInfo>::Ok(ImGuiPlatformViewportInfo{
        .id = viewport,
        .windowId = window->Id(),
        .kind = record->borrowed ? ImGuiPlatformViewportKind::Primary
                                 : ImGuiPlatformViewportKind::Auxiliary,
        .logicalWidth = logicalSize.Unwrap().first,
        .logicalHeight = logicalSize.Unwrap().second,
        .dpiScale = dpiScale.Unwrap(),
        .active = visible.Unwrap() && !minimized.Unwrap() && !retiring,
        .focused = focused.Unwrap(),
        .maximized = maximized.Unwrap(),
    });
}

auto ImGuiViewportOwner::ConfigureToolWindow(ImGuiPlatformViewportId viewport,
                                             const platform::WindowSizeConstraints& sizeConstraints)
    -> Result<platform::WindowChromeCapabilities> {
    if (!impl_->initialized || impl_->policy != MultiViewportPolicy::Required) {
        return Result<platform::WindowChromeCapabilities>::Err(
            ErrorCode::InvalidState,
            "Tool-window configuration requires initialized Required multi-viewport mode",
            ErrorSubsystem::Editor);
    }
    if (!viewport.IsValid() || viewport.Value() > std::numeric_limits<ImGuiID>::max()) {
        return Result<platform::WindowChromeCapabilities>::Err(
            ErrorCode::InvalidData, "Tool-window viewport identity is invalid",
            ErrorSubsystem::Editor);
    }
    auto* record = impl_->FindRecord(static_cast<ImGuiID>(viewport.Value()));
    auto* window = record != nullptr ? record->WindowRef() : nullptr;
    if (record == nullptr || window == nullptr || record->borrowed ||
        !IsManagedDuctHostViewport(record->viewport)) {
        return Result<platform::WindowChromeCapabilities>::Err(
            ErrorCode::InvalidData,
            "Tool-window configuration requires a live managed auxiliary Duct host",
            ErrorSubsystem::Editor);
    }

    DUCT_TRY(window->SetSizeConstraints(sizeConstraints));
    DUCT_TRY(window->SetChromeMode(platform::WindowChromeMode::CustomEditorChrome));
    return window->GetChromeCapabilities();
}

auto ImGuiViewportOwner::SubmitHitTestProvider(ImGuiPlatformViewportId viewport,
                                               platform::WindowHitTestProvider provider)
    -> Result<void> {
    if (!impl_->initialized || impl_->policy != MultiViewportPolicy::Required) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "Viewport hit testing requires initialized Required multi-viewport mode",
            ErrorSubsystem::Editor);
    }
    if (!viewport.IsValid() || viewport.Value() > std::numeric_limits<ImGuiID>::max()) {
        return Result<void>::Err(ErrorCode::InvalidData, "Viewport hit-test identity is invalid",
                                 ErrorSubsystem::Editor);
    }
    auto* record = impl_->FindRecord(static_cast<ImGuiID>(viewport.Value()));
    auto* window = record != nullptr ? record->WindowRef() : nullptr;
    if (record == nullptr || window == nullptr || record->borrowed ||
        !IsManagedDuctHostViewport(record->viewport)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Viewport hit testing requires a live managed auxiliary Duct host",
                                 ErrorSubsystem::Editor);
    }
    return window->SetHitTestProvider(std::move(provider));
}

auto ImGuiViewportOwner::Minimize(ImGuiPlatformViewportId viewport) -> Result<void> {
    if (!impl_->initialized || impl_->policy != MultiViewportPolicy::Required) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "Viewport minimization requires initialized Required multi-viewport mode",
            ErrorSubsystem::Editor);
    }
    if (!viewport.IsValid() || viewport.Value() > std::numeric_limits<ImGuiID>::max()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Viewport minimization identity is invalid",
                                 ErrorSubsystem::Editor);
    }
    auto* record = impl_->FindRecord(static_cast<ImGuiID>(viewport.Value()));
    auto* window = record != nullptr ? record->WindowRef() : nullptr;
    if (record == nullptr || window == nullptr || record->borrowed ||
        !IsManagedDuctHostViewport(record->viewport)) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Viewport minimization requires a live managed auxiliary Duct host",
            ErrorSubsystem::Editor);
    }
    return window->Minimize();
}

auto ImGuiViewportOwner::SetRelativePointerMode(platform::WindowId window,
                                                platform::WindowRelativePointerMode mode)
    -> Result<void> {
    if (!impl_->initialized) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "Viewport window owner is not initialized",
                                 ErrorSubsystem::Editor);
    }
    auto* record = impl_->FindRecord(window);
    auto* nativeWindow = record != nullptr ? record->WindowRef() : nullptr;
    if (nativeWindow == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Relative pointer target is not a live owned window",
                                 ErrorSubsystem::Editor);
    }
    return nativeWindow->SetRelativePointerMode(mode);
}

auto ImGuiViewportOwner::ToggleMaximize(ImGuiPlatformViewportId viewport) -> Result<void> {
    if (!impl_->initialized || impl_->policy != MultiViewportPolicy::Required) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "Viewport maximize/restore requires initialized Required multi-viewport mode",
            ErrorSubsystem::Editor);
    }
    if (!viewport.IsValid() || viewport.Value() > std::numeric_limits<ImGuiID>::max()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Viewport maximize/restore identity is invalid",
                                 ErrorSubsystem::Editor);
    }
    auto* record = impl_->FindRecord(static_cast<ImGuiID>(viewport.Value()));
    auto* window = record != nullptr ? record->WindowRef() : nullptr;
    if (record == nullptr || window == nullptr || record->borrowed ||
        !IsManagedDuctHostViewport(record->viewport)) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Viewport maximize/restore requires a live managed auxiliary Duct host",
            ErrorSubsystem::Editor);
    }
    return window->ToggleMaximize();
}

void ImGuiViewportOwner::OnPlatformCreateWindow(ImGuiViewport* viewport) {
    impl_->OnPlatformCreateWindow(viewport);
}

void ImGuiViewportOwner::OnPlatformDestroyWindow(ImGuiViewport* viewport) {
    const auto* record = impl_->FindRecord(viewport);
    if (record && record->WindowRef()) {
        impl_->LatchCallbackFailure(CancelPointerInput(record->WindowRef()->Id()),
                                    "Platform_DestroyWindow input cancellation");
    }
    impl_->OnPlatformDestroyWindow(viewport);
}

void ImGuiViewportOwner::OnPlatformShowWindow(ImGuiViewport* viewport) {
    impl_->OnPlatformShowWindow(viewport);
}

void ImGuiViewportOwner::OnPlatformSetWindowPosition(ImGuiViewport* viewport, ImVec2 position) {
    impl_->OnPlatformSetWindowPosition(viewport, position);
}

auto ImGuiViewportOwner::OnPlatformGetWindowPosition(ImGuiViewport* viewport) -> ImVec2 {
    return impl_->OnPlatformGetWindowPosition(viewport);
}

void ImGuiViewportOwner::OnPlatformSetWindowSize(ImGuiViewport* viewport, ImVec2 size) {
    impl_->OnPlatformSetWindowSize(viewport, size);
}

auto ImGuiViewportOwner::OnPlatformGetWindowSize(ImGuiViewport* viewport) -> ImVec2 {
    return impl_->OnPlatformGetWindowSize(viewport);
}

auto ImGuiViewportOwner::OnPlatformGetFramebufferScale(ImGuiViewport* viewport) -> ImVec2 {
    return impl_->OnPlatformGetFramebufferScale(viewport);
}

void ImGuiViewportOwner::OnPlatformSetWindowFocus(ImGuiViewport* viewport) {
    impl_->OnPlatformSetWindowFocus(viewport);
}

bool ImGuiViewportOwner::OnPlatformGetWindowFocus(ImGuiViewport* viewport) {
    return impl_->OnPlatformGetWindowFocus(viewport);
}

bool ImGuiViewportOwner::OnPlatformGetWindowMinimized(ImGuiViewport* viewport) {
    return impl_->OnPlatformGetWindowMinimized(viewport);
}

void ImGuiViewportOwner::OnPlatformSetWindowTitle(ImGuiViewport* viewport, const char* title) {
    impl_->OnPlatformSetWindowTitle(viewport, title);
}

void ImGuiViewportOwner::OnPlatformSetWindowAlpha(ImGuiViewport* viewport, float alpha) {
    impl_->OnPlatformSetWindowAlpha(viewport, alpha);
}

void ImGuiViewportOwner::OnPlatformUpdateWindow(ImGuiViewport* viewport) {
    impl_->OnPlatformUpdateWindow(viewport);
}

float ImGuiViewportOwner::OnPlatformGetWindowDpiScale(ImGuiViewport* viewport) {
    return impl_->OnPlatformGetWindowDpiScale(viewport);
}

void ImGuiViewportOwner::OnRendererCreateWindow(ImGuiViewport* viewport) {
    impl_->OnRendererCreateWindow(viewport);
}

void ImGuiViewportOwner::OnRendererDestroyWindow(ImGuiViewport* viewport) {
    impl_->OnRendererDestroyWindow(viewport);
}

void ImGuiViewportOwner::OnRendererSetWindowSize(ImGuiViewport* viewport, ImVec2 size) {
    impl_->OnRendererSetWindowSize(viewport, size);
}

auto ImGuiViewportOwner::ArmFailureInjection(SupplementalFaultStage stage) -> Result<void> {
    if (!IsRequired()) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "Failure injection requires an initialized Required multi-viewport backend",
            ErrorSubsystem::Editor);
    }
    switch (stage) {
    case SupplementalFaultStage::PlatformWindowOperation:
    case SupplementalFaultStage::PresentationTargetCreate:
    case SupplementalFaultStage::Resize:
    case SupplementalFaultStage::Present:
    case SupplementalFaultStage::Retirement:
        break;
    case SupplementalFaultStage::PlatformWindowCreate:
    case SupplementalFaultStage::Acquire:
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Requested supplemental presentation stage is not injectable",
                                 ErrorSubsystem::Editor);
    }
    if (impl_->injectedFailure.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "A one-shot supplemental failure is already armed",
                                 ErrorSubsystem::Editor);
    }
    impl_->injectedFailure = stage;
    return Result<void>::Ok();
}

auto ImGuiViewportOwner::PendingFailureInjection() const
    -> Result<std::optional<SupplementalFaultStage>> {
    if (!IsRequired()) {
        return Result<std::optional<SupplementalFaultStage>>::Err(
            ErrorCode::InvalidState,
            "Failure injection query requires an initialized Required multi-viewport backend",
            ErrorSubsystem::Editor);
    }
    return Result<std::optional<SupplementalFaultStage>>::Ok(impl_->injectedFailure);
}

auto ImGuiViewportOwner::ProcessEvent(const platform::Event& event) -> Result<void> {
    if (!impl_->initialized) {
        return Result<void>::Err(ErrorCode::NotInitialized, "ImGuiViewportBackend not initialized",
                                 ErrorSubsystem::Editor);
    }
    if (impl_->policy == MultiViewportPolicy::Disabled) {
        return Result<void>::Ok();
    }
    if (event.type == platform::EventType::Quit) {
        return Result<void>::Ok();
    }
    auto* record = impl_->FindRecord(event.windowId);
    if (record == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Required ImGui viewport received an unowned WindowId event",
                                 ErrorSubsystem::Editor);
    }
    ImGuiViewport* viewport = record->viewport;
    switch (event.type) {
    case platform::EventType::WindowClose:
        if (record->borrowed || IsManagedDuctHostViewport(viewport)) {
            // Managed product hosts must first transfer or hide their state. Omitting the
            // committed DGUI host on the next frame then enters the normal retirement path.
            viewport->PlatformRequestClose = true;
        } else {
            impl_->RequestAuxiliaryRetirement(*record);
        }
        break;
    case platform::EventType::WindowMoved:
        // Pointer previews are positioned by this frame's UI. Their native move echo must not
        // become an OS move request: ImGui would override SetNextWindowPos with the old position.
        if ((viewport->Flags & ImGuiViewportFlags_NoInputs) != 0) {
            break;
        }
        record->lastPosition = event.data.windowMoved;
        viewport->PlatformRequestMove = true;
        break;
    case platform::EventType::WindowResize:
        record->lastWidth = event.data.windowResize.width;
        record->lastHeight = event.data.windowResize.height;
        viewport->PlatformRequestResize = true;
        break;
    case platform::EventType::WindowFramebufferResize:
        viewport->PlatformRequestResize = true;
        break;
    case platform::EventType::WindowDisplayScaleChanged:
        if (!(event.data.windowDisplayScale.scale > 0.0F)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Window display-scale event is not positive",
                                     ErrorSubsystem::Editor);
        }
        record->lastDpiScale = event.data.windowDisplayScale.scale;
        viewport->DpiScale = record->lastDpiScale;
        break;
    case platform::EventType::WindowMinimized:
        if (!record->borrowed) {
            if (record->presentationState != AuxiliaryViewportPresentationState::Visible &&
                record->presentationState != AuxiliaryViewportPresentationState::Minimized) {
                return Result<void>::Err(
                    ErrorCode::InvalidState,
                    "Auxiliary viewport minimize event requires Visible presentation state",
                    ErrorSubsystem::Editor);
            }
            record->presentationState = AuxiliaryViewportPresentationState::Minimized;
        }
        break;
    case platform::EventType::WindowRestored:
        if (!record->borrowed) {
            if (record->presentationState != AuxiliaryViewportPresentationState::Minimized &&
                record->presentationState != AuxiliaryViewportPresentationState::Visible) {
                return Result<void>::Err(
                    ErrorCode::InvalidState,
                    "Auxiliary viewport restore event requires Minimized presentation state",
                    ErrorSubsystem::Editor);
            }
            record->presentationState = AuxiliaryViewportPresentationState::Visible;
        }
        break;
    case platform::EventType::MouseMove:
    case platform::EventType::MouseButtonDown:
    case platform::EventType::MouseButtonUp:
    case platform::EventType::MouseWheel:
    case platform::EventType::WindowPointerEnter:
        ImGui::GetIO().AddMouseViewportEvent(viewport->ID);
        break;
    case platform::EventType::WindowPointerLeave:
        ImGui::GetIO().AddMouseViewportEvent(0);
        break;
    default:
        break;
    }
    return impl_->CheckFatal();
}

auto ImGuiViewportOwner::HasPointerInput() const noexcept -> bool {
    return impl_->capturedWindow.has_value() ||
           std::ranges::any_of(impl_->mouseButtonWindows,
                               [](const auto& window) { return window.has_value(); });
}

auto ImGuiViewportOwner::HasFocusedWindow() const -> Result<bool> {
    for (const auto& [id, record] : impl_->records) {
        const auto* window = record->WindowRef();
        if (window == nullptr ||
            record->presentationState == AuxiliaryViewportPresentationState::Retiring) {
            continue;
        }
        DUCT_TRY_ASSIGN(const bool focused, window->IsFocused());
        if (focused) {
            return Result<bool>::Ok(true);
        }
    }
    return Result<bool>::Ok(false);
}

auto ImGuiViewportOwner::CancelPointerInput(std::optional<platform::WindowId> window)
    -> Result<void> {
    if (!IsRequired())
        return Result<void>::Ok();
    for (auto& owner : impl_->mouseButtonWindows) {
        if (!window || owner == window)
            owner.reset();
    }
    if (impl_->capturedWindow && (!window || impl_->capturedWindow == window)) {
        auto released = impl_->platform->SetPointerCapture(std::nullopt);
        if (released.IsErr())
            return Result<void>::Err(std::move(released).TakeError());
        impl_->capturedWindow.reset();
    }
    return Result<void>::Ok();
}

auto ImGuiViewportOwner::ProcessPointerEvent(const platform::Event& event) -> Result<void> {
    if (!IsRequired())
        return Result<void>::Ok();
    using ET = platform::EventType;
    if (event.type != ET::MouseButtonDown && event.type != ET::MouseButtonUp &&
        event.type != ET::MouseMove)
        return Result<void>::Ok();
    if (event.type != ET::MouseMove) {
        const auto button = event.data.mouseButton.button;
        if (button >= 1 && button <= impl_->mouseButtonWindows.size()) {
            impl_->mouseButtonWindows[button - 1] =
                event.type == ET::MouseButtonDown ? std::optional{event.windowId} : std::nullopt;
        }
    }
    const auto pressed = std::ranges::find_if(impl_->mouseButtonWindows,
                                              [](const auto& owner) { return owner.has_value(); });
    if (pressed == impl_->mouseButtonWindows.end())
        return CancelPointerInput();
    // Native capture can be released by the OS. The platform reconciles repeated requests.
    if (impl_->FindRecord(**pressed)) {
        DUCT_TRY_ASSIGN(const auto outcome, impl_->platform->SetPointerCapture(**pressed));
        if (outcome == platform::PointerCaptureUpdateOutcome::Applied)
            impl_->capturedWindow = **pressed;
    }
    return Result<void>::Ok();
}

auto ImGuiViewportOwner::UpdatePointerState(ImGuiPlatformInput& input,
                                            platform::Window& primaryWindow, bool samplePosition)
    -> Result<bool> {
    if (!IsRequired()) {
        DUCT_TRY(input.UpdateMouseCursor(primaryWindow));
        return Result<bool>::Ok(true);
    }

    std::optional<platform::DesktopLogicalPosition> position;
    if (samplePosition) {
        DUCT_TRY_ASSIGN(position, impl_->platform->GetGlobalPointerPosition());
    }
    return impl_->platform->GetPointerFocusWindowId().AndThen([&](auto windowId) {
        return ApplySampledPointerState(input, primaryWindow, position, windowId);
    });
}

auto ImGuiViewportOwner::ApplySampledPointerState(
    ImGuiPlatformInput& input, platform::Window& primaryWindow,
    std::optional<platform::DesktopLogicalPosition> position,
    std::optional<platform::WindowId> hoveredWindow) -> Result<bool> {
    if (position)
        ImGui::GetIO().AddMousePosEvent(position->x, position->y);
    platform::Window* cursorWindow = &primaryWindow;
    ImGuiID hoveredViewportId = 0;
    if (hoveredWindow.has_value()) {
        auto* record = impl_->FindRecord(*hoveredWindow);
        if (record != nullptr && record->WindowRef() != nullptr) {
            cursorWindow = record->WindowRef();
            hoveredViewportId = record->viewport->ID;
        }
    }
    // Capture routes events to their source window even after the pointer has left it.
    // Ordered coordinates may wait, but the physical hover must still replace that source ID.
    ImGui::GetIO().AddMouseViewportEvent(hoveredViewportId);
    DUCT_TRY(input.UpdateMouseCursor(*cursorWindow));
    return Result<bool>::Ok(hoveredViewportId != 0);
}

auto ImGuiViewportOwner::UpdateImeState(platform::Window& primaryWindow,
                                        bool suppressNativeTextInput) -> Result<void> {
    if (!IsRequired()) {
        return Result<void>::Ok();
    }
    const auto& ime = platformUserData_.ime;
    ImGuiViewportOwner::Impl::ViewportRecord* requested =
        ime.viewportId != 0 ? impl_->FindRecord(ime.viewportId)
                            : impl_->FindRecord(primaryWindow.Id());
    const bool wantsTextInput = !suppressNativeTextInput && (ime.wantVisible || ime.wantTextInput);
    if (!wantsTextInput) {
        if (impl_->activeTextInputWindow.has_value()) {
            auto* active = impl_->FindRecord(*impl_->activeTextInputWindow);
            if (active != nullptr && active->WindowRef() != nullptr) {
                auto disabled = active->WindowRef()->SetTextInputEnabled(false);
                if (disabled.IsErr()) {
                    return disabled;
                }
                active->textInputEnabled = false;
            }
            impl_->activeTextInputWindow.reset();
        }
        return Result<void>::Ok();
    }
    if (requested == nullptr || requested->WindowRef() == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "IME request does not map to a live ImGui viewport window",
                                 ErrorSubsystem::Editor);
    }
    const platform::WindowId requestedId = requested->WindowRef()->Id();
    if (impl_->activeTextInputWindow.has_value() && *impl_->activeTextInputWindow != requestedId) {
        auto* previous = impl_->FindRecord(*impl_->activeTextInputWindow);
        if (previous != nullptr && previous->WindowRef() != nullptr) {
            auto disabled = previous->WindowRef()->SetTextInputEnabled(false);
            if (disabled.IsErr()) {
                return disabled;
            }
            previous->textInputEnabled = false;
        }
    }
    if (!requested->textInputEnabled) {
        auto enabled = requested->WindowRef()->SetTextInputEnabled(true);
        if (enabled.IsErr()) {
            return enabled;
        }
        requested->textInputEnabled = true;
    }
    impl_->activeTextInputWindow = requestedId;

    if (!ime.wantVisible) {
        return Result<void>::Ok();
    }
    const auto rect = ImGuiPlatformInput::DesktopImeRectToWindowLogical(
        ime.inputPosX, ime.inputPosY, ime.inputLineHeight, requested->viewport->Pos.x,
        requested->viewport->Pos.y);
    return requested->WindowRef()->SetTextInputArea(
        platform::TextInputRect{
            .x = rect.x,
            .y = rect.y,
            .width = rect.w,
            .height = rect.h,
        },
        0);
}

auto ImGuiViewportOwner::UpdateAfterRender() -> Result<void> {
    if (!IsRequired()) {
        return Result<void>::Ok();
    }
    auto monitors = impl_->UpdateMonitors();
    if (monitors.IsErr()) {
        return monitors;
    }
    ImGui::UpdatePlatformWindows();
    for (const auto& [id, record] : impl_->records) {
        (void)id;
        if (record != nullptr && record->resizeFailureCloseRequested &&
            record->viewport != nullptr) {
            impl_->RequestAuxiliaryRetirement(*record);
        }
    }
    auto service = ServiceRetirements(rhi::PresentationRetirementServiceMode::PollOnly);
    if (service.IsErr()) {
        return service;
    }
    return impl_->CheckFatal();
}

auto ImGuiViewportOwner::CollectRenderData(
    std::span<const rhi::AcquiredPresentationTarget> acquired) const
    -> Result<std::vector<ViewportRenderData>> {
    if (!IsRequired()) {
        return Result<std::vector<ViewportRenderData>>::Err(
            ErrorCode::InvalidState, "Viewport render-data collection requires Required policy",
            ErrorSubsystem::Editor);
    }
    if (acquired.empty()) {
        return Result<std::vector<ViewportRenderData>>::Err(
            ErrorCode::InvalidData, "Viewport render-data collection requires acquired targets",
            ErrorSubsystem::Editor);
    }
    std::vector<ViewportRenderData> result;
    result.reserve(acquired.size());
    for (const auto& acquiredTarget : acquired) {
        const ImGuiViewportOwner::Impl::ViewportRecord* match = nullptr;
        for (const auto& [id, record] : impl_->records) {
            (void)id;
            if (record->target == acquiredTarget.target) {
                match = record.get();
                break;
            }
        }
        if (match == nullptr) {
            continue;
        }
        if (match->viewport == nullptr || match->viewport->DrawData == nullptr) {
            return Result<std::vector<ViewportRenderData>>::Err(
                ErrorCode::InvalidState,
                "Acquired ImGui viewport target has no finalized draw data",
                ErrorSubsystem::Editor);
        }
        if (acquiredTarget.info.windowId != match->WindowRef()->Id() ||
            acquiredTarget.info.colorFormat == rhi::Format::Undefined ||
            acquiredTarget.info.width == 0 || acquiredTarget.info.height == 0) {
            return Result<std::vector<ViewportRenderData>>::Err(
                ErrorCode::InvalidData,
                "Acquired ImGui viewport target info violates window/format/extent contract",
                ErrorSubsystem::Editor);
        }
        auto transparent = match->WindowRef()->HasTransparentFramebuffer();
        if (transparent.IsErr()) {
            return Result<std::vector<ViewportRenderData>>::Err(std::move(transparent).TakeError());
        }
        result.push_back(ViewportRenderData{
            .target = acquiredTarget.target,
            .drawData = match->viewport->DrawData,
            .acquiredInfo = acquiredTarget.info,
            .transparentFramebuffer = transparent.Unwrap(),
        });
    }
    if (result.empty()) {
        return Result<std::vector<ViewportRenderData>>::Err(
            ErrorCode::InvalidState,
            "No acquired target belongs to the Required ImGui viewport backend",
            ErrorSubsystem::Editor);
    }
    return Result<std::vector<ViewportRenderData>>::Ok(std::move(result));
}

bool ImGuiViewportOwner::OwnsSupplementalWindow(platform::WindowId window) const noexcept {
    if (!IsRequired() || !window.IsValid()) {
        return false;
    }
    const auto found = impl_->viewportByWindow.find(PackWindowId(window));
    if (found == impl_->viewportByWindow.end()) {
        return false;
    }
    const auto record = impl_->records.find(found->second->ID);
    return record != impl_->records.end() && !record->second->borrowed;
}

auto ImGuiViewportOwner::CollectPresentationTargets() const
    -> Result<std::vector<rhi::PresentationTargetHandle>> {
    if (!IsRequired()) {
        return Result<std::vector<rhi::PresentationTargetHandle>>::Err(
            ErrorCode::InvalidState,
            "Supplemental presentation targets require Required multi-viewport policy",
            ErrorSubsystem::Editor);
    }
    std::vector<rhi::PresentationTargetHandle> targets;
    for (const auto& [id, record] : impl_->records) {
        (void)id;
        if (!record->borrowed && record->target.IsValid() &&
            IsPresentationEligible(record->presentationState)) {
            targets.push_back(record->target);
        }
    }
    std::sort(targets.begin(), targets.end(), [](auto lhs, auto rhs) {
        return lhs.index < rhs.index || (lhs.index == rhs.index && lhs.generation < rhs.generation);
    });
    return Result<std::vector<rhi::PresentationTargetHandle>>::Ok(std::move(targets));
}

auto ImGuiViewportOwner::ProcessFrameReport(const SupplementalFrameReportView& report)
    -> Result<void> {
    if (!IsRequired()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Supplemental frame report requires Required policy",
                                 ErrorSubsystem::Editor);
    }
    if (report.submitted != report.progress.IsValid()) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Supplemental frame report submitted state and GPU progress disagree",
            ErrorSubsystem::Editor);
    }
    if (!report.submitted && !report.outcomes.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Inactive supplemental frame report contains submit outcomes",
                                 ErrorSubsystem::Editor);
    }
    for (const auto& unavailable : report.unavailable) {
        auto* record = impl_->FindRecord(unavailable.target);
        if (record == nullptr || record->borrowed) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Supplemental unavailable target is not owned by ImGui",
                                     ErrorSubsystem::Editor);
        }
        if (unavailable.reason == rhi::PresentationUnavailableReason::SurfaceLost) {
            impl_->QueueFault(
                SupplementalFaultStage::Acquire, record->WindowRef()->Id(), unavailable.target,
                Error(ErrorCode::BackendFailure,
                      "Auxiliary presentation surface was lost while acquiring the target",
                      ErrorSubsystem::Editor));
            impl_->RequestAuxiliaryRetirement(*record);
        }
    }
    for (const auto& failed : report.failedAcquires) {
        auto* record = impl_->FindRecord(failed.target);
        if (record == nullptr || record->borrowed) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Supplemental acquire failure target is not owned by ImGui",
                                     ErrorSubsystem::Editor);
        }
        impl_->QueueFault(SupplementalFaultStage::Acquire, record->WindowRef()->Id(), failed.target,
                          failed.failure);
        impl_->RequestAuxiliaryRetirement(*record);
    }
    for (const auto& outcome : report.outcomes) {
        auto target = std::visit([](const auto& value) { return value.target; }, outcome);
        auto* record = impl_->FindRecord(target);
        if (record == nullptr || record->borrowed) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Supplemental submit outcome target is not owned by ImGui",
                                     ErrorSubsystem::Editor);
        }
        if (const auto* presented = std::get_if<rhi::PresentedTarget>(&outcome)) {
            if (presented->width == 0 || presented->height == 0) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Presented supplemental target has zero extent",
                                         ErrorSubsystem::Editor);
            }
            if (impl_->ConsumeInjectedFailure(SupplementalFaultStage::Present)) {
                impl_->QueueFault(SupplementalFaultStage::Present, record->WindowRef()->Id(),
                                  target,
                                  Error(ErrorCode::BackendFailure,
                                        "Injected one-shot presentation-target present failure",
                                        ErrorSubsystem::Editor));
                impl_->RequestAuxiliaryRetirement(*record);
                continue;
            }
            if (record->presentationState ==
                AuxiliaryViewportPresentationState::AwaitingFirstPresent) {
                impl_->RevealAfterFirstPresent(*record);
            }
        } else if (const auto* notPresented = std::get_if<rhi::NotPresentedTarget>(&outcome)) {
            if (notPresented->reason == rhi::NotPresentedReason::SurfaceLost) {
                impl_->QueueFault(
                    SupplementalFaultStage::Present, record->WindowRef()->Id(), target,
                    Error(ErrorCode::BackendFailure,
                          "Auxiliary presentation surface was lost while presenting the target",
                          ErrorSubsystem::Editor));
                impl_->RequestAuxiliaryRetirement(*record);
            }
        } else if (const auto* failed = std::get_if<rhi::FailedPresentationTarget>(&outcome)) {
            impl_->QueueFault(SupplementalFaultStage::Present, record->WindowRef()->Id(), target,
                              failed->failure);
            impl_->RequestAuxiliaryRetirement(*record);
        }
    }
    return impl_->CheckFatal();
}

auto ImGuiViewportOwner::TakeFaults() -> Result<std::vector<SupplementalFault>> {
    if (!impl_->initialized) {
        return Result<std::vector<SupplementalFault>>::Err(ErrorCode::NotInitialized,
                                                           "ImGuiViewportBackend not initialized",
                                                           ErrorSubsystem::Editor);
    }
    auto result = std::move(impl_->faults);
    impl_->faults.clear();
    return Result<std::vector<SupplementalFault>>::Ok(std::move(result));
}

auto ImGuiViewportOwner::GetDiagnostics() const -> Result<SupplementalDiagnostics> {
    if (!IsRequired()) {
        return Result<SupplementalDiagnostics>::Err(
            ErrorCode::InvalidState,
            "Supplemental presentation diagnostics require Required policy",
            ErrorSubsystem::Editor);
    }
    SupplementalDiagnostics diagnostics{};
    diagnostics.managedAuxiliaryWindowBudget = impl_->budget.maxManagedAuxiliaryWindows;
    diagnostics.faultQueueBudget = impl_->budget.maxQueuedFaults;
    diagnostics.queuedFaults = impl_->faults.size();
    diagnostics.retiringWindowLeases = impl_->retiringWindows.size();
    diagnostics.stickyFatalError = impl_->fatalError.has_value();
    for (const auto& [id, record] : impl_->records) {
        (void)id;
        if (record == nullptr || record->borrowed) {
            continue;
        }
        ++diagnostics.liveAuxiliaryWindows;
        if (record->target.IsValid()) {
            ++diagnostics.liveAuxiliaryPresentationTargets;
        }
        if (record->retirementTicket.has_value()) {
            ++diagnostics.pendingRetirementTickets;
        }
    }
    for (const auto& retiring : impl_->retiringWindows) {
        if (retiring.ticket.has_value()) {
            ++diagnostics.pendingRetirementTickets;
        }
        if (retiring.unreleasedTarget.IsValid()) {
            ++diagnostics.unreleasedRetiringTargets;
        }
    }
    return Result<SupplementalDiagnostics>::Ok(diagnostics);
}

auto ImGuiViewportOwner::ServiceRetirements(rhi::PresentationRetirementServiceMode mode)
    -> Result<void> {
    if (!IsRequired()) {
        return Result<void>::Ok();
    }
    for (auto& retiring : impl_->retiringWindows) {
        if (!retiring.retirementBegan) {
            auto begin = retiring.window.BeginRetirement();
            if (begin.IsErr()) {
                return duct::PropagateError(std::move(begin).TakeError(),
                                            "Retry supplemental Window retirement");
            }
            retiring.retirementBegan = true;
            auto report = std::move(begin).Unwrap();
            if (report.nativeHideFailure.has_value()) {
                const std::optional<rhi::PresentationTargetHandle> target =
                    retiring.unreleasedTarget.IsValid()
                        ? std::optional<rhi::PresentationTargetHandle>{retiring.unreleasedTarget}
                        : std::nullopt;
                impl_->QueueFault(SupplementalFaultStage::Retirement, retiring.windowId, target,
                                  std::move(*report.nativeHideFailure));
            }
        }
        if (retiring.unreleasedTarget.IsValid() && !retiring.ticket.has_value()) {
            auto released = impl_->device->ReleasePresentationTarget(retiring.unreleasedTarget);
            if (released.IsErr()) {
                return duct::PropagateError(std::move(released).TakeError(),
                                            "Retry supplemental target release");
            }
            retiring.ticket = released.Unwrap();
            retiring.unreleasedTarget.Reset();
        }
    }
    auto service = impl_->device->ServicePresentationRetirements(mode);
    if (service.IsErr()) {
        return Result<void>::Err(std::move(service).TakeError());
    }
    if (service.Unwrap().presentQueueDrainRequired &&
        mode == rhi::PresentationRetirementServiceMode::AllowPresentQueueDrain) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "RHI still requires a present-queue drain after an explicitly allowed drain",
            ErrorSubsystem::Editor);
    }
    for (auto iterator = impl_->retiringWindows.begin();
         iterator != impl_->retiringWindows.end();) {
        bool retired = !iterator->ticket.has_value();
        if (iterator->ticket.has_value()) {
            auto query = impl_->device->IsPresentationTargetRetired(*iterator->ticket);
            if (query.IsErr()) {
                return Result<void>::Err(std::move(query).TakeError());
            }
            retired = query.Unwrap();
        }
        if (retired && iterator->retirementBegan) {
            iterator = impl_->retiringWindows.erase(iterator);
        } else {
            ++iterator;
        }
    }
    return impl_->CheckFatal();
}

} // namespace duct::imgui_backend
