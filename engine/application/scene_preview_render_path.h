#pragma once

#include "engine/application/render_path.h"
#include "engine/rendering/frame_graph/frame_graph_compile_plan.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_types.h"
#include "engine/scene/components/camera_view.h"

#include <cstdint>
#include <memory>
#include <string>

namespace duct::app {

/// Where ScenePreviewRenderPath's tonemap pass writes its LDR output.
enum class SceneViewportOutput : std::uint8_t {
    Swapchain =
        0, ///< Tonemap straight to the swapchain (Present). Default; used by runtime "scene" mode.
    ViewportTexture, ///< Tonemap into an owned LDR ViewportColor texture (ShaderRead) for editor
                     ///< compositing.
};

enum class ScenePreviewCameraSource : std::uint8_t {
    EcsWorldCamera = 0,
    ExternalSceneCameraView,
};

struct ScenePreviewCreateOptions {
    SceneViewportOutput output = SceneViewportOutput::Swapchain;
    bool bootstrapSampleScene = true;
    ScenePreviewCameraSource cameraSource = ScenePreviewCameraSource::EcsWorldCamera;
};

// RF-02 migration-only scene preview owner.
//
// Runtime product "scene" mode must enter through AppSceneRenderPathAdapter,
// which validates RenderSetup and owns RenderFrameLifecycle. This class still
// owns the legacy shader/pipeline/cache composition until RF-05 replaces it
// with the final render runtime/pipeline owner.
class ScenePreviewRenderPath final : public IRenderPath {
  public:
    static auto Create(EngineContext& context, const std::string& shaderDir,
                       ScenePreviewCreateOptions options = {})
        -> Result<std::unique_ptr<ScenePreviewRenderPath>>;

    ~ScenePreviewRenderPath() override;

    ScenePreviewRenderPath(const ScenePreviewRenderPath&) = delete;
    auto operator=(const ScenePreviewRenderPath&) -> ScenePreviewRenderPath& = delete;
    ScenePreviewRenderPath(ScenePreviewRenderPath&&) noexcept = default;
    auto operator=(ScenePreviewRenderPath&&) noexcept -> ScenePreviewRenderPath& = default;

    [[nodiscard]] auto Name() const noexcept -> std::string_view override;
    auto Tick(EngineContext& engine) -> Result<void> override;
    auto BuildFrameGraph(RenderPathFrameContext& context) -> Result<void> override;
    void OnFramebufferResized(EngineContext& engine, std::uint32_t width,
                              std::uint32_t height) override;
    void Shutdown(EngineContext& engine) override;

    /// The LDR ViewportColor texture the tonemap pass writes when created in
    /// ViewportTexture mode. Returns an invalid handle in Swapchain mode.
    [[nodiscard]] auto GetViewportColor() const noexcept -> rhi::TextureHandle;
    [[nodiscard]] auto GetViewportColorWidth() const noexcept -> std::uint32_t;
    [[nodiscard]] auto GetViewportColorHeight() const noexcept -> std::uint32_t;
    [[nodiscard]] auto GetViewportColorFormat() const noexcept -> rhi::Format;
    [[nodiscard]] auto GetViewportColorFrameGraphResource() const noexcept
        -> frame_graph::ResourceHandle;

    /// Override the offscreen render resolution (SceneColor / SceneDepth /
    /// ViewportColor) so it follows an editor viewport panel instead of the
    /// swapchain extent. Zero width or height is rejected. The swapchain pass is
    /// unaffected — only the offscreen targets the editor samples into a panel.
    /// Used by the editor render path in ViewportTexture mode; runtime "scene"
    /// mode never sets this, so its behaviour is unchanged.
    auto SetViewportRenderSize(std::uint32_t width, std::uint32_t height) -> Result<void>;

    /// Submit the editor-owned camera snapshot for the next Tick() in
    /// ExternalSceneCameraView mode. It is a per-frame input: Tick() consumes
    /// and clears it so stale editor camera state cannot become a hidden
    /// persistent fallback.
    auto SetExternalCameraView(const scene::SceneCameraView& view) -> Result<void>;

    /// Clear a previously set viewport render-size override, reverting the
    /// offscreen targets to follow the swapchain extent.
    void ClearViewportRenderSize() noexcept;

    ScenePreviewRenderPath() noexcept;

  private:
    struct Impl;
    friend auto RegisterPreviewScene(Impl& impl) -> Result<void>;
    void DestroyImpl() noexcept;

    std::unique_ptr<Impl> impl_;
};

} // namespace duct::app
