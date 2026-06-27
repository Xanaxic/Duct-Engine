#pragma once

#include "engine/rendering/pipelines/forward/forward_render_pipeline.h"
#include "engine/rendering/pipelines/forward/traditional_geometry_backend.h"

#include <memory>
#include <optional>
#include <string>

namespace duct::render_pipeline_forward {

struct ForwardRenderPipelineCreateDesc {
    ForwardSceneRuntimeContext runtime;
    std::string shaderDir;
    ForwardPipelineCreateOptions options;
};

class ForwardRenderPipelineInstance final : public render::RenderPipelineInstance {
  public:
    static auto Create(ForwardRenderPipelineCreateDesc desc)
        -> Result<std::unique_ptr<ForwardRenderPipelineInstance>>;

    ~ForwardRenderPipelineInstance() override;

    ForwardRenderPipelineInstance(const ForwardRenderPipelineInstance&) = delete;
    auto operator=(const ForwardRenderPipelineInstance&) -> ForwardRenderPipelineInstance& = delete;

    [[nodiscard]] auto BeginFrame(const render::RenderFrameBeginContext& context)
        -> Result<void> override;
    [[nodiscard]] auto Extract(const render::RenderExtractContext& context)
        -> Result<void> override;
    [[nodiscard]] auto BuildGraph(const render::RenderGraphBuildContext& context)
        -> Result<void> override;
    [[nodiscard]] auto EndFrame(const render::RenderFrameEndContext& context)
        -> Result<void> override;

    void SetFrameResourceContext(std::optional<rhi::FrameResourceContext> context) noexcept;
    void OnFramebufferResized(std::uint32_t width, std::uint32_t height);
    void Shutdown();

    [[nodiscard]] auto GetViewportColor() const noexcept -> rhi::TextureHandle;
    [[nodiscard]] auto GetViewportColorWidth() const noexcept -> std::uint32_t;
    [[nodiscard]] auto GetViewportColorHeight() const noexcept -> std::uint32_t;
    [[nodiscard]] auto GetViewportColorFormat() const noexcept -> rhi::Format;
    [[nodiscard]] auto GetViewportColorFrameGraphResource() const noexcept
        -> frame_graph::ResourceHandle;

    [[nodiscard]] auto SetViewportRenderSize(std::uint32_t width, std::uint32_t height)
        -> Result<void>;
    [[nodiscard]] auto SetExternalCameraView(const scene::SceneCameraView& view) -> Result<void>;
    void ClearViewportRenderSize() noexcept;

  private:
    ForwardRenderPipelineInstance(ForwardSceneRuntimeContext runtime,
                                  std::unique_ptr<TraditionalGeometryBackend> backend) noexcept;

    ForwardSceneRuntimeContext runtime_;
    std::unique_ptr<TraditionalGeometryBackend> backend_;
    std::optional<rhi::FrameResourceContext> frameResource_;
    bool extractedThisFrame_ = false;
    bool graphBuiltThisFrame_ = false;
    bool shutdown_ = false;
};

[[nodiscard]] auto CreateForwardRenderPipelineInstance(ForwardRenderPipelineCreateDesc desc)
    -> Result<std::unique_ptr<ForwardRenderPipelineInstance>>;

} // namespace duct::render_pipeline_forward
