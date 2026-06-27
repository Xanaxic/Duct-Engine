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
    rhi::TextureHandle texture{};
    rhi::BufferHandle buffer{};
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    rhi::Format format = rhi::Format::Undefined;
    std::uint64_t sizeBytes = 0;
    rhi::BufferUsage bufferUsage = rhi::BufferUsage::None;
    rhi::MemoryUsage memoryUsage = rhi::MemoryUsage::GpuOnly;
};

struct FrameTextureView {
    frame_graph::ResourceHandle resource = frame_graph::kInvalidResourceHandle;
    rhi::TextureHandle texture{};
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    rhi::Format format = rhi::Format::Undefined;
};

struct FrameBufferView {
    frame_graph::ResourceHandle resource = frame_graph::kInvalidResourceHandle;
    rhi::BufferHandle buffer{};
    std::uint64_t sizeBytes = 0;
    rhi::BufferUsage usage = rhi::BufferUsage::None;
    rhi::MemoryUsage memoryUsage = rhi::MemoryUsage::GpuOnly;
};

class FrameContext {
  public:
    [[nodiscard]] auto DeclareResource(FrameResourceDeclaration declaration) -> Result<void>;
    [[nodiscard]] auto AccessResource(frame_graph::ResourceHandle handle,
                                      FrameResourceAccess access) const -> Result<void>;
    [[nodiscard]] auto ResolveTexture(frame_graph::ResourceHandle handle,
                                      FrameResourceAccess access) const -> Result<FrameTextureView>;
    [[nodiscard]] auto ResolveBuffer(frame_graph::ResourceHandle handle,
                                     FrameResourceAccess access) const -> Result<FrameBufferView>;
    [[nodiscard]] auto DeclarationCount() const noexcept -> std::size_t {
        return declarations_.size();
    }

  private:
    std::unordered_map<frame_graph::ResourceHandle, FrameResourceDeclaration> declarations_;
};

} // namespace duct::render
