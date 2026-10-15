#pragma once

#include "engine/rendering/frame_graph/frame_graph.h"

#include <vector>

namespace duct::shader {
class Library;
}

namespace duct::editor {

// One sampling pipeline and one descriptor per retired frame slot; never a UI registration.
class ThumbnailRenderPass {
  public:
    ThumbnailRenderPass() = default;
    ThumbnailRenderPass(const ThumbnailRenderPass&) = delete;
    auto operator=(const ThumbnailRenderPass&) -> ThumbnailRenderPass& = delete;

    [[nodiscard]] auto Initialize(rhi::Device& device, const shader::Library& shaders,
                                  std::uint32_t frameSlots,
                                  rhi::Format format = rhi::Format::R8G8B8A8_SRGB) -> Result<void>;
    [[nodiscard]] auto Build(frame_graph::Builder& builder, frame_graph::ResourceHandle input,
                             rhi::TextureHandle inputTexture, frame_graph::ResourceHandle atlas,
                             rhi::FrameResourceContext frame, std::size_t cell, bool& recorded,
                             std::uint32_t targetExtent) -> Result<void>;
    void ShutdownAfterDrain(bool deviceLost);

  private:
    rhi::Device* device_ = nullptr;
    rhi::ShaderHandle vertex_;
    rhi::ShaderHandle fragment_;
    rhi::BindGroupLayoutHandle bindingLayout_;
    rhi::PipelineHandle layout_;
    rhi::PipelineHandle pipeline_;
    rhi::SamplerHandle sampler_;
    rhi::BufferHandle vertices_;
    std::vector<rhi::BindGroupHandle> bindings_;
    rhi::Format format_ = rhi::Format::Undefined;
};

} // namespace duct::editor
