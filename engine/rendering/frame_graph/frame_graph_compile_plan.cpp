#include "frame_graph_compile_plan.h"

#include "engine/core/error/result_macros.h"
#include "engine/rendering/frame_graph/frame_graph.h"

#include <algorithm>
#include <sstream>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace duct::frame_graph {

namespace {

[[nodiscard]] auto ValidateTextureDesc(const TextureDesc& desc, ResourceHandle handle)
    -> Result<void> {
    if (desc.dimension == rhi::TextureDimension::Texture3D)
        return detail::ValidateVolumeTextureDesc(desc);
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

[[nodiscard]] auto IsImportedKind(ResourceKind kind) noexcept -> bool {
    return kind == ResourceKind::ImportedPresentationTarget ||
           kind == ResourceKind::ImportedTexture || kind == ResourceKind::ImportedBuffer;
}

[[nodiscard]] auto IsHistoryKind(ResourceKind kind) noexcept -> bool {
    return kind == ResourceKind::HistoryTexture || kind == ResourceKind::HistoryBuffer;
}

[[nodiscard]] auto IsTextureKind(ResourceKind kind) noexcept -> bool {
    return kind == ResourceKind::ImportedPresentationTarget ||
           kind == ResourceKind::ImportedTexture || kind == ResourceKind::TransientTexture ||
           kind == ResourceKind::HistoryTexture;
}

[[nodiscard]] auto IsBufferKind(ResourceKind kind) noexcept -> bool {
    return kind == ResourceKind::ImportedBuffer || kind == ResourceKind::TransientBuffer ||
           kind == ResourceKind::HistoryBuffer || kind == ResourceKind::ScratchBuffer;
}

[[nodiscard]] auto IsWriteUse(UseKind kind) noexcept -> bool {
    return kind == UseKind::Write || kind == UseKind::ReadWrite ||
           kind == UseKind::ColorAttachment || kind == UseKind::DepthAttachment ||
           kind == UseKind::AccelerationStructureBuild ||
           kind == UseKind::AccelerationStructureUpdate;
}

[[nodiscard]] auto IsReadUse(UseKind kind) noexcept -> bool {
    return kind == UseKind::Read || kind == UseKind::ReadWrite ||
           kind == UseKind::DepthReadAttachment || kind == UseKind::AccelerationStructureRead;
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
    case rhi::ResourceState::AccelerationStructureBuildInputRead:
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
    case rhi::ResourceState::AccelerationStructureBuildInputRead:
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

[[nodiscard]] auto ValidateImportedTextureDesc(const TextureDesc& desc, ResourceKind kind,
                                               ResourceHandle handle) -> Result<void> {
    if (!IsImportedKind(kind)) {
        return Result<void>::Ok();
    }
    if (desc.importedOwnership == ImportedResourceOwnership::Unknown) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraph::Compile: imported resource " +
                                     std::to_string(handle) + " is missing ownership",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.initialState == rhi::ResourceState::ShaderRead &&
        desc.initialShaderReadStages == rhi::ShaderStageMask::None)
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraph::Compile: imported shader read needs producer stages",
                                 duct::ErrorSubsystem::Rendering);
    if (!IsTextureInitialState(desc.initialState) &&
        !(desc.initialState == rhi::ResourceState::Undefined &&
          desc.discardContentsBeforeFirstWrite && kind == ResourceKind::ImportedTexture)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraph::Compile: imported texture " + std::to_string(handle) +
                                     " must declare a concrete texture "
                                     "initial state",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (kind == ResourceKind::ImportedPresentationTarget &&
        desc.importedOwnership != ImportedResourceOwnership::PresentationTarget) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraph::Compile: imported presentation target " +
                                     std::to_string(handle) +
                                     " must declare presentation-target ownership",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (kind == ResourceKind::ImportedPresentationTarget &&
        desc.lifetime != FrameResourceLifetime::ImportedCurrentFrame) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraph::Compile: imported presentation target " +
                                     std::to_string(handle) +
                                     " must declare current-frame lifetime",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (kind == ResourceKind::ImportedPresentationTarget &&
        desc.initialState != rhi::ResourceState::Present) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraph::Compile: imported presentation target " +
                                     std::to_string(handle) + " must start from Present state",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (kind == ResourceKind::ImportedTexture &&
        desc.importedOwnership == ImportedResourceOwnership::PresentationTarget) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraph::Compile: imported texture resource " +
                                     std::to_string(handle) +
                                     " must not declare presentation-target ownership",
                                 duct::ErrorSubsystem::Rendering);
    }
    // Private persistent imports (e.g. an unfinished mip upload) are not frame outputs.
    if (desc.outputKind == FrameOutputKind::None && desc.outputPolicy == FrameOutputPolicy::None &&
        kind == ResourceKind::ImportedTexture &&
        desc.importedOwnership == ImportedResourceOwnership::ExternalOwner &&
        desc.lifetime == FrameResourceLifetime::ImportedPersistent) {
        return Result<void>::Ok();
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
    if (kind == ResourceKind::ImportedPresentationTarget &&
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

[[nodiscard]] auto ValidateBufferDesc(const BufferDesc& desc, ResourceHandle handle)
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

[[nodiscard]] auto ValidateImportedBufferDesc(const BufferDesc& desc, ResourceHandle handle)
    -> Result<void> {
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
    if (history.initialized && history.initialState == rhi::ResourceState::Undefined) {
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

[[nodiscard]] auto ValidateHistoryTextureDesc(const TextureDesc& desc,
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

[[nodiscard]] auto ValidateHistoryBufferDesc(const BufferDesc& desc,
                                             const HistoryResourceDesc& history,
                                             ResourceHandle handle) -> Result<void> {
    return ValidateHistoryResourceDesc(desc.importedOwnership, history, handle);
}

[[nodiscard]] auto ValidateResourceHandle(const Builder& builder, ResourceHandle resource,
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

void RebuildResourceIndex(CompilePlan& plan) {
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

[[nodiscard]] auto IsImportedResource(const ResourceRecord& resource) noexcept -> bool {
    return resource.kind == ResourceKind::ImportedPresentationTarget ||
           resource.kind == ResourceKind::ImportedTexture ||
           resource.kind == ResourceKind::ImportedBuffer ||
           (resource.accelerationStructure.IsValid() &&
            resource.initialState != rhi::ResourceState::Undefined);
}

[[nodiscard]] auto IsHistoryResource(const ResourceRecord& resource) noexcept -> bool {
    return IsHistoryKind(resource.kind) ||
           resource.lifetime == FrameResourceLifetime::HistoryPersistent;
}

[[nodiscard]] auto IsScratchResource(const ResourceRecord& resource) noexcept -> bool {
    return resource.kind == ResourceKind::ScratchBuffer ||
           (resource.kind == ResourceKind::ImportedBuffer &&
            rhi::HasAnyFlag(resource.bufferUsage, rhi::BufferUsage::AccelerationStructureScratch));
}

[[nodiscard]] auto IsTransientAllocatableResource(const ResourceRecord& resource) noexcept -> bool {
    return resource.kind == ResourceKind::TransientTexture ||
           resource.kind == ResourceKind::TransientBuffer ||
           (resource.kind == ResourceKind::AccelerationStructure &&
            !resource.accelerationStructure.IsValid()) ||
           resource.kind == ResourceKind::ScratchBuffer;
}

void NoteReader(CompilePlan& plan, const ResourceUse& use, std::uint32_t passIndex) {
    if (auto* resource = FindResourceRecord(plan, use.resource)) {
        resource->lastReaderPassIndex = passIndex;
        if (resource->lifetimeInterval.firstUsePassIndex == kInvalidPassIndex) {
            resource->lifetimeInterval.firstUsePassIndex = passIndex;
        }
        resource->lifetimeInterval.lastUsePassIndex = passIndex;
    }
}

void NoteWriter(CompilePlan& plan, const ResourceUse& use, std::uint32_t passIndex) {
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

void NoteScratchReader(CompilePlan& plan, const ResourceUse& use, std::uint32_t passIndex) {
    if (auto* resource = FindResourceRecord(plan, use.scratch)) {
        resource->lastReaderPassIndex = passIndex;
        if (resource->lifetimeInterval.firstUsePassIndex == kInvalidPassIndex) {
            resource->lifetimeInterval.firstUsePassIndex = passIndex;
        }
        resource->lifetimeInterval.lastUsePassIndex = passIndex;
    }
}

[[nodiscard]] auto IntentFor(rhi::GpuQueueClass queue) noexcept -> FrameQueueIntent {
    switch (queue) {
    case rhi::GpuQueueClass::Graphics:
        return FrameQueueIntent::Graphics;
    case rhi::GpuQueueClass::Compute:
        return FrameQueueIntent::Compute;
    case rhi::GpuQueueClass::Copy:
        return FrameQueueIntent::Copy;
    }
    return FrameQueueIntent::Unknown;
}

[[nodiscard]] auto UsageName(UseKind kind) noexcept -> const char* {
    switch (kind) {
    case UseKind::Read:
        return "Read";
    case UseKind::Write:
        return "Write";
    case UseKind::ReadWrite:
        return "ReadWriteStorage";
    case UseKind::ColorAttachment:
        return "ColorAttachment";
    case UseKind::DepthAttachment:
        return "DepthAttachment";
    case UseKind::DepthReadAttachment:
        return "DepthReadAttachment";
    case UseKind::AccelerationStructureBuild:
        return "AccelerationStructureBuild";
    case UseKind::AccelerationStructureUpdate:
        return "AccelerationStructureUpdate";
    case UseKind::AccelerationStructureRead:
        return "AccelerationStructureRead";
    }
    return "Unknown";
}

void NoteUse(CompilePlan& plan, const ResourceUse& use, std::uint32_t passIndex) {
    switch (use.kind) {
    case UseKind::Read:
    case UseKind::DepthReadAttachment:
    case UseKind::AccelerationStructureRead:
        NoteReader(plan, use, passIndex);
        break;
    case UseKind::Write:
    case UseKind::ColorAttachment:
    case UseKind::DepthAttachment:
    case UseKind::AccelerationStructureBuild:
    case UseKind::AccelerationStructureUpdate:
        NoteWriter(plan, use, passIndex);
        break;
    case UseKind::ReadWrite:
        NoteReader(plan, use, passIndex);
        NoteWriter(plan, use, passIndex);
        break;
    }
    if (use.scratch != kInvalidResourceHandle) {
        NoteScratchReader(plan, use, passIndex);
    }
}

[[nodiscard]] auto ValidateUseIntent(const ResourceUse& use, const std::string& passName)
    -> Result<void> {
    if (use.state == rhi::ResourceState::Undefined) {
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

[[nodiscard]] auto FilterUses(const PassRecord& pass, UseKind kind) -> std::vector<ResourceUse> {
    std::vector<ResourceUse> result;
    for (const auto& use : pass.uses) {
        if (use.kind == kind) {
            result.push_back(use);
        }
    }
    return result;
}

[[nodiscard]] auto HasImportedOutputUse(const PassRecord& pass, const CompilePlan& plan) -> bool {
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

[[nodiscard]] auto HasPresentOutputUse(const PassRecord& pass, const CompilePlan& plan) -> bool {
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

[[nodiscard]] auto HasWriteUse(const PassRecord& pass) noexcept -> bool {
    for (const auto& use : pass.uses) {
        if (IsWriteUse(use.kind)) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] auto SelectKeepReason(const PassRecord& pass, const CompilePlan& plan)
    -> PassCullReason {
    if (pass.hasSideEffects) {
        return PassCullReason::ExplicitSideEffect;
    }
    if (HasPresentOutputUse(pass, plan)) {
        return PassCullReason::PresentOutput;
    }
    if (HasImportedOutputUse(pass, plan)) {
        return PassCullReason::ImportedOutput;
    }
    return PassCullReason::UsedOutput;
}

template <typename Handle> struct RhiHandleHash {
    auto operator()(const Handle& handle) const noexcept -> std::size_t {
        return rhi::Hash(handle);
    }
};

using PhysicalIdentities = std::unordered_map<ResourceHandle, ResourceHandle>;

[[nodiscard]] auto FindPhysicalIdentities(const CompilePlan& plan) -> PhysicalIdentities {
    // Find the first import of each typed native handle, including its generation.
    std::unordered_map<rhi::BufferHandle, ResourceHandle, RhiHandleHash<rhi::BufferHandle>> buffers;
    std::unordered_map<rhi::TextureHandle, ResourceHandle, RhiHandleHash<rhi::TextureHandle>>
        images;
    std::unordered_map<rhi::AccelerationStructureHandle, ResourceHandle,
                       RhiHandleHash<rhi::AccelerationStructureHandle>>
        acceleration;
    std::unordered_map<rhi::PresentationTargetHandle, ResourceHandle,
                       RhiHandleHash<rhi::PresentationTargetHandle>>
        presentation;
    PhysicalIdentities aliases;
    const auto identify = [&](auto& imports, auto native, ResourceHandle handle) {
        const auto representative = imports.try_emplace(native, handle).first->second;
        if (representative != handle)
            aliases.emplace(handle, representative);
    };
    for (const auto& resource : plan.resources) {
        if (resource.buffer.IsValid())
            identify(buffers, resource.buffer, resource.handle);
        if (resource.texture.IsValid())
            identify(images, resource.texture, resource.handle);
        if (resource.accelerationStructure.IsValid())
            identify(acceleration, resource.accelerationStructure, resource.handle);
        if (resource.presentationTarget.IsValid())
            identify(presentation, resource.presentationTarget, resource.handle);
    }
    return aliases;
}

[[nodiscard]] auto IdentityOf(const PhysicalIdentities& aliases, ResourceHandle resource)
    -> ResourceHandle {
    if (aliases.empty())
        return resource;
    const auto alias = aliases.find(resource);
    return alias == aliases.end() ? resource : alias->second;
}

void AnalyzePassCulling(CompilePlan& plan, const PhysicalIdentities& aliases) {
    std::vector<bool> live(plan.passes.size(), false);
    std::unordered_map<ResourceHandle, std::vector<std::uint32_t>> writersByResource;
    for (const auto& pass : plan.passes) {
        for (const auto& use : pass.uses) {
            if (IsWriteUse(use.kind)) {
                writersByResource[IdentityOf(aliases, use.resource)].push_back(pass.passIndex);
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
                const auto writers = writersByResource.find(IdentityOf(aliases, use.resource));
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
            pass.culled ? PassCullReason::UnusedOutputs : SelectKeepReason(pass, plan);
        plan.culling.push_back(PassCullingDiagnostic{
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
void RecomputeLifetimesAfterCull(CompilePlan& plan) {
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

[[nodiscard]] auto ValidateReadBeforeWrite(const CompilePlan& plan) -> Result<void> {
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

[[nodiscard]] auto FinalStateForOutput(const ResourceRecord& resource) -> rhi::ResourceState {
    if (resource.outputPolicy == FrameOutputPolicy::DirectPresent ||
        resource.outputKind == FrameOutputKind::PresentationTarget) {
        return rhi::ResourceState::Present;
    }
    if (resource.outputKind == FrameOutputKind::Viewport ||
        resource.outputKind == FrameOutputKind::Capture ||
        (resource.outputKind == FrameOutputKind::Offscreen &&
         (!rhi::IsDepthFormat(resource.format) ||
          resource.finalShaderReadStages != rhi::ShaderStageMask::None))) {
        return rhi::ResourceState::ShaderRead;
    }
    return rhi::ResourceState::Undefined;
}

void AssignOutputFinalStates(CompilePlan& plan) {
    for (auto& resource : plan.resources) {
        const auto requiredFinalState = FinalStateForOutput(resource);
        if (requiredFinalState == rhi::ResourceState::Undefined) {
            continue;
        }
        if (resource.firstWriterPassIndex == kInvalidPassIndex &&
            (resource.lifetimeInterval.firstUsePassIndex == kInvalidPassIndex ||
             resource.lifetime != FrameResourceLifetime::ImportedPersistent ||
             resource.finalShaderReadStages == rhi::ShaderStageMask::None)) {
            continue;
        }
        resource.finalState = requiredFinalState;
    }
}

[[nodiscard]] auto AnalyzeQueueBatches(CompilePlan& plan, const PhysicalIdentities& aliases,
                                       const rhi::QueueTopology& topology) -> Result<void> {
    if (std::ranges::none_of(plan.execution.passes, [&](auto index) {
            return plan.passes[index].executionQueue != rhi::GpuQueueClass::Graphics;
        }))
        return Result<void>::Ok();

    using QueuePasses = std::array<std::uint32_t, rhi::kGpuQueueCount>;
    constexpr QueuePasses unused{kInvalidPassIndex, kInvalidPassIndex, kInvalidPassIndex};
    struct UsageHistory {
        std::uint32_t writer = kInvalidPassIndex;
        std::uint32_t lastUse = kInvalidPassIndex;
        rhi::ResourceState state = rhi::ResourceState::Undefined;
        QueuePasses readers{kInvalidPassIndex, kInvalidPassIndex, kInvalidPassIndex};
        std::array<ResourceLifetimeInterval, rhi::kGpuQueueCount> ranges{};
    };
    std::unordered_map<ResourceHandle, UsageHistory> resources;
    std::vector<QueuePasses> waits(plan.passes.size(), unused);
    const auto queueIndex = [&](std::uint32_t pass) {
        return rhi::QueueIndex(plan.passes[pass].executionQueue);
    };
    for (const auto pass : plan.execution.passes) {
        const auto queue = queueIndex(pass);
        const auto waitFor = [&](std::uint32_t producer) {
            if (producer == kInvalidPassIndex || producer == pass)
                return;
            const auto source = queueIndex(producer);
            if (source == queue)
                return;
            auto& dependency = waits[pass][source];
            if (dependency == kInvalidPassIndex || producer > dependency)
                dependency = producer;
        };
        const auto visit = [&](ResourceHandle handle, rhi::ResourceState state, bool writes) {
            auto& history = resources[IdentityOf(aliases, handle)];
            waitFor(history.writer); // RAW or WAW.
            if (writes || (history.lastUse != kInvalidPassIndex && history.state != state)) {
                for (const auto reader : history.readers)
                    waitFor(reader); // WAR or readers of the previous layout.
                history.readers = unused;
            }
            if (topology.exclusiveQueueOwnership &&
                !FindResourceRecord(plan, IdentityOf(aliases, handle))->concurrentQueueRead)
                waitFor(history.lastUse); // EXCLUSIVE ownership also orders RAR.
            if (writes)
                history.writer = pass;
            else
                history.readers[queue] = pass;
            history.lastUse = pass;
            history.state = state;
            auto& range = history.ranges[queue];
            if (range.firstUsePassIndex == kInvalidPassIndex)
                range.firstUsePassIndex = pass;
            range.lastUsePassIndex = pass;
        };
        for (const auto& use : plan.passes[pass].uses) {
            visit(use.resource, use.state, IsWriteUse(use.kind));
            if (use.scratch != kInvalidResourceHandle)
                visit(use.scratch, rhi::ResourceState::AccelerationStructureScratch, true);
        }
    }

    // Keep only the latest sufficient dependency on a producer timeline. Mark those producer
    // passes before batching so unrelated tail work does not postpone the required signal.
    std::vector<bool> endsBatch(plan.passes.size());
    for (const auto& incoming : waits) {
        for (const auto pass : incoming) {
            if (pass != kInvalidPassIndex)
                endsBatch[pass] = true;
        }
    }
    auto& schedule = plan.queuePlan;
    schedule.passBatches.assign(plan.passes.size(), kInvalidPassIndex);
    QueuePasses active = unused;
    QueuePasses previous = unused;
    for (const auto pass : plan.execution.passes) {
        const auto queue = queueIndex(pass);
        const auto coversWaits = [&](const QueueBatch& batch) {
            for (const auto producer : waits[pass]) {
                if (producer == kInvalidPassIndex)
                    continue;
                const auto producerQueue = queueIndex(producer);
                const auto covered = batch.precedesThrough[producerQueue];
                if (covered == kInvalidPassIndex || covered < schedule.passBatches[producer])
                    return false;
            }
            return true;
        };
        if (active[queue] == kInvalidPassIndex || !coversWaits(schedule.batches[active[queue]])) {
            const auto id = static_cast<std::uint32_t>(schedule.batches.size());
            auto& batch =
                schedule.batches.emplace_back(QueueBatch{.batchId = id,
                                                         .queue = plan.passes[pass].executionQueue,
                                                         .precedesThrough = unused});
            const auto addPredecessor = [&](std::uint32_t source) -> Result<void> {
                if (source == kInvalidPassIndex)
                    return Result<void>::Ok();
                if (source >= id)
                    return Result<void>::Err(ErrorCode::InvalidState,
                                             "FrameGraph queue batch dependency is cyclic",
                                             ErrorSubsystem::Rendering);
                const auto& producer = schedule.batches[source];
                const auto producerQueue = rhi::QueueIndex(producer.queue);
                const auto addAncestor = [&](std::size_t lane, std::uint32_t ancestor) {
                    auto& value = batch.precedesThrough[lane];
                    if (ancestor != kInvalidPassIndex &&
                        (value == kInvalidPassIndex || value < ancestor))
                        value = ancestor;
                };
                if (batch.precedesThrough[producerQueue] != kInvalidPassIndex &&
                    batch.precedesThrough[producerQueue] >= source)
                    return Result<void>::Ok();
                batch.predecessors.push_back(source);
                addAncestor(producerQueue, source);
                for (std::size_t lane = 0; lane < rhi::kGpuQueueCount; ++lane)
                    addAncestor(lane, producer.precedesThrough[lane]);
                return Result<void>::Ok();
            };
            DUCT_TRY(addPredecessor(previous[queue]));
            for (const auto producer : waits[pass]) {
                if (producer != kInvalidPassIndex)
                    DUCT_TRY(addPredecessor(schedule.passBatches[producer]));
            }
            active[queue] = previous[queue] = id;
        }
        schedule.passBatches[pass] = active[queue];
        schedule.batches[active[queue]].passes.push_back(pass);
        if (endsBatch[pass])
            active[queue] = kInvalidPassIndex;
    }
    schedule.resources.reserve(resources.size());
    for (const auto& [resource, history] : resources) {
        const auto* record = FindResourceRecord(plan, resource);
        schedule.resources.push_back({
            .resource = resource,
            .ranges = history.ranges,
            .lastPass = history.lastUse,
            .finalOwner = plan.passes[history.lastUse].executionQueue,
            .finalState = record->finalState == rhi::ResourceState::Undefined ? history.state
                                                                              : record->finalState,
        });
    }
    std::ranges::sort(schedule.resources, {}, &QueueResourceUse::resource);
    return Result<void>::Ok();
}

void AnalyzeBarriers(CompilePlan& plan, const PhysicalIdentities& aliases,
                     const rhi::QueueTopology& topology) {
    const auto readState = [](rhi::ResourceState state) {
        return state == rhi::ResourceState::ShaderRead ||
               state == rhi::ResourceState::AccelerationStructureRead;
    };
    const auto readStages = [](FrameAccessStage stage) {
        return stage == FrameAccessStage::AccelerationStructureBuild ? rhi::ShaderStageMask::None
                                                                     : ShaderReadStagesFor(stage);
    };
    std::unordered_map<ResourceHandle, rhi::ResourceState> currentState;
    std::unordered_map<ResourceHandle, FrameQueueIntent> currentQueue;
    struct PreviousUse {
        std::uint32_t pass = kInvalidPassIndex;
        bool writes = false;
    };
    const bool multiQueue = !plan.queuePlan.batches.empty();
    std::unordered_map<ResourceHandle, PreviousUse> previousUses;
    std::unordered_map<ResourceHandle, rhi::ShaderStageMask> shaderReads;
    std::unordered_map<ResourceHandle, std::size_t> textureWriteToReadBarriers;
    for (const auto& resource : plan.resources) {
        currentState[resource.handle] = resource.initialState;
        currentQueue[resource.handle] = FrameQueueIntent::Unknown;
        shaderReads[resource.handle] = readState(resource.initialState)
                                           ? resource.initialShaderReadStages
                                           : rhi::ShaderStageMask::None;
    }

    auto transitionResource = [&](ResourceHandle resource, rhi::ResourceState state,
                                  FrameQueueIntent queue, std::uint32_t passIndex,
                                  const char* reason, FrameAccessStage stage, bool writes) {
        const auto srcState = currentState[resource];
        const auto srcQueue = currentQueue[resource];
        const auto previous = multiQueue ? previousUses[resource] : PreviousUse{};
        if (previous.pass != kInvalidPassIndex && srcQueue == queue) {
            const auto before = plan.queuePlan.passBatches[previous.pass];
            const auto current = plan.queuePlan.passBatches[passIndex];
            if (before != current)
                plan.queuePlan.batches[current].sameQueueEntries.push_back(
                    {.resource = resource, .srcState = srcState, .dstState = srcState});
        }
        const bool exclusive = multiQueue && topology.exclusiveQueueOwnership &&
                               !FindResourceRecord(plan, resource)->concurrentQueueRead;
        const bool queueTransfer = previous.pass != kInvalidPassIndex && srcQueue != queue &&
                                   (exclusive || previous.writes || writes || srcState != state);
        // A new reader needs visibility even when the image layout stays ShaderRead.
        const bool newReadScope =
            readState(state) && !rhi::HasAllFlags(shaderReads[resource], readStages(stage));
        auto firstRead = textureWriteToReadBarriers.find(resource);
        if (state != rhi::ResourceState::ShaderRead || queueTransfer) {
            if (firstRead != textureWriteToReadBarriers.end())
                textureWriteToReadBarriers.erase(firstRead);
        } else if (srcState == rhi::ResourceState::ColorAttachment) {
            textureWriteToReadBarriers.emplace(resource, plan.barriers.size());
        } else if (srcState == rhi::ResourceState::ShaderWrite) {
            const auto* record = FindResourceRecord(plan, resource);
            if (record && IsTextureKind(record->kind) &&
                rhi::HasAnyFlag(record->textureUsage, rhi::TextureUsage::Storage))
                textureWriteToReadBarriers.emplace(resource, plan.barriers.size());
        }
        if (!queueTransfer && newReadScope && srcState == rhi::ResourceState::ShaderRead &&
            state == rhi::ResourceState::ShaderRead &&
            firstRead != textureWriteToReadBarriers.end()) {
            plan.barriers[firstRead->second].dstShaderReadStages =
                plan.barriers[firstRead->second].dstShaderReadStages | ShaderReadStagesFor(stage);
        } else if (srcState != state || queueTransfer || newReadScope ||
                   state == rhi::ResourceState::ShaderWrite ||
                   state == rhi::ResourceState::AccelerationStructureScratch ||
                   state == rhi::ResourceState::CopyDst) {
            const auto srcShaderReads =
                readState(srcState) ? shaderReads[resource] : rhi::ShaderStageMask::Fragment;
            plan.barriers.push_back(Barrier{
                .resource = resource,
                .beforePassIndex = passIndex,
                .srcState = srcState,
                .dstState = state,
                .srcShaderReadStages = srcShaderReads,
                .dstShaderReadStages = readStages(stage),
                .srcQueue = srcQueue,
                .dstQueue = queue,
                .reason = reason,
            });
        }
        if (queueTransfer) {
            plan.queuePlan.syncPoints.push_back(QueueSyncPoint{
                .resource = resource,
                .afterPassIndex = previous.pass,
                .beforePassIndex = passIndex,
                .producerBatch = plan.queuePlan.passBatches[previous.pass],
                .consumerBatch = plan.queuePlan.passBatches[passIndex],
                .srcQueue = srcQueue,
                .dstQueue = queue,
                .before = srcState,
                .after = state,
                .exclusiveHandoff = exclusive,
            });
        }
        if (multiQueue)
            previousUses[resource] = {passIndex, writes};
        currentState[resource] = state;
        currentQueue[resource] = queue;
        if (readState(state)) {
            shaderReads[resource] = shaderReads[resource] | readStages(stage);
        } else {
            shaderReads[resource] = rhi::ShaderStageMask::None;
        }
    };

    for (const auto passIndex : plan.execution.passes) {
        const auto& pass = plan.passes[passIndex];
        for (const auto& use : pass.uses) {
            transitionResource(IdentityOf(aliases, use.resource), use.state, use.queue,
                               pass.passIndex, "pass access transition", use.stage,
                               IsWriteUse(use.kind));
            if ((use.kind == UseKind::AccelerationStructureBuild ||
                 use.kind == UseKind::AccelerationStructureUpdate) &&
                use.scratch != kInvalidResourceHandle) {
                transitionResource(use.scratch, rhi::ResourceState::AccelerationStructureScratch,
                                   use.queue, pass.passIndex,
                                   "acceleration structure scratch transition",
                                   FrameAccessStage::Unknown, true);
            }
        }
    }

    for (const auto& resource : plan.resources) {
        if (resource.finalState == rhi::ResourceState::Undefined ||
            IdentityOf(aliases, resource.handle) != resource.handle) {
            continue;
        }
        const auto current = currentState[resource.handle];
        const bool exportedReadScope = resource.finalState == rhi::ResourceState::ShaderRead &&
                                       resource.finalShaderReadStages != rhi::ShaderStageMask::None;
        if (current != resource.finalState ||
            (exportedReadScope &&
             !rhi::HasAllFlags(shaderReads[resource.handle], resource.finalShaderReadStages))) {
            const auto srcShaderReads = current == rhi::ResourceState::ShaderRead
                                            ? shaderReads[resource.handle]
                                            : rhi::ShaderStageMask::Fragment;
            plan.barriers.push_back(Barrier{
                .resource = resource.handle,
                .beforePassIndex = kInvalidPassIndex,
                .srcState = current,
                .dstState = resource.finalState,
                .srcShaderReadStages = srcShaderReads,
                .dstShaderReadStages = exportedReadScope ? resource.finalShaderReadStages
                                                         : rhi::ShaderStageMask::Fragment,
                .srcQueue = currentQueue[resource.handle],
                .dstQueue = currentQueue[resource.handle],
                .reason = "resource final state policy",
            });
        }
    }
}

void AnalyzeAliasPlan(CompilePlan& plan) {
    plan.aliasPlan.policy = AliasPolicy::ConservativeNoReuse;
    plan.aliasPlan.policyReason =
        "Compile is device-free; physical aliasing is decided by the physicalization planner";
    plan.aliasPlan.allocations.clear();
    for (const auto& resource : plan.resources) {
        if (!IsTransientAllocatableResource(resource)) {
            continue;
        }
        // Allocation demand is live demand. A transient whose only uses were culled has no
        // post-cull lifetime interval, needs no backing range, and is skipped by
        // BuildPhysicalizationPlan for the same reason. Keeping the two calibers aligned makes
        // RequiresTransientPhysicalization() exactly "the planner has work to do".
        if (resource.lifetimeInterval.firstUsePassIndex == kInvalidPassIndex) {
            continue;
        }
        TransientAllocation allocation{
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

[[nodiscard]] auto ValidateScratchAndAccelerationStructures(CompilePlan& plan) -> Result<void> {
    for (const auto& resource : plan.resources) {
        if (resource.kind == ResourceKind::AccelerationStructure && resource.sizeBytes == 0) {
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
            if (use.kind == UseKind::AccelerationStructureBuild ||
                use.kind == UseKind::AccelerationStructureUpdate) {
                const auto* accelerationStructure = FindResourceRecord(plan, use.resource);
                if (accelerationStructure == nullptr ||
                    accelerationStructure->kind != ResourceKind::AccelerationStructure) {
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
            if (use.kind == UseKind::AccelerationStructureRead) {
                const auto* accelerationStructure = FindResourceRecord(plan, use.resource);
                if (accelerationStructure == nullptr ||
                    accelerationStructure->kind != ResourceKind::AccelerationStructure) {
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

auto FindResourceRecord(CompilePlan& plan, ResourceHandle resource) -> ResourceRecord* {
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

auto FindResourceRecord(const CompilePlan& plan, ResourceHandle resource) -> const ResourceRecord* {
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

auto BuildDebugDump(const CompilePlan& plan, const std::string& failureReason,
                    const PhysicalizationPlan* physicalization) -> DebugDump {
    std::ostringstream out;
    out << "DebugDump\n";
    if (!failureReason.empty()) {
        out << "failure: " << failureReason << "\n";
    }
    out << "passes:\n";
    for (const auto& pass : plan.passes) {
        out << "  [" << pass.passIndex << "] " << pass.name << (pass.culled ? " culled" : " live")
            << "\n";
    }
    if (!plan.queuePlan.batches.empty()) {
        out << "queue batches:\n";
        for (const auto& batch : plan.queuePlan.batches) {
            out << "  [" << batch.batchId << "] queue=" << rhi::QueueIndex(batch.queue)
                << " passes=";
            for (const auto pass : batch.passes)
                out << pass << " ";
            out << "predecessors=";
            for (const auto predecessor : batch.predecessors)
                out << predecessor << " ";
            out << "\n";
        }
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
    const auto policy = physicalization ? physicalization->policy : plan.aliasPlan.policy;
    const auto& policyReason =
        physicalization ? physicalization->policyReason : plan.aliasPlan.policyReason;
    switch (policy) {
    case AliasPolicy::ConservativeNoReuse:
        policyName = "conservative-no-reuse";
        break;
    case AliasPolicy::AliasDisabledByCapabilityOrBudget:
        policyName = "alias-disabled";
        break;
    case AliasPolicy::PhysicalAliasingEnabled:
        policyName = "physical-aliasing";
        break;
    }
    out << "alias-plan: " << policyName;
    if (!policyReason.empty()) {
        out << " (" << policyReason << ")";
    }
    out << "\n";
    if (physicalization) {
        out << "  logical=" << physicalization->logicalBytes
            << " backing=" << physicalization->backingBytes
            << " occupied=" << physicalization->occupiedBytes
            << " zero-offset-reference=" << physicalization->zeroOffsetReferenceBytes << "\n";
        for (const auto& block : physicalization->blocks) {
            out << "  block=" << block.blockIndex << " members=" << block.members.size()
                << " size=" << block.capacity
                << " alignment=" << block.requirements.backingBlockAlignment
                << " heap-class=" << static_cast<unsigned>(block.requirements.heapClass)
                << " dedicated=" << block.requirements.requiresDedicatedAllocation;
            if (block.rejectionReason)
                out << " rejected: " << block.rejectionReason;
            out << "\n";
        }
        for (const auto& placement : physicalization->placements)
            out << "  resource=" << placement.resource << " block=" << placement.blockIndex
                << " offset=" << placement.offset << " size=" << placement.requiredSize
                << " alignment=" << placement.requiredAlignment << "\n";
        for (const auto& resource : physicalization->placedResourceRequirements)
            if (resource.requirements.prefersDedicatedAllocation)
                out << "  resource=" << resource.resource << " prefers-dedicated=1\n";
    } else {
        for (const auto& allocation : plan.aliasPlan.allocations)
            out << "  allocation=" << allocation.allocationIndex
                << " resource=" << allocation.resource << " aliases=false\n";
    }
    return DebugDump{.text = out.str()};
}

auto BuildCompilePlan(const Builder& builder, const rhi::QueueTopology& topology)
    -> Result<CompilePlan> {
    CompilePlan plan;

    const auto& resources = builder.GetResourceDeclarations();
    for (const auto& resource : resources) {
        if (IsTextureKind(resource.kind)) {
            DUCT_TRY(ValidateTextureDesc(resource.desc, resource.handle));
            auto importedValidation =
                ValidateImportedTextureDesc(resource.desc, resource.kind, resource.handle);
            if (importedValidation.IsErr()) {
                return Result<CompilePlan>::Err(std::move(importedValidation).TakeError());
            }
            if (resource.kind == ResourceKind::ImportedTexture && !resource.texture.IsValid()) {
                return Result<CompilePlan>::Err(ErrorCode::InvalidData,
                                                "FrameGraph::Compile: imported texture resource " +
                                                    std::to_string(resource.handle) +
                                                    " has invalid RHI texture handle",
                                                duct::ErrorSubsystem::Rendering);
            }
            if (resource.kind == ResourceKind::ImportedTexture &&
                rhi::HasAnyFlag(resource.desc.usage, rhi::TextureUsage::Storage) &&
                std::ranges::any_of(resources, [&](const auto& other) {
                    return other.handle != resource.handle && other.texture == resource.texture;
                })) {
                return Result<CompilePlan>::Err(ErrorCode::InvalidData,
                                                "FrameGraph::Compile: import a Storage texture "
                                                "only once (all mips share one state)",
                                                ErrorSubsystem::Rendering);
            }
            if (resource.kind == ResourceKind::ImportedPresentationTarget &&
                !resource.presentationTarget.IsValid()) {
                return Result<CompilePlan>::Err(
                    ErrorCode::InvalidData,
                    "FrameGraph::Compile: imported presentation target resource " +
                        std::to_string(resource.handle) + " has an invalid target handle",
                    duct::ErrorSubsystem::Rendering);
            }
            if (resource.kind == ResourceKind::HistoryTexture) {
                auto historyValidation = ValidateHistoryTextureDesc(
                    resource.desc, resource.historyDesc, resource.handle);
                if (historyValidation.IsErr()) {
                    return Result<CompilePlan>::Err(std::move(historyValidation).TakeError());
                }
                if (!resource.texture.IsValid()) {
                    return Result<CompilePlan>::Err(
                        ErrorCode::InvalidData,
                        "FrameGraph::Compile: history texture resource " +
                            std::to_string(resource.handle) + " has invalid RHI texture handle",
                        duct::ErrorSubsystem::Rendering);
                }
            }
        }
        if (IsBufferKind(resource.kind) && resource.kind != ResourceKind::ScratchBuffer) {
            DUCT_TRY(ValidateBufferDesc(resource.bufferDesc, resource.handle));
            if (resource.kind == ResourceKind::ImportedBuffer) {
                auto importedValidation =
                    ValidateImportedBufferDesc(resource.bufferDesc, resource.handle);
                if (importedValidation.IsErr()) {
                    return Result<CompilePlan>::Err(std::move(importedValidation).TakeError());
                }
                if (!resource.buffer.IsValid()) {
                    return Result<CompilePlan>::Err(
                        ErrorCode::InvalidData,
                        "FrameGraph::Compile: imported buffer resource " +
                            std::to_string(resource.handle) + " has invalid RHI buffer handle",
                        duct::ErrorSubsystem::Rendering);
                }
            }
            if (resource.kind == ResourceKind::HistoryBuffer) {
                auto historyValidation = ValidateHistoryBufferDesc(
                    resource.bufferDesc, resource.historyDesc, resource.handle);
                if (historyValidation.IsErr()) {
                    return Result<CompilePlan>::Err(std::move(historyValidation).TakeError());
                }
                if (!resource.buffer.IsValid()) {
                    return Result<CompilePlan>::Err(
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
        rhi::ResourceState initialState = rhi::ResourceState::Undefined;
        if (resource.kind == ResourceKind::AccelerationStructure) {
            name = !resource.name.empty() ? resource.name
                                          : (resource.accelerationStructureDesc.debugName
                                                 ? resource.accelerationStructureDesc.debugName
                                                 : "");
            sizeBytes = resource.accelerationStructureDesc.sizeBytes;
            bufferUsage = rhi::BufferUsage::Storage;
            lifetime = resource.accelerationStructure.IsValid()
                           ? FrameResourceLifetime::ImportedPersistent
                           : FrameResourceLifetime::Transient;
            initialState = resource.accelerationStructureDesc.initialState;
        } else if (resource.kind == ResourceKind::ScratchBuffer) {
            name = !resource.name.empty()
                       ? resource.name
                       : (resource.scratchDesc.debugName ? resource.scratchDesc.debugName : "");
            sizeBytes = resource.scratchDesc.sizeBytes;
            bufferUsage = rhi::BufferUsage::AccelerationStructureScratch |
                          rhi::BufferUsage::DeviceAddressable;
            memoryUsage = rhi::MemoryUsage::GpuOnly;
            lifetime = FrameResourceLifetime::Scratch;
        } else if (resource.kind == ResourceKind::ImportedTexture ||
                   resource.kind == ResourceKind::ImportedPresentationTarget) {
            initialState = resource.desc.initialState;
        } else if (resource.kind == ResourceKind::ImportedBuffer) {
            initialState = resource.bufferDesc.initialState;
        } else if (IsHistoryKind(resource.kind)) {
            initialState = resource.historyDesc.initialState;
        }

        plan.resources.push_back(ResourceRecord{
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
            .accelerationStructure = resource.accelerationStructure,
            .sizeBytes = sizeBytes,
            .bufferUsage = bufferUsage,
            .memoryUsage = memoryUsage,
            .importedOwnership =
                resource.accelerationStructure.IsValid()
                    ? ImportedResourceOwnership::ExternalOwner
                    : (IsBufferKind(resource.kind) ? resource.bufferDesc.importedOwnership
                                                   : resource.desc.importedOwnership),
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
            .finalState = IsBufferKind(resource.kind) ? resource.bufferDesc.finalState
                                                      : rhi::ResourceState::Undefined,
            .initialShaderReadStages = resource.kind == ResourceKind::AccelerationStructure
                                           ? resource.accelerationStructureDesc.initialReadStages
                                       : IsBufferKind(resource.kind)
                                           ? resource.bufferDesc.initialShaderReadStages
                                           : resource.desc.initialShaderReadStages,
            .finalShaderReadStages = resource.desc.finalShaderReadStages,
            .historyInitialized = resource.historyDesc.initialized,
            .concurrentQueueRead = resource.bufferDesc.concurrentQueueRead,
            .historyLastProducedFrameSerial = resource.historyDesc.lastProducedFrameSerial,
            .historyLastProducedExtentSerial = resource.historyDesc.lastProducedExtentSerial,
        });
        if (resource.kind == ResourceKind::ScratchBuffer)
            plan.resources.back().scratchWorkspace = resource.scratchDesc.workspace;
    }
    RebuildResourceIndex(plan);

    std::unordered_set<std::string> passNames;
    const auto& declarations = builder.GetDeclarations();
    plan.passes.reserve(declarations.size());

    for (std::size_t declarationIndex = 0; declarationIndex < declarations.size();
         ++declarationIndex) {
        const auto& declaration = declarations[declarationIndex];

        if (declaration.name.empty()) {
            return Result<CompilePlan>::Err(ErrorCode::InvalidData,
                                            "FrameGraph::Compile: pass[" +
                                                std::to_string(declarationIndex) +
                                                "] has empty name",
                                            duct::ErrorSubsystem::Rendering);
        }
        if (!passNames.insert(declaration.name).second) {
            return Result<CompilePlan>::Err(ErrorCode::InvalidData,
                                            "FrameGraph::Compile: duplicate pass name '" +
                                                declaration.name + "'",
                                            duct::ErrorSubsystem::Rendering);
        }
        if (!declaration.execute) {
            return Result<CompilePlan>::Err(ErrorCode::InvalidData,
                                            "FrameGraph::Compile: pass '" + declaration.name +
                                                "' has null callback",
                                            duct::ErrorSubsystem::Rendering);
        }

        const auto passIndex = static_cast<std::uint32_t>(plan.passes.size());
        PassRecord pass;
        pass.passIndex = passIndex;
        pass.declarationIndex = static_cast<std::uint32_t>(declarationIndex);
        pass.name = declaration.name;
        pass.type = declaration.type;
        pass.preferredQueue = declaration.options.preferredQueue;
        const auto preferred = pass.preferredQueue;
        if ((preferred == rhi::GpuQueueClass::Compute && pass.type != PassType::Compute &&
             pass.type != PassType::Copy) ||
            (preferred == rhi::GpuQueueClass::Copy && pass.type != PassType::Copy)) {
            return Result<CompilePlan>::Err(ErrorCode::InvalidData,
                                            "Incompatible preferred queue for FrameGraph pass '" +
                                                pass.name + "'",
                                            ErrorSubsystem::Rendering);
        }
        const auto actual = topology.Resolve(preferred);
        if (actual != rhi::GpuQueueClass::Graphics) {
            const auto& caps = topology.channels[rhi::QueueIndex(actual)];
            if ((pass.type == PassType::Compute && caps.compute) ||
                (pass.type == PassType::Copy && caps.copy)) {
                pass.executionQueue = actual;
            }
        }
        pass.hasSideEffects = declaration.options.hasSideEffects;

        pass.uses.reserve(declaration.uses.size());
        for (const auto& use : declaration.uses) {
            auto validation = ValidateResourceHandle(builder, use.resource, declaration.name,
                                                     UsageName(use.kind));
            if (validation.IsErr()) {
                return Result<CompilePlan>::Err(std::move(validation).TakeError());
            }
            DUCT_TRY(ValidateUseIntent(use, declaration.name));
            auto scheduled = use;
            scheduled.queue = IntentFor(pass.executionQueue);
            pass.uses.push_back(scheduled);
            NoteUse(plan, scheduled, passIndex);
        }

        plan.passes.push_back(std::move(pass));
    }

    for (const auto& declaration : builder.GetResourceDeclarations()) {
        if (!declaration.desc.discardContentsBeforeFirstWrite) {
            continue;
        }
        const ResourceUse* firstUse = nullptr;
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
        if (firstUse == nullptr || firstUse->kind != UseKind::Write ||
            (firstUse->state != rhi::ResourceState::CopyDst &&
             firstUse->state != rhi::ResourceState::ShaderWrite)) {
            return Result<CompilePlan>::Err(
                ErrorCode::InvalidData,
                "FrameGraph::Compile: discard-before-first-write texture " +
                    std::to_string(declaration.handle) +
                    " must first be fully initialized by a copy or storage write",
                duct::ErrorSubsystem::Rendering);
        }
    }

    auto scratchValidation = ValidateScratchAndAccelerationStructures(plan);
    if (scratchValidation.IsErr()) {
        plan.debugDump = BuildDebugDump(plan, std::string(scratchValidation.GetError().Message()));
        return Result<CompilePlan>::Err(std::move(scratchValidation).TakeError());
    }
    auto readBeforeWriteValidation = ValidateReadBeforeWrite(plan);
    if (readBeforeWriteValidation.IsErr()) {
        plan.debugDump =
            BuildDebugDump(plan, std::string(readBeforeWriteValidation.GetError().Message()));
        return Result<CompilePlan>::Err(std::move(readBeforeWriteValidation).TakeError());
    }
    AssignOutputFinalStates(plan);
    const bool requestsAsync = std::ranges::any_of(plan.passes, [](const auto& pass) {
        return pass.executionQueue != rhi::GpuQueueClass::Graphics;
    });
    const auto aliases = requestsAsync ? FindPhysicalIdentities(plan) : PhysicalIdentities{};
    AnalyzePassCulling(plan, aliases);
    RecomputeLifetimesAfterCull(plan);
    DUCT_TRY(AnalyzeQueueBatches(plan, aliases, topology));
    AnalyzeBarriers(plan, aliases, topology);
    AnalyzeAliasPlan(plan);
    plan.debugDump = BuildDebugDump(plan);

    return Result<CompilePlan>::Ok(std::move(plan));
}

auto HappensBefore(const QueuePlan& plan, std::uint32_t before, std::uint32_t after) -> bool {
    if (plan.batches.empty())
        return before < after;
    const auto a = plan.passBatches[before];
    const auto b = plan.passBatches[after];
    if (a == b)
        return before < after;
    const auto ancestor = plan.batches[b].precedesThrough[rhi::QueueIndex(plan.batches[a].queue)];
    return ancestor != kInvalidPassIndex && ancestor >= a;
}

auto GetReads(const PassRecord& pass) -> std::vector<ResourceUse> {
    return FilterUses(pass, UseKind::Read);
}

auto GetWrites(const PassRecord& pass) -> std::vector<ResourceUse> {
    return FilterUses(pass, UseKind::Write);
}

auto GetColorAttachments(const PassRecord& pass) -> std::vector<ResourceUse> {
    return FilterUses(pass, UseKind::ColorAttachment);
}

auto GetDepthAttachments(const PassRecord& pass) -> std::vector<ResourceUse> {
    std::vector<ResourceUse> result = FilterUses(pass, UseKind::DepthAttachment);
    auto readOnly = FilterUses(pass, UseKind::DepthReadAttachment);
    result.insert(result.end(), readOnly.begin(), readOnly.end());
    return result;
}

auto FindFirstUse(const CompilePlan& plan, ResourceHandle resource) -> const ResourceUse* {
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

auto FindLastUse(const CompilePlan& plan, ResourceHandle resource) -> const ResourceUse* {
    const ResourceUse* lastUse = nullptr;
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
