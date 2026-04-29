#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_handles.h"

#include <cstdint>
#include <memory>
#include <string>

namespace duct {

namespace rhi {
class RHIDevice;
} // namespace rhi

namespace gpu {
class GPUResourceBridge;
} // namespace gpu

namespace frame_graph {
class FrameGraph;
} // namespace frame_graph

namespace app {

// Owns the rendering resources for the textured_quad mode.
// Uses only RHI public API — no Vulkan backend includes.
class TexturedQuadRenderPath {
public:
    // Create the render path. Loads shaders, creates texture/sampler/descriptor,
    // pipeline and vertex buffer.
    static auto Create(rhi::RHIDevice& device,
                       const std::string& shaderDir) -> Result<std::unique_ptr<TexturedQuadRenderPath>>;

    ~TexturedQuadRenderPath();

    TexturedQuadRenderPath(const TexturedQuadRenderPath&) = delete;
    auto operator=(const TexturedQuadRenderPath&) -> TexturedQuadRenderPath& = delete;
    TexturedQuadRenderPath(TexturedQuadRenderPath&&) noexcept = default;
    auto operator=(TexturedQuadRenderPath&&) noexcept -> TexturedQuadRenderPath& = default;

    // Build the FrameGraph for one frame. Caller owns the FrameGraph.
    void BuildFrameGraph(frame_graph::FrameGraph& graph);

    // Access the GPU bridge for uploads.
    [[nodiscard]] gpu::GPUResourceBridge* GetBridge() noexcept { return bridge_.get(); }

    TexturedQuadRenderPath() noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    std::unique_ptr<gpu::GPUResourceBridge> bridge_;
};

} // namespace app
} // namespace duct
