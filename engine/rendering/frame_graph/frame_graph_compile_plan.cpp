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

        pass.uses.reserve(declaration.uses.size());
        for (const auto& use : declaration.uses) {
            const auto validation = ValidateResourceHandle(builder, use.resource, declaration.name,
                                                           UsageName(use.kind));
            if (validation.IsErr()) {
                return Result<FrameGraphCompilePlan>::Err(validation.GetError(),
                                                          std::string(validation.GetMessage()));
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
