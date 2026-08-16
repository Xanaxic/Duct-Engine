#pragma once

#include "editor-app/app/workbench/document/editor_dirty_document_state.h"
#include "editor-app/app/workbench/viewport/editor_viewport_camera.h"
#include "editor-app/app/workspace/editor_workspace_persistence.h"

#include "engine/application/render_path.h"
#include "engine/core/error/result.h"
#include "engine/rendering/overlays/analytic_grid_overlay.h"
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

namespace duct::app {
struct EngineContext;
class StartupGateWriter;
} // namespace duct::app

namespace duct::render_runtime {
class RenderRuntimeInstance;
} // namespace duct::render_runtime

namespace duct::platform {
struct Event;
class Input;
} // namespace duct::platform

namespace duct::editor_framework {
class EditorReflectionContext;
} // namespace duct::editor_framework

namespace duct::dgui {
class DguiFrame;
} // namespace duct::dgui

namespace duct::editor {

class EditorToolManager;
class EditorSettingsSession;

enum class EditorWorkbenchShutdownPolicy : std::uint8_t {
    PersistUserState,
    DiscardTransientState,
};

struct EditorWorkbenchDesc {
    bool consoleVisualReview = false;
    bool sceneVisualReview = false;
    bool assetBrowserVisualReview = false;
    EditorSettingsSession* settings = nullptr;
};

struct EditorFrameDesc {
    dgui::DguiFrame* dguiFrame = nullptr;
    ui_theme::UiThemeRuntimeStore* theme = nullptr;
    render_runtime::RenderRuntimeInstance* scenePreview = nullptr;
    /// Per-frame platform input snapshot (game-loop owned). When non-null and the
    /// viewport is hovered, drives the RMB fly camera via ViewportNavigationTool.
    const platform::Input* input = nullptr;
    /// Seconds elapsed since the previous frame; used for movement integration.
    float deltaSeconds = 1.0F / 60.0F;
};

struct EditorDrawContext {
    render_runtime::RenderRuntimeInstance* scenePreview = nullptr;
    ui_runtime::UiTextureHandle viewportTexture{};
    bool viewportTextureAvailable = false;
};

struct EditorInputCaptureState {
    bool imguiInitialized = false;
    bool wantCaptureMouse = false;
    bool wantCaptureKeyboard = false;
};

class EditorWorkbench {
  public:
    EditorWorkbench() noexcept;
    ~EditorWorkbench();

    EditorWorkbench(const EditorWorkbench&) = delete;
    auto operator=(const EditorWorkbench&) -> EditorWorkbench& = delete;
    EditorWorkbench(EditorWorkbench&&) noexcept;
    auto operator=(EditorWorkbench&&) noexcept -> EditorWorkbench&;

    [[nodiscard]] auto Initialize(app::EngineContext& engine, const EditorWorkbenchDesc& desc,
                                  app::StartupGateWriter* startupGates = nullptr) -> Result<void>;

    /// Load persisted dock layout once after the ImGui backend has created and
    /// made its context current, but before the first frame draws windows.
    [[nodiscard]] auto LoadLayoutIfNeeded() -> Result<void>;

    /// Capture live dock placement and panel visibility before the active DGUI
    /// generation is destroyed. This is memory-only and never reloads disk.
    [[nodiscard]] auto CaptureLayoutSnapshot() const -> Result<EditorWorkspaceLayoutBundle>;

    /// Restore a previously captured layout after a new DGUI generation has
    /// been initialized and made current.
    [[nodiscard]] auto RestoreLayoutSnapshot(const EditorWorkspaceLayoutBundle& snapshot)
        -> Result<void>;

    [[nodiscard]] auto PrepareScenePreviewFrame(render_runtime::RenderRuntimeInstance& scenePreview,
                                                std::uint32_t fallbackViewportWidth,
                                                std::uint32_t fallbackViewportHeight)
        -> Result<EditorViewportSize>;
    [[nodiscard]] auto SubmitScenePreviewCamera(render_runtime::RenderRuntimeInstance& scenePreview)
        -> Result<void>;

    [[nodiscard]] auto BeginEditorFrame(app::EngineContext& engine, const EditorFrameDesc& frame)
        -> Result<void>;

    [[nodiscard]] auto Draw(app::EngineContext& engine, EditorDrawContext& drawContext)
        -> Result<void>;

    [[nodiscard]] auto EndEditorFrame(app::EngineContext& engine) -> Result<void>;
    [[nodiscard]] auto AbortEditorFrame(app::EngineContext& engine) -> Result<void>;

    [[nodiscard]] auto HandleEvent(app::EngineContext& engine, const platform::Event& event)
        -> Result<app::EventRouteResult>;

    [[nodiscard]] auto OnCloseRequested(app::EngineContext& engine) -> Result<app::CloseDecision>;

    [[nodiscard]] auto CompletePendingClose(app::EngineContext& engine,
                                            EditorPendingCloseAction action) -> Result<void>;

    [[nodiscard]] auto PendingClose() const noexcept
        -> const std::optional<EditorPendingCloseState>&;

    [[nodiscard]] auto PendingDocumentAction() const noexcept
        -> const std::optional<EditorPendingDocumentActionState>&;

    [[nodiscard]] auto UiScale() const -> Result<ui_runtime::UiUserScale>;

    void Shutdown(app::EngineContext& engine, EditorWorkbenchShutdownPolicy policy) noexcept;

    void SetInputCaptureState(EditorInputCaptureState state) noexcept;

    [[nodiscard]] auto Services() -> Result<editor_framework::EditorServices>;

    /// Resolve the editor grid floor overlay config from current workbench state
    /// and theme roles. Returns Err if the theme roles are unavailable; the grid
    /// must not render with hardcoded fallback colours.
    [[nodiscard]] auto BuildAnalyticGridOverlayConfig() const
        -> Result<render_overlays::AnalyticGridOverlayConfig>;

    void RecordPreviewDeviceLost(std::string_view message) noexcept;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::editor
