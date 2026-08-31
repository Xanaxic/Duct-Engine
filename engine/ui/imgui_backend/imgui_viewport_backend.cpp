#include "imgui_viewport_backend.h"

#include "imgui_backend_fault_injection_internal.h"
#include "imgui_viewport_owner_internal.h"
#include "imgui_viewport_pointer_state_internal.h"

#include <utility>

namespace duct::imgui_backend {

ImGuiViewportBackend::ImGuiViewportBackend() noexcept
    : owner_(std::make_unique<ImGuiViewportOwner>()) {}

ImGuiViewportBackend::~ImGuiViewportBackend() = default;

auto ImGuiViewportBackend::SharedPlatformState() noexcept -> detail::ImGuiPlatformBackendUserData* {
    return owner_->SharedPlatformState();
}

auto ImGuiViewportBackend::Initialize(ImGuiContext* context, const ImGuiBackendDesc& desc)
    -> Result<void> {
    return owner_->Initialize(context, desc);
}

void ImGuiViewportBackend::Shutdown() noexcept {
    owner_->Shutdown();
}

bool ImGuiViewportBackend::IsRequired() const noexcept {
    return owner_->IsRequired();
}

auto ImGuiViewportBackend::QueryPlatformViewport(ImGuiPlatformViewportId viewport) const
    -> Result<ImGuiPlatformViewportInfo> {
    return owner_->QueryPlatformViewport(viewport);
}

auto ImGuiViewportBackend::ConfigureToolWindow(
    ImGuiPlatformViewportId viewport, const platform::WindowSizeConstraints& sizeConstraints)
    -> Result<platform::WindowChromeCapabilities> {
    return owner_->ConfigureToolWindow(viewport, sizeConstraints);
}

auto ImGuiViewportBackend::SubmitPlatformViewportHitTest(ImGuiPlatformViewportId viewport,
                                                         platform::WindowHitTestProvider provider)
    -> Result<void> {
    return owner_->SubmitPlatformViewportHitTest(viewport, std::move(provider));
}

auto ImGuiViewportBackend::MinimizePlatformViewport(ImGuiPlatformViewportId viewport)
    -> Result<void> {
    return owner_->MinimizePlatformViewport(viewport);
}

auto ImGuiViewportBackend::MaximizeOrRestorePlatformViewport(ImGuiPlatformViewportId viewport)
    -> Result<void> {
    return owner_->MaximizeOrRestorePlatformViewport(viewport);
}

auto ImGuiViewportBackend::ArmFailureInjection(SupplementalPresentationFaultStage stage)
    -> Result<void> {
    return owner_->ArmFailureInjection(stage);
}

auto ImGuiViewportBackend::PendingFailureInjection() const
    -> Result<std::optional<SupplementalPresentationFaultStage>> {
    return owner_->PendingFailureInjection();
}

auto detail::ImGuiBackendFaultInjectionAccess::ArmOneShot(ImGuiViewportBackend& backend,
                                                          SupplementalPresentationFaultStage stage)
    -> Result<void> {
    return backend.ArmFailureInjection(stage);
}

auto detail::ImGuiBackendFaultInjectionAccess::PendingOneShot(const ImGuiViewportBackend& backend)
    -> Result<std::optional<SupplementalPresentationFaultStage>> {
    return backend.PendingFailureInjection();
}

auto ImGuiViewportBackend::ProcessEvent(const platform::Event& event) -> Result<void> {
    return owner_->ProcessEvent(event);
}

auto ImGuiViewportBackend::UpdatePointerState(ImGuiPlatformInput& input,
                                              platform::Window& primaryWindow) -> Result<void> {
    return owner_->UpdatePointerState(input, primaryWindow);
}

auto detail::ImGuiViewportPointerStateAccess::ApplySampledPointerState(
    ImGuiViewportBackend& backend, ImGuiPlatformInput& input, platform::Window& primaryWindow,
    platform::DesktopLogicalPosition position, std::optional<platform::WindowId> hoveredWindow)
    -> Result<void> {
    return backend.owner_->ApplySampledPointerState(input, primaryWindow, position, hoveredWindow);
}

auto ImGuiViewportBackend::UpdateImeState(platform::Window& primaryWindow) -> Result<void> {
    return owner_->UpdateImeState(primaryWindow);
}

auto ImGuiViewportBackend::UpdateAfterRender() -> Result<void> {
    return owner_->UpdateAfterRender();
}

auto ImGuiViewportBackend::CollectRenderData(
    std::span<const rhi::AcquiredPresentationTarget> acquired) const
    -> Result<std::vector<ViewportRenderData>> {
    return owner_->CollectRenderData(acquired);
}

bool ImGuiViewportBackend::OwnsSupplementalWindow(platform::WindowId window) const noexcept {
    return owner_->OwnsSupplementalWindow(window);
}

auto ImGuiViewportBackend::CollectPresentationTargets() const
    -> Result<std::vector<rhi::PresentationTargetHandle>> {
    return owner_->CollectPresentationTargets();
}

auto ImGuiViewportBackend::ProcessFrameReport(const SupplementalPresentationFrameReportView& report)
    -> Result<void> {
    return owner_->ProcessFrameReport(report);
}

auto ImGuiViewportBackend::TakeFaults() -> Result<std::vector<SupplementalPresentationFault>> {
    return owner_->TakeFaults();
}

auto ImGuiViewportBackend::GetDiagnostics() const -> Result<SupplementalPresentationDiagnostics> {
    return owner_->GetDiagnostics();
}

auto ImGuiViewportBackend::ServiceRetirements(rhi::PresentationRetirementServiceMode mode)
    -> Result<void> {
    return owner_->ServiceRetirements(mode);
}

} // namespace duct::imgui_backend
