#pragma once

// EditorRenderPath — editor's IRenderPath implementation.
//
// Composes ScenePreviewRenderPath (ViewportTexture mode) with ImGuiBackend.
// The scene path builds two frame-graph passes (scene → SceneColor HDR,
// tonemap → ViewportColor LDR ShaderRead). EditorRenderPath then adds a
// single swapchain pass that clears the backbuffer and records the ImGui
// draw data into it. There is no second swapchain pass anywhere in this path.
//
// ImGui is lazily initialised on the first Tick() call (after BeginFrame),
// because FrameResourceContext (required for framesInFlight) is only valid
// inside an active frame.

#include "engine/application/render_path.h"

#include <memory>
#include <string>

namespace duct::editor {

class EditorRenderPath final : public duct::app::IRenderPath {
  public:
    /// Factory. Validates the context, creates the inner ScenePreviewRenderPath
    /// in ViewportTexture mode, and allocates the ImGuiBackend (not yet
    /// initialised). Returns Err on any failure.
    [[nodiscard]] static auto Create(duct::app::EngineContext& context,
                                     const std::string& shaderDir)
        -> duct::Result<std::unique_ptr<EditorRenderPath>>;

    EditorRenderPath() noexcept;
    ~EditorRenderPath() override;

    EditorRenderPath(const EditorRenderPath&) = delete;
    auto operator=(const EditorRenderPath&) -> EditorRenderPath& = delete;

    // IRenderPath overrides
    [[nodiscard]] auto Name() const noexcept -> std::string_view override;
    auto Tick(duct::app::EngineContext& engine) -> duct::Result<void> override;
    auto BuildFrameGraph(duct::app::RenderPathFrameContext& context) -> duct::Result<void> override;
    void OnFramebufferResized(duct::app::EngineContext& engine, std::uint32_t width,
                              std::uint32_t height) override;
    void Shutdown(duct::app::EngineContext& engine) override;
    auto HandleEvent(duct::app::EngineContext& engine, const duct::platform::Event& event)
        -> duct::Result<duct::app::EventRouteResult> override;

  private:
    // Batch B scene persistence. These take the current EngineContext because
    // render paths do not cache Application-owned service pointers.
    void DrawMainMenuBar(app::EngineContext& engine);
    [[nodiscard]] auto SaveSceneNow(app::EngineContext& engine) -> Result<void>;
    [[nodiscard]] auto UndoSceneEdit(app::EngineContext& engine) -> Result<void>;
    [[nodiscard]] auto RedoSceneEdit(app::EngineContext& engine) -> Result<void>;

    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::editor
