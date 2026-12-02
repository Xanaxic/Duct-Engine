#pragma once

// EditorRenderPath — editor's IRenderPath implementation.
//
// Composes Instance (ViewportTexture mode) with ImGuiBackend.
// The scene path builds two frame-graph passes (scene → SceneColor HDR,
// tonemap → ViewportColor LDR ShaderRead). EditorRenderPath then adds a
// single primary-presentation-target pass that clears the output and records the ImGui draw data
// into it. There is no second presentation pass anywhere in this path.
//
// ImGui is lazily initialised on the first Tick() call. Per-frame descriptor writes still use the
// RHI frame slot supplied by the product frame driver during BuildFrameGraph.

#include "engine/application/render_path.h"
#include "engine/application/supplemental_presentation_path.h"

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace duct::app {
struct RenderPathCreateContext;
class StartupTransaction;
} // namespace duct::app

namespace duct::config {
struct RenderingConfig;
}

namespace duct::editor {

enum class WorkbenchShutdownPolicy : std::uint8_t;
class SettingsSession;

struct EditorRenderPathDesc {
    bool consoleVisualReview = false;
    bool sceneVisualReview = false;
    bool assetBrowserVisualReview = false;
    SettingsSession* settings = nullptr;
    std::shared_ptr<const app::StartupTransaction> startupTransaction;
};

[[nodiscard]] auto
ResolveWorkbenchShutdownPolicy(duct::app::RenderPathShutdownDisposition disposition)
    -> duct::Result<WorkbenchShutdownPolicy>;

class EditorRenderPath final : public duct::app::IRenderPath,
                               public duct::app::IFrameLifecyclePath,
                               public duct::app::IFramePhysicalizationPath,
                               public duct::app::ISupplementalPresentationPath {
  public:
    /// Factory. Validates the context, creates the inner Instance
    /// in ViewportTexture mode, and allocates the ImGuiBackend (not yet
    /// initialised). Returns Err on any failure.
    [[nodiscard]] static auto Create(duct::app::RenderPathCreateContext context,
                                     const EditorRenderPathDesc& desc = {})
        -> duct::Result<std::unique_ptr<EditorRenderPath>>;

    EditorRenderPath() noexcept;
    ~EditorRenderPath() override;

    EditorRenderPath(const EditorRenderPath&) = delete;
    auto operator=(const EditorRenderPath&) -> EditorRenderPath& = delete;

    // Persist before publishing the live AA controls. Backend and VSync apply at startup.
    [[nodiscard]] auto UpdateProjectRendering(const config::RenderingConfig& rendering)
        -> Result<void>;

    // IRenderPath overrides
    [[nodiscard]] auto Name() const noexcept -> std::string_view override;
    auto Tick(duct::app::EngineContext& engine) -> duct::Result<void> override;
    [[nodiscard]] auto AttachWorld(const scene_renderer::RenderSceneWorldDesc& desc)
        -> Result<render::WorldId> override;
    [[nodiscard]] auto DetachWorld(render::WorldId id) -> Result<void> override;
    [[nodiscard]] auto TakeRecoverableFrameFailure() -> std::optional<duct::Error> override;
    auto BuildFrameGraph(duct::app::RenderPathFrameContext& context) -> duct::Result<void> override;
    void OnFramebufferResized(duct::app::EngineContext& engine, std::uint32_t width,
                              std::uint32_t height) override;
    void Shutdown(duct::app::RenderPathShutdownContext context) override;
    auto OnCloseRequested(duct::app::EngineContext& engine, duct::app::CloseRequestOrigin origin)
        -> duct::Result<duct::app::CloseDecision> override;
    auto HandleEvent(duct::app::EngineContext& engine, const duct::platform::Event& event)
        -> duct::Result<duct::app::EventDisposition> override;
    [[nodiscard]] auto BeginFrame(duct::app::EngineContext& engine) -> duct::Result<void> override;
    [[nodiscard]] auto BindFrameResourceContext(duct::app::FrameResourceContext context)
        -> duct::Result<void> override;
    [[nodiscard]] auto AcquireFrameOutputs(duct::app::EngineContext& engine)
        -> duct::Result<void> override;
    [[nodiscard]] auto BeginFrameGraphBuild(duct::app::EngineContext& engine)
        -> duct::Result<void> override;
    void AnnotateFrameFailure(Error& error, app::FrameFailureKind kind) override;
    [[nodiscard]] auto AbortFrame(duct::render::FrameAbortReason reason)
        -> duct::Result<void> override;
    [[nodiscard]] auto AbortPreparedFrame(duct::render::FrameAbortReason reason)
        -> duct::Result<void> override;
    [[nodiscard]] auto NotifySubmittedFrameDeviceLost(std::string_view message)
        -> duct::Result<void> override;
    [[nodiscard]] auto PrepareFrameSubmission() -> duct::Result<void> override;
    [[nodiscard]] auto ConfirmFrameGpuSubmission() -> duct::Result<void> override;
    [[nodiscard]] auto PresentFrame() -> duct::Result<void> override;
    [[nodiscard]] auto RetireFrame() -> duct::Result<void> override;
    [[nodiscard]] auto CurrentFrameSlot() const -> duct::Result<std::uint32_t> override;

    [[nodiscard]] bool
    OwnsSupplementalWindow(duct::platform::WindowId window) const noexcept override;
    [[nodiscard]] auto CollectPresentationTargets(duct::app::EngineContext& engine)
        -> duct::Result<std::vector<duct::rhi::PresentationTargetHandle>> override;
    [[nodiscard]] auto OnSupplementalFrameOutcome(duct::app::EngineContext& engine,
                                                  const duct::app::SupplementalFrameOutcome& result)
        -> duct::Result<void> override;
    [[nodiscard]] auto ServiceSupplementalRetirements(duct::app::EngineContext& engine)
        -> duct::Result<void> override;

    [[nodiscard]] auto PhysicalizeFrameGraph(duct::frame_graph::Graph& graph,
                                             duct::app::FrameResourceContext frameResource,
                                             duct::rhi::GpuRetirementToken rollbackToken)
        -> duct::Result<duct::frame_graph::Physicalization> override;
    [[nodiscard]] auto SubmitPhysicalizedFrame(duct::app::FrameResourceContext frameResource,
                                               duct::rhi::GpuRetirementToken token)
        -> duct::Result<void> override;
    [[nodiscard]] auto AbortPhysicalizedFrame(duct::app::FrameResourceContext frameResource,
                                              duct::rhi::GpuRetirementToken token)
        -> duct::Result<void> override;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::editor
