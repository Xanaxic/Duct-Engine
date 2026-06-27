#pragma once

#include "engine/rendering/frame_graph/frame_graph_compile_plan.h"
#include "engine/rendering/render_core/render_ids.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"

#include <string>
#include <unordered_map>

namespace duct::render {

enum class FrameResourceAccess : std::uint8_t {
    Read,
    Write,
};

struct FrameResourceDeclaration {
    std::string name;
    frame_graph::ResourceHandle handle = frame_graph::kInvalidResourceHandle;
    rhi::ResourceState state = rhi::ResourceState::Undefined;
    FrameResourceAccess access = FrameResourceAccess::Read;
};

class FrameContext {
  public:
    [[nodiscard]] auto DeclareResource(FrameResourceDeclaration declaration) -> Result<void>;
    [[nodiscard]] auto AccessResource(frame_graph::ResourceHandle handle,
                                      FrameResourceAccess access) const -> Result<void>;
    [[nodiscard]] auto DeclarationCount() const noexcept -> std::size_t {
        return declarations_.size();
    }

  private:
    std::unordered_map<frame_graph::ResourceHandle, FrameResourceDeclaration> declarations_;
};

} // namespace duct::render
