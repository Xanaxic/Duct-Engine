#pragma once

#include "editor-app/app/product/editor_product_settings.h"

#include "editor-app/app/product/dispatch/editor_input_ownership.h"
#include "editor-app/app/product/editor_product_frame_snapshot.h"
#include "editor-app/app/product/editor_product_style_sheet.h"
#include "editor-app/app/workspace/editor_scene_pane_keys.h"
#include "engine/ui/dgui/dgui_input.h"

#include "engine/core/error/result.h"
#include "engine/platform/event.h"
#include "engine/ui/editor_surfaces/editor_global_toolbar_surface.h"
#include "engine/ui/ui_runtime/ui_resource_handles.h"

#include <functional>
#include <memory>
#include <optional>

namespace duct::app {
struct EngineContext;
}

namespace duct::dgui {
class Frame;
}

namespace duct::editor_framework {
struct Services;
}

namespace duct::render {
struct MaterialStreamingMetrics;
}

namespace duct::editor {

class ChromeController;
class DomainSession;
class ScenePaneFrameContext;
class SettingsSession;
namespace workspace {
class Session;
}
class FrozenPaneRegistry;
class IManagedWindowPlatform;
enum class PlayMode : std::uint8_t;
struct StatusBarModel;

[[nodiscard]] auto ProjectStatusBarFeedback(StatusBarModel model,
                                            std::string_view operationFeedback,
                                            std::string_view assetDiagnostic) noexcept
    -> StatusBarModel;

struct ProductSurfaceCreateDesc {
    bool consoleVisualReview = false;
    bool sceneVisualReview = false;
    bool assetBrowserVisualReview = false;
    ProductSettings settings{};
    const FrozenPaneRegistry* paneRegistry = nullptr;
    workspace::Session* workspaceSession = nullptr;
    ScenePaneFrameContext* paneFrameContext = nullptr;
    SceneWorkspacePaneKeys paneKeys{};
};

struct ViewportContextMenuRequest {
    platform::WindowId window{};
    platform::WindowLocalLogicalPosition position{};
};

struct ProductSurfaceDrawDesc {
    class AssetThumbnails* assetThumbnails = nullptr;
    app::EngineContext* engine = nullptr;
    DomainSession* domain = nullptr;
    const SettingsSession* settings = nullptr;
    editor_framework::Services* services = nullptr;
    ChromeController* chrome = nullptr;
    IManagedWindowPlatform* managedWindows = nullptr;
    dgui::Frame* dguiFrame = nullptr;
    const ProductResolvedStyle* style = nullptr;
    ProductFrameView frame{};
    float frameDeltaSeconds = 0.0F;
    std::array<ui_runtime::UiTextureHandle, kViewportSlotCount> viewportTextures{};
    bool sceneLoading = false;
    bool interactionEnabled = true;
    std::optional<ViewportContextMenuRequest> viewportContextMenu{};
    const InputSession* inputSession = nullptr;
    const render::MaterialStreamingMetrics* profilerStreaming = nullptr;
};

struct ProductSurfaceCommitDesc {
    app::EngineContext* engine = nullptr;
    DomainSession* domain = nullptr;
    ChromeController* chrome = nullptr;
    IManagedWindowPlatform* managedWindows = nullptr;
    editor_framework::Services* services = nullptr;
    SettingsSession* settings = nullptr;
    std::function<Result<void>(PlayMode)> requestPlayMode;
};

// Formal owner of the Editor product UI. Builds projections from DomainSession and commits
// state after the UI backend has finalized the frame.
class ProductSurface final {
  public:
    [[nodiscard]] static auto Create(ProductSurfaceCreateDesc desc) -> Result<ProductSurface>;

    ProductSurface(const ProductSurface&) = delete;
    auto operator=(const ProductSurface&) -> ProductSurface& = delete;
    ProductSurface(ProductSurface&&) noexcept;
    auto operator=(ProductSurface&&) noexcept -> ProductSurface&;
    ~ProductSurface();

    [[nodiscard]] auto Draw(const ProductSurfaceDrawDesc& desc) -> Result<void>;
    [[nodiscard]] auto Commit(const ProductSurfaceCommitDesc& desc) -> Result<void>;
    [[nodiscard]] auto ActivePage() const noexcept -> WorkspacePage;
    void AbortFrame() noexcept;
    [[nodiscard]] auto HasPendingFrame() const noexcept -> bool;
    [[nodiscard]] auto PublishInputFocus(InputSession& session,
                                         std::span<const dgui::InputObservation> observations,
                                         IManagedWindowPlatform& windows,
                                         platform::WindowId primaryWindow) const -> Result<void>;
    [[nodiscard]] auto QueuePaneAction(const PaneStableKey& pane, std::string_view action,
                                       const DomainSession& domain) -> Result<void>;
    void QueuePreferences();
    [[nodiscard]] auto HasModal() const -> bool;
    [[nodiscard]] auto HasPendingInputActivation() const -> bool;
    [[nodiscard]] auto IsGroupedHierarchy() const noexcept -> bool;

  private:
    struct Impl;
    explicit ProductSurface(std::unique_ptr<Impl> impl) noexcept;

    std::unique_ptr<Impl> impl_;
};

} // namespace duct::editor
