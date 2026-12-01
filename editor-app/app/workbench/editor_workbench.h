#pragma once

#include "editor-app/app/product/editor_product_settings.h"

#include "editor-app/app/workbench/document/editor_dirty_document_state.h"
#include "editor-app/app/workbench/viewport/editor_viewport_camera.h"
#include "editor-app/app/workbench/viewport/editor_viewport_state.h"
#include "engine/application/render_path.h"
#include "engine/core/error/result.h"
#include "engine/rendering/overlays/analytic_grid_overlay.h"
#include "engine/rendering/overlays/editor_selection_outline.h"
#include "engine/rendering/overlays/world_line_overlay.h"
#include "engine/rendering/render_runtime/render_view_request.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_services.h"
#include "engine/ui/editor_surfaces/editor_global_toolbar_surface.h"
#include "engine/ui/imgui_backend/imgui_input_event.h"
#include "engine/ui/ui_runtime/ui_resource_handles.h"
#include "engine/ui/ui_runtime/ui_scale_environment.h"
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
class StartupTransaction;
} // namespace duct::app

namespace duct::render_runtime {
class Instance;
} // namespace duct::render_runtime

namespace duct::render {
struct MaterialStreamingMetrics;
}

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
struct InputObservation;
} // namespace duct::dgui

namespace duct::imgui_backend {
struct InputEvent;
}

namespace duct::editor {

class SettingsSession;
class DomainSession;
class IManagedWindowPlatform;
enum class PlayMode : std::uint8_t;

enum class WorkbenchShutdownPolicy : std::uint8_t {
    PersistUserState,
    DiscardTransientState,
};

struct WorkbenchDesc {
    bool consoleVisualReview = false;
    bool sceneVisualReview = false;
    bool assetBrowserVisualReview = false;
    SettingsSession* settings = nullptr;
    ProjectRenderingSettings projectRendering{};
    std::shared_ptr<const app::StartupTransaction> startupTransaction{};
};

struct WorkbenchFrameDesc {
    ui_runtime::ScaleEnvironment scale{};
    dgui::Frame* dguiFrame = nullptr;
    ui_theme::RuntimeStore* theme = nullptr;
    render_runtime::Instance* scenePreview = nullptr;
    /// Seconds elapsed since the previous frame; used for movement integration.
    float deltaSeconds = 1.0F / 60.0F;
};

struct WorkbenchDrawContext {
    class AssetThumbnails* assetThumbnails = nullptr;
    render_runtime::Instance* scenePreview = nullptr;
    // The host outlives Workbench; its borrow also serves the early HandleEvent capture path.
    IManagedWindowPlatform* managedWindows = nullptr;
    std::array<ui_runtime::UiTextureHandle, kViewportSlotCount> viewportTextures{};
    bool sceneLoading = false;
    const render::MaterialStreamingMetrics* profilerStreaming = nullptr;
};

struct InputCaptureState {
    bool imguiInitialized = false;
    bool wantCaptureKeyboard = false;
    bool wantTextInput = false;
};

struct WorkbenchInputResult {
    app::EventDisposition disposition = app::EventDisposition::PassThrough;
    bool deliverToUi = true;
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

    /// Prepare requests during the active workbench frame, while its UI theme is borrowed.
    [[nodiscard]] auto
    PrepareScenePreviewViews(const app::EngineContext& engine, std::uint32_t fallbackViewportWidth,
                             std::uint32_t fallbackViewportHeight, bool wireframeSupported)
        -> Result<std::vector<render_runtime::ViewRequest>>;
    [[nodiscard]] auto ViewportViewCount() const noexcept -> std::size_t;
    [[nodiscard]] auto ShowsProfiler() const noexcept -> bool;
    [[nodiscard]] auto PlayActiveOutputId() const -> std::optional<render::OutputId>;
    [[nodiscard]] auto SynchronizePlaySession(app::EngineContext& engine) -> Result<void>;
    [[nodiscard]] auto RequestPlayMode(app::EngineContext& engine, PlayMode mode) -> Result<void>;

    [[nodiscard]] auto BeginFrame(app::EngineContext& engine, const WorkbenchFrameDesc& frame)
        -> Result<void>;

    [[nodiscard]] auto Draw(app::EngineContext& engine, WorkbenchDrawContext& drawContext)
        -> Result<void>;

    [[nodiscard]] auto EndFrame(app::EngineContext& engine,
                                std::span<const imgui_backend::InputEvent> events = {},
                                std::span<const dgui::InputObservation> observations = {})
        -> Result<void>;
    [[nodiscard]] auto AbortFrame(app::EngineContext& engine) -> Result<void>;

    [[nodiscard]] auto HandleEvent(app::EngineContext& engine, const platform::Event& event)
        -> Result<WorkbenchInputResult>;

    [[nodiscard]] auto PrepareInputEvent(app::EngineContext& engine,
                                         const imgui_backend::InputEvent& source)
        -> Result<imgui_backend::InputDelivery>;

    [[nodiscard]] auto OnCloseRequested(app::EngineContext& engine, app::CloseRequestOrigin origin)
        -> Result<app::CloseDecision>;

    [[nodiscard]] auto PendingClose() const noexcept -> const std::optional<PendingCloseState>&;

    [[nodiscard]] auto PendingDocumentAction() const noexcept
        -> const std::optional<PendingDocumentActionState>&;

    [[nodiscard]] auto UiScale() const -> Result<ui_runtime::UserScale>;

    void Shutdown(app::EngineContext& engine, WorkbenchShutdownPolicy policy) noexcept;

    /// Continuous navigation uses the latest native text gate; triggers use event receipts.
    void SetInputCaptureState(InputCaptureState state) noexcept;

    [[nodiscard]] auto Domain() noexcept -> DomainSession&;
    [[nodiscard]] auto Services() -> Result<editor_framework::Services>;

    /// Resolve the editor grid floor overlay config from current workbench state
    /// and theme roles. Returns Err if the theme roles are unavailable; the grid
    /// must not render with hardcoded fallback colours.
    [[nodiscard]] auto BuildAnalyticGridOverlayConfigs() const
        -> Result<std::vector<render_overlays::AnalyticGridViewConfig>>;
    [[nodiscard]] auto BuildSelectionOutlineConfig() const
        -> Result<render_overlays::EditorSelectionOutlineConfig>;
    [[nodiscard]] auto BuildWorldLineOverlayConfigs() const
        -> Result<std::vector<render_overlays::WorldLineViewConfig>>;
    [[nodiscard]] auto SnapshotSelectedSceneEntities() const
        -> Result<std::vector<core::SceneEntityId>>;
    [[nodiscard]] auto SnapshotHiddenSceneEntities() const
        -> Result<std::vector<core::SceneEntityId>>;

    void RecordPreviewDeviceLost(std::string_view message) noexcept;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::editor
