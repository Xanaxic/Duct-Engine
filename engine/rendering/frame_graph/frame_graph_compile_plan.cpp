#include "frame_graph_compile_plan.h"

#include "engine/rendering/frame_graph/frame_graph.h"

#include <algorithm>
#include <sstream>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace duct::frame_graph {

namespace {

[[nodiscard]] auto ValidateTextureDesc(const FrameGraphTextureDesc& desc, ResourceHandle handle)
    -> Result<void> {
    if (desc.width == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraph::Compile: texture resource " + std::to_string(handle) +
                                     " has zero width",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.height == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraph::Compile: texture resource " + std::to_string(handle) +
                                     " has zero height",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.format == rhi::Format::Undefined) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraph::Compile: texture resource " + std::to_string(handle) +
                                     " has undefined format",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto IsImportedKind(FrameGraphResourceKind kind) noexcept -> bool {
    return kind == FrameGraphResourceKind::ImportedPresentationTarget ||
           kind == FrameGraphResourceKind::ImportedTexture ||
           kind == FrameGraphResourceKind::ImportedBuffer;
}

[[nodiscard]] auto IsHistoryKind(FrameGraphResourceKind kind) noexcept -> bool {
    return kind == FrameGraphResourceKind::HistoryTexture ||
           kind == FrameGraphResourceKind::HistoryBuffer;
}

[[nodiscard]] auto IsTextureKind(FrameGraphResourceKind kind) noexcept -> bool {
    return kind == FrameGraphResourceKind::ImportedPresentationTarget ||
           kind == FrameGraphResourceKind::ImportedTexture ||
           kind == FrameGraphResourceKind::TransientTexture ||
           kind == FrameGraphResourceKind::HistoryTexture;
}

[[nodiscard]] auto IsBufferKind(FrameGraphResourceKind kind) noexcept -> bool {
    return kind == FrameGraphResourceKind::ImportedBuffer ||
           kind == FrameGraphResourceKind::TransientBuffer ||
           kind == FrameGraphResourceKind::HistoryBuffer ||
           kind == FrameGraphResourceKind::ScratchBuffer;
}

[[nodiscard]] auto IsWriteUse(FrameGraphUseKind kind) noexcept -> bool {
    return kind == FrameGraphUseKind::Write || kind == FrameGraphUseKind::ColorAttachment ||
           kind == FrameGraphUseKind::DepthAttachment ||
           kind == FrameGraphUseKind::AccelerationStructureBuild ||
           kind == FrameGraphUseKind::AccelerationStructureUpdate;
}

[[nodiscard]] auto IsReadUse(FrameGraphUseKind kind) noexcept -> bool {
    return kind == FrameGraphUseKind::Read || kind == FrameGraphUseKind::DepthReadAttachment ||
           kind == FrameGraphUseKind::AccelerationStructureRead;
}

[[nodiscard]] auto IsTextureInitialState(rhi::ResourceState state) noexcept -> bool {
    switch (state) {
    case rhi::ResourceState::Common:
    case rhi::ResourceState::Present:
    case rhi::ResourceState::CopySrc:
    case rhi::ResourceState::CopyDst:
    case rhi::ResourceState::ShaderRead:
    case rhi::ResourceState::ShaderWrite:
    case rhi::ResourceState::ColorAttachment:
    case rhi::ResourceState::DepthWrite:
    case rhi::ResourceState::DepthRead:
    case rhi::ResourceState::ResolveSrc:
    case rhi::ResourceState::ResolveDst:
        return true;
    case rhi::ResourceState::Undefined:
    case rhi::ResourceState::VertexBuffer:
    case rhi::ResourceState::IndexBuffer:
    case rhi::ResourceState::UniformBuffer:
    case rhi::ResourceState::AccelerationStructureBuild:
    case rhi::ResourceState::AccelerationStructureRead:
    case rhi::ResourceState::AccelerationStructureScratch:
        return false;
    }
    return false;
}

[[nodiscard]] auto IsBufferInitialState(rhi::ResourceState state) noexcept -> bool {
    switch (state) {
    case rhi::ResourceState::Common:
    case rhi::ResourceState::CopySrc:
    case rhi::ResourceState::CopyDst:
    case rhi::ResourceState::VertexBuffer:
    case rhi::ResourceState::IndexBuffer:
    case rhi::ResourceState::UniformBuffer:
    case rhi::ResourceState::ShaderRead:
    case rhi::ResourceState::ShaderWrite:
    case rhi::ResourceState::AccelerationStructureScratch:
        return true;
    case rhi::ResourceState::Undefined:
    case rhi::ResourceState::Present:
    case rhi::ResourceState::ColorAttachment:
    case rhi::ResourceState::DepthWrite:
    case rhi::ResourceState::DepthRead:
    case rhi::ResourceState::ResolveSrc:
    case rhi::ResourceState::ResolveDst:
    case rhi::ResourceState::AccelerationStructureBuild:
    case rhi::ResourceState::AccelerationStructureRead:
        return false;
    }
    return false;
}

[[nodiscard]] auto ValidateImportedTextureDesc(const FrameGraphTextureDesc& desc,
                                               FrameGraphResourceKind kind, ResourceHandle handle)
    -> Result<void> {
    if (!IsImportedKind(kind)) {
        return Result<void>::Ok();
    }
    if (desc.importedOwnership == ImportedResourceOwnership::Unknown) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraph::Compile: imported resource " +
                                     std::to_string(handle) + " is missing ownership",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!IsTextureInitialState(desc.initialState) &&
        !(desc.initialState == rhi::ResourceState::Undefined &&
          desc.discardContentsBeforeFirstWrite &&
          kind == FrameGraphResourceKind::ImportedTexture)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraph::Compile: imported texture " + std::to_string(handle) +
                                     " must declare a concrete texture "
                                     "initial state",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (kind == FrameGraphResourceKind::ImportedPresentationTarget &&
        desc.importedOwnership != ImportedResourceOwnership::PresentationTarget) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraph::Compile: imported presentation target " +
                                     std::to_string(handle) +
                                     " must declare presentation-target ownership",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (kind == FrameGraphResourceKind::ImportedPresentationTarget &&
        desc.lifetime != FrameResourceLifetime::ImportedCurrentFrame) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraph::Compile: imported presentation target " +
                                     std::to_string(handle) +
                                     " must declare current-frame lifetime",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (kind == FrameGraphResourceKind::ImportedPresentationTarget &&
        desc.initialState != rhi::ResourceState::Present) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraph::Compile: imported presentation target " +
                                     std::to_string(handle) + " must start from Present state",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (kind == FrameGraphResourceKind::ImportedTexture &&
        desc.importedOwnership == ImportedResourceOwnership::PresentationTarget) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraph::Compile: imported texture resource " +
                                     std::to_string(handle) +
                                     " must not declare presentation-target ownership",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.outputKind == FrameOutputKind::None) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraph::Compile: imported resource " +
                                     std::to_string(handle) + " is missing output kind",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.outputPolicy == FrameOutputPolicy::None) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraph::Compile: imported resource " +
                                     std::to_string(handle) + " is missing output policy",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (kind == FrameGraphResourceKind::ImportedPresentationTarget &&
        desc.outputKind != FrameOutputKind::PresentationTarget) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraph::Compile: imported presentation target " +
                                     std::to_string(handle) +
                                     " must declare presentation-target output kind",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.outputPolicy == FrameOutputPolicy::OneFrameLatencyViewport) {
        if (desc.outputKind != FrameOutputKind::Viewport) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "FrameGraph::Compile: one-frame-latency policy is valid only for viewport output",
                duct::ErrorSubsystem::Rendering);
        }
        if (desc.frameSerial == 0 || desc.lastProducedFrameSerial == 0) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "FrameGraph::Compile: one-frame-latency viewport resource " +
                                         std::to_string(handle) +
                                         " must carry current and previous frame serial",
                                     duct::ErrorSubsystem::Rendering);
        }
        if (desc.frameSerial != desc.lastProducedFrameSerial + 1) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "FrameGraph::Compile: stale viewport frame serial for resource " +
                    std::to_string(handle),
                duct::ErrorSubsystem::Rendering);
        }
        if (desc.extentSerial != 0 && desc.lastProducedExtentSerial != 0 &&
            desc.extentSerial != desc.lastProducedExtentSerial) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "FrameGraph::Compile: stale viewport output extent for resource " +
                    std::to_string(handle),
                duct::ErrorSubsystem::Rendering);
        }
    }
    if (desc.lifetime == FrameResourceLifetime::ImportedCurrentFrame &&
        (desc.frameSerial == 0 || desc.frameSlot == kInvalidFrameSlot)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraph::Compile: imported current-frame resource " +
                                     std::to_string(handle) +
                                     " must carry frame serial and frame slot",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateBufferDesc(const FrameGraphBufferDesc& desc, ResourceHandle handle)
    -> Result<void> {
    if (desc.sizeBytes == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraph::Compile: buffer resource " + std::to_string(handle) +
                                     " has zero size",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.usage == rhi::BufferUsage::None) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraph::Compile: buffer resource " + std::to_string(handle) +
                                     " has no usage",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateImportedBufferDesc(const FrameGraphBufferDesc& desc,
                                              ResourceHandle handle) -> Result<void> {
    if (desc.importedOwnership == ImportedResourceOwnership::Unknown) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraph::Compile: imported buffer resource " +
                                     std::to_string(handle) + " is missing ownership",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.importedOwnership == ImportedResourceOwnership::PresentationTarget) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraph::Compile: imported buffer resource " +
                                     std::to_string(handle) +
                                     " must not declare presentation-target ownership",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!IsBufferInitialState(desc.initialState)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraph::Compile: imported buffer resource " +
                                     std::to_string(handle) +
                                     " must declare a concrete buffer initial state",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.lifetime == FrameResourceLifetime::ImportedCurrentFrame &&
        (desc.frameSerial == 0 || desc.frameSlot == kInvalidFrameSlot)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraph::Compile: imported current-frame buffer resource " +
                                     std::to_string(handle) +
                                     " must carry frame serial and frame slot",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateHistoryResourceDesc(ImportedResourceOwnership ownership,
                                               const HistoryResourceDesc& history,
                                               ResourceHandle handle) -> Result<void> {
    if (ownership == ImportedResourceOwnership::Unknown) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraph::Compile: history resource " + std::to_string(handle) +
                                     " is missing ownership",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (ownership != ImportedResourceOwnership::ExternalOwner) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraph::Compile: history resource " + std::to_string(handle) +
                                     " must declare external-owner ownership",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (history.initialized && history.initialState == FrameResourceState::Undefined) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraph::Compile: initialized history resource " +
                                     std::to_string(handle) +
                                     " must declare a concrete initial state",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (history.initialized && history.lastProducedFrameSerial == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraph::Compile: initialized history resource " +
                                     std::to_string(handle) + " must carry a producer frame serial",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateHistoryTextureDesc(const FrameGraphTextureDesc& desc,
                                              const HistoryResourceDesc& history,
                                              ResourceHandle handle) -> Result<void> {
    auto validation = ValidateHistoryResourceDesc(desc.importedOwnership, history, handle);
    if (validation.IsErr()) {
        return validation;
    }
    if (history.initialized && desc.extentSerial != 0 && history.lastProducedExtentSerial != 0 &&
        desc.extentSerial != history.lastProducedExtentSerial) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraph::Compile: stale history texture extent for resource " +
                                     std::to_string(handle),
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateHistoryBufferDesc(const FrameGraphBufferDesc& desc,
                                             const HistoryResourceDesc& history,
                                             ResourceHandle handle) -> Result<void> {
    return ValidateHistoryResourceDesc(desc.importedOwnership, history, handle);
}

[[nodiscard]] auto ValidateResourceHandle(const FrameGraphBuilder& builder, ResourceHandle resource,
                                          const std::string& passName, const char* usage)
    -> Result<void> {
    if (resource == kInvalidResourceHandle) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraph::Compile: pass '" + passName + "' " + usage +
                                     " references invalid resource handle",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!builder.IsResourceDeclared(resource)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraph::Compile: pass '" + passName + "' " + usage +
                                     " references unknown resource handle " +
                                     std::to_string(resource),
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

void RebuildResourceIndex(FrameGraphCompilePlan& plan) {
    plan.resourceIndexByHandle.clear();
    ResourceHandle maxHandle = 0;
    bool hasResource = false;
    for (const auto& resource : plan.resources) {
        if (resource.handle == kInvalidResourceHandle) {
            continue;
        }
        maxHandle = hasResource ? (std::max)(maxHandle, resource.handle) : resource.handle;
        hasResource = true;
    }
    if (!hasResource) {
        return;
    }

    plan.resourceIndexByHandle.assign(static_cast<std::size_t>(maxHandle) + 1U,
                                      kInvalidResourceIndex);
    for (std::size_t index = 0; index < plan.resources.size(); ++index) {
        const auto handle = plan.resources[index].handle;
        if (handle != kInvalidResourceHandle &&
            static_cast<std::size_t>(handle) < plan.resourceIndexByHandle.size()) {
            plan.resourceIndexByHandle[static_cast<std::size_t>(handle)] =
                static_cast<std::uint32_t>(index);
        }
    }
}

[[nodiscard]] auto IsImportedResource(const FrameGraphResourceRecord& resource) noexcept -> bool {
    return resource.kind == FrameGraphResourceKind::ImportedPresentationTarget ||
           resource.kind == FrameGraphResourceKind::ImportedTexture ||
           resource.kind == FrameGraphResourceKind::ImportedBuffer;
}

[[nodiscard]] auto IsHistoryResource(const FrameGraphResourceRecord& resource) noexcept -> bool {
    return IsHistoryKind(resource.kind) ||
           resource.lifetime == FrameResourceLifetime::HistoryPersistent;
}

[[nodiscard]] auto IsScratchResource(const FrameGraphResourceRecord& resource) noexcept -> bool {
    return resource.kind == FrameGraphResourceKind::ScratchBuffer ||
           resource.lifetime == FrameResourceLifetime::Scratch;
}

[[nodiscard]] auto IsTransientAllocatableResource(const FrameGraphResourceRecord& resource) noexcept
    -> bool {
    return resource.kind == FrameGraphResourceKind::TransientTexture ||
           resource.kind == FrameGraphResourceKind::TransientBuffer ||
           resource.kind == FrameGraphResourceKind::AccelerationStructure ||
           resource.kind == FrameGraphResourceKind::ScratchBuffer;
}

void NoteReader(FrameGraphCompilePlan& plan, const FrameGraphResourceUse& use,
                std::uint32_t passIndex) {
    if (auto* resource = FindResourceRecord(plan, use.resource)) {
        resource->lastReaderPassIndex = passIndex;
        if (resource->lifetimeInterval.firstUsePassIndex == kInvalidPassIndex) {
            resource->lifetimeInterval.firstUsePassIndex = passIndex;
        }
        resource->lifetimeInterval.lastUsePassIndex = passIndex;
    }
}

void NoteWriter(FrameGraphCompilePlan& plan, const FrameGraphResourceUse& use,
                std::uint32_t passIndex) {
    if (auto* resource = FindResourceRecord(plan, use.resource)) {
        if (resource->firstWriterPassIndex == kInvalidPassIndex) {
            resource->firstWriterPassIndex = passIndex;
        }
        if (resource->lifetimeInterval.firstUsePassIndex == kInvalidPassIndex) {
            resource->lifetimeInterval.firstUsePassIndex = passIndex;
        }
        resource->lifetimeInterval.lastUsePassIndex = passIndex;
    }
}

void NoteScratchReader(FrameGraphCompilePlan& plan, const FrameGraphResourceUse& use,
                       std::uint32_t passIndex) {
    if (auto* resource = FindResourceRecord(plan, use.scratch)) {
        resource->lastReaderPassIndex = passIndex;
        if (resource->lifetimeInterval.firstUsePassIndex == kInvalidPassIndex) {
            resource->lifetimeInterval.firstUsePassIndex = passIndex;
        }
        resource->lifetimeInterval.lastUsePassIndex = passIndex;
    }
}

[[nodiscard]] auto UsageName(FrameGraphUseKind kind) noexcept -> const char* {
    switch (kind) {
    case FrameGraphUseKind::Read:
        return "Read";
    case FrameGraphUseKind::Write:
        return "Write";
    case FrameGraphUseKind::ColorAttachment:
        return "ColorAttachment";
    case FrameGraphUseKind::DepthAttachment:
        return "DepthAttachment";
    case FrameGraphUseKind::DepthReadAttachment:
        return "DepthReadAttachment";
    case FrameGraphUseKind::AccelerationStructureBuild:
        return "AccelerationStructureBuild";
    case FrameGraphUseKind::AccelerationStructureUpdate:
        return "AccelerationStructureUpdate";
    case FrameGraphUseKind::AccelerationStructureRead:
        return "AccelerationStructureRead";
    }
    return "Unknown";
}

void NoteUse(FrameGraphCompilePlan& plan, const FrameGraphResourceUse& use,
             std::uint32_t passIndex) {
    switch (use.kind) {
    case FrameGraphUseKind::Read:
    case FrameGraphUseKind::DepthReadAttachment:
    case FrameGraphUseKind::AccelerationStructureRead:
        NoteReader(plan, use, passIndex);
        break;
    case FrameGraphUseKind::Write:
    case FrameGraphUseKind::ColorAttachment:
    case FrameGraphUseKind::DepthAttachment:
    case FrameGraphUseKind::AccelerationStructureBuild:
    case FrameGraphUseKind::AccelerationStructureUpdate:
        NoteWriter(plan, use, passIndex);
        break;
    }
    if (use.scratch != kInvalidResourceHandle) {
        NoteScratchReader(plan, use, passIndex);
    }
}

[[nodiscard]] auto ValidateUseIntent(const FrameGraphResourceUse& use, const std::string& passName)
    -> Result<void> {
    if (use.state == FrameResourceState::Undefined) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraph::Compile: pass '" + passName + "' resource " +
                                     std::to_string(use.resource) +
                                     " uses undefined resource state",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (use.stage == FrameAccessStage::Unknown) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraph::Compile: pass '" + passName + "' resource " +
                                     std::to_string(use.resource) + " is missing access stage",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (use.queue == FrameQueueIntent::Unknown) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraph::Compile: pass '" + passName + "' resource " +
                                     std::to_string(use.resource) + " is missing queue intent",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto FilterUses(const FrameGraphPassRecord& pass, FrameGraphUseKind kind)
    -> std::vector<FrameGraphResourceUse> {
    std::vector<FrameGraphResourceUse> result;
    for (const auto& use : pass.uses) {
        if (use.kind == kind) {
            result.push_back(use);
        }
    }
    return result;
}

[[nodiscard]] auto HasImportedOutputUse(const FrameGraphPassRecord& pass,
                                        const FrameGraphCompilePlan& plan) -> bool {
    for (const auto& use : pass.uses) {
        if (!IsWriteUse(use.kind)) {
            continue;
        }
        const auto* resource = FindResourceRecord(plan, use.resource);
        if (resource != nullptr && IsImportedResource(*resource) &&
            resource->outputKind != FrameOutputKind::None) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] auto HasPresentOutputUse(const FrameGraphPassRecord& pass,
                                       const FrameGraphCompilePlan& plan) -> bool {
    for (const auto& use : pass.uses) {
        if (!IsWriteUse(use.kind)) {
            continue;
        }
        const auto* resource = FindResourceRecord(plan, use.resource);
        if (resource != nullptr && (resource->outputKind == FrameOutputKind::PresentationTarget ||
                                    resource->outputPolicy == FrameOutputPolicy::DirectPresent)) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] auto HasWriteUse(const FrameGraphPassRecord& pass) noexcept -> bool {
    for (const auto& use : pass.uses) {
        if (IsWriteUse(use.kind)) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] auto SelectKeepReason(const FrameGraphPassRecord& pass,
                                    const FrameGraphCompilePlan& plan) -> FrameGraphPassCullReason {
    if (pass.hasSideEffects) {
        return FrameGraphPassCullReason::ExplicitSideEffect;
    }
    if (HasPresentOutputUse(pass, plan)) {
        return FrameGraphPassCullReason::PresentOutput;
    }
    if (HasImportedOutputUse(pass, plan)) {
        return FrameGraphPassCullReason::ImportedOutput;
    }
    return FrameGraphPassCullReason::UsedOutput;
}

void AnalyzePassCulling(FrameGraphCompilePlan& plan) {
    std::vector<bool> live(plan.passes.size(), false);
    std::unordered_map<ResourceHandle, std::vector<std::uint32_t>> writersByResource;
    for (const auto& pass : plan.passes) {
        for (const auto& use : pass.uses) {
            if (IsWriteUse(use.kind)) {
                writersByResource[use.resource].push_back(pass.passIndex);
            }
        }
    }

    for (const auto& pass : plan.passes) {
        if (pass.uses.empty() || !HasWriteUse(pass) || pass.hasSideEffects ||
            HasImportedOutputUse(pass, plan) || HasPresentOutputUse(pass, plan)) {
            live[pass.passIndex] = true;
        }
    }

    bool changed = true;
    while (changed) {
        changed = false;
        for (const auto& pass : plan.passes) {
            if (!live[pass.passIndex]) {
                continue;
            }
            for (const auto& use : pass.uses) {
                if (!IsReadUse(use.kind)) {
                    continue;
                }
                const auto writers = writersByResource.find(use.resource);
                if (writers == writersByResource.end()) {
                    continue;
                }
                for (const auto writerPassIndex : writers->second) {
                    if (!live[writerPassIndex]) {
                        live[writerPassIndex] = true;
                        changed = true;
                    }
                }
            }
        }
    }

    for (auto& pass : plan.passes) {
        pass.culled = !live[pass.passIndex];
        const auto reason =
            pass.culled ? FrameGraphPassCullReason::UnusedOutputs : SelectKeepReason(pass, plan);
        plan.culling.push_back(FrameGraphPassCullingDiagnostic{
            .passIndex = pass.passIndex,
            .reason = reason,
            .message = pass.culled ? "culled: outputs are unused"
                                   : "kept: pass contributes to live output",
        });
        if (!pass.culled) {
            plan.execution.passes.push_back(pass.passIndex);
        }
    }
}

// Recompute lifetime intervals from live (non-culled) passes only. The initial interval set
// during pass build includes culled passes; a culled pass must not extend or split a resource's
// interval. This runs after culling so the physicalization planner consumes post-cull intervals.
// Only lifetimeInterval is recomputed — firstWriterPassIndex and lastReaderPassIndex are left
// as-is because they are consumed by barrier analysis which already ran on the pre-cull pass set.
void RecomputeLifetimeIntervalsPostCull(FrameGraphCompilePlan& plan) {
    for (auto& resource : plan.resources) {
        resource.lifetimeInterval.firstUsePassIndex = kInvalidPassIndex;
        resource.lifetimeInterval.lastUsePassIndex = kInvalidPassIndex;
    }
    for (const auto passIndex : plan.execution.passes) {
        if (passIndex >= plan.passes.size()) {
            continue;
        }
        const auto& pass = plan.passes[passIndex];
        for (const auto& use : pass.uses) {
            if (use.resource != kInvalidResourceHandle) {
                if (auto* resource = FindResourceRecord(plan, use.resource)) {
                    if (resource->lifetimeInterval.firstUsePassIndex == kInvalidPassIndex) {
                        resource->lifetimeInterval.firstUsePassIndex = passIndex;
                    }
                    resource->lifetimeInterval.lastUsePassIndex = passIndex;
                }
            }
            // Acceleration-structure build/update uses carry a scratch buffer handle in
            // use.scratch. The scratch's lifetime must be recomputed too, otherwise it stays at
            // kInvalidPassIndex and the physicalization planner skips it.
            if (use.scratch != kInvalidResourceHandle) {
                if (auto* scratchResource = FindResourceRecord(plan, use.scratch)) {
                    if (scratchResource->lifetimeInterval.firstUsePassIndex == kInvalidPassIndex) {
                        scratchResource->lifetimeInterval.firstUsePassIndex = passIndex;
                    }
                    scratchResource->lifetimeInterval.lastUsePassIndex = passIndex;
                }
            }
        }
    }
}

[[nodiscard]] auto ValidateReadBeforeWrite(const FrameGraphCompilePlan& plan) -> Result<void> {
    std::unordered_set<ResourceHandle> written;
    for (const auto& pass : plan.passes) {
        for (const auto& use : pass.uses) {
            const auto* resource = FindResourceRecord(plan, use.resource);
            if (resource == nullptr) {
                continue;
            }
            if (IsReadUse(use.kind) && !written.contains(use.resource) &&
                !IsImportedResource(*resource) && !IsHistoryResource(*resource)) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "FrameGraph::Compile: pass '" + pass.name +
                                             "' read before write resource " +
                                             std::to_string(use.resource),
                                         duct::ErrorSubsystem::Rendering);
            }
            if (IsReadUse(use.kind) && !written.contains(use.resource) &&
                IsHistoryResource(*resource) && !resource->historyInitialized) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "FrameGraph::Compile: pass '" + pass.name +
                                             "' read before initialized history resource " +
                                             std::to_string(use.resource),
                                         duct::ErrorSubsystem::Rendering);
            }
            if (IsWriteUse(use.kind)) {
                written.insert(use.resource);
            }
        }
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto FinalStateForOutput(const FrameGraphResourceRecord& resource)
    -> FrameResourceState {
    if (resource.outputPolicy == FrameOutputPolicy::DirectPresent ||
        resource.outputKind == FrameOutputKind::PresentationTarget) {
        return FrameResourceState::Present;
    }
    if (resource.outputKind == FrameOutputKind::Viewport ||
        resource.outputKind == FrameOutputKind::Capture ||
        (resource.outputKind == FrameOutputKind::Offscreen &&
         !rhi::IsDepthFormat(resource.format))) {
        return FrameResourceState::ShaderRead;
    }
    return FrameResourceState::Undefined;
}

[[nodiscard]] auto ValidateOutputFinalStates(FrameGraphCompilePlan& plan) -> Result<void> {
    for (auto& resource : plan.resources) {
        const auto requiredFinalState = FinalStateForOutput(resource);
        if (requiredFinalState == FrameResourceState::Undefined) {
            continue;
        }
        if (resource.firstWriterPassIndex == kInvalidPassIndex) {
            continue;
        }
        resource.finalState = requiredFinalState;
    }
    return Result<void>::Ok();
}

void AnalyzeBarriers(FrameGraphCompilePlan& plan) {
    std::unordered_map<ResourceHandle, FrameResourceState> currentState;
    std::unordered_map<ResourceHandle, FrameQueueIntent> currentQueue;
    for (const auto& resource : plan.resources) {
        currentState[resource.handle] = resource.initialState;
        currentQueue[resource.handle] = FrameQueueIntent::Unknown;
    }

    auto transitionResource = [&](ResourceHandle resource, FrameResourceState state,
                                  FrameQueueIntent queue, std::uint32_t passIndex,
                                  const char* reason) {
        const auto srcState = currentState[resource];
        const auto srcQueue = currentQueue[resource];
        const bool queueTransfer = srcQueue != FrameQueueIntent::Unknown && srcQueue != queue;
        if (srcState != state || queueTransfer) {
            plan.barriers.push_back(FrameGraphBarrier{
                .resource = resource,
                .beforePassIndex = passIndex,
                .srcState = srcState,
                .dstState = state,
                .srcQueue = srcQueue,
                .dstQueue = queue,
                .reason = reason,
            });
        }
        if (queueTransfer) {
            plan.queuePlan.syncPoints.push_back(FrameGraphQueueSyncPoint{
                .resource = resource,
                .beforePassIndex = passIndex,
                .srcQueue = srcQueue,
                .dstQueue = queue,
            });
        }
        currentState[resource] = state;
        currentQueue[resource] = queue;
    };

    for (const auto passIndex : plan.execution.passes) {
        const auto& pass = plan.passes[passIndex];
        for (const auto& use : pass.uses) {
            transitionResource(use.resource, use.state, use.queue, pass.passIndex,
                               "pass access transition");
            if ((use.kind == FrameGraphUseKind::AccelerationStructureBuild ||
                 use.kind == FrameGraphUseKind::AccelerationStructureUpdate) &&
                use.scratch != kInvalidResourceHandle) {
                transitionResource(use.scratch, FrameResourceState::Scratch, use.queue,
                                   pass.passIndex, "acceleration structure scratch transition");
            }
        }
    }

    for (const auto& resource : plan.resources) {
        if (resource.finalState == FrameResourceState::Undefined) {
            continue;
        }
        const auto current = currentState[resource.handle];
        if (current != resource.finalState) {
            plan.barriers.push_back(FrameGraphBarrier{
                .resource = resource.handle,
                .beforePassIndex = kInvalidPassIndex,
                .srcState = current,
                .dstState = resource.finalState,
                .srcQueue = currentQueue[resource.handle],
                .dstQueue = currentQueue[resource.handle],
                .reason = "resource final state policy",
            });
        }
    }
}

void AnalyzeAliasPlan(FrameGraphCompilePlan& plan) {
    plan.aliasPlan.policy = FrameGraphAliasPolicy::ConservativeNoReuse;
    plan.aliasPlan.policyReason =
        "Compile is device-free; physical aliasing is decided by the physicalization planner";
    plan.aliasPlan.aliasGroups.clear();
    plan.aliasPlan.allocations.clear();
    for (const auto& resource : plan.resources) {
        if (!IsTransientAllocatableResource(resource)) {
            continue;
        }
        FrameGraphTransientAllocation allocation{
            .resource = resource.handle,
            .allocationIndex = static_cast<std::uint32_t>(plan.aliasPlan.allocations.size()),
            .lifetimeInterval = resource.lifetimeInterval,
            .aliasesPhysicalMemory = false,
            .aliasGroupIndex = kInvalidResourceIndex,
            .placedResourceKind = resource.kind,
            .budgetClass = rhi::GpuMemoryBudgetClass::Transient,
        };
        plan.aliasPlan.allocations.push_back(allocation);
    }
}

[[nodiscard]] auto ValidateScratchAndAccelerationStructures(FrameGraphCompilePlan& plan)
    -> Result<void> {
    for (const auto& resource : plan.resources) {
        if (resource.kind == FrameGraphResourceKind::AccelerationStructure &&
            resource.sizeBytes == 0) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "FrameGraph::Compile: acceleration structure resource " +
                                         std::to_string(resource.handle) + " has zero size",
                                     duct::ErrorSubsystem::Rendering);
        }
        if (IsScratchResource(resource) && resource.sizeBytes == 0) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "FrameGraph::Compile: scratch resource " +
                                         std::to_string(resource.handle) + " has zero size",
                                     duct::ErrorSubsystem::Rendering);
        }
    }

    std::unordered_map<ResourceHandle, AccelerationStructureBarrier> pendingBuilds;
    for (const auto& pass : plan.passes) {
        for (const auto& use : pass.uses) {
            if (use.kind == FrameGraphUseKind::AccelerationStructureBuild ||
                use.kind == FrameGraphUseKind::AccelerationStructureUpdate) {
                const auto* accelerationStructure = FindResourceRecord(plan, use.resource);
                if (accelerationStructure == nullptr ||
                    accelerationStructure->kind != FrameGraphResourceKind::AccelerationStructure) {
                    return Result<void>::Err(ErrorCode::InvalidData,
                                             "FrameGraph::Compile: acceleration structure pass '" +
                                                 pass.name +
                                                 "' must target an acceleration-structure resource",
                                             duct::ErrorSubsystem::Rendering);
                }
                auto* scratch = FindResourceRecord(plan, use.scratch);
                if (scratch == nullptr || !IsScratchResource(*scratch)) {
                    return Result<void>::Err(ErrorCode::InvalidData,
                                             "FrameGraph::Compile: acceleration structure pass '" +
                                                 pass.name +
                                                 "' must declare a valid scratch lifetime",
                                             duct::ErrorSubsystem::Rendering);
                }
                scratch->scratchFor = use.resource;
                pendingBuilds[use.resource] = AccelerationStructureBarrier{
                    .resource = use.resource,
                    .scratch = use.scratch,
                    .buildPassIndex = pass.passIndex,
                };
            }
            if (use.kind == FrameGraphUseKind::AccelerationStructureRead) {
                const auto* accelerationStructure = FindResourceRecord(plan, use.resource);
                if (accelerationStructure == nullptr ||
                    accelerationStructure->kind != FrameGraphResourceKind::AccelerationStructure) {
                    return Result<void>::Err(ErrorCode::InvalidData,
                                             "FrameGraph::Compile: acceleration structure pass '" +
                                                 pass.name +
                                                 "' must read an acceleration-structure resource",
                                             duct::ErrorSubsystem::Rendering);
                }
                auto it = pendingBuilds.find(use.resource);
                if (it != pendingBuilds.end()) {
                    it->second.readPassIndex = pass.passIndex;
                    plan.accelerationStructureBarriers.push_back(it->second);
                }
            }
        }
    }
    return Result<void>::Ok();
}

} // namespace

auto FindResourceRecord(FrameGraphCompilePlan& plan, ResourceHandle resource)
    -> FrameGraphResourceRecord* {
    if (resource == kInvalidResourceHandle ||
        static_cast<std::size_t>(resource) >= plan.resourceIndexByHandle.size()) {
        return nullptr;
    }
    const auto index = plan.resourceIndexByHandle[static_cast<std::size_t>(resource)];
    if (index == kInvalidResourceIndex ||
        static_cast<std::size_t>(index) >= plan.resources.size()) {
        return nullptr;
    }
    return &plan.resources[static_cast<std::size_t>(index)];
}

auto FindResourceRecord(const FrameGraphCompilePlan& plan, ResourceHandle resource)
    -> const FrameGraphResourceRecord* {
    if (resource == kInvalidResourceHandle ||
        static_cast<std::size_t>(resource) >= plan.resourceIndexByHandle.size()) {
        return nullptr;
    }
    const auto index = plan.resourceIndexByHandle[static_cast<std::size_t>(resource)];
    if (index == kInvalidResourceIndex ||
        static_cast<std::size_t>(index) >= plan.resources.size()) {
        return nullptr;
    }
    return &plan.resources[static_cast<std::size_t>(index)];
}

auto ToFrameResourceState(rhi::ResourceState state) noexcept -> FrameResourceState {
    switch (state) {
    case rhi::ResourceState::Undefined:
        return FrameResourceState::Undefined;
    case rhi::ResourceState::Common:
        return FrameResourceState::Common;
    case rhi::ResourceState::Present:
        return FrameResourceState::Present;
    case rhi::ResourceState::CopySrc:
        return FrameResourceState::CopySrc;
    case rhi::ResourceState::CopyDst:
        return FrameResourceState::CopyDst;
    case rhi::ResourceState::VertexBuffer:
        return FrameResourceState::VertexBuffer;
    case rhi::ResourceState::IndexBuffer:
        return FrameResourceState::IndexBuffer;
    case rhi::ResourceState::UniformBuffer:
        return FrameResourceState::UniformBuffer;
    case rhi::ResourceState::ShaderRead:
        return FrameResourceState::ShaderRead;
    case rhi::ResourceState::ShaderWrite:
        return FrameResourceState::ShaderWrite;
    case rhi::ResourceState::ColorAttachment:
        return FrameResourceState::ColorAttachment;
    case rhi::ResourceState::DepthWrite:
        return FrameResourceState::DepthWrite;
    case rhi::ResourceState::DepthRead:
        return FrameResourceState::DepthRead;
    case rhi::ResourceState::ResolveSrc:
        return FrameResourceState::ResolveSrc;
    case rhi::ResourceState::ResolveDst:
        return FrameResourceState::ResolveDst;
    case rhi::ResourceState::AccelerationStructureBuild:
        return FrameResourceState::AccelerationStructureBuild;
    case rhi::ResourceState::AccelerationStructureRead:
        return FrameResourceState::AccelerationStructureRead;
    case rhi::ResourceState::AccelerationStructureScratch:
        return FrameResourceState::Scratch;
    }
    return FrameResourceState::Undefined;
}

auto ToRhiResourceState(FrameResourceState state) noexcept -> rhi::ResourceState {
    switch (state) {
    case FrameResourceState::Undefined:
        return rhi::ResourceState::Undefined;
    case FrameResourceState::Common:
        return rhi::ResourceState::Common;
    case FrameResourceState::Present:
        return rhi::ResourceState::Present;
    case FrameResourceState::CopySrc:
        return rhi::ResourceState::CopySrc;
    case FrameResourceState::CopyDst:
        return rhi::ResourceState::CopyDst;
    case FrameResourceState::VertexBuffer:
        return rhi::ResourceState::VertexBuffer;
    case FrameResourceState::IndexBuffer:
        return rhi::ResourceState::IndexBuffer;
    case FrameResourceState::UniformBuffer:
        return rhi::ResourceState::UniformBuffer;
    case FrameResourceState::ShaderRead:
        return rhi::ResourceState::ShaderRead;
    case FrameResourceState::ShaderWrite:
        return rhi::ResourceState::ShaderWrite;
    case FrameResourceState::ColorAttachment:
        return rhi::ResourceState::ColorAttachment;
    case FrameResourceState::DepthWrite:
        return rhi::ResourceState::DepthWrite;
    case FrameResourceState::DepthRead:
        return rhi::ResourceState::DepthRead;
    case FrameResourceState::ResolveSrc:
        return rhi::ResourceState::ResolveSrc;
    case FrameResourceState::ResolveDst:
        return rhi::ResourceState::ResolveDst;
    case FrameResourceState::AccelerationStructureBuild:
        return rhi::ResourceState::AccelerationStructureBuild;
    case FrameResourceState::AccelerationStructureRead:
        return rhi::ResourceState::AccelerationStructureRead;
    case FrameResourceState::Scratch:
        return rhi::ResourceState::AccelerationStructureScratch;
    }
    return rhi::ResourceState::Undefined;
}

auto BuildFrameGraphDebugDump(const FrameGraphCompilePlan& plan, const std::string& failureReason)
    -> FrameGraphDebugDump {
    std::ostringstream out;
    out << "FrameGraphDebugDump\n";
    if (!failureReason.empty()) {
        out << "failure: " << failureReason << "\n";
    }
    out << "passes:\n";
    for (const auto& pass : plan.passes) {
        out << "  [" << pass.passIndex << "] " << pass.name << (pass.culled ? " culled" : " live")
            << "\n";
    }
    out << "resources:\n";
    for (const auto& resource : plan.resources) {
        out << "  [" << resource.handle << "] " << resource.name
            << " first=" << resource.lifetimeInterval.firstUsePassIndex
            << " last=" << resource.lifetimeInterval.lastUsePassIndex << "\n";
    }
    out << "barriers:\n";
    for (const auto& barrier : plan.barriers) {
        out << "  resource=" << barrier.resource << " before=" << barrier.beforePassIndex
            << " reason=" << barrier.reason << "\n";
    }
    const char* policyName = "no-reuse";
    switch (plan.aliasPlan.policy) {
    case FrameGraphAliasPolicy::ConservativeNoReuse:
        policyName = "conservative-no-reuse";
        break;
    case FrameGraphAliasPolicy::AliasDisabledByCapabilityOrBudget:
        policyName = "alias-disabled";
        break;
    case FrameGraphAliasPolicy::PhysicalAliasingEnabled:
        policyName = "physical-aliasing";
        break;
    }
    out << "alias-plan: " << policyName;
    if (!plan.aliasPlan.policyReason.empty()) {
        out << " (" << plan.aliasPlan.policyReason << ")";
    }
    out << "\n";
    for (const auto& allocation : plan.aliasPlan.allocations) {
        out << "  allocation=" << allocation.allocationIndex << " resource=" << allocation.resource
            << " aliases=" << (allocation.aliasesPhysicalMemory ? "true" : "false");
        if (allocation.aliasGroupIndex != kInvalidResourceIndex) {
            out << " group=" << allocation.aliasGroupIndex
                << " offset=" << allocation.backingBlockOffset
                << " size=" << allocation.backingBlockSize;
        }
        out << "\n";
    }
    for (const auto& group : plan.aliasPlan.aliasGroups) {
        out << "  alias-group=" << group.groupIndex << " members=" << group.members.size()
            << " size=" << group.mergedBackingSize;
        if (!group.rejectionReason.empty()) {
            out << " rejected: " << group.rejectionReason;
        }
        out << "\n";
    }
    return FrameGraphDebugDump{.text = out.str()};
}

auto BuildFrameGraphCompilePlan(const FrameGraphBuilder& builder) -> Result<FrameGraphCompilePlan> {
    FrameGraphCompilePlan plan;

    const auto& resources = builder.GetResourceDeclarations();
    for (const auto& resource : resources) {
        if (IsTextureKind(resource.kind)) {
            auto validation = ValidateTextureDesc(resource.desc, resource.handle);
            if (validation.IsErr()) {
                return Result<FrameGraphCompilePlan>::Err(std::move(validation).TakeError());
            }
            auto importedValidation =
                ValidateImportedTextureDesc(resource.desc, resource.kind, resource.handle);
            if (importedValidation.IsErr()) {
                return Result<FrameGraphCompilePlan>::Err(
                    std::move(importedValidation).TakeError());
            }
            if (resource.kind == FrameGraphResourceKind::ImportedTexture &&
                !resource.texture.IsValid()) {
                return Result<FrameGraphCompilePlan>::Err(
                    ErrorCode::InvalidData,
                    "FrameGraph::Compile: imported texture resource " +
                        std::to_string(resource.handle) + " has invalid RHI texture handle",
                    duct::ErrorSubsystem::Rendering);
            }
            if (resource.kind == FrameGraphResourceKind::ImportedPresentationTarget &&
                !resource.presentationTarget.IsValid()) {
                return Result<FrameGraphCompilePlan>::Err(
                    ErrorCode::InvalidData,
                    "FrameGraph::Compile: imported presentation target resource " +
                        std::to_string(resource.handle) + " has an invalid target handle",
                    duct::ErrorSubsystem::Rendering);
            }
            if (resource.kind == FrameGraphResourceKind::HistoryTexture) {
                auto historyValidation = ValidateHistoryTextureDesc(
                    resource.desc, resource.historyDesc, resource.handle);
                if (historyValidation.IsErr()) {
                    return Result<FrameGraphCompilePlan>::Err(
                        std::move(historyValidation).TakeError());
                }
                if (!resource.texture.IsValid()) {
                    return Result<FrameGraphCompilePlan>::Err(
                        ErrorCode::InvalidData,
                        "FrameGraph::Compile: history texture resource " +
                            std::to_string(resource.handle) + " has invalid RHI texture handle",
                        duct::ErrorSubsystem::Rendering);
                }
            }
        }
        if (IsBufferKind(resource.kind) && resource.kind != FrameGraphResourceKind::ScratchBuffer) {
            auto validation = ValidateBufferDesc(resource.bufferDesc, resource.handle);
            if (validation.IsErr()) {
                return Result<FrameGraphCompilePlan>::Err(std::move(validation).TakeError());
            }
            if (resource.kind == FrameGraphResourceKind::ImportedBuffer) {
                auto importedValidation =
                    ValidateImportedBufferDesc(resource.bufferDesc, resource.handle);
                if (importedValidation.IsErr()) {
                    return Result<FrameGraphCompilePlan>::Err(
                        std::move(importedValidation).TakeError());
                }
                if (!resource.buffer.IsValid()) {
                    return Result<FrameGraphCompilePlan>::Err(
                        ErrorCode::InvalidData,
                        "FrameGraph::Compile: imported buffer resource " +
                            std::to_string(resource.handle) + " has invalid RHI buffer handle",
                        duct::ErrorSubsystem::Rendering);
                }
            }
            if (resource.kind == FrameGraphResourceKind::HistoryBuffer) {
                auto historyValidation = ValidateHistoryBufferDesc(
                    resource.bufferDesc, resource.historyDesc, resource.handle);
                if (historyValidation.IsErr()) {
                    return Result<FrameGraphCompilePlan>::Err(
                        std::move(historyValidation).TakeError());
                }
                if (!resource.buffer.IsValid()) {
                    return Result<FrameGraphCompilePlan>::Err(
                        ErrorCode::InvalidData,
                        "FrameGraph::Compile: history buffer resource " +
                            std::to_string(resource.handle) + " has invalid RHI buffer handle",
                        duct::ErrorSubsystem::Rendering);
                }
            }
        }

        std::string name =
            !resource.name.empty()
                ? resource.name
                : (IsBufferKind(resource.kind)
                       ? (resource.bufferDesc.debugName ? resource.bufferDesc.debugName : "")
                       : (resource.desc.debugName ? resource.desc.debugName : ""));
        std::uint64_t sizeBytes = resource.bufferDesc.sizeBytes;
        rhi::BufferUsage bufferUsage = resource.bufferDesc.usage;
        rhi::MemoryUsage memoryUsage = resource.bufferDesc.memoryUsage;
        FrameResourceLifetime lifetime =
            IsBufferKind(resource.kind) ? resource.bufferDesc.lifetime : resource.desc.lifetime;
        FrameResourceState initialState = FrameResourceState::Undefined;
        if (resource.kind == FrameGraphResourceKind::AccelerationStructure) {
            name = !resource.name.empty() ? resource.name
                                          : (resource.accelerationStructureDesc.debugName
                                                 ? resource.accelerationStructureDesc.debugName
                                                 : "");
            sizeBytes = resource.accelerationStructureDesc.sizeBytes;
            bufferUsage = rhi::BufferUsage::Storage;
            lifetime = FrameResourceLifetime::Transient;
        } else if (resource.kind == FrameGraphResourceKind::ScratchBuffer) {
            name = !resource.name.empty()
                       ? resource.name
                       : (resource.scratchDesc.debugName ? resource.scratchDesc.debugName : "");
            sizeBytes = resource.scratchDesc.sizeBytes;
            bufferUsage = rhi::BufferUsage::Storage;
            lifetime = FrameResourceLifetime::Scratch;
        } else if (resource.kind == FrameGraphResourceKind::ImportedTexture ||
                   resource.kind == FrameGraphResourceKind::ImportedPresentationTarget) {
            initialState = ToFrameResourceState(resource.desc.initialState);
        } else if (resource.kind == FrameGraphResourceKind::ImportedBuffer) {
            initialState = ToFrameResourceState(resource.bufferDesc.initialState);
        } else if (IsHistoryKind(resource.kind) && resource.historyDesc.initialized) {
            initialState = resource.historyDesc.initialState;
        }

        plan.resources.push_back(FrameGraphResourceRecord{
            .handle = resource.handle,
            .kind = resource.kind,
            .name = name,
            .width = resource.desc.width,
            .height = resource.desc.height,
            .depth = resource.desc.depth,
            .mipLevels = resource.desc.mipLevels,
            .arrayLayers = resource.desc.arrayLayers,
            .dimension = resource.desc.dimension,
            .textureUsage = resource.desc.usage,
            .samples = resource.desc.samples,
            .format = resource.desc.format,
            .optimizedClearValue = resource.desc.optimizedClearValue,
            .presentationTarget = resource.presentationTarget,
            .texture = resource.texture,
            .buffer = resource.buffer,
            .sizeBytes = sizeBytes,
            .bufferUsage = bufferUsage,
            .memoryUsage = memoryUsage,
            .importedOwnership = IsBufferKind(resource.kind) ? resource.bufferDesc.importedOwnership
                                                             : resource.desc.importedOwnership,
            .lifetime = lifetime,
            .outputKind = resource.desc.outputKind,
            .outputPolicy = resource.desc.outputPolicy,
            .frameSerial = IsBufferKind(resource.kind) ? resource.bufferDesc.frameSerial
                                                       : resource.desc.frameSerial,
            .frameSlot = IsBufferKind(resource.kind) ? resource.bufferDesc.frameSlot
                                                     : resource.desc.frameSlot,
            .extentSerial = resource.desc.extentSerial,
            .lastProducedFrameSerial = resource.desc.lastProducedFrameSerial,
            .lastProducedExtentSerial = resource.desc.lastProducedExtentSerial,
            .initialState = initialState,
            .historyInitialized = resource.historyDesc.initialized,
            .historyLastProducedFrameSerial = resource.historyDesc.lastProducedFrameSerial,
            .historyLastProducedExtentSerial = resource.historyDesc.lastProducedExtentSerial,
        });
    }
    RebuildResourceIndex(plan);

    std::unordered_set<std::string> passNames;
    const auto& declarations = builder.GetDeclarations();
    plan.passes.reserve(declarations.size());

    for (std::size_t declarationIndex = 0; declarationIndex < declarations.size();
         ++declarationIndex) {
        const auto& declaration = declarations[declarationIndex];

        if (declaration.name.empty()) {
            return Result<FrameGraphCompilePlan>::Err(ErrorCode::InvalidData,
                                                      "FrameGraph::Compile: pass[" +
                                                          std::to_string(declarationIndex) +
                                                          "] has empty name",
                                                      duct::ErrorSubsystem::Rendering);
        }
        if (!passNames.insert(declaration.name).second) {
            return Result<FrameGraphCompilePlan>::Err(ErrorCode::InvalidData,
                                                      "FrameGraph::Compile: duplicate pass name '" +
                                                          declaration.name + "'",
                                                      duct::ErrorSubsystem::Rendering);
        }
        if (!declaration.execute) {
            return Result<FrameGraphCompilePlan>::Err(ErrorCode::InvalidData,
                                                      "FrameGraph::Compile: pass '" +
                                                          declaration.name + "' has null callback",
                                                      duct::ErrorSubsystem::Rendering);
        }

        const auto passIndex = static_cast<std::uint32_t>(plan.passes.size());
        FrameGraphPassRecord pass;
        pass.passIndex = passIndex;
        pass.declarationIndex = static_cast<std::uint32_t>(declarationIndex);
        pass.name = declaration.name;
        pass.type = declaration.type;
        pass.hasSideEffects = declaration.options.hasSideEffects;

        pass.uses.reserve(declaration.uses.size());
        for (const auto& use : declaration.uses) {
            auto validation = ValidateResourceHandle(builder, use.resource, declaration.name,
                                                     UsageName(use.kind));
            if (validation.IsErr()) {
                return Result<FrameGraphCompilePlan>::Err(std::move(validation).TakeError());
            }
            auto intentValidation = ValidateUseIntent(use, declaration.name);
            if (intentValidation.IsErr()) {
                return Result<FrameGraphCompilePlan>::Err(std::move(intentValidation).TakeError());
            }
            pass.uses.push_back(use);
            NoteUse(plan, use, passIndex);
        }

        plan.passes.push_back(std::move(pass));
    }

    for (const auto& declaration : builder.GetResourceDeclarations()) {
        if (!declaration.desc.discardContentsBeforeFirstWrite) {
            continue;
        }
        const FrameGraphResourceUse* firstUse = nullptr;
        for (const auto& pass : plan.passes) {
            for (const auto& use : pass.uses) {
                if (use.resource == declaration.handle) {
                    firstUse = &use;
                    break;
                }
            }
            if (firstUse != nullptr) {
                break;
            }
        }
        if (firstUse == nullptr || !IsWriteUse(firstUse->kind) ||
            firstUse->state != FrameResourceState::CopyDst) {
            return Result<FrameGraphCompilePlan>::Err(
                ErrorCode::InvalidData,
                "FrameGraph::Compile: discard-before-first-write texture " +
                    std::to_string(declaration.handle) +
                    " must first be fully initialized by a CopyDst write",
                duct::ErrorSubsystem::Rendering);
        }
    }

    auto scratchValidation = ValidateScratchAndAccelerationStructures(plan);
    if (scratchValidation.IsErr()) {
        plan.debugDump =
            BuildFrameGraphDebugDump(plan, std::string(scratchValidation.GetError().Message()));
        return Result<FrameGraphCompilePlan>::Err(std::move(scratchValidation).TakeError());
    }
    auto readBeforeWriteValidation = ValidateReadBeforeWrite(plan);
    if (readBeforeWriteValidation.IsErr()) {
        plan.debugDump = BuildFrameGraphDebugDump(
            plan, std::string(readBeforeWriteValidation.GetError().Message()));
        return Result<FrameGraphCompilePlan>::Err(std::move(readBeforeWriteValidation).TakeError());
    }
    auto finalStateValidation = ValidateOutputFinalStates(plan);
    if (finalStateValidation.IsErr()) {
        plan.debugDump =
            BuildFrameGraphDebugDump(plan, std::string(finalStateValidation.GetError().Message()));
        return Result<FrameGraphCompilePlan>::Err(std::move(finalStateValidation).TakeError());
    }
    AnalyzePassCulling(plan);
    RecomputeLifetimeIntervalsPostCull(plan);
    AnalyzeBarriers(plan);
    AnalyzeAliasPlan(plan);
    plan.debugDump = BuildFrameGraphDebugDump(plan);

    return Result<FrameGraphCompilePlan>::Ok(std::move(plan));
}

auto GetReads(const FrameGraphPassRecord& pass) -> std::vector<FrameGraphResourceUse> {
    return FilterUses(pass, FrameGraphUseKind::Read);
}

auto GetWrites(const FrameGraphPassRecord& pass) -> std::vector<FrameGraphResourceUse> {
    return FilterUses(pass, FrameGraphUseKind::Write);
}

auto GetColorAttachments(const FrameGraphPassRecord& pass) -> std::vector<FrameGraphResourceUse> {
    return FilterUses(pass, FrameGraphUseKind::ColorAttachment);
}

auto GetDepthAttachments(const FrameGraphPassRecord& pass) -> std::vector<FrameGraphResourceUse> {
    std::vector<FrameGraphResourceUse> result =
        FilterUses(pass, FrameGraphUseKind::DepthAttachment);
    auto readOnly = FilterUses(pass, FrameGraphUseKind::DepthReadAttachment);
    result.insert(result.end(), readOnly.begin(), readOnly.end());
    return result;
}

auto FindFirstUse(const FrameGraphCompilePlan& plan, ResourceHandle resource)
    -> const FrameGraphResourceUse* {
    for (const auto passIndex : plan.execution.passes) {
        if (passIndex >= plan.passes.size()) {
            continue;
        }
        const auto& pass = plan.passes[passIndex];
        for (const auto& use : pass.uses) {
            if (use.resource == resource) {
                return &use;
            }
        }
    }
    return nullptr;
}

auto FindLastUse(const FrameGraphCompilePlan& plan, ResourceHandle resource)
    -> const FrameGraphResourceUse* {
    const FrameGraphResourceUse* lastUse = nullptr;
    for (const auto passIndex : plan.execution.passes) {
        if (passIndex >= plan.passes.size()) {
            continue;
        }
        const auto& pass = plan.passes[passIndex];
        for (const auto& use : pass.uses) {
            if (use.resource == resource) {
                lastUse = &use;
            }
        }
    }
    return lastUse;
}

} // namespace duct::frame_graph
