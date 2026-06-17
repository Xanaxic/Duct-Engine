#include "frame_graph_compile_plan.h"

#include "engine/rendering/frame_graph/frame_graph.h"

#include <string>
#include <unordered_set>

namespace duct::frame_graph {

namespace {

[[nodiscard]] auto ValidateTextureDesc(const FrameGraphTextureDesc& desc, ResourceHandle handle)
    -> Result<void> {
    if (desc.width == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraph::Compile: texture resource " +
                                     std::to_string(handle) + " has zero width");
    }
    if (desc.height == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraph::Compile: texture resource " +
                                     std::to_string(handle) + " has zero height");
    }
    if (desc.format == rhi::Format::Undefined) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraph::Compile: texture resource " +
                                     std::to_string(handle) + " has undefined format");
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateResourceHandle(const FrameGraphBuilder& builder, ResourceHandle resource,
                                          const std::string& passName, const char* usage)
    -> Result<void> {
    if (resource == kInvalidResourceHandle) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraph::Compile: pass '" + passName + "' " + usage +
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

    if (resource > builder.GetTextures().size()) {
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

auto BuildFrameGraphCompilePlan(const FrameGraphBuilder& builder)
    -> Result<FrameGraphCompilePlan> {
    FrameGraphCompilePlan plan;

    if (builder.HasImportedBackbuffer()) {
        plan.resources.push_back(FrameGraphResourceRecord{
            .handle = 0,
            .kind = FrameGraphResourceKind::ImportedBackbuffer,
            .name = builder.GetBackbufferName(),
        });
    }

    const auto& textures = builder.GetTextures();
    for (std::size_t textureIndex = 0; textureIndex < textures.size(); ++textureIndex) {
        const auto handle = static_cast<ResourceHandle>(textureIndex + 1);
        const auto validation = ValidateTextureDesc(textures[textureIndex], handle);
        if (validation.IsErr()) {
            return Result<FrameGraphCompilePlan>::Err(validation.GetError(),
                                                     std::string(validation.GetMessage()));
        }

        const auto& desc = textures[textureIndex];
        plan.resources.push_back(FrameGraphResourceRecord{
            .handle = handle,
            .kind = FrameGraphResourceKind::TransientTexture,
            .name = desc.debugName ? desc.debugName : "",
            .width = desc.width,
            .height = desc.height,
            .format = desc.format,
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
                ErrorCode::InvalidData,
                "FrameGraph::Compile: pass[" + std::to_string(declarationIndex) +
                    "] has empty name");
        }
        if (!passNames.insert(declaration.name).second) {
            return Result<FrameGraphCompilePlan>::Err(
                ErrorCode::InvalidData,
                "FrameGraph::Compile: duplicate pass name '" + declaration.name + "'");
        }
        if (!declaration.execute) {
            return Result<FrameGraphCompilePlan>::Err(
                ErrorCode::InvalidData,
                "FrameGraph::Compile: pass '" + declaration.name + "' has null callback");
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
            const auto validation = ValidateResourceHandle(
                builder, declaration.colorAttachment, declaration.name, "ColorAttachment");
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

        plan.passes.push_back(std::move(pass));
    }

    return Result<FrameGraphCompilePlan>::Ok(std::move(plan));
}

} // namespace duct::frame_graph
