#include "engine/ui/dgui/dgui_auxiliary_host_window.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/hash/fnv1a.h"
#include "engine/ui/dgui/internal/dgui_context_internal.h"
#include "engine/ui/dgui/internal/dgui_native_style.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <utility>

namespace duct::dgui {

namespace {

[[nodiscard]] auto IsFinite(Vec2 value) noexcept -> bool {
    return std::isfinite(value.x) && std::isfinite(value.y);
}

[[nodiscard]] auto NativeRect(const ImRect& rect) noexcept -> Rect {
    return Rect{
        .min = {.x = rect.Min.x, .y = rect.Min.y},
        .max = {.x = rect.Max.x, .y = rect.Max.y},
    };
}

} // namespace

auto ValidateAuxiliaryHostWindowDesc(const AuxiliaryHostWindowDesc& desc) -> Result<void> {
    if (desc.stableId.empty() || desc.title.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI auxiliary host requires stable identity and title",
                                 ErrorSubsystem::Editor);
    }
    if (!IsFinite(desc.initialPosition) || !IsFinite(desc.initialSize) ||
        !IsFinite(desc.minimumSize) || !std::isfinite(desc.chromeInset)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI auxiliary host geometry must be finite",
                                 ErrorSubsystem::Editor);
    }
    if (desc.initialSize.x <= 0.0F || desc.initialSize.y <= 0.0F || desc.minimumSize.x <= 0.0F ||
        desc.minimumSize.y <= desc.chromeInset || desc.chromeInset <= 0.0F) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "DGUI auxiliary host requires positive initial/minimum size and a fitting chrome inset",
            ErrorSubsystem::Editor);
    }
    if (desc.requestedPlacement.has_value()) {
        const auto& rect = *desc.requestedPlacement;
        if (!IsFinite(rect.min) || !IsFinite(rect.max) || rect.Width() < desc.minimumSize.x ||
            rect.Height() < desc.minimumSize.y) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Auxiliary host placement must satisfy its minimum size",
                                     ErrorSubsystem::Editor);
        }
    }
    return Result<void>::Ok();
}

AuxiliaryHostWindowScope::~AuxiliaryHostWindowScope() {
    if (!active_) {
        return;
    }
    if (context_ == nullptr || !context_->IsActive()) {
        context_ = nullptr;
        semanticScopeId_ = 0;
        result_ = {};
        active_ = false;
        return;
    }
    const Context* context = context_;
    auto ended = End();
    if (ended.IsErr()) {
        detail::ContextAccess::RecordScopeCleanupFailure(
            *context, Result<void>::Err(std::move(ended).TakeError()));
    }
}

AuxiliaryHostWindowScope::AuxiliaryHostWindowScope(AuxiliaryHostWindowScope&& other) noexcept
    : context_(other.context_), semanticScopeId_(other.semanticScopeId_), result_(other.result_),
      active_(other.active_) {
    other.context_ = nullptr;
    other.semanticScopeId_ = 0;
    other.result_ = {};
    other.active_ = false;
}

auto AuxiliaryHostWindowScope::operator=(AuxiliaryHostWindowScope&& other) noexcept
    -> AuxiliaryHostWindowScope& {
    if (this == &other) {
        return *this;
    }
    if (active_) {
        if (context_ == nullptr || !context_->IsActive()) {
            context_ = nullptr;
            semanticScopeId_ = 0;
            result_ = {};
            active_ = false;
        } else {
            const Context* context = context_;
            auto ended = End();
            if (ended.IsErr()) {
                detail::ContextAccess::RecordScopeCleanupFailure(
                    *context, Result<void>::Err(std::move(ended).TakeError()));
            }
        }
    }
    context_ = other.context_;
    semanticScopeId_ = other.semanticScopeId_;
    result_ = other.result_;
    active_ = other.active_;
    other.context_ = nullptr;
    other.semanticScopeId_ = 0;
    other.result_ = {};
    other.active_ = false;
    return *this;
}

auto AuxiliaryHostWindowScope::Begin(const Context& context, const AuxiliaryHostWindowDesc& desc)
    -> Result<AuxiliaryHostWindowScope> {
    if (!context.IsActive() || ImGui::GetCurrentContext() == nullptr) {
        return Result<AuxiliaryHostWindowScope>::Err(ErrorCode::InvalidState,
                                                     "DGUI auxiliary host requires an active frame",
                                                     ErrorSubsystem::Editor);
    }
    DUCT_TRY(ValidateAuxiliaryHostWindowDesc(desc));

    ImGuiWindowClass windowClass{};
    const std::uint64_t stableHash = core::Fnv1a64HashStringBytes(desc.stableId);
    windowClass.ClassId =
        static_cast<ImGuiID>(stableHash ^ static_cast<std::uint32_t>(stableHash >> 32U));
    windowClass.DockingAllowUnclassed = false;
    windowClass.ParentViewportId = ImGui::GetMainViewport()->ID;
    windowClass.ViewportFlagsOverrideSet = ImGuiViewportFlags_NoAutoMerge |
                                           ImGuiViewportFlags_NoDecoration |
                                           ImGuiViewportFlags_NoTaskBarIcon;
    windowClass.ViewportFlagsOverrideClear = ImGuiViewportFlags_TopMost;
    ImGui::SetNextWindowClass(&windowClass);
    ImGui::SetNextWindowPos(ImVec2{desc.initialPosition.x, desc.initialPosition.y},
                            ImGuiCond_FirstUseEver);
    const ImVec2 initialSize{(std::max)(desc.initialSize.x, desc.minimumSize.x),
                             (std::max)(desc.initialSize.y, desc.minimumSize.y)};
    ImGui::SetNextWindowSize(initialSize, ImGuiCond_FirstUseEver);
    if (desc.requestedPlacement.has_value()) {
        const auto& rect = *desc.requestedPlacement;
        ImGui::SetNextWindowPos({rect.min.x, rect.min.y}, ImGuiCond_Always);
        ImGui::SetNextWindowSize({rect.Width(), rect.Height()}, ImGuiCond_Always);
    }
    const float maximum = (std::numeric_limits<float>::max)();
    ImGui::SetNextWindowSizeConstraints(ImVec2{desc.minimumSize.x, desc.minimumSize.y},
                                        ImVec2{maximum, maximum});

    constexpr ImGuiWindowFlags kFlags =
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoScrollbar |
        ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoDocking;
    const auto nativeStyleToken = detail::PushNativeAuxiliaryHostStyle();
    bool nativeOpen = true;
    const std::string label = std::string(desc.title) + "###" + std::string(desc.stableId);
    const bool visible = ImGui::Begin(label.c_str(), &nativeOpen, kFlags);
    detail::PopNativeStyle(nativeStyleToken);

    auto registered = context.RegisterSemanticScope(SemanticScopeKind::AuxiliaryHostWindow, true);
    if (registered.IsErr()) {
        ImGui::End();
        return Result<AuxiliaryHostWindowScope>::Err(std::move(registered).TakeError());
    }

    ImGuiWindow* window = ImGui::GetCurrentWindow();
    ImGuiViewport* viewport = window != nullptr ? window->Viewport : nullptr;
    if (window == nullptr || viewport == nullptr || viewport->ID == 0 ||
        !std::isfinite(viewport->DpiScale) || viewport->DpiScale <= 0.0F ||
        window->Size.x <= 0.0F || window->Size.y <= desc.chromeInset) {
        auto closed = context.CloseSemanticScope(registered.Unwrap(),
                                                 SemanticScopeKind::AuxiliaryHostWindow, true);
        ImGui::End();
        if (closed.IsErr()) {
            return Result<AuxiliaryHostWindowScope>::Err(std::move(closed).TakeError());
        }
        return Result<AuxiliaryHostWindowScope>::Err(
            ErrorCode::InvalidState,
            "DGUI auxiliary host did not resolve a valid platform viewport",
            ErrorSubsystem::Editor);
    }

    const Rect windowRect = NativeRect(window->Rect());
    AuxiliaryHostWindowScope scope;
    scope.context_ = &context;
    scope.semanticScopeId_ = registered.Unwrap();
    scope.result_ = AuxiliaryHostWindowResult{
        .visible = visible && !window->Hidden && !window->Collapsed,
        .focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows),
        .closeRequested = !nativeOpen || viewport->PlatformRequestClose,
        .platformWindowReady = viewport->PlatformHandle != nullptr,
        .platformViewport = PlatformViewportId{viewport->ID},
        .dpiScale = viewport->DpiScale,
        .windowRect = windowRect,
        .chromeRect = {.min = windowRect.min,
                       .max = {.x = windowRect.max.x, .y = windowRect.min.y + desc.chromeInset}},
        .contentRect = {.min = {.x = windowRect.min.x, .y = windowRect.min.y + desc.chromeInset},
                        .max = windowRect.max},
    };
    scope.active_ = true;
    const auto* nativeViewport = static_cast<const ImGuiViewportP*>(viewport);
    scope.result_.platformPlacementSynchronized =
        viewport->PlatformHandle != nullptr && nativeViewport->LastPlatformPos.x == window->Pos.x &&
        nativeViewport->LastPlatformPos.y == window->Pos.y &&
        nativeViewport->LastPlatformSize.x == window->Size.x &&
        nativeViewport->LastPlatformSize.y == window->Size.y;
    const auto& monitors = ImGui::GetPlatformIO().Monitors;
    const int monitorIndex = nativeViewport->PlatformMonitor;
    if (monitorIndex >= 0 && monitorIndex < monitors.Size) {
        const auto& monitor = monitors[monitorIndex];
        scope.result_.monitorWorkArea = Rect{.min = {monitor.WorkPos.x, monitor.WorkPos.y},
                                             .max = {monitor.WorkPos.x + monitor.WorkSize.x,
                                                     monitor.WorkPos.y + monitor.WorkSize.y}};
    }
    return Result<AuxiliaryHostWindowScope>::Ok(std::move(scope));
}

auto AuxiliaryHostWindowScope::End() -> Result<AuxiliaryHostWindowResult> {
    if (!active_ || context_ == nullptr || !context_->IsActive() ||
        ImGui::GetCurrentContext() == nullptr) {
        return Result<AuxiliaryHostWindowResult>::Err(
            ErrorCode::InvalidState, "AuxiliaryHostWindowScope::End called without an active scope",
            ErrorSubsystem::Editor);
    }
    ImGui::End();
    auto closed = context_->CloseSemanticScope(semanticScopeId_,
                                               SemanticScopeKind::AuxiliaryHostWindow, true);
    const auto result = result_;
    context_ = nullptr;
    semanticScopeId_ = 0;
    result_ = {};
    active_ = false;
    if (closed.IsErr()) {
        return Result<AuxiliaryHostWindowResult>::Err(std::move(closed).TakeError());
    }
    return Result<AuxiliaryHostWindowResult>::Ok(result);
}

} // namespace duct::dgui
