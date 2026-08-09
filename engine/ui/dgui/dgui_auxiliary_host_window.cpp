#include "engine/ui/dgui/dgui_auxiliary_host_window.h"

#include "engine/core/error/error_code.h"
#include "engine/core/hash/fnv1a.h"
#include "engine/ui/dgui/internal/dgui_native_style.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <cmath>
#include <cstdint>
#include <exception>
#include <string>
#include <utility>

namespace duct::dgui {

namespace {

[[nodiscard]] auto IsFinite(DguiVec2 value) noexcept -> bool {
    return std::isfinite(value.x) && std::isfinite(value.y);
}

[[nodiscard]] auto NativeRect(const ImRect& rect) noexcept -> DguiRect {
    return DguiRect{
        .min = {.x = rect.Min.x, .y = rect.Min.y},
        .max = {.x = rect.Max.x, .y = rect.Max.y},
    };
}

} // namespace

auto ValidateDguiAuxiliaryHostWindowDesc(const DguiAuxiliaryHostWindowDesc& desc) -> Result<void> {
    if (desc.stableId.empty() || desc.title.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI auxiliary host requires stable identity and title",
                                 ErrorSubsystem::Editor);
    }
    if (!IsFinite(desc.initialPosition) || !IsFinite(desc.initialSize) ||
        !std::isfinite(desc.chromeInset)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI auxiliary host geometry must be finite",
                                 ErrorSubsystem::Editor);
    }
    if (desc.initialSize.x <= 0.0F || desc.initialSize.y <= 0.0F || desc.chromeInset <= 0.0F ||
        desc.chromeInset >= desc.initialSize.y) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "DGUI auxiliary host requires positive size and a fitting chrome inset",
            ErrorSubsystem::Editor);
    }
    switch (desc.taskbarMode) {
    case DguiAuxiliaryHostTaskbarMode::Normal:
    case DguiAuxiliaryHostTaskbarMode::Utility:
        return Result<void>::Ok();
    }
    return Result<void>::Err(ErrorCode::InvalidData, "DGUI auxiliary host taskbar mode is invalid",
                             ErrorSubsystem::Editor);
}

DguiAuxiliaryHostWindowScope::~DguiAuxiliaryHostWindowScope() {
    if (!active_) {
        return;
    }
    auto ended = End();
    if (ended.IsErr()) {
        std::terminate();
    }
}

DguiAuxiliaryHostWindowScope::DguiAuxiliaryHostWindowScope(
    DguiAuxiliaryHostWindowScope&& other) noexcept
    : context_(other.context_), semanticScopeId_(other.semanticScopeId_), result_(other.result_),
      active_(other.active_) {
    other.context_ = nullptr;
    other.semanticScopeId_ = 0;
    other.result_ = {};
    other.active_ = false;
}

auto DguiAuxiliaryHostWindowScope::operator=(DguiAuxiliaryHostWindowScope&& other) noexcept
    -> DguiAuxiliaryHostWindowScope& {
    if (this == &other) {
        return *this;
    }
    if (active_) {
        auto ended = End();
        if (ended.IsErr()) {
            std::terminate();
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

auto DguiAuxiliaryHostWindowScope::Begin(const DguiContext& context,
                                         const DguiAuxiliaryHostWindowDesc& desc)
    -> Result<DguiAuxiliaryHostWindowScope> {
    if (!context.IsActive() || ImGui::GetCurrentContext() == nullptr) {
        return Result<DguiAuxiliaryHostWindowScope>::Err(
            ErrorCode::InvalidState, "DGUI auxiliary host requires an active frame",
            ErrorSubsystem::Editor);
    }
    auto validation = ValidateDguiAuxiliaryHostWindowDesc(desc);
    if (validation.IsErr()) {
        return Result<DguiAuxiliaryHostWindowScope>::Err(std::move(validation).TakeError());
    }

    ImGuiWindowClass windowClass{};
    const std::uint64_t stableHash = core::Fnv1a64HashStringBytes(desc.stableId);
    windowClass.ClassId =
        static_cast<ImGuiID>(stableHash ^ static_cast<std::uint32_t>(stableHash >> 32U));
    windowClass.DockingAllowUnclassed = false;
    windowClass.ViewportFlagsOverrideSet =
        ImGuiViewportFlags_NoAutoMerge | ImGuiViewportFlags_NoDecoration;
    if (desc.taskbarMode == DguiAuxiliaryHostTaskbarMode::Utility) {
        windowClass.ViewportFlagsOverrideSet |= ImGuiViewportFlags_NoTaskBarIcon;
    }
    ImGui::SetNextWindowClass(&windowClass);
    ImGui::SetNextWindowPos(ImVec2{desc.initialPosition.x, desc.initialPosition.y},
                            ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2{desc.initialSize.x, desc.initialSize.y},
                             ImGuiCond_FirstUseEver);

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

    auto registered =
        context.RegisterSemanticScope(DguiSemanticScopeKind::AuxiliaryHostWindow, true);
    if (registered.IsErr()) {
        ImGui::End();
        return Result<DguiAuxiliaryHostWindowScope>::Err(std::move(registered).TakeError());
    }

    ImGuiWindow* window = ImGui::GetCurrentWindow();
    ImGuiViewport* viewport = window != nullptr ? window->Viewport : nullptr;
    if (window == nullptr || viewport == nullptr || viewport->ID == 0 ||
        !std::isfinite(viewport->DpiScale) || viewport->DpiScale <= 0.0F ||
        window->Size.x <= 0.0F || window->Size.y <= desc.chromeInset) {
        auto closed = context.CloseSemanticScope(registered.Unwrap(),
                                                 DguiSemanticScopeKind::AuxiliaryHostWindow, true);
        ImGui::End();
        if (closed.IsErr()) {
            return Result<DguiAuxiliaryHostWindowScope>::Err(std::move(closed).TakeError());
        }
        return Result<DguiAuxiliaryHostWindowScope>::Err(
            ErrorCode::InvalidState,
            "DGUI auxiliary host did not resolve a valid platform viewport",
            ErrorSubsystem::Editor);
    }

    const DguiRect windowRect = NativeRect(window->Rect());
    DguiAuxiliaryHostWindowScope scope;
    scope.context_ = &context;
    scope.semanticScopeId_ = registered.Unwrap();
    scope.result_ = DguiAuxiliaryHostWindowResult{
        .visible = visible && !window->Hidden && !window->Collapsed,
        .focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows),
        .closeRequested = !nativeOpen || viewport->PlatformRequestClose,
        .platformWindowReady = viewport->PlatformHandle != nullptr,
        .platformViewport = DguiPlatformViewportId{viewport->ID},
        .dpiScale = viewport->DpiScale,
        .windowRect = windowRect,
        .chromeRect = {.min = windowRect.min,
                       .max = {.x = windowRect.max.x, .y = windowRect.min.y + desc.chromeInset}},
        .contentRect = {.min = {.x = windowRect.min.x, .y = windowRect.min.y + desc.chromeInset},
                        .max = windowRect.max},
    };
    scope.active_ = true;
    return Result<DguiAuxiliaryHostWindowScope>::Ok(std::move(scope));
}

auto DguiAuxiliaryHostWindowScope::End() -> Result<DguiAuxiliaryHostWindowResult> {
    if (!active_ || context_ == nullptr || !context_->IsActive() ||
        ImGui::GetCurrentContext() == nullptr) {
        return Result<DguiAuxiliaryHostWindowResult>::Err(
            ErrorCode::InvalidState,
            "DguiAuxiliaryHostWindowScope::End called without an active scope",
            ErrorSubsystem::Editor);
    }
    ImGui::End();
    auto closed = context_->CloseSemanticScope(semanticScopeId_,
                                               DguiSemanticScopeKind::AuxiliaryHostWindow, true);
    const auto result = result_;
    context_ = nullptr;
    semanticScopeId_ = 0;
    result_ = {};
    active_ = false;
    if (closed.IsErr()) {
        return Result<DguiAuxiliaryHostWindowResult>::Err(std::move(closed).TakeError());
    }
    return Result<DguiAuxiliaryHostWindowResult>::Ok(result);
}

} // namespace duct::dgui
