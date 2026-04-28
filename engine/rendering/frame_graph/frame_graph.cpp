#include "frame_graph.h"

#include "engine/core/log/log.h"
#include "engine/rendering/rhi/rhi_device.h"

#include <string>
#include <unordered_set>
#include <utility>

namespace duct {
namespace frame_graph {

// ── FrameGraphBuilder ─────────────────────────────────────────────

auto FrameGraphBuilder::CreateTexture(const FrameGraphTextureDesc& desc) -> ResourceHandle {
    // Texture handles start at 1; 0 is reserved for the imported backbuffer.
    auto handle = static_cast<ResourceHandle>(textures_.size() + 1);
    textures_.push_back(desc);
    Touch();
    return handle;
}

auto FrameGraphBuilder::ImportBackbuffer(const char* name) -> ResourceHandle {
    if (name) {
        backbufferName_ = name;
    }
    backbufferHandle_ = 0;
    Touch();
    return backbufferHandle_;
}

void FrameGraphBuilder::Read(ResourceHandle resource, rhi::ResourceState state) {
    if (passes_.empty()) return;
    passes_.back().reads.push_back({resource, state});
    Touch();
}

void FrameGraphBuilder::Write(ResourceHandle resource, rhi::ResourceState state) {
    if (passes_.empty()) return;
    passes_.back().writes.push_back({resource, state});
    Touch();
}

void FrameGraphBuilder::SetColorAttachment(ResourceHandle resource,
                                           rhi::LoadOp loadOp,
                                           rhi::StoreOp storeOp) {
    if (passes_.empty()) return;
    auto& pass = passes_.back();
    pass.hasColorAttachment = true;
    pass.colorAttachment = resource;
    pass.colorLoadOp = loadOp;
    pass.colorStoreOp = storeOp;
    Touch();
}

void FrameGraphBuilder::BeginPass(const std::string& name, PassType type, ExecuteCallback execute) {
    PassDeclaration decl;
    decl.name = name;
    decl.type = type;
    decl.execute = std::move(execute);
    passes_.push_back(std::move(decl));
    Touch();
}

void FrameGraphBuilder::Reset() {
    passes_.clear();
    textures_.clear();
    backbufferHandle_ = kInvalidResourceHandle;
    Touch();
}

// ── FrameGraph ───────────────────────────────────────────────────

auto FrameGraph::AddPass(PassDesc desc) -> PassHandle {
    const PassHandle handle = static_cast<PassHandle>(passes_.size());
    passes_.push_back(std::move(desc));
    compiled_ = false;
    return handle;
}

auto FrameGraph::Compile() -> Result<void> {
    if (passes_.empty() && builder_.GetDeclarations().empty()) {
        DUCT_LOG_DEBUG(duct::log::Category{"FrameGraph"}, "Compile: no passes to compile");
        compiled_ = true;
        compiledBuilderGeneration_ = builder_.GetMutationGeneration();
        return Result<void>::Ok();
    }

    // Validate passes added via AddPass (legacy path).
    std::unordered_set<std::string> nameSet;
    for (std::size_t i = 0; i < passes_.size(); ++i) {
        const auto& pass = passes_[i];

        if (pass.name.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "FrameGraph::Compile: pass[" + std::to_string(i) +
                                     "] has empty name");
        }

        if (nameSet.contains(pass.name)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "FrameGraph::Compile: duplicate pass name '" +
                                     pass.name + "'");
        }
        nameSet.insert(pass.name);

        if (!pass.execute) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "FrameGraph::Compile: pass '" + pass.name +
                                     "' has null callback");
        }
    }

    // Validate builder declarations.
    for (const auto& decl : builder_.GetDeclarations()) {
        if (decl.name.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "FrameGraph::Compile: builder pass has empty name");
        }
        if (nameSet.contains(decl.name)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "FrameGraph::Compile: duplicate pass name '" +
                                     decl.name + "'");
        }
        nameSet.insert(decl.name);

        if (!decl.execute) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "FrameGraph::Compile: builder pass '" + decl.name +
                                     "' has null callback");
        }

        // Validate color attachment reference if set.
        if (decl.hasColorAttachment && decl.colorAttachment == kInvalidResourceHandle) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "FrameGraph::Compile: pass '" + decl.name +
                                     "' references invalid color attachment");
        }
    }

    compiled_ = true;
    compiledBuilderGeneration_ = builder_.GetMutationGeneration();
    DUCT_LOG_INFO(duct::log::Category{"FrameGraph"},
                  "Compiled %zu passes", passes_.size() + builder_.GetDeclarations().size());
    return Result<void>::Ok();
}

auto FrameGraph::Execute(rhi::RHIDevice& device, rhi::RHICommandList& commandList)
    -> Result<void> {
    if (!compiled_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraph::Execute: graph must be compiled before execution");
    }
    if (compiledBuilderGeneration_ != builder_.GetMutationGeneration()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraph::Execute: graph changed after compile");
    }

    ExecuteContext ctx{device, commandList};

    // Execute legacy passes first.
    for (const auto& pass : passes_) {
        DUCT_LOG_DEBUG(duct::log::Category{"FrameGraph"},
                       "Executing pass: %s", pass.name.c_str());

        auto result = pass.execute(ctx);
        if (result.IsErr()) {
            DUCT_LOG_ERROR(duct::log::Category{"FrameGraph"},
                           "Pass '%s' failed: %.*s",
                           pass.name.c_str(),
                           static_cast<int>(result.GetMessage().size()),
                           result.GetMessage().data());
            return Result<void>::Err(result.GetError(),
                                     "FrameGraph: pass '" + pass.name + "' failed: " +
                                     std::string(result.GetMessage()));
        }
    }

    // Execute builder-declared passes.
    for (const auto& decl : builder_.GetDeclarations()) {
        DUCT_LOG_DEBUG(duct::log::Category{"FrameGraph"},
                       "Executing pass: %s", decl.name.c_str());

        auto result = decl.execute(ctx);
        if (result.IsErr()) {
            DUCT_LOG_ERROR(duct::log::Category{"FrameGraph"},
                           "Pass '%s' failed: %.*s",
                           decl.name.c_str(),
                           static_cast<int>(result.GetMessage().size()),
                           result.GetMessage().data());
            return Result<void>::Err(result.GetError(),
                                     "FrameGraph: pass '" + decl.name + "' failed: " +
                                     std::string(result.GetMessage()));
        }
    }

    return Result<void>::Ok();
}

void FrameGraph::Reset() {
    passes_.clear();
    builder_.Reset();
    compiled_ = false;
}

} // namespace frame_graph
} // namespace duct
