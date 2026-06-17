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

} // namespace

auto BuildFrameGraphCompilePlan(const FrameGraphBuilder& builder) -> Result<FrameGraphCompilePlan> {
    FrameGraphCompilePlan plan;

    if (builder.HasImportedBackbuffer()) {
        plan.resources.push_back(FrameGraphResourceRecord{
            .handle = 0,
            .kind = FrameGraphResourceKind::ImportedBackbuffer,
            .name = builder.GetBackbufferName(),
        });
    }

    const auto& resources = builder.GetResourceDeclarations();
    for (const auto& resource : resources) {
        const auto validation = ValidateTextureDesc(resource.desc, resource.handle);
        if (validation.IsErr()) {
            return Result<FrameGraphCompilePlan>::Err(validation.GetError(),
                                                      std::string(validation.GetMessage()));
        }
        if (resource.kind == FrameGraphResourceKind::ImportedTexture &&
            !resource.texture.IsValid()) {
            return Result<FrameGraphCompilePlan>::Err(
                ErrorCode::InvalidData, "FrameGraph::Compile: imported texture resource " +
                                            std::to_string(resource.handle) +
                                            " has invalid RHI texture handle");
        }

        plan.resources.push_back(FrameGraphResourceRecord{
            .handle = resource.handle,
            .kind = resource.kind,
            .name = !resource.name.empty()
                        ? resource.name
                        : (resource.desc.debugName ? resource.desc.debugName : ""),
            .width = resource.desc.width,
            .height = resource.desc.height,
            .format = resource.desc.format,
            .texture = resource.texture,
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

        pass.reads.reserve(declaration.reads.size());
        for (const auto& access : declaration.reads) {
            const auto validation =
                ValidateResourceHandle(builder, access.resource, declaration.name, "Read");
            if (validation.IsErr()) {
                return Result<FrameGraphCompilePlan>::Err(validation.GetError(),
                                                          std::string(validation.GetMessage()));
            }
            pass.reads.push_back({.resource = access.resource, .state = access.state});
            NoteReader(plan, access.resource, passIndex);
        }

        pass.writes.reserve(declaration.writes.size());
        for (const auto& access : declaration.writes) {
            const auto validation =
                ValidateResourceHandle(builder, access.resource, declaration.name, "Write");
            if (validation.IsErr()) {
                return Result<FrameGraphCompilePlan>::Err(validation.GetError(),
                                                          std::string(validation.GetMessage()));
            }
            pass.writes.push_back({.resource = access.resource, .state = access.state});
            NoteWriter(plan, access.resource, passIndex);
        }

        if (declaration.hasColorAttachment) {
            const auto validation = ValidateResourceHandle(builder, declaration.colorAttachment,
                                                           declaration.name, "ColorAttachment");
            if (validation.IsErr()) {
                return Result<FrameGraphCompilePlan>::Err(validation.GetError(),
                                                          std::string(validation.GetMessage()));
            }
            pass.hasColorAttachment = true;
            pass.colorAttachment = {
                .resource = declaration.colorAttachment,
                .loadOp = declaration.colorLoadOp,
                .storeOp = declaration.colorStoreOp,
            };
            NoteWriter(plan, declaration.colorAttachment, passIndex);
        }

        if (declaration.hasDepthAttachment) {
            const auto validation = ValidateResourceHandle(builder, declaration.depthAttachment,
                                                           declaration.name, "DepthAttachment");
            if (validation.IsErr()) {
                return Result<FrameGraphCompilePlan>::Err(validation.GetError(),
                                                          std::string(validation.GetMessage()));
            }
            pass.hasDepthAttachment = true;
            pass.depthAttachment = {
                .resource = declaration.depthAttachment,
                .loadOp = declaration.depthLoadOp,
                .storeOp = declaration.depthStoreOp,
            };
            NoteWriter(plan, declaration.depthAttachment, passIndex);
        }

        plan.passes.push_back(std::move(pass));
    }

    return Result<FrameGraphCompilePlan>::Ok(std::move(plan));
}

} // namespace duct::frame_graph
