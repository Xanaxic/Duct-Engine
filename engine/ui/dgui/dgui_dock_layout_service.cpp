#include "engine/ui/dgui/dgui_dock_layout_service.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_dock_runtime.h"
#include "engine/ui/dgui/dgui_frame.h"
#include "engine/ui/dgui/internal/dgui_native_window.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace duct::dgui {

namespace {

struct NativeDockspaceRecord {
    ImGuiContext* context = nullptr;
    std::uint64_t runtimeGeneration = 0;
    std::uint64_t hostFrameSerial = 0;
    ImGuiID nativeId = 0;
    std::string stableId;
    DguiVec2 size{};
    bool submitted = false;
};

struct PendingDockLayout {
    ImGuiContext* context = nullptr;
    std::uint64_t runtimeGeneration = 0;
    std::vector<DguiDockPanelPlacement> panels;
};

[[nodiscard]] auto ValidateDockspaceDesc(const DguiDockspaceDesc& desc) -> Result<void> {
    if (desc.stableId.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData, "DGUI dockspace requires a stable ID",
                                 duct::ErrorSubsystem::Editor);
    }
    if (!std::isfinite(desc.size.x) || !std::isfinite(desc.size.y) || desc.size.x <= 0.0F ||
        desc.size.y <= 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI dockspace size must be positive and finite",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateActiveDockingContext(const DguiContext& context) -> Result<void> {
    if (!context.IsActive() || ImGui::GetCurrentContext() == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI dock layout requires an active frame context",
                                 duct::ErrorSubsystem::Editor);
    }
    if (!detail::HasActiveNativeWindow()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "DGUI dock layout requires an active window",
                                 duct::ErrorSubsystem::Editor);
    }
    if ((ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_DockingEnable) == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI dock layout requires Dear ImGui docking to be enabled",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateNativeContext() -> Result<void> {
    if (ImGui::GetCurrentContext() == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI dock layout requires a native context",
                                 duct::ErrorSubsystem::Editor);
    }
    if ((ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_DockingEnable) == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI dock layout requires Dear ImGui docking to be enabled",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidatePlacements(std::span<const DguiDockPanelPlacement> panels)
    -> Result<void> {
    std::unordered_set<std::string_view> stableIds;
    stableIds.reserve(panels.size());
    for (const auto& panel : panels) {
        if (panel.stablePanelId.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "DGUI dock panel placement requires a stable panel ID",
                                     duct::ErrorSubsystem::Editor);
        }
        if (!stableIds.insert(panel.stablePanelId).second) {
            return Result<void>::Err(
                ErrorCode::AlreadyExists,
                "DGUI dock panel placements contain a duplicate stable panel ID",
                duct::ErrorSubsystem::Editor);
        }
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateLayoutPayload(const DguiDockLayoutBlob& blob) -> Result<void> {
    if (blob.nativePayload.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI dock layout blob has an empty native payload",
                                 duct::ErrorSubsystem::Editor);
    }
    if (blob.nativePayload.find('\0') != std::string::npos) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI dock layout blob contains an embedded NUL byte",
                                 duct::ErrorSubsystem::Editor);
    }
    if (blob.nativePayload.find("[Docking][Data]") == std::string::npos) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI dock layout blob is missing Dear ImGui docking data",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto BuildDockLayout(ImGuiID dockspaceId, DguiVec2 size,
                                   std::span<const DguiDockPanelPlacement> panels) -> Result<void> {
    auto placements = ValidatePlacements(panels);
    if (placements.IsErr()) {
        return placements;
    }
    if (dockspaceId == 0 || !std::isfinite(size.x) || !std::isfinite(size.y) || size.x <= 0.0F ||
        size.y <= 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI dock layout requires a valid dockspace and size",
                                 duct::ErrorSubsystem::Editor);
    }

    ImGui::DockBuilderRemoveNode(dockspaceId);
    ImGui::DockBuilderAddNode(dockspaceId, ImGuiDockNodeFlags_DockSpace);
    ImGui::DockBuilderSetNodeSize(dockspaceId, ImVec2{size.x, size.y});

    ImGuiID centerId = dockspaceId;
    ImGuiID leftId = 0;
    ImGuiID rightId = 0;
    ImGuiID bottomId = 0;

    const auto hasPlacement = [panels](DguiDockPlacement placement) {
        for (const auto& panel : panels) {
            if (panel.open && panel.placement == placement) {
                return true;
            }
        }
        return false;
    };

    // Known ImGui host lock: native docking topology stays behind DGUI; see dgui.md.
    if (hasPlacement(DguiDockPlacement::Left)) {
        ImGui::DockBuilderSplitNode(centerId, ImGuiDir_Left, 0.22F, &leftId, &centerId);
    }
    if (hasPlacement(DguiDockPlacement::Right)) {
        ImGui::DockBuilderSplitNode(centerId, ImGuiDir_Right, 0.26F, &rightId, &centerId);
    }
    if (hasPlacement(DguiDockPlacement::Bottom)) {
        ImGui::DockBuilderSplitNode(centerId, ImGuiDir_Down, 0.28F, &bottomId, &centerId);
    }

    for (const auto& panel : panels) {
        if (!panel.open || panel.placement == DguiDockPlacement::Floating) {
            continue;
        }
        ImGuiID targetId = centerId;
        switch (panel.placement) {
        case DguiDockPlacement::Center:
            targetId = centerId;
            break;
        case DguiDockPlacement::Left:
            targetId = leftId;
            break;
        case DguiDockPlacement::Right:
            targetId = rightId;
            break;
        case DguiDockPlacement::Bottom:
            targetId = bottomId;
            break;
        case DguiDockPlacement::Floating:
            continue;
        }
        if (targetId == 0) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "DGUI dock layout did not create a requested placement node",
                                     duct::ErrorSubsystem::Editor);
        }
        ImGui::DockBuilderDockWindow(panel.stablePanelId.c_str(), targetId);
    }

    ImGui::DockBuilderFinish(dockspaceId);
    return Result<void>::Ok();
}

[[nodiscard]] auto SubmitLegacyDockspace(DguiDockRuntime& runtime, const DguiContext& context,
                                         const DguiDockspaceDesc& desc) -> Result<void> {
    const DguiDockHostId hostId{HashStableId(desc.stableId)};
    auto host = runtime.BeginHost(context, DguiDockHostDesc{
                                               .id = hostId,
                                               .stableId = desc.stableId,
                                               .size = desc.size,
                                               .topology = DguiDockTopologySnapshot{.host = hostId},
                                               .topologyRevision = 1,
                                               .initializeNativeTopology = false,
                                               .captureTopology = false,
                                           });
    if (host.IsErr()) {
        return Result<void>::Err(std::move(host).TakeError());
    }
    return host.Unwrap().End();
}

} // namespace

struct DguiDockLayoutService::Impl {
    std::uint64_t nextHandle = 1;
    ImGuiContext* activeContext = nullptr;
    std::uint64_t activeRuntimeGeneration = 0;
    std::uint64_t activeHostFrameSerial = 0;
    std::unordered_map<std::uint64_t, NativeDockspaceRecord> dockspaces;
    std::unordered_map<ImGuiID, PendingDockLayout> pendingLayouts;
    DguiDockRuntime compatibilityRuntime;
};

DguiDockLayoutService::DguiDockLayoutService() : impl_(std::make_unique<Impl>()) {}
DguiDockLayoutService::~DguiDockLayoutService() = default;
DguiDockLayoutService::DguiDockLayoutService(DguiDockLayoutService&&) noexcept = default;
auto DguiDockLayoutService::operator=(DguiDockLayoutService&&) noexcept
    -> DguiDockLayoutService& = default;

auto DguiDockLayoutService::BeginDockspace(const DguiContext& context,
                                           const DguiDockspaceDesc& desc)
    -> Result<DguiDockspaceHandle> {
    auto validDesc = ValidateDockspaceDesc(desc);
    if (validDesc.IsErr()) {
        return Result<DguiDockspaceHandle>::Err(std::move(validDesc).TakeError());
    }
    auto validContext = ValidateActiveDockingContext(context);
    if (validContext.IsErr()) {
        return Result<DguiDockspaceHandle>::Err(std::move(validContext).TakeError());
    }
    if (!impl_) {
        impl_ = std::make_unique<Impl>();
    }

    const ImGuiID nativeId =
        ImGui::GetID(desc.stableId.data(), desc.stableId.data() + desc.stableId.size());
    if (nativeId == 0) {
        return Result<DguiDockspaceHandle>::Err(ErrorCode::InvalidData,
                                                "DGUI dockspace native ID resolved to zero",
                                                duct::ErrorSubsystem::Editor);
    }
    ImGuiContext* const nativeContext = ImGui::GetCurrentContext();
    if (impl_->activeContext != nativeContext ||
        impl_->activeRuntimeGeneration != context.runtimeGeneration_ ||
        impl_->activeHostFrameSerial != context.HostFrameSerial()) {
        impl_->dockspaces.clear();
        impl_->activeContext = nativeContext;
        impl_->activeRuntimeGeneration = context.runtimeGeneration_;
        impl_->activeHostFrameSerial = context.HostFrameSerial();
    }
    for (auto record = impl_->dockspaces.begin(); record != impl_->dockspaces.end();) {
        if (record->second.context == nativeContext && record->second.nativeId == nativeId) {
            record = impl_->dockspaces.erase(record);
        } else {
            ++record;
        }
    }

    const auto pending = impl_->pendingLayouts.find(nativeId);
    if (!desc.deferSubmissionForLayout && pending != impl_->pendingLayouts.end()) {
        if (pending->second.context == nativeContext &&
            pending->second.runtimeGeneration == context.runtimeGeneration_) {
            auto applied = BuildDockLayout(nativeId, desc.size, pending->second.panels);
            if (applied.IsErr()) {
                return Result<DguiDockspaceHandle>::Err(std::move(applied).TakeError());
            }
        }
        impl_->pendingLayouts.erase(pending);
    }

    if (!desc.deferSubmissionForLayout) {
        auto submitted = SubmitLegacyDockspace(impl_->compatibilityRuntime, context, desc);
        if (submitted.IsErr()) {
            return Result<DguiDockspaceHandle>::Err(std::move(submitted).TakeError());
        }
    }

    const std::uint64_t handleValue = impl_->nextHandle++;
    if (handleValue == 0) {
        return Result<DguiDockspaceHandle>::Err(ErrorCode::InvalidData,
                                                "DGUI dockspace handle generation overflowed",
                                                duct::ErrorSubsystem::Editor);
    }
    impl_->dockspaces.emplace(handleValue,
                              NativeDockspaceRecord{.context = ImGui::GetCurrentContext(),
                                                    .runtimeGeneration = context.runtimeGeneration_,
                                                    .hostFrameSerial = context.HostFrameSerial(),
                                                    .nativeId = nativeId,
                                                    .stableId = std::string(desc.stableId),
                                                    .size = desc.size,
                                                    .submitted = !desc.deferSubmissionForLayout});
    DguiDockspaceHandle handle;
    handle.value_ = handleValue;
    return Result<DguiDockspaceHandle>::Ok(handle);
}

auto DguiDockLayoutService::ApplyBuiltInLayout(const DguiContext& context,
                                               DguiDockspaceHandle dockspace,
                                               std::span<const DguiDockPanelPlacement> panels)
    -> Result<void> {
    if (!context.IsActive() || !dockspace.IsValid() || !impl_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI dock layout requires an active context and valid handle",
                                 duct::ErrorSubsystem::Editor);
    }
    auto record = impl_->dockspaces.find(dockspace.value_);
    if (record == impl_->dockspaces.end() || record->second.context != ImGui::GetCurrentContext() ||
        record->second.runtimeGeneration != context.runtimeGeneration_ ||
        record->second.hostFrameSerial != context.HostFrameSerial()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI dockspace handle belongs to another frame or generation",
                                 duct::ErrorSubsystem::Editor);
    }
    auto validPlacements = ValidatePlacements(panels);
    if (validPlacements.IsErr()) {
        return validPlacements;
    }
    if (record->second.submitted) {
        impl_->pendingLayouts[record->second.nativeId] = PendingDockLayout{
            .context = record->second.context,
            .runtimeGeneration = record->second.runtimeGeneration,
            .panels = std::vector<DguiDockPanelPlacement>(panels.begin(), panels.end()),
        };
        return Result<void>::Ok();
    }
    impl_->pendingLayouts.erase(record->second.nativeId);
    auto applied = BuildDockLayout(record->second.nativeId, record->second.size, panels);
    if (applied.IsErr()) {
        return applied;
    }
    auto submitted = SubmitLegacyDockspace(
        impl_->compatibilityRuntime, context,
        DguiDockspaceDesc{.stableId = record->second.stableId, .size = record->second.size});
    if (submitted.IsErr()) {
        return submitted;
    }
    record->second.submitted = true;
    return Result<void>::Ok();
}

auto DguiDockLayoutService::LoadLayout(const DguiDockLayoutBlob& blob) -> Result<void> {
    auto validContext = ValidateNativeContext();
    if (validContext.IsErr()) {
        return validContext;
    }
    auto validPayload = ValidateLayoutPayload(blob);
    if (validPayload.IsErr()) {
        return validPayload;
    }
    ImGui::LoadIniSettingsFromMemory(blob.nativePayload.c_str(),
                                     static_cast<std::size_t>(blob.nativePayload.size()));
    return Result<void>::Ok();
}

auto DguiDockLayoutService::SaveLayout() const -> Result<DguiDockLayoutBlob> {
    auto validContext = ValidateNativeContext();
    if (validContext.IsErr()) {
        return Result<DguiDockLayoutBlob>::Err(std::move(validContext).TakeError());
    }
    std::size_t size = 0;
    const char* payload = ImGui::SaveIniSettingsToMemory(&size);
    if (payload == nullptr || size == 0) {
        return Result<DguiDockLayoutBlob>::Err(ErrorCode::InvalidData,
                                               "DGUI dock layout has no native payload to save",
                                               duct::ErrorSubsystem::Editor);
    }
    DguiDockLayoutBlob blob{.nativePayload = std::string(payload, size)};
    auto validPayload = ValidateLayoutPayload(blob);
    if (validPayload.IsErr()) {
        return Result<DguiDockLayoutBlob>::Err(std::move(validPayload).TakeError());
    }
    ImGui::GetIO().WantSaveIniSettings = false;
    return Result<DguiDockLayoutBlob>::Ok(std::move(blob));
}

auto DguiDockLayoutService::ResetLayout(const DguiContext& context, DguiDockspaceHandle dockspace,
                                        std::span<const DguiDockPanelPlacement> panels)
    -> Result<void> {
    return ApplyBuiltInLayout(context, dockspace, panels);
}

} // namespace duct::dgui
