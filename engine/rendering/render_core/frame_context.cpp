#include "frame_context.h"

#include "engine/core/error/error_code.h"

namespace duct::render {

auto FrameContext::DeclareResource(FrameResourceDeclaration declaration) -> Result<void> {
    if (declaration.handle == frame_graph::kInvalidResourceHandle) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameContext: resource handle must be declared");
    }
    if (declaration.name.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameContext: resource name must be non-empty");
    }
    if (declarations_.contains(declaration.handle)) {
        return Result<void>::Err(ErrorCode::AlreadyExists,
                                 "FrameContext: duplicate resource declaration '" +
                                     declaration.name + "'");
    }
    if (declaration.texture.IsValid()) {
        if (declaration.width == 0 || declaration.height == 0) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "FrameContext: texture resource extent must be non-zero");
        }
        if (declaration.format == rhi::Format::Undefined) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "FrameContext: texture resource format must be defined");
        }
    }
    if (declaration.buffer.IsValid()) {
        if (declaration.sizeBytes == 0) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "FrameContext: buffer resource size must be non-zero");
        }
        if (declaration.bufferUsage == rhi::BufferUsage::None) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "FrameContext: buffer resource usage must be declared");
        }
    }
    if (declaration.texture.IsValid() && declaration.buffer.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameContext: resource declaration cannot be both texture and "
                                 "buffer");
    }
    declarations_.emplace(declaration.handle, std::move(declaration));
    return Result<void>::Ok();
}

auto FrameContext::AccessResource(frame_graph::ResourceHandle handle,
                                  FrameResourceAccess access) const -> Result<void> {
    const auto it = declarations_.find(handle);
    if (it == declarations_.end()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameContext: undeclared resource access");
    }
    const FrameResourceDeclaration& declaration = it->second;
    if (declaration.access == FrameResourceAccess::Read && access == FrameResourceAccess::Write) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameContext: write access was not declared for resource '" +
                                     declaration.name + "'");
    }
    return Result<void>::Ok();
}

auto FrameContext::ResolveTexture(frame_graph::ResourceHandle handle,
                                  FrameResourceAccess access) const -> Result<FrameTextureView> {
    auto accessResult = AccessResource(handle, access);
    if (accessResult.IsErr()) {
        return Result<FrameTextureView>::Err(accessResult.GetError(),
                                             std::string(accessResult.GetMessage()));
    }
    const auto it = declarations_.find(handle);
    const FrameResourceDeclaration& declaration = it->second;
    if (!declaration.texture.IsValid()) {
        return Result<FrameTextureView>::Err(ErrorCode::InvalidData,
                                             "FrameContext: declared resource '" +
                                                 declaration.name + "' is not a texture view");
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
        return Result<FrameBufferView>::Err(accessResult.GetError(),
                                            std::string(accessResult.GetMessage()));
    }
    const auto it = declarations_.find(handle);
    const FrameResourceDeclaration& declaration = it->second;
    if (!declaration.buffer.IsValid()) {
        return Result<FrameBufferView>::Err(ErrorCode::InvalidData,
                                            "FrameContext: declared resource '" + declaration.name +
                                                "' is not a buffer view");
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
