#include "frame_graph.h"

#include "engine/core/log/log.h"
#include "engine/rendering/rhi/rhi_device.h"

#include <string>
#include <utility>

namespace duct::frame_graph {

namespace {

[[nodiscard]] bool PassHasUseKind(const FrameGraphBuilder::PassDeclaration& pass,
                                  FrameGraphUseKind kind) noexcept {
    for (const auto& use : pass.uses) {
        if (use.kind == kind) {
            return true;
        }
    }
    return false;
}

} // namespace

auto ExecuteContext::ResolveTexture(ResourceHandle resource, FrameAccessIntent intent) const
    -> Result<rhi::TextureHandle> {
    bool declaredForPass = false;
    for (const auto& use : pass.uses) {
        if (use.resource != resource) {
            continue;
        }
        if (use.intent == intent) {
            declaredForPass = true;
            break;
        }
    }
    if (!declaredForPass) {
        return Result<rhi::TextureHandle>::Err(ErrorCode::InvalidData,
                                               "FrameGraph ExecuteContext: pass '" + pass.name +
                                                   "' attempted undeclared resource access " +
                                                   std::to_string(resource));
    }
    for (const auto& record : plan.resources) {
        if (record.handle != resource) {
            continue;
        }
        if (record.kind == FrameGraphResourceKind::ImportedBackbuffer) {
            return Result<rhi::TextureHandle>::Err(
                ErrorCode::InvalidData,
                "FrameGraph ExecuteContext: swapchain resource has no persistent texture handle");
        }
        if (!record.texture.IsValid()) {
            return Result<rhi::TextureHandle>::Err(ErrorCode::InvalidData,
                                                   "FrameGraph ExecuteContext: resource " +
                                                       std::to_string(resource) +
                                                       " has no valid imported texture");
        }
        return Result<rhi::TextureHandle>::Ok(record.texture);
    }
    return Result<rhi::TextureHandle>::Err(
        ErrorCode::InvalidData, "FrameGraph ExecuteContext: resource " + std::to_string(resource) +
                                    " is not in the compile plan");
}

auto ExecuteContext::ResolveBuffer(ResourceHandle resource, FrameAccessIntent intent) const
    -> Result<rhi::BufferHandle> {
    bool declaredForPass = false;
    for (const auto& use : pass.uses) {
        if (use.resource != resource) {
            continue;
        }
        if (use.intent == intent) {
            declaredForPass = true;
            break;
        }
    }
    if (!declaredForPass) {
        return Result<rhi::BufferHandle>::Err(ErrorCode::InvalidData,
                                              "FrameGraph ExecuteContext: pass '" + pass.name +
                                                  "' attempted undeclared buffer access " +
                                                  std::to_string(resource));
    }
    for (const auto& record : plan.resources) {
        if (record.handle != resource) {
            continue;
        }
        if (record.kind != FrameGraphResourceKind::ImportedBuffer &&
            record.kind != FrameGraphResourceKind::TransientBuffer &&
            record.kind != FrameGraphResourceKind::HistoryBuffer) {
            return Result<rhi::BufferHandle>::Err(
                ErrorCode::InvalidData, "FrameGraph ExecuteContext: resource " +
                                            std::to_string(resource) + " is not a buffer");
        }
        if (!record.buffer.IsValid()) {
            return Result<rhi::BufferHandle>::Err(ErrorCode::InvalidData,
                                                  "FrameGraph ExecuteContext: resource " +
                                                      std::to_string(resource) +
                                                      " has no valid imported buffer");
        }
        return Result<rhi::BufferHandle>::Ok(record.buffer);
    }
    return Result<rhi::BufferHandle>::Err(
        ErrorCode::InvalidData, "FrameGraph ExecuteContext: resource " + std::to_string(resource) +
                                    " is not in the compile plan");
}

auto ExecuteContext::ResolveAttachmentFinalState(ResourceHandle resource) const
    -> Result<rhi::ResourceState> {
    const FrameGraphResourceUse* currentUse = nullptr;
    for (const auto& use : pass.uses) {
        if (use.resource == resource && use.intent == FrameAccessIntent::Write) {
            currentUse = &use;
            break;
        }
    }
    if (currentUse == nullptr) {
        return Result<rhi::ResourceState>::Err(
            ErrorCode::InvalidData, "FrameGraph ExecuteContext: pass '" + pass.name +
                                        "' requested final state for a resource it does not write");
    }

    for (const auto& barrier : plan.barriers) {
        if (barrier.resource != resource) {
            continue;
        }
        if (barrier.beforePassIndex == kInvalidPassIndex ||
            barrier.beforePassIndex > pass.passIndex) {
            return Result<rhi::ResourceState>::Ok(ToRhiResourceState(barrier.dstState));
        }
    }

    for (const auto& record : plan.resources) {
        if (record.handle == resource && record.finalState != FrameResourceState::Undefined) {
            return Result<rhi::ResourceState>::Ok(ToRhiResourceState(record.finalState));
        }
    }

    return Result<rhi::ResourceState>::Ok(ToRhiResourceState(currentUse->state));
}

// ── FrameGraphBuilder ─────────────────────────────────────────────

auto FrameGraphBuilder::CreateTexture(const FrameGraphTextureDesc& desc) -> ResourceHandle {
    const auto handle = NextResourceHandle();
    resources_.push_back(ResourceDeclaration{
        .handle = handle,
        .kind = FrameGraphResourceKind::TransientTexture,
        .name = desc.debugName ? desc.debugName : "",
        .desc = desc,
    });
    Touch();
    return handle;
}

auto FrameGraphBuilder::CreateBuffer(const FrameGraphBufferDesc& desc) -> ResourceHandle {
    const auto handle = NextResourceHandle();
    resources_.push_back(ResourceDeclaration{
        .handle = handle,
        .kind = FrameGraphResourceKind::TransientBuffer,
        .name = desc.debugName ? desc.debugName : "",
        .bufferDesc = desc,
    });
    Touch();
    return handle;
}

auto FrameGraphBuilder::CreateAccelerationStructure(const AccelerationStructureResourceDesc& desc)
    -> ResourceHandle {
    const auto handle = NextResourceHandle();
    resources_.push_back(ResourceDeclaration{
        .handle = handle,
        .kind = FrameGraphResourceKind::AccelerationStructure,
        .name = desc.debugName ? desc.debugName : "",
        .accelerationStructureDesc = desc,
    });
    Touch();
    return handle;
}

auto FrameGraphBuilder::CreateScratchBuffer(const ScratchBufferLifetime& desc) -> ResourceHandle {
    const auto handle = NextResourceHandle();
    resources_.push_back(ResourceDeclaration{
        .handle = handle,
        .kind = FrameGraphResourceKind::ScratchBuffer,
        .name = desc.debugName ? desc.debugName : "",
        .scratchDesc = desc,
    });
    Touch();
    return handle;
}

auto FrameGraphBuilder::ImportBackbuffer(const char* name, const FrameGraphTextureDesc& desc)
    -> ResourceHandle {
    backbufferName_ = name ? name : "";
    backbufferHandle_ = 0;
    auto existing = FindResourceDeclaration(backbufferHandle_);
    if (existing == nullptr) {
        resources_.push_back(ResourceDeclaration{
            .handle = backbufferHandle_,
            .kind = FrameGraphResourceKind::ImportedBackbuffer,
            .name = backbufferName_,
            .desc = desc,
        });
    } else {
        for (auto& resource : resources_) {
            if (resource.handle == backbufferHandle_) {
                resource.name = backbufferName_;
                resource.desc = desc;
                break;
            }
        }
    }
    Touch();
    return backbufferHandle_;
}

auto FrameGraphBuilder::ImportTexture(const char* name, rhi::TextureHandle texture,
                                      const FrameGraphTextureDesc& desc) -> ResourceHandle {
    const auto handle = NextResourceHandle();
    resources_.push_back(ResourceDeclaration{
        .handle = handle,
        .kind = FrameGraphResourceKind::ImportedTexture,
        .name = name ? name : "",
        .desc = desc,
        .texture = texture,
    });
    Touch();
    return handle;
}

auto FrameGraphBuilder::ImportBuffer(const char* name, rhi::BufferHandle buffer,
                                     const FrameGraphBufferDesc& desc) -> ResourceHandle {
    const auto handle = NextResourceHandle();
    resources_.push_back(ResourceDeclaration{
        .handle = handle,
        .kind = FrameGraphResourceKind::ImportedBuffer,
        .name = name ? name : "",
        .bufferDesc = desc,
        .buffer = buffer,
    });
    Touch();
    return handle;
}

auto FrameGraphBuilder::ImportHistoryTexture(const char* name, rhi::TextureHandle texture,
                                             const FrameGraphTextureDesc& desc,
                                             const HistoryResourceDesc& history) -> ResourceHandle {
    auto historyDesc = desc;
    historyDesc.lifetime = FrameResourceLifetime::HistoryPersistent;
    const auto handle = NextResourceHandle();
    resources_.push_back(ResourceDeclaration{
        .handle = handle,
        .kind = FrameGraphResourceKind::HistoryTexture,
        .name = name ? name : "",
        .desc = historyDesc,
        .historyDesc = history,
        .texture = texture,
    });
    Touch();
    return handle;
}

auto FrameGraphBuilder::ImportHistoryBuffer(const char* name, rhi::BufferHandle buffer,
                                            const FrameGraphBufferDesc& desc,
                                            const HistoryResourceDesc& history) -> ResourceHandle {
    auto historyDesc = desc;
    historyDesc.lifetime = FrameResourceLifetime::HistoryPersistent;
    const auto handle = NextResourceHandle();
    resources_.push_back(ResourceDeclaration{
        .handle = handle,
        .kind = FrameGraphResourceKind::HistoryBuffer,
        .name = name ? name : "",
        .bufferDesc = historyDesc,
        .historyDesc = history,
        .buffer = buffer,
    });
    Touch();
    return handle;
}

auto FrameGraphBuilder::Read(ResourceHandle resource, rhi::ResourceState state,
                             FrameAccessStage stage, FrameQueueIntent queue) -> Result<void> {
    return Read(resource, ToFrameResourceState(state), stage, queue);
}

auto FrameGraphBuilder::Read(ResourceHandle resource, FrameResourceState state,
                             FrameAccessStage stage, FrameQueueIntent queue) -> Result<void> {
    auto validation = ValidateAccess(resource, state, "Read", stage, queue);
    if (validation.IsErr()) {
        return validation;
    }
    declarations_.back().uses.push_back(FrameGraphResourceUse{
        .resource = resource,
        .state = state,
        .kind = FrameGraphUseKind::Read,
        .intent = FrameAccessIntent::Read,
        .stage = stage,
        .queue = queue,
    });
    Touch();
    return Result<void>::Ok();
}

auto FrameGraphBuilder::Write(ResourceHandle resource, rhi::ResourceState state,
                              FrameAccessStage stage, FrameQueueIntent queue) -> Result<void> {
    return Write(resource, ToFrameResourceState(state), stage, queue);
}

auto FrameGraphBuilder::Write(ResourceHandle resource, FrameResourceState state,
                              FrameAccessStage stage, FrameQueueIntent queue) -> Result<void> {
    auto validation = ValidateAccess(resource, state, "Write", stage, queue);
    if (validation.IsErr()) {
        return validation;
    }
    declarations_.back().uses.push_back(FrameGraphResourceUse{
        .resource = resource,
        .state = state,
        .kind = FrameGraphUseKind::Write,
        .intent = FrameAccessIntent::Write,
        .stage = stage,
        .queue = queue,
    });
    Touch();
    return Result<void>::Ok();
}

auto FrameGraphBuilder::BuildAccelerationStructure(ResourceHandle accelerationStructure,
                                                   ResourceHandle scratch) -> Result<void> {
    auto validation = ValidateAccess(
        accelerationStructure, FrameResourceState::AccelerationStructureBuild,
        "BuildAccelerationStructure", FrameAccessStage::ComputeShader, FrameQueueIntent::Compute);
    if (validation.IsErr()) {
        return validation;
    }
    auto scratchValidation = ValidateResourceHandle(scratch, "BuildAccelerationStructureScratch");
    if (scratchValidation.IsErr()) {
        return scratchValidation;
    }
    declarations_.back().uses.push_back(FrameGraphResourceUse{
        .resource = accelerationStructure,
        .state = FrameResourceState::AccelerationStructureBuild,
        .kind = FrameGraphUseKind::AccelerationStructureBuild,
        .intent = FrameAccessIntent::Write,
        .stage = FrameAccessStage::ComputeShader,
        .queue = FrameQueueIntent::Compute,
        .scratch = scratch,
    });
    Touch();
    return Result<void>::Ok();
}

auto FrameGraphBuilder::UpdateAccelerationStructure(ResourceHandle accelerationStructure,
                                                    ResourceHandle scratch) -> Result<void> {
    auto validation = ValidateAccess(
        accelerationStructure, FrameResourceState::AccelerationStructureBuild,
        "UpdateAccelerationStructure", FrameAccessStage::ComputeShader, FrameQueueIntent::Compute);
    if (validation.IsErr()) {
        return validation;
    }
    auto scratchValidation = ValidateResourceHandle(scratch, "UpdateAccelerationStructureScratch");
    if (scratchValidation.IsErr()) {
        return scratchValidation;
    }
    declarations_.back().uses.push_back(FrameGraphResourceUse{
        .resource = accelerationStructure,
        .state = FrameResourceState::AccelerationStructureBuild,
        .kind = FrameGraphUseKind::AccelerationStructureUpdate,
        .intent = FrameAccessIntent::Write,
        .stage = FrameAccessStage::ComputeShader,
        .queue = FrameQueueIntent::Compute,
        .scratch = scratch,
    });
    Touch();
    return Result<void>::Ok();
}

auto FrameGraphBuilder::ReadAccelerationStructure(ResourceHandle accelerationStructure,
                                                  FrameAccessStage stage, FrameQueueIntent queue)
    -> Result<void> {
    auto validation =
        ValidateAccess(accelerationStructure, FrameResourceState::AccelerationStructureRead,
                       "ReadAccelerationStructure", stage, queue);
    if (validation.IsErr()) {
        return validation;
    }
    declarations_.back().uses.push_back(FrameGraphResourceUse{
        .resource = accelerationStructure,
        .state = FrameResourceState::AccelerationStructureRead,
        .kind = FrameGraphUseKind::AccelerationStructureRead,
        .intent = FrameAccessIntent::Read,
        .stage = stage,
        .queue = queue,
    });
    Touch();
    return Result<void>::Ok();
}

auto FrameGraphBuilder::SetColorAttachment(ResourceHandle resource, rhi::LoadOp loadOp,
                                           rhi::StoreOp storeOp) -> Result<void> {
    if (declarations_.empty()) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "FrameGraphBuilder::SetColorAttachment: no active pass for resource " +
                std::to_string(resource));
    }
    auto& pass = declarations_.back();
    if (PassHasUseKind(pass, FrameGraphUseKind::ColorAttachment)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraphBuilder::SetColorAttachment: pass '" + pass.name +
                                     "' already has a color attachment");
    }
    auto handleValidation = ValidateResourceHandle(resource, "ColorAttachment");
    if (handleValidation.IsErr()) {
        return handleValidation;
    }
    auto conflictValidation = ValidateNoPassConflict(pass, resource, "ColorAttachment");
    if (conflictValidation.IsErr()) {
        return conflictValidation;
    }
    pass.uses.push_back(FrameGraphResourceUse{
        .resource = resource,
        .state = FrameResourceState::ColorAttachment,
        .kind = FrameGraphUseKind::ColorAttachment,
        .intent = FrameAccessIntent::Write,
        .stage = FrameAccessStage::ColorAttachment,
        .queue = FrameQueueIntent::Graphics,
        .loadOp = loadOp,
        .storeOp = storeOp,
    });
    Touch();
    return Result<void>::Ok();
}

auto FrameGraphBuilder::SetDepthAttachment(ResourceHandle resource, rhi::LoadOp loadOp,
                                           rhi::StoreOp storeOp) -> Result<void> {
    if (declarations_.empty()) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "FrameGraphBuilder::SetDepthAttachment: no active pass for resource " +
                std::to_string(resource));
    }
    auto& pass = declarations_.back();
    if (PassHasUseKind(pass, FrameGraphUseKind::DepthAttachment)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraphBuilder::SetDepthAttachment: pass '" + pass.name +
                                     "' already has a depth attachment");
    }
    auto handleValidation = ValidateResourceHandle(resource, "DepthAttachment");
    if (handleValidation.IsErr()) {
        return handleValidation;
    }
    auto conflictValidation = ValidateNoPassConflict(pass, resource, "DepthAttachment");
    if (conflictValidation.IsErr()) {
        return conflictValidation;
    }
    pass.uses.push_back(FrameGraphResourceUse{
        .resource = resource,
        .state = FrameResourceState::DepthWrite,
        .kind = FrameGraphUseKind::DepthAttachment,
        .intent = FrameAccessIntent::Write,
        .stage = FrameAccessStage::DepthStencilAttachment,
        .queue = FrameQueueIntent::Graphics,
        .loadOp = loadOp,
        .storeOp = storeOp,
    });
    Touch();
    return Result<void>::Ok();
}

auto FrameGraphBuilder::BeginPass(const std::string& name, PassType type, ExecuteCallback execute)
    -> Result<void> {
    return BeginPass(name, type, std::move(execute), {});
}

auto FrameGraphBuilder::BeginPass(const std::string& name, PassType type, ExecuteCallback execute,
                                  PassOptions options) -> Result<void> {
    if (name.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraphBuilder::BeginPass: pass name must not be empty");
    }
    if (!execute) {
        return Result<void>::Err(ErrorCode::InvalidData, "FrameGraphBuilder::BeginPass: pass '" +
                                                             name + "' has null callback");
    }

    PassDeclaration decl;
    decl.name = name;
    decl.type = type;
    decl.execute = std::move(execute);
    decl.options = options;
    declarations_.push_back(std::move(decl));
    Touch();
    return Result<void>::Ok();
}

void FrameGraphBuilder::Reset() {
    declarations_.clear();
    resources_.clear();
    backbufferHandle_ = kInvalidResourceHandle;
    backbufferName_.clear();
    Touch();
}

auto FrameGraphBuilder::NextResourceHandle() const noexcept -> ResourceHandle {
    // Texture handles start at 1; 0 is reserved for the imported backbuffer.
    ResourceHandle next = 1;
    for (const auto& resource : resources_) {
        if (resource.handle >= next && resource.handle != kInvalidResourceHandle) {
            next = resource.handle + 1;
        }
    }
    return next;
}

auto FrameGraphBuilder::FindResourceDeclaration(ResourceHandle resource) const noexcept
    -> const ResourceDeclaration* {
    for (const auto& declaration : resources_) {
        if (declaration.handle == resource) {
            return &declaration;
        }
    }
    return nullptr;
}

auto FrameGraphBuilder::IsResourceDeclared(ResourceHandle resource) const noexcept -> bool {
    return FindResourceDeclaration(resource) != nullptr;
}

auto FrameGraphBuilder::FindResourceDeclarationFor(ResourceHandle resource) const noexcept
    -> const ResourceDeclaration* {
    return FindResourceDeclaration(resource);
}

auto FrameGraphBuilder::ValidateResourceHandle(ResourceHandle resource,
                                               const char* accessKind) const -> Result<void> {
    const auto passName = declarations_.empty() ? std::string{} : declarations_.back().name;
    if (resource == kInvalidResourceHandle) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraphBuilder::" + std::string(accessKind) + ": pass '" +
                                     passName + "' references invalid resource handle");
    }
    if (resource == 0) {
        if (HasImportedBackbuffer()) {
            return Result<void>::Ok();
        }
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraphBuilder::" + std::string(accessKind) + ": pass '" +
                                     passName +
                                     "' references backbuffer handle 0 before ImportBackbuffer");
    }
    if (FindResourceDeclaration(resource) == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraphBuilder::" + std::string(accessKind) + ": pass '" +
                                     passName + "' references unknown resource handle " +
                                     std::to_string(resource));
    }
    return Result<void>::Ok();
}

auto FrameGraphBuilder::ValidateAccess(ResourceHandle resource, FrameResourceState state,
                                       const char* accessKind, FrameAccessStage stage,
                                       FrameQueueIntent queue) const -> Result<void> {
    if (declarations_.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraphBuilder::" + std::string(accessKind) +
                                     ": no active pass for resource " + std::to_string(resource));
    }
    if (state == FrameResourceState::Undefined) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraphBuilder::" + std::string(accessKind) + ": pass '" +
                                     declarations_.back().name +
                                     "' uses undefined resource state for resource " +
                                     std::to_string(resource));
    }
    if (stage == FrameAccessStage::Unknown) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraphBuilder::" + std::string(accessKind) + ": pass '" +
                                     declarations_.back().name +
                                     "' must declare a concrete access stage for resource " +
                                     std::to_string(resource));
    }
    if (queue == FrameQueueIntent::Unknown) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraphBuilder::" + std::string(accessKind) + ": pass '" +
                                     declarations_.back().name +
                                     "' must declare a concrete queue intent for resource " +
                                     std::to_string(resource));
    }
    auto handleValidation = ValidateResourceHandle(resource, accessKind);
    if (handleValidation.IsErr()) {
        return handleValidation;
    }
    return ValidateNoPassConflict(declarations_.back(), resource, accessKind);
}

auto FrameGraphBuilder::ValidateNoPassConflict(const PassDeclaration& pass, ResourceHandle resource,
                                               const char* accessKind) const -> Result<void> {
    for (const auto& use : pass.uses) {
        if (use.resource != resource) {
            continue;
        }
        const char* existingKind = "Read";
        switch (use.kind) {
        case FrameGraphUseKind::Read:
            existingKind = "Read";
            break;
        case FrameGraphUseKind::Write:
            existingKind = "Write";
            break;
        case FrameGraphUseKind::ColorAttachment:
            existingKind = "ColorAttachment";
            break;
        case FrameGraphUseKind::DepthAttachment:
            existingKind = "DepthAttachment";
            break;
        case FrameGraphUseKind::AccelerationStructureBuild:
            existingKind = "AccelerationStructureBuild";
            break;
        case FrameGraphUseKind::AccelerationStructureUpdate:
            existingKind = "AccelerationStructureUpdate";
            break;
        case FrameGraphUseKind::AccelerationStructureRead:
            existingKind = "AccelerationStructureRead";
            break;
        }
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraphBuilder::" + std::string(accessKind) + ": pass '" +
                                     pass.name + "' already declares resource " +
                                     std::to_string(resource) + " as " + existingKind);
    }
    return Result<void>::Ok();
}

// ── FrameGraph ───────────────────────────────────────────────────

auto FrameGraph::Compile() -> Result<void> {
    auto plan = BuildFrameGraphCompilePlan(builder_);
    if (plan.IsErr()) {
        compiled_ = false;
        FrameGraphCompilePlan failedPlan;
        failedPlan.debugDump = FrameGraphDebugDump{
            .text = "FrameGraphDebugDump\nfailure: " + std::string(plan.GetMessage()) + "\n"};
        compilePlan_ = failedPlan;
        lastDebugDump_ = failedPlan.debugDump;
        return Result<void>::Err(plan.GetError(), std::string(plan.GetMessage()));
    }

    compilePlan_ = std::move(plan).Unwrap();
    lastDebugDump_ = compilePlan_.debugDump;
    compiled_ = true;
    compiledBuilderGeneration_ = builder_.GetMutationGeneration();
    DUCT_LOG_INFO(duct::log::Category{"FrameGraph"}, "Compiled %zu passes",
                  compilePlan_.passes.size());
    return Result<void>::Ok();
}

auto FrameGraph::GetCompilePlan() const
    -> Result<std::reference_wrapper<const FrameGraphCompilePlan>> {
    if (!compiled_) {
        return Result<std::reference_wrapper<const FrameGraphCompilePlan>>::Err(
            ErrorCode::InvalidData,
            "FrameGraph::GetCompilePlan: graph must be compiled before querying the plan");
    }
    if (compiledBuilderGeneration_ != builder_.GetMutationGeneration()) {
        return Result<std::reference_wrapper<const FrameGraphCompilePlan>>::Err(
            ErrorCode::InvalidData, "FrameGraph::GetCompilePlan: graph changed after compile");
    }
    return Result<std::reference_wrapper<const FrameGraphCompilePlan>>::Ok(std::cref(compilePlan_));
}

auto FrameGraph::Execute(rhi::RHIDevice& device, rhi::RHICommandList& commandList) -> Result<void> {
    auto planResult = GetCompilePlan();
    if (planResult.IsErr()) {
        return Result<void>::Err(planResult.GetError(), std::string(planResult.GetMessage()));
    }

    const auto& plan = planResult.Unwrap().get();
    if (plan.passes.empty()) {
        return Result<void>::Ok();
    }

    const auto& declarations = builder_.GetDeclarations();

    for (const auto passIndex : plan.execution.passes) {
        const auto& pass = plan.passes[passIndex];
        const auto& declaration = declarations[pass.declarationIndex];
        ExecuteContext ctx{device, commandList, plan, pass};
        DUCT_LOG_DEBUG(duct::log::Category{"FrameGraph"}, "Executing pass: %s", pass.name.c_str());

        auto result = declaration.execute(ctx);
        if (result.IsErr()) {
            DUCT_LOG_ERROR(duct::log::Category{"FrameGraph"}, "Pass '%s' failed: %.*s",
                           pass.name.c_str(), static_cast<int>(result.GetMessage().size()),
                           result.GetMessage().data());
            return Result<void>::Err(result.GetError(),
                                     "FrameGraph: pass '" + pass.name +
                                         "' failed: " + std::string(result.GetMessage()));
        }
    }

    return Result<void>::Ok();
}

void FrameGraph::Reset() {
    builder_.Reset();
    compilePlan_ = {};
    lastDebugDump_ = {};
    compiled_ = false;
    compiledBuilderGeneration_ = 0;
}

} // namespace duct::frame_graph
