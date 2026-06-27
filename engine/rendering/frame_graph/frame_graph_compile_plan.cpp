#include "frame_graph_compile_plan.h"

#include "engine/rendering/frame_graph/frame_graph.h"

#include <string>
#include <unordered_set>

namespace duct::frame_graph {

namespace {

[[nodiscard]] auto ValidateTextureDesc(const FrameGraphTextureDesc& desc, ResourceHandle handle)
    -> Result<void> {
    if (desc.width == 0) {
        return Result<void>::Err(ErrorCode::InvalidData, "FrameGraph::Compile: texture resource " +
                                                             std::to_string(handle) +
                                                             " has zero width");
    }
    if (desc.height == 0) {
        return Result<void>::Err(ErrorCode::InvalidData, "FrameGraph::Compile: texture resource " +
                                                             std::to_string(handle) +
                                                             " has zero height");
    }
    if (desc.format == rhi::Format::Undefined) {
        return Result<void>::Err(ErrorCode::InvalidData, "FrameGraph::Compile: texture resource " +
                                                             std::to_string(handle) +
                                                             " has undefined format");
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto IsImportedKind(FrameGraphResourceKind kind) noexcept -> bool {
    return kind == FrameGraphResourceKind::ImportedBackbuffer ||
           kind == FrameGraphResourceKind::ImportedTexture ||
           kind == FrameGraphResourceKind::ImportedBuffer;
}

[[nodiscard]] auto IsTextureKind(FrameGraphResourceKind kind) noexcept -> bool {
    return kind == FrameGraphResourceKind::ImportedBackbuffer ||
           kind == FrameGraphResourceKind::ImportedTexture ||
           kind == FrameGraphResourceKind::TransientTexture;
}

[[nodiscard]] auto IsBufferKind(FrameGraphResourceKind kind) noexcept -> bool {
    return kind == FrameGraphResourceKind::ImportedBuffer ||
           kind == FrameGraphResourceKind::TransientBuffer;
}

[[nodiscard]] auto ValidateImportedTextureDesc(const FrameGraphTextureDesc& desc,
                                               FrameGraphResourceKind kind, ResourceHandle handle)
    -> Result<void> {
    if (!IsImportedKind(kind)) {
        return Result<void>::Ok();
    }
    if (desc.importedOwnership == ImportedResourceOwnership::Unknown) {
        return Result<void>::Err(ErrorCode::InvalidData, "FrameGraph::Compile: imported resource " +
                                                             std::to_string(handle) +
                                                             " is missing ownership");
    }
    if (kind == FrameGraphResourceKind::ImportedBackbuffer &&
        desc.importedOwnership != ImportedResourceOwnership::Swapchain) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraph::Compile: imported swapchain resource " +
                                     std::to_string(handle) + " must declare swapchain ownership");
    }
    if (kind == FrameGraphResourceKind::ImportedTexture &&
        desc.importedOwnership == ImportedResourceOwnership::Swapchain) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraph::Compile: imported texture resource " +
                                     std::to_string(handle) +
                                     " must not declare swapchain ownership");
    }
    if (desc.outputKind == FrameOutputKind::None) {
        return Result<void>::Err(ErrorCode::InvalidData, "FrameGraph::Compile: imported resource " +
                                                             std::to_string(handle) +
                                                             " is missing output kind");
    }
    if (desc.outputPolicy == FrameOutputPolicy::None) {
        return Result<void>::Err(ErrorCode::InvalidData, "FrameGraph::Compile: imported resource " +
                                                             std::to_string(handle) +
                                                             " is missing output policy");
    }
    if (kind == FrameGraphResourceKind::ImportedBackbuffer &&
        desc.outputKind != FrameOutputKind::Swapchain) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraph::Compile: imported backbuffer resource " +
                                     std::to_string(handle) +
                                     " must declare swapchain output kind");
    }
    if (desc.outputPolicy == FrameOutputPolicy::OneFrameLatencyViewport) {
        if (desc.outputKind != FrameOutputKind::Viewport) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "FrameGraph::Compile: one-frame-latency policy is valid only for viewport output");
        }
        if (desc.frameSerial == 0 || desc.lastProducedFrameSerial == 0) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "FrameGraph::Compile: one-frame-latency viewport resource " +
                                         std::to_string(handle) +
                                         " must carry current and previous frame serial");
        }
        if (desc.frameSerial != desc.lastProducedFrameSerial + 1) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "FrameGraph::Compile: stale viewport frame serial for resource " +
                    std::to_string(handle));
        }
        if (desc.extentSerial != 0 && desc.lastProducedExtentSerial != 0 &&
            desc.extentSerial != desc.lastProducedExtentSerial) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "FrameGraph::Compile: stale viewport output extent for resource " +
                    std::to_string(handle));
        }
    }
    if (desc.lifetime == FrameResourceLifetime::ImportedCurrentFrame &&
        (desc.frameSerial == 0 || desc.frameSlot == kInvalidFrameSlot)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraph::Compile: imported current-frame resource " +
                                     std::to_string(handle) +
                                     " must carry frame serial and frame slot");
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateBufferDesc(const FrameGraphBufferDesc& desc, ResourceHandle handle)
    -> Result<void> {
    if (desc.sizeBytes == 0) {
        return Result<void>::Err(ErrorCode::InvalidData, "FrameGraph::Compile: buffer resource " +
                                                             std::to_string(handle) +
                                                             " has zero size");
    }
    if (desc.usage == rhi::BufferUsage::None) {
        return Result<void>::Err(ErrorCode::InvalidData, "FrameGraph::Compile: buffer resource " +
                                                             std::to_string(handle) +
                                                             " has no usage");
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateImportedBufferDesc(const FrameGraphBufferDesc& desc,
                                              ResourceHandle handle) -> Result<void> {
    if (desc.importedOwnership == ImportedResourceOwnership::Unknown) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraph::Compile: imported buffer resource " +
                                     std::to_string(handle) + " is missing ownership");
    }
    if (desc.importedOwnership == ImportedResourceOwnership::Swapchain) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraph::Compile: imported buffer resource " +
                                     std::to_string(handle) +
                                     " must not declare swapchain ownership");
    }
    if (desc.lifetime == FrameResourceLifetime::ImportedCurrentFrame &&
        (desc.frameSerial == 0 || desc.frameSlot == kInvalidFrameSlot)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraph::Compile: imported current-frame buffer resource " +
                                     std::to_string(handle) +
                                     " must carry frame serial and frame slot");
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateResourceHandle(const FrameGraphBuilder& builder, ResourceHandle resource,
                                          const std::string& passName, const char* usage)
    -> Result<void> {
    if (resource == kInvalidResourceHandle) {
        return Result<void>::Err(ErrorCode::InvalidData, "FrameGraph::Compile: pass '" + passName +
                                                             "' " + usage +
                                                             " references invalid resource handle");
    }
    if (resource == 0) {
        if (builder.HasImportedBackbuffer()) {
            return Result<void>::Ok();
        }
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraph::Compile: pass '" + passName + "' " + usage +
                                     " references backbuffer handle 0 before ImportBackbuffer");
    }

    if (!builder.IsResourceDeclared(resource)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraph::Compile: pass '" + passName + "' " + usage +
                                     " references unknown resource handle " +
                                     std::to_string(resource));
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto FindResource(FrameGraphCompilePlan& plan, ResourceHandle handle)
    -> FrameGraphResourceRecord* {
    for (auto& resource : plan.resources) {
        if (resource.handle == handle) {
            return &resource;
        }
    }
    return nullptr;
}

void NoteReader(FrameGraphCompilePlan& plan, ResourceHandle handle, std::uint32_t passIndex) {
    if (auto* resource = FindResource(plan, handle)) {
        resource->lastReaderPassIndex = passIndex;
    }
}

void NoteWriter(FrameGraphCompilePlan& plan, ResourceHandle handle, std::uint32_t passIndex) {
    if (auto* resource = FindResource(plan, handle);
        resource && resource->firstWriterPassIndex == kInvalidPassIndex) {
        resource->firstWriterPassIndex = passIndex;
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
    }
    return "Unknown";
}

void NoteUse(FrameGraphCompilePlan& plan, const FrameGraphResourceUse& use,
             std::uint32_t passIndex) {
    switch (use.kind) {
    case FrameGraphUseKind::Read:
        NoteReader(plan, use.resource, passIndex);
        break;
    case FrameGraphUseKind::Write:
    case FrameGraphUseKind::ColorAttachment:
    case FrameGraphUseKind::DepthAttachment:
        NoteWriter(plan, use.resource, passIndex);
        break;
    }
}

[[nodiscard]] auto ValidateUseIntent(const FrameGraphResourceUse& use, const std::string& passName)
    -> Result<void> {
    if (use.state == rhi::ResourceState::Undefined) {
        return Result<void>::Err(ErrorCode::InvalidData, "FrameGraph::Compile: pass '" + passName +
                                                             "' resource " +
                                                             std::to_string(use.resource) +
                                                             " uses undefined resource state");
    }
    if (use.stage == FrameAccessStage::Unknown) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraph::Compile: pass '" + passName + "' resource " +
                                     std::to_string(use.resource) + " is missing access stage");
    }
    if (use.queue == FrameQueueIntent::Unknown) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraph::Compile: pass '" + passName + "' resource " +
                                     std::to_string(use.resource) + " is missing queue intent");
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

} // namespace

auto BuildFrameGraphCompilePlan(const FrameGraphBuilder& builder) -> Result<FrameGraphCompilePlan> {
    FrameGraphCompilePlan plan;

    const auto& resources = builder.GetResourceDeclarations();
    for (const auto& resource : resources) {
        if (IsTextureKind(resource.kind)) {
            const auto validation = ValidateTextureDesc(resource.desc, resource.handle);
            if (validation.IsErr()) {
                return Result<FrameGraphCompilePlan>::Err(validation.GetError(),
                                                          std::string(validation.GetMessage()));
            }
            const auto importedValidation =
                ValidateImportedTextureDesc(resource.desc, resource.kind, resource.handle);
            if (importedValidation.IsErr()) {
                return Result<FrameGraphCompilePlan>::Err(
                    importedValidation.GetError(), std::string(importedValidation.GetMessage()));
            }
            if (resource.kind == FrameGraphResourceKind::ImportedTexture &&
                !resource.texture.IsValid()) {
                return Result<FrameGraphCompilePlan>::Err(
                    ErrorCode::InvalidData, "FrameGraph::Compile: imported texture resource " +
                                                std::to_string(resource.handle) +
                                                " has invalid RHI texture handle");
            }
        }
        if (IsBufferKind(resource.kind)) {
            const auto validation = ValidateBufferDesc(resource.bufferDesc, resource.handle);
            if (validation.IsErr()) {
                return Result<FrameGraphCompilePlan>::Err(validation.GetError(),
                                                          std::string(validation.GetMessage()));
            }
            if (resource.kind == FrameGraphResourceKind::ImportedBuffer) {
                const auto importedValidation =
                    ValidateImportedBufferDesc(resource.bufferDesc, resource.handle);
                if (importedValidation.IsErr()) {
                    return Result<FrameGraphCompilePlan>::Err(
                        importedValidation.GetError(),
                        std::string(importedValidation.GetMessage()));
                }
                if (!resource.buffer.IsValid()) {
                    return Result<FrameGraphCompilePlan>::Err(
                        ErrorCode::InvalidData, "FrameGraph::Compile: imported buffer resource " +
                                                    std::to_string(resource.handle) +
                                                    " has invalid RHI buffer handle");
                }
            }
        }

        plan.resources.push_back(FrameGraphResourceRecord{
            .handle = resource.handle,
            .kind = resource.kind,
            .name =
                !resource.name.empty()
                    ? resource.name
                    : (IsBufferKind(resource.kind)
                           ? (resource.bufferDesc.debugName ? resource.bufferDesc.debugName : "")
                           : (resource.desc.debugName ? resource.desc.debugName : "")),
            .width = resource.desc.width,
            .height = resource.desc.height,
            .format = resource.desc.format,
            .texture = resource.texture,
            .buffer = resource.buffer,
            .sizeBytes = resource.bufferDesc.sizeBytes,
            .bufferUsage = resource.bufferDesc.usage,
            .memoryUsage = resource.bufferDesc.memoryUsage,
            .importedOwnership = IsBufferKind(resource.kind) ? resource.bufferDesc.importedOwnership
                                                             : resource.desc.importedOwnership,
            .lifetime =
                IsBufferKind(resource.kind) ? resource.bufferDesc.lifetime : resource.desc.lifetime,
            .outputKind = resource.desc.outputKind,
            .outputPolicy = resource.desc.outputPolicy,
            .frameSerial = IsBufferKind(resource.kind) ? resource.bufferDesc.frameSerial
                                                       : resource.desc.frameSerial,
            .frameSlot = IsBufferKind(resource.kind) ? resource.bufferDesc.frameSlot
                                                     : resource.desc.frameSlot,
            .extentSerial = resource.desc.extentSerial,
            .lastProducedFrameSerial = resource.desc.lastProducedFrameSerial,
            .lastProducedExtentSerial = resource.desc.lastProducedExtentSerial,
        });
    }

    std::unordered_set<std::string> passNames;
    const auto& declarations = builder.GetDeclarations();
    plan.passes.reserve(declarations.size());

    for (std::size_t declarationIndex = 0; declarationIndex < declarations.size();
         ++declarationIndex) {
        const auto& declaration = declarations[declarationIndex];

        if (declaration.name.empty()) {
            return Result<FrameGraphCompilePlan>::Err(
                ErrorCode::InvalidData, "FrameGraph::Compile: pass[" +
                                            std::to_string(declarationIndex) + "] has empty name");
        }
        if (!passNames.insert(declaration.name).second) {
            return Result<FrameGraphCompilePlan>::Err(ErrorCode::InvalidData,
                                                      "FrameGraph::Compile: duplicate pass name '" +
                                                          declaration.name + "'");
        }
        if (!declaration.execute) {
            return Result<FrameGraphCompilePlan>::Err(ErrorCode::InvalidData,
                                                      "FrameGraph::Compile: pass '" +
                                                          declaration.name + "' has null callback");
        }

        const auto passIndex = static_cast<std::uint32_t>(plan.passes.size());
        FrameGraphPassRecord pass;
        pass.passIndex = passIndex;
        pass.declarationIndex = static_cast<std::uint32_t>(declarationIndex);
        pass.name = declaration.name;
        pass.type = declaration.type;

        pass.uses.reserve(declaration.uses.size());
        for (const auto& use : declaration.uses) {
            const auto validation = ValidateResourceHandle(builder, use.resource, declaration.name,
                                                           UsageName(use.kind));
            if (validation.IsErr()) {
                return Result<FrameGraphCompilePlan>::Err(validation.GetError(),
                                                          std::string(validation.GetMessage()));
            }
            const auto intentValidation = ValidateUseIntent(use, declaration.name);
            if (intentValidation.IsErr()) {
                return Result<FrameGraphCompilePlan>::Err(
                    intentValidation.GetError(), std::string(intentValidation.GetMessage()));
            }
            pass.uses.push_back(use);
            NoteUse(plan, use, passIndex);
        }

        plan.passes.push_back(std::move(pass));
    }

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
    return FilterUses(pass, FrameGraphUseKind::DepthAttachment);
}

auto FindFirstUse(const FrameGraphCompilePlan& plan, ResourceHandle resource)
    -> const FrameGraphResourceUse* {
    for (const auto& pass : plan.passes) {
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
    for (const auto& pass : plan.passes) {
        for (const auto& use : pass.uses) {
            if (use.resource == resource) {
                lastUse = &use;
            }
        }
    }
    return lastUse;
}

} // namespace duct::frame_graph
