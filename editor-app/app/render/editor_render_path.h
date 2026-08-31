#pragma once

// EditorRenderPath — editor's IRenderPath implementation.
//
// Composes RenderRuntimeInstance (ViewportTexture mode) with ImGuiBackend.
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
}

namespace duct::editor {

enum class EditorWorkbenchShutdownPolicy : std::uint8_t;
class EditorSettingsSession;

struct EditorRenderPathDesc {
    bool consoleVisualReview = false;
    bool sceneVisualReview = false;
    bool assetBrowserVisualReview = false;
    EditorSettingsSession* settings = nullptr;
};

[[nodiscard]] auto
ResolveEditorWorkbenchShutdownPolicy(duct::app::RenderPathShutdownDisposition disposition)
    -> duct::Result<EditorWorkbenchShutdownPolicy>;

class EditorRenderPath final : public duct::app::IRenderPath,
                               public duct::app::IRenderFrameLifecyclePath,
                               public duct::app::IRenderFramePhysicalizationPath,
                               public duct::app::ISupplementalPresentationPath {
  public:
    /// Factory. Validates the context, creates the inner RenderRuntimeInstance
    /// in ViewportTexture mode, and allocates the ImGuiBackend (not yet
    /// initialised). Returns Err on any failure.
    [[nodiscard]] static auto Create(duct::app::RenderPathCreateContext context,
                                     const EditorRenderPathDesc& desc = {})
        -> duct::Result<std::unique_ptr<EditorRenderPath>>;

    EditorRenderPath() noexcept;
    ~EditorRenderPath() override;

    EditorRenderPath(const EditorRenderPath&) = delete;
    auto operator=(const EditorRenderPath&) -> EditorRenderPath& = delete;

    // IRenderPath overrides
    [[nodiscard]] auto Name() const noexcept -> std::string_view override;
    auto Tick(duct::app::EngineContext& engine) -> duct::Result<void> override;
    [[nodiscard]] auto TakeRecoverableFrameFailure() -> std::optional<duct::Error> override;
    auto BuildFrameGraph(duct::app::RenderPathFrameContext& context) -> duct::Result<void> override;
    void OnFramebufferResized(duct::app::EngineContext& engine, std::uint32_t width,
                              std::uint32_t height) override;
    void Shutdown(duct::app::RenderPathShutdownContext context) override;
    auto OnCloseRequested(duct::app::EngineContext& engine)
        -> duct::Result<duct::app::CloseDecision> override;
    auto HandleEvent(duct::app::EngineContext& engine, const duct::platform::Event& event)
        -> duct::Result<duct::app::EventRouteResult> override;
    [[nodiscard]] auto BeginRenderFrame(duct::app::EngineContext& engine)
        -> duct::Result<void> override;
    [[nodiscard]] auto BindFrameResourceContext(duct::app::RenderFrameResourceContext context)
        -> duct::Result<void> override;
    [[nodiscard]] auto AcquireFrameOutputs(duct::app::EngineContext& engine)
        -> duct::Result<void> override;
    [[nodiscard]] auto BeginFrameGraphBuild(duct::app::EngineContext& engine)
        -> duct::Result<void> override;
    [[nodiscard]] auto AbortRenderFrame(duct::render::RenderFrameAbortReason reason)
        -> duct::Result<void> override;
    [[nodiscard]] auto
    AbortPreparedRenderFrameWithoutGpuWork(duct::render::RenderFrameAbortReason reason)
        -> duct::Result<void> override;
    [[nodiscard]] auto NotifySubmittedRenderFrameDeviceLost(std::string_view message)
        -> duct::Result<void> override;
    [[nodiscard]] auto PrepareRenderFrameSubmission() -> duct::Result<void> override;
    [[nodiscard]] auto ConfirmRenderFrameGpuSubmission() -> duct::Result<void> override;
    [[nodiscard]] auto PresentRenderFrame() -> duct::Result<void> override;
    [[nodiscard]] auto RetireRenderFrame() -> duct::Result<void> override;
    [[nodiscard]] auto CurrentRenderFrameSlot() const -> duct::Result<std::uint32_t> override;

    [[nodiscard]] bool
    OwnsSupplementalWindow(duct::platform::WindowId window) const noexcept override;
    [[nodiscard]] auto CollectPresentationTargets(duct::app::EngineContext& engine)
        -> duct::Result<std::vector<duct::rhi::PresentationTargetHandle>> override;
    [[nodiscard]] auto OnSupplementalPresentationFrameResult(
        duct::app::EngineContext& engine,
        const duct::app::SupplementalPresentationFrameResult& result)
        -> duct::Result<void> override;
    [[nodiscard]] auto
    ServiceSupplementalPresentationRetirementsAtSafePoint(duct::app::EngineContext& engine)
        -> duct::Result<void> override;

    [[nodiscard]] auto PhysicalizeFrameGraph(duct::frame_graph::FrameGraph& graph,
                                             duct::app::RenderFrameResourceContext frameResource,
                                             duct::rhi::GpuRetirementToken rollbackToken)
        -> duct::Result<duct::frame_graph::FrameGraphPhysicalization> override;
    [[nodiscard]] auto SubmitPhysicalizedFrame(duct::app::RenderFrameResourceContext frameResource,
                                               duct::rhi::GpuRetirementToken token)
        -> duct::Result<void> override;
    [[nodiscard]] auto AbortPhysicalizedFrame(duct::app::RenderFrameResourceContext frameResource,
                                              duct::rhi::GpuRetirementToken token,
                                              duct::app::PhysicalizedFrameAbortReason reason)
        -> duct::Result<void> override;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::editor
