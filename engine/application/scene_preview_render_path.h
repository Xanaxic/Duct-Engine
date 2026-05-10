#pragma once

#include "engine/application/render_path.h"

#include <memory>
#include <string>

namespace duct::app {

// Application-owned preview scene path used by the "scene" render mode.
// The renderer module stays reusable; this class owns only app/sample wiring.
class ScenePreviewRenderPath final : public IRenderPath {
  public:
    static auto Create(EngineContext& context, const std::string& shaderDir)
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

    ScenePreviewRenderPath() noexcept;

  private:
    struct Impl;
    friend auto RegisterPreviewScene(Impl& impl) -> Result<void>;
    void DestroyImpl() noexcept;

    std::unique_ptr<Impl> impl_;
};

} // namespace duct::app
