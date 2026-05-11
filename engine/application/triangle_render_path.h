#pragma once

#include "engine/application/render_path.h"
#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_handles.h"

#include <cstdint>
#include <memory>
#include <string>

namespace duct::rhi {
class RHIDevice;
} // namespace duct::rhi

namespace duct::frame_graph {
class FrameGraph;
} // namespace duct::frame_graph

namespace duct::app {

// Owns the rendering resources for the triangle mode.
// Uses only RHI public API — no Vulkan backend includes.
class TriangleRenderPath final : public IRenderPath {
  public:
    // Create the render path. Loads shaders, creates pipeline and vertex buffer.
    static auto Create(EngineContext& context, const std::string& shaderDir)
        -> Result<std::unique_ptr<TriangleRenderPath>>;

    ~TriangleRenderPath();

    TriangleRenderPath(const TriangleRenderPath&) = delete;
    auto operator=(const TriangleRenderPath&) -> TriangleRenderPath& = delete;
    TriangleRenderPath(TriangleRenderPath&&) noexcept = default;
    auto operator=(TriangleRenderPath&&) noexcept -> TriangleRenderPath& = default;

    [[nodiscard]] auto Name() const noexcept -> std::string_view override;
    auto Tick(EngineContext& engine) -> Result<void> override;
    auto BuildFrameGraph(RenderPathFrameContext& context) -> Result<void> override;
    void OnFramebufferResized(EngineContext& engine, std::uint32_t width,
                              std::uint32_t height) override;
    void Shutdown(EngineContext& engine) override;

    TriangleRenderPath() noexcept;

  private:
    struct Impl;
    void DestroyImpl() noexcept;

    std::unique_ptr<Impl> impl_;
};

} // namespace duct::app
