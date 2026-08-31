#pragma once

#include "editor-app/app/product/editor_product_frame_snapshot.h"
#include "editor-app/app/product/editor_product_style_sheet.h"
#include "editor-app/app/workspace/editor_scene_pane_keys.h"

#include "engine/core/error/result.h"
#include "engine/ui/editor_surfaces/editor_global_toolbar_surface.h"
#include "engine/ui/ui_runtime/ui_resource_handles.h"

#include <memory>

namespace duct::app {
struct EngineContext;
}

namespace duct::config {
struct Project;
}

namespace duct::dgui {
class DguiFrame;
}

namespace duct::editor_framework {
struct EditorServices;
}

namespace duct::editor {

class EditorChromeController;
class EditorDomainSession;
class EditorScenePaneFrameContext;
class EditorSettingsSession;
class EditorWorkspaceSession;
class FrozenEditorPaneRegistry;
class IEditorManagedWindowPlatform;

struct EditorProductSurfaceCreateDesc {
    const config::Project* project = nullptr;
    bool consoleVisualReview = false;
    bool sceneVisualReview = false;
    bool assetBrowserVisualReview = false;
    ui_runtime::UiUserScale initialUiScale = ui_runtime::UiUserScale::Percent100;
    const FrozenEditorPaneRegistry* paneRegistry = nullptr;
    EditorWorkspaceSession* workspaceSession = nullptr;
    EditorScenePaneFrameContext* paneFrameContext = nullptr;
    SceneWorkspacePaneKeys paneKeys{};
};

struct EditorProductSurfaceDrawDesc {
    app::EngineContext* engine = nullptr;
    EditorDomainSession* domain = nullptr;
    EditorChromeController* chrome = nullptr;
    IEditorManagedWindowPlatform* managedWindows = nullptr;
    dgui::DguiFrame* dguiFrame = nullptr;
    const EditorProductResolvedStyle* style = nullptr;
    EditorProductFrameView frame{};
    float frameDeltaSeconds = 0.0F;
    ui_runtime::UiTextureHandle viewportTexture{};
    bool viewportTextureAvailable = false;
    bool interactionEnabled = true;
};

struct EditorProductSurfaceCommitDesc {
    app::EngineContext* engine = nullptr;
    EditorDomainSession* domain = nullptr;
    EditorChromeController* chrome = nullptr;
    IEditorManagedWindowPlatform* managedWindows = nullptr;
    editor_framework::EditorServices* services = nullptr;
    EditorSettingsSession* settings = nullptr;
};

// Formal owner of the Editor product UI. Builds projections from EditorDomainSession and commits
// state after the UI backend has finalized the frame.
class EditorProductSurface final {
  public:
    [[nodiscard]] static auto Create(const EditorProductSurfaceCreateDesc& desc)
        -> Result<EditorProductSurface>;

    EditorProductSurface(const EditorProductSurface&) = delete;
    auto operator=(const EditorProductSurface&) -> EditorProductSurface& = delete;
    EditorProductSurface(EditorProductSurface&&) noexcept;
    auto operator=(EditorProductSurface&&) noexcept -> EditorProductSurface&;
    ~EditorProductSurface();

    [[nodiscard]] auto Draw(const EditorProductSurfaceDrawDesc& desc) -> Result<void>;
    [[nodiscard]] auto Commit(const EditorProductSurfaceCommitDesc& desc) -> Result<void>;
    void AbortFrame() noexcept;
    [[nodiscard]] auto HasPendingFrame() const noexcept -> bool;

  private:
    struct Impl;
    explicit EditorProductSurface(std::unique_ptr<Impl> impl) noexcept;

    std::unique_ptr<Impl> impl_;
};

} // namespace duct::editor
