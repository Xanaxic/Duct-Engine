#include "frame_context.h"

#include "engine/core/error/error_code.h"

namespace duct::render {

namespace {

[[nodiscard]] auto IsReadCompatibleState(rhi::ResourceState state) noexcept -> bool {
    switch (state) {
    case rhi::ResourceState::Common:
    case rhi::ResourceState::Present:
    case rhi::ResourceState::CopySrc:
    case rhi::ResourceState::VertexBuffer:
    case rhi::ResourceState::IndexBuffer:
    case rhi::ResourceState::UniformBuffer:
    case rhi::ResourceState::ShaderRead:
    case rhi::ResourceState::DepthRead:
    case rhi::ResourceState::ResolveSrc:
    case rhi::ResourceState::AccelerationStructureRead:
        return true;
    case rhi::ResourceState::Undefined:
    case rhi::ResourceState::CopyDst:
    case rhi::ResourceState::ShaderWrite:
    case rhi::ResourceState::ColorAttachment:
    case rhi::ResourceState::DepthWrite:
    case rhi::ResourceState::ResolveDst:
    case rhi::ResourceState::AccelerationStructureBuild:
    case rhi::ResourceState::AccelerationStructureScratch:
        return false;
    }
    return false;
}

[[nodiscard]] auto IsWriteCompatibleState(rhi::ResourceState state) noexcept -> bool {
    switch (state) {
    case rhi::ResourceState::Common:
    case rhi::ResourceState::CopyDst:
    case rhi::ResourceState::ShaderWrite:
    case rhi::ResourceState::ColorAttachment:
    case rhi::ResourceState::DepthWrite:
    case rhi::ResourceState::ResolveDst:
    case rhi::ResourceState::AccelerationStructureBuild:
    case rhi::ResourceState::AccelerationStructureScratch:
        return true;
    case rhi::ResourceState::Undefined:
    case rhi::ResourceState::Present:
    case rhi::ResourceState::CopySrc:
    case rhi::ResourceState::VertexBuffer:
    case rhi::ResourceState::IndexBuffer:
    case rhi::ResourceState::UniformBuffer:
    case rhi::ResourceState::ShaderRead:
    case rhi::ResourceState::DepthRead:
    case rhi::ResourceState::ResolveSrc:
    case rhi::ResourceState::AccelerationStructureRead:
        return false;
    }
    return false;
}

[[nodiscard]] auto IsAccessCompatibleWithState(FrameResourceAccess access,
                                               rhi::ResourceState state) noexcept -> bool {
    return access == FrameResourceAccess::Read ? IsReadCompatibleState(state)
                                               : IsWriteCompatibleState(state);
}

} // namespace

auto FrameContext::DeclareResource(FrameResourceDeclaration declaration) -> Result<void> {
    if (declaration.handle == frame_graph::kInvalidResourceHandle) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameContext: resource handle must be declared",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (declaration.name.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameContext: resource name must be non-empty",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (declarations_.contains(declaration.handle)) {
        return Result<void>::Err(ErrorCode::AlreadyExists,
                                 "FrameContext: duplicate resource declaration '" +
                                     declaration.name + "'",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (declaration.state == rhi::ResourceState::Undefined) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameContext: resource state must be defined",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!IsAccessCompatibleWithState(declaration.access, declaration.state)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameContext: resource access is not compatible with state",
                                 duct::ErrorSubsystem::Rendering);
    }

    const bool hasTexture = declaration.texture.IsValid();
    const bool hasBuffer = declaration.buffer.IsValid();
    if (hasTexture == hasBuffer) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameContext: resource declaration must be exactly one texture "
                                 "or buffer",
                                 duct::ErrorSubsystem::Rendering);
    }

    if (hasTexture) {
        if (declaration.width == 0 || declaration.height == 0) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "FrameContext: texture resource extent must be non-zero",
                                     duct::ErrorSubsystem::Rendering);
        }
        if (declaration.format == rhi::Format::Undefined) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "FrameContext: texture resource format must be defined",
                                     duct::ErrorSubsystem::Rendering);
        }
    }
    if (hasBuffer) {
        if (declaration.sizeBytes == 0) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "FrameContext: buffer resource size must be non-zero",
                                     duct::ErrorSubsystem::Rendering);
        }
        if (declaration.bufferUsage == rhi::BufferUsage::None) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "FrameContext: buffer resource usage must be declared",
                                     duct::ErrorSubsystem::Rendering);
        }
    }
    declarations_.emplace(declaration.handle, std::move(declaration));
    return Result<void>::Ok();
}

auto FrameContext::AccessResource(frame_graph::ResourceHandle handle,
                                  FrameResourceAccess access) const -> Result<void> {
    const auto it = declarations_.find(handle);
    if (it == declarations_.end()) {
        return Result<void>::Err(ErrorCode::InvalidData, "FrameContext: undeclared resource access",
                                 duct::ErrorSubsystem::Rendering);
    }
    const FrameResourceDeclaration& declaration = it->second;
    if (declaration.access == FrameResourceAccess::Read && access == FrameResourceAccess::Write) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameContext: write access was not declared for resource '" +
                                     declaration.name + "'",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

auto FrameContext::ResolveTexture(frame_graph::ResourceHandle handle,
                                  FrameResourceAccess access) const -> Result<FrameTextureView> {
    auto accessResult = AccessResource(handle, access);
    if (accessResult.IsErr()) {
        return Result<FrameTextureView>::Err(std::move(accessResult).TakeError());
    }
    const auto it = declarations_.find(handle);
    const FrameResourceDeclaration& declaration = it->second;
    if (!declaration.texture.IsValid()) {
        return Result<FrameTextureView>::Err(ErrorCode::InvalidData,
                                             "FrameContext: declared resource '" +
                                                 declaration.name + "' is not a texture view",
                                             duct::ErrorSubsystem::Rendering);
    }
    return Result<FrameTextureView>::Ok(FrameTextureView{
        .resource = handle,
        .texture = declaration.texture,
        .width = declaration.width,
        .height = declaration.height,
        .format = declaration.format,
    });
}

auto FrameContext::ResolveBuffer(frame_graph::ResourceHandle handle,
                                 FrameResourceAccess access) const -> Result<FrameBufferView> {
    auto accessResult = AccessResource(handle, access);
    if (accessResult.IsErr()) {
        return Result<FrameBufferView>::Err(std::move(accessResult).TakeError());
    }
    const auto it = declarations_.find(handle);
    const FrameResourceDeclaration& declaration = it->second;
    if (!declaration.buffer.IsValid()) {
        return Result<FrameBufferView>::Err(ErrorCode::InvalidData,
                                            "FrameContext: declared resource '" + declaration.name +
                                                "' is not a buffer view",
                                            duct::ErrorSubsystem::Rendering);
    }
    return Result<FrameBufferView>::Ok(FrameBufferView{
        .resource = handle,
        .buffer = declaration.buffer,
        .sizeBytes = declaration.sizeBytes,
        .usage = declaration.bufferUsage,
        .memoryUsage = declaration.memoryUsage,
    });
}

} // namespace duct::render
