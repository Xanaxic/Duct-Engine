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

// Owns the rendering resources for the triangle mode.
// Uses only RHI public API — no Vulkan backend includes.
class TriangleRenderPath {
public:
    // Create the render path. Loads shaders, creates pipeline and vertex buffer.
    static auto Create(rhi::RHIDevice& device,
                       const std::string& shaderDir) -> Result<std::unique_ptr<TriangleRenderPath>>;

    ~TriangleRenderPath();

    TriangleRenderPath(const TriangleRenderPath&) = delete;
    auto operator=(const TriangleRenderPath&) -> TriangleRenderPath& = delete;
    TriangleRenderPath(TriangleRenderPath&&) noexcept = default;
    auto operator=(TriangleRenderPath&&) noexcept -> TriangleRenderPath& = default;

    // Build the FrameGraph for one frame. Caller owns the FrameGraph.
    void BuildFrameGraph(frame_graph::FrameGraph& graph);

    // Access the GPU bridge for uploads.
    [[nodiscard]] gpu::GPUResourceBridge* GetBridge() noexcept { return bridge_.get(); }

private:
    TriangleRenderPath() noexcept;

    struct Impl;
    std::unique_ptr<Impl> impl_;
    std::unique_ptr<gpu::GPUResourceBridge> bridge_;
};

} // namespace app
} // namespace duct
