#pragma once

#include "editor-app/app/bootstrap/editor_app.h"
#include "editor-app/app/manager/project_manager/preview/project_manager_preview_scenarios.h"
#include "editor-app/app/manager/project_manager_startup_error.h"
#include "editor-app/app/preview/editor_ui_preview_scenarios.h"

#include "engine/application/render_path.h"
#include "engine/platform/window_chrome.h"

#include <memory>
#include <optional>
#include <string>

namespace duct::editor {

namespace detail {

class ProjectManagerNativeDialogCloseGuard {
  public:
    [[nodiscard]] auto OnCloseRequested(bool hasPendingNativeDialog) noexcept -> app::CloseDecision;
    [[nodiscard]] auto TakeDeferredQuitRequest(bool hasPendingNativeDialog) noexcept -> bool;

  private:
    bool closeDeferred_ = false;
};

[[nodiscard]] auto ShouldConsumeUiInteractionEvent(platform::EventType eventType) noexcept -> bool;

} // namespace detail

struct ProjectManagerRenderPathDesc {
    std::optional<ProjectManagerStartupError> startupError;
    std::optional<ProjectManagerWorkspaceLaunchRecovery> workspaceRecovery;
    // Dev-only deterministic scenario selection. Both false and true use the same renderer.
    bool visualPreview = false;
    bool visualPreviewCaptureSync = false;
    ProjectManagerPreviewScenario visualPreviewScenario = ProjectManagerPreviewScenario::Projects;
    std::optional<ProjectManagerVisualTarget> visualPreviewTarget;
    // Dev-only editor workspace visual experiment. Reuses the proven UI-only render lifecycle
    // but draws an app-local raw ImGui surface instead of the Project Manager route.
    bool editorUiPreview = false;
    EditorUiPreviewScenario editorUiPreviewScenario = EditorUiPreviewScenario::SceneDefault;
    // Dev-only app-owned GPU capture destination. Presence enables the capture seam.
    std::optional<std::filesystem::path> editorUiPreviewCaptureOutput;
    // Optional harness-owned arm file. Capture waits until this path exists.
    std::optional<std::filesystem::path> editorUiPreviewCaptureArmFile;
    ProjectManagerLaunchRequestSink* launchRequestSink = nullptr;
    platform::WindowChromeMode windowChromeMode = platform::WindowChromeMode::NativeDecorated;
};

class ProjectManagerRenderPath final : public app::IRenderPath,
                                       public app::IRenderFrameLifecyclePath {
  public:
    [[nodiscard]] static auto Create(app::EngineContext& context, const std::string& shaderDir,
                                     ProjectManagerRenderPathDesc desc)
        -> Result<std::unique_ptr<ProjectManagerRenderPath>>;

    ProjectManagerRenderPath() noexcept;
    ~ProjectManagerRenderPath() override;

    ProjectManagerRenderPath(const ProjectManagerRenderPath&) = delete;
    auto operator=(const ProjectManagerRenderPath&) -> ProjectManagerRenderPath& = delete;

    [[nodiscard]] auto Name() const noexcept -> std::string_view override;
    auto Tick(app::EngineContext& engine) -> Result<void> override;
    auto BuildFrameGraph(app::RenderPathFrameContext& context) -> Result<void> override;
    void OnFramebufferResized(app::EngineContext& engine, std::uint32_t width,
                              std::uint32_t height) override;
    void Shutdown(app::RenderPathShutdownContext context) override;
    auto HandleEvent(app::EngineContext& engine, const platform::Event& event)
        -> Result<app::EventRouteResult> override;
    auto OnCloseRequested(app::EngineContext& engine) -> Result<app::CloseDecision> override;
    [[nodiscard]] auto BeginRenderFrame(app::EngineContext& engine) -> Result<void> override;
    [[nodiscard]] auto BindFrameResourceContext(app::RenderFrameResourceContext context)
        -> Result<void> override;
    [[nodiscard]] auto AcquireFrameOutputs(app::EngineContext& engine) -> Result<void> override;
    [[nodiscard]] auto BeginFrameGraphBuild(app::EngineContext& engine) -> Result<void> override;
    [[nodiscard]] auto AbortRenderFrame(render::RenderFrameAbortReason reason)
        -> Result<void> override;
    [[nodiscard]] auto AbortPreparedRenderFrameWithoutGpuWork(render::RenderFrameAbortReason reason)
        -> Result<void> override;
    [[nodiscard]] auto NotifySubmittedRenderFrameDeviceLost(std::string_view message)
        -> Result<void> override;
    [[nodiscard]] auto PrepareRenderFrameSubmission() -> Result<void> override;
    [[nodiscard]] auto ConfirmRenderFrameGpuSubmission() -> Result<void> override;
    [[nodiscard]] auto PresentRenderFrame() -> Result<void> override;
    [[nodiscard]] auto RetireRenderFrame() -> Result<void> override;
    [[nodiscard]] auto CurrentRenderFrameSlot() const -> Result<std::uint32_t> override;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::editor
