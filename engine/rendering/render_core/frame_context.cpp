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

} // namespace duct::render
