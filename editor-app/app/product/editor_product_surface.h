#pragma once

#include "editor-app/app/product/editor_product_frame_snapshot.h"
#include "editor-app/app/product/editor_product_style_sheet.h"
#include "editor-app/app/workspace/editor_pane_registry.h"
#include "editor-app/app/workspace/editor_workspace_persistence.h"

#include "engine/core/error/result.h"
#include "engine/ui/editor_surfaces/editor_global_toolbar_surface.h"
#include "engine/ui/ui_runtime/ui_resource_handles.h"

#include <filesystem>
#include <memory>
#include <vector>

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
class EditorSettingsSession;

struct EditorProductSurfaceCreateDesc {
    FrozenEditorPaneRegistry paneRegistry;
    const config::Project* project = nullptr;
    bool consoleVisualReview = false;
    bool sceneVisualReview = false;
    bool assetBrowserVisualReview = false;
    ui_runtime::UiUserScale initialUiScale = ui_runtime::UiUserScale::Percent100;
};

struct EditorProductSurfaceDrawDesc {
    app::EngineContext* engine = nullptr;
    EditorDomainSession* domain = nullptr;
    EditorChromeController* chrome = nullptr;
    dgui::DguiFrame* dguiFrame = nullptr;
    const EditorProductResolvedStyle* style = nullptr;
    EditorProductFrameView frame{};
    ui_runtime::UiTextureHandle viewportTexture{};
    bool viewportTextureAvailable = false;
    bool interactionEnabled = true;
};

struct EditorProductSurfaceCommitDesc {
    app::EngineContext* engine = nullptr;
    EditorDomainSession* domain = nullptr;
    EditorChromeController* chrome = nullptr;
    editor_framework::EditorServices* services = nullptr;
    EditorSettingsSession* settings = nullptr;
};

// Formal owner of the Editor product UI. Preview fixtures and preview route state are deliberately
// absent from this API: every projection is built from EditorDomainSession and committed only after
// the UI backend has finalized the frame.
class EditorProductSurface final {
  public:
    [[nodiscard]] static auto Create(EditorProductSurfaceCreateDesc desc)
        -> Result<EditorProductSurface>;

    EditorProductSurface(const EditorProductSurface&) = delete;
    auto operator=(const EditorProductSurface&) -> EditorProductSurface& = delete;
    EditorProductSurface(EditorProductSurface&&) noexcept;
    auto operator=(EditorProductSurface&&) noexcept -> EditorProductSurface&;
    ~EditorProductSurface();

    [[nodiscard]] auto PaneFrameInputs() const -> Result<std::vector<EditorProductPaneFrameInput>>;

    [[nodiscard]] auto Draw(const EditorProductSurfaceDrawDesc& desc) -> Result<void>;
    [[nodiscard]] auto Commit(const EditorProductSurfaceCommitDesc& desc) -> Result<void>;
    void AbortFrame() noexcept;
    [[nodiscard]] auto HasPendingFrame() const noexcept -> bool;
    [[nodiscard]] auto UiScale() const -> Result<ui_runtime::UiUserScale>;

    [[nodiscard]] auto CaptureLayout() const -> Result<EditorWorkspaceLayoutBundle>;
    [[nodiscard]] auto RestoreLayout(const EditorWorkspaceLayoutBundle& bundle) -> Result<void>;
    [[nodiscard]] auto SaveLayout(const std::filesystem::path& path) const -> Result<void>;
    [[nodiscard]] auto PaneRegistry() const -> const FrozenEditorPaneRegistry&;

  private:
    struct Impl;
    explicit EditorProductSurface(std::unique_ptr<Impl> impl) noexcept;

    std::unique_ptr<Impl> impl_;
};

} // namespace duct::editor
