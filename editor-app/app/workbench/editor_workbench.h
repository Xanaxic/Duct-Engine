#pragma once

#include "editor-app/app/workbench/document/editor_dirty_document_state.h"
#include "editor-app/app/workbench/viewport/editor_viewport_camera.h"
#include "engine/application/render_path.h"
#include "engine/core/error/result.h"
#include "engine/rendering/overlays/analytic_grid_overlay.h"
#include "engine/rendering/overlays/editor_selection_outline.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_services.h"
#include "engine/ui/editor_surfaces/editor_global_toolbar_surface.h"
#include "engine/ui/ui_runtime/ui_resource_handles.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace duct::app {
struct EngineContext;
class StartupGateWriter;
} // namespace duct::app

namespace duct::render_runtime {
class Instance;
} // namespace duct::render_runtime

namespace duct::platform {
struct Event;
class Input;
class Window;
} // namespace duct::platform

namespace duct::editor_framework {
class ReflectionContext;
} // namespace duct::editor_framework

namespace duct::dgui {
class Frame;
} // namespace duct::dgui

namespace duct::editor {

class SettingsSession;
class IManagedWindowPlatform;

enum class WorkbenchShutdownPolicy : std::uint8_t {
    PersistUserState,
    DiscardTransientState,
};

struct WorkbenchDesc {
    bool consoleVisualReview = false;
    bool sceneVisualReview = false;
    bool assetBrowserVisualReview = false;
    SettingsSession* settings = nullptr;
};

struct WorkbenchFrameDesc {
    dgui::Frame* dguiFrame = nullptr;
    ui_theme::RuntimeStore* theme = nullptr;
    render_runtime::Instance* scenePreview = nullptr;
    /// Per-frame platform input snapshot (game-loop owned). When non-null and the
    /// viewport is hovered, drives the RMB fly camera via ViewportNavigationTool.
    const platform::Input* input = nullptr;
    /// Seconds elapsed since the previous frame; used for movement integration.
    float deltaSeconds = 1.0F / 60.0F;
};

struct WorkbenchDrawContext {
    render_runtime::Instance* scenePreview = nullptr;
    IManagedWindowPlatform* managedWindows = nullptr;
    ui_runtime::UiTextureHandle viewportTexture{};
    bool viewportTextureAvailable = false;
};

struct InputCaptureState {
    bool imguiInitialized = false;
    bool wantCaptureKeyboard = false;
    bool wantTextInput = false;
};

class Workbench {
  public:
    Workbench() noexcept;
    ~Workbench();

    Workbench(const Workbench&) = delete;
    auto operator=(const Workbench&) -> Workbench& = delete;
    Workbench(Workbench&&) noexcept;
    auto operator=(Workbench&&) noexcept -> Workbench&;

    [[nodiscard]] auto Initialize(app::EngineContext& engine, const WorkbenchDesc& desc,
                                  app::StartupGateWriter* startupGates = nullptr) -> Result<void>;

    /// Construct the product Workspace once from persisted Accepted state or the deterministic
    /// Scene default before the first product frame.
    [[nodiscard]] auto LoadWorkspaceIfNeeded(platform::Window& window, float paneTabHeight)
        -> Result<void>;

    [[nodiscard]] auto PrepareScenePreviewFrame(std::uint32_t fallbackViewportWidth,
                                                std::uint32_t fallbackViewportHeight)
        -> Result<ViewportSize>;
    [[nodiscard]] auto SubmitScenePreviewCamera() -> Result<scene::CameraView>;

    [[nodiscard]] auto BeginFrame(app::EngineContext& engine, const WorkbenchFrameDesc& frame)
        -> Result<void>;

    [[nodiscard]] auto Draw(app::EngineContext& engine, WorkbenchDrawContext& drawContext)
        -> Result<void>;

    [[nodiscard]] auto EndFrame(app::EngineContext& engine) -> Result<void>;
    [[nodiscard]] auto AbortFrame(app::EngineContext& engine) -> Result<void>;

    [[nodiscard]] auto HandleEvent(app::EngineContext& engine, const platform::Event& event)
        -> Result<app::EventDisposition>;

    [[nodiscard]] auto OnCloseRequested(app::EngineContext& engine, app::CloseRequestOrigin origin)
        -> Result<app::CloseDecision>;

    [[nodiscard]] auto CompletePendingClose(app::EngineContext& engine, PendingCloseAction action)
        -> Result<void>;

    [[nodiscard]] auto PendingClose() const noexcept -> const std::optional<PendingCloseState>&;

    [[nodiscard]] auto PendingDocumentAction() const noexcept
        -> const std::optional<PendingDocumentActionState>&;

    [[nodiscard]] auto UiScale() const -> Result<ui_runtime::UserScale>;

    void Shutdown(app::EngineContext& engine, WorkbenchShutdownPolicy policy) noexcept;

    /// Writes the capture gate for the current frame. The render path resolves it exactly once,
    /// after ImGui's NewFrame; event handling only reads the most recent resolution. A same-frame
    /// click that focuses a text field therefore takes effect at the next frame's resolution, not
    /// inside the event drain that carried it.
    void SetInputCaptureState(InputCaptureState state) noexcept;

    [[nodiscard]] auto Services() -> Result<editor_framework::Services>;

    /// Resolve the editor grid floor overlay config from current workbench state
    /// and theme roles. Returns Err if the theme roles are unavailable; the grid
    /// must not render with hardcoded fallback colours.
    [[nodiscard]] auto BuildAnalyticGridOverlayConfig() const
        -> Result<render_overlays::AnalyticGridConfig>;
    [[nodiscard]] auto BuildSelectionOutlineConfig() const
        -> Result<render_overlays::EditorSelectionOutlineConfig>;
    [[nodiscard]] auto SnapshotSelectedSceneEntities() const
        -> Result<std::vector<core::SceneEntityId>>;

    void RecordPreviewDeviceLost(std::string_view message) noexcept;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::editor
