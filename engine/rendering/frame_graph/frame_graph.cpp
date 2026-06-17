#include "frame_graph.h"

#include "engine/core/log/log.h"
#include "engine/rendering/rhi/rhi_device.h"

#include <string>
#include <utility>

namespace duct::frame_graph {

// ── FrameGraphBuilder ─────────────────────────────────────────────

auto FrameGraphBuilder::CreateTexture(const FrameGraphTextureDesc& desc) -> ResourceHandle {
    // Texture handles start at 1; 0 is reserved for the imported backbuffer.
    auto handle = static_cast<ResourceHandle>(textures_.size() + 1);
    textures_.push_back(desc);
    Touch();
    return handle;
}

auto FrameGraphBuilder::ImportBackbuffer(const char* name) -> ResourceHandle {
    backbufferName_ = name ? name : "";
    backbufferHandle_ = 0;
    Touch();
    return backbufferHandle_;
}

auto FrameGraphBuilder::Read(ResourceHandle resource, rhi::ResourceState state) -> Result<void> {
    auto validation = ValidateAccess(resource, state, "Read");
    if (validation.IsErr()) {
        return validation;
    }
    declarations_.back().reads.push_back({resource, state});
    Touch();
    return Result<void>::Ok();
}

auto FrameGraphBuilder::Write(ResourceHandle resource, rhi::ResourceState state) -> Result<void> {
    auto validation = ValidateAccess(resource, state, "Write");
    if (validation.IsErr()) {
        return validation;
    }
    declarations_.back().writes.push_back({resource, state});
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
    if (pass.hasColorAttachment) {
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
    pass.hasColorAttachment = true;
    pass.colorAttachment = resource;
    pass.colorLoadOp = loadOp;
    pass.colorStoreOp = storeOp;
    Touch();
    return Result<void>::Ok();
}

auto FrameGraphBuilder::BeginPass(const std::string& name, PassType type, ExecuteCallback execute)
    -> Result<void> {
    if (name.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraphBuilder::BeginPass: pass name must not be empty");
    }
    if (!execute) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraphBuilder::BeginPass: pass '" + name +
                                     "' has null callback");
    }

    PassDeclaration decl;
    decl.name = name;
    decl.type = type;
    decl.execute = std::move(execute);
    declarations_.push_back(std::move(decl));
    Touch();
    return Result<void>::Ok();
}

void FrameGraphBuilder::Reset() {
    declarations_.clear();
    textures_.clear();
    backbufferHandle_ = kInvalidResourceHandle;
    backbufferName_.clear();
    Touch();
}

auto FrameGraphBuilder::ValidateResourceHandle(ResourceHandle resource, const char* accessKind) const
    -> Result<void> {
    const auto passName = declarations_.empty() ? std::string{} : declarations_.back().name;
    if (resource == kInvalidResourceHandle) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraphBuilder::" + std::string(accessKind) + ": pass '" +
                                     passName + "' references invalid resource handle");
    }
    if (resource == 0 && !HasImportedBackbuffer()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraphBuilder::" + std::string(accessKind) + ": pass '" +
                                     passName +
                                     "' references backbuffer handle 0 before ImportBackbuffer");
    }
    if (resource > textures_.size()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraphBuilder::" + std::string(accessKind) + ": pass '" +
                                     passName + "' references unknown resource handle " +
                                     std::to_string(resource));
    }
    return Result<void>::Ok();
}

auto FrameGraphBuilder::ValidateAccess(ResourceHandle resource, rhi::ResourceState state,
                                       const char* accessKind) const -> Result<void> {
    if (declarations_.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraphBuilder::" + std::string(accessKind) +
                                     ": no active pass for resource " +
                                     std::to_string(resource));
    }
    if (state == rhi::ResourceState::Undefined) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraphBuilder::" + std::string(accessKind) + ": pass '" +
                                     declarations_.back().name +
                                     "' uses undefined resource state for resource " +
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
    for (const auto& read : pass.reads) {
        if (read.resource == resource) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "FrameGraphBuilder::" + std::string(accessKind) +
                                         ": pass '" + pass.name +
                                         "' already declares resource " +
                                         std::to_string(resource) + " as Read");
        }
    }
    for (const auto& write : pass.writes) {
        if (write.resource == resource) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "FrameGraphBuilder::" + std::string(accessKind) +
                                         ": pass '" + pass.name +
                                         "' already declares resource " +
                                         std::to_string(resource) + " as Write");
        }
    }
    if (pass.hasColorAttachment && pass.colorAttachment == resource) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraphBuilder::" + std::string(accessKind) + ": pass '" +
                                     pass.name + "' already declares resource " +
                                     std::to_string(resource) + " as ColorAttachment");
    }
    return Result<void>::Ok();
}

// ── FrameGraph ───────────────────────────────────────────────────

auto FrameGraph::Compile() -> Result<void> {
    auto plan = BuildFrameGraphCompilePlan(builder_);
    if (plan.IsErr()) {
        compiled_ = false;
        compilePlan_ = {};
        return Result<void>::Err(plan.GetError(), std::string(plan.GetMessage()));
    }

    compilePlan_ = std::move(plan).Unwrap();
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
            ErrorCode::InvalidData,
            "FrameGraph::GetCompilePlan: graph changed after compile");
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

    ExecuteContext ctx{device, commandList};
    const auto& declarations = builder_.GetDeclarations();

    for (const auto& pass : plan.passes) {
        const auto& declaration = declarations[pass.declarationIndex];
        DUCT_LOG_DEBUG(duct::log::Category{"FrameGraph"}, "Executing pass: %s",
                       pass.name.c_str());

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
    compiled_ = false;
    compiledBuilderGeneration_ = 0;
}

} // namespace duct::frame_graph
