#pragma once

#include "engine/application/render_path.h"
#include "engine/core/error/result.h"
#include "engine/rendering/overlays/analytic_grid_overlay.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_services.h"
#include "engine/ui/editor_framework/editor_texture_id.h"
#include "engine/ui/imgui_theme/imgui_theme.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_runtime/ui_texture_policy.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>

namespace duct::app {
struct EngineContext;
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
class EditorLayoutManager;
} // namespace duct::editor_framework

namespace duct::editor {

class EditorToolManager;

struct EditorWorkbenchDesc {
    imgui_theme::EditorThemeId themeId = imgui_theme::EditorThemeId::DuctIndustrialGraphite;
    float dpiScale = 1.0F;
};

struct EditorFrameDesc {
    render_runtime::RenderRuntimeInstance* scenePreview = nullptr;
    imgui_theme::IEditorFontResolver* fontResolver = nullptr;
    ui_runtime::UiIconAtlasDesc iconAtlas{};
    ui_runtime::UiIconManifestDesc iconManifest{};
    const ui_runtime::UiEffectTextureDesc* effectTextures = nullptr;
    std::size_t effectTextureCount = 0;
    ui_runtime::UiTexturePolicyDesc texturePolicy{};
    /// Per-frame platform input snapshot (game-loop owned). When non-null and the
    /// viewport is hovered, drives the RMB fly camera via ViewportNavigationTool.
    const platform::Input* input = nullptr;
    /// Seconds elapsed since the previous frame; used for movement integration.
    float deltaSeconds = 1.0F / 60.0F;
    float dpiScale = 1.0F;
};

struct EditorDrawContext {
    render_runtime::RenderRuntimeInstance* scenePreview = nullptr;
    editor_framework::EditorTextureId viewportTexture{};
    bool viewportTextureAvailable = false;
};

struct EditorInputCaptureState {
    bool imguiInitialized = false;
    bool wantCaptureMouse = false;
    bool wantCaptureKeyboard = false;
};

enum class EditorCloseRequestSource : std::uint8_t {
    PlatformClose,
    CustomChrome,
};

enum class EditorPendingCloseAction : std::uint8_t {
    Cancel,
    DiscardChanges,
    SaveAndClose,
};

struct EditorPendingCloseState {
    EditorCloseRequestSource source = EditorCloseRequestSource::PlatformClose;
    std::uint64_t requestedAtFrame = 0;
    std::string errorMessage;
};

enum class EditorPendingDocumentActionKind : std::uint8_t {
    OpenScene,
};

struct EditorPendingDocumentActionState {
    EditorPendingDocumentActionKind kind = EditorPendingDocumentActionKind::OpenScene;
    std::uint64_t requestedAtFrame = 0;
    std::string errorMessage;
};

class EditorWorkbench {
  public:
    EditorWorkbench() noexcept;
    ~EditorWorkbench();

    EditorWorkbench(const EditorWorkbench&) = delete;
    auto operator=(const EditorWorkbench&) -> EditorWorkbench& = delete;
    EditorWorkbench(EditorWorkbench&&) noexcept;
    auto operator=(EditorWorkbench&&) noexcept -> EditorWorkbench&;

    [[nodiscard]] auto Initialize(app::EngineContext& engine, const EditorWorkbenchDesc& desc)
        -> Result<void>;

    /// Load persisted dock layout once after the ImGui backend has created and
    /// made its context current, but before the first frame draws windows.
    [[nodiscard]] auto LoadLayoutIfNeeded() -> Result<void>;

    [[nodiscard]] auto BeginEditorFrame(app::EngineContext& engine, const EditorFrameDesc& frame)
        -> Result<void>;

    [[nodiscard]] auto Draw(app::EngineContext& engine, EditorDrawContext& drawContext)
        -> Result<void>;

    [[nodiscard]] auto EndEditorFrame(app::EngineContext& engine) -> Result<void>;

    [[nodiscard]] auto HandleEvent(app::EngineContext& engine, const platform::Event& event)
        -> Result<app::EventRouteResult>;

    [[nodiscard]] auto OnCloseRequested(app::EngineContext& engine) -> Result<app::CloseDecision>;

    [[nodiscard]] auto CompletePendingClose(app::EngineContext& engine,
                                            EditorPendingCloseAction action) -> Result<void>;

    [[nodiscard]] auto PendingClose() const noexcept
        -> const std::optional<EditorPendingCloseState>&;

    [[nodiscard]] auto PendingDocumentAction() const noexcept
        -> const std::optional<EditorPendingDocumentActionState>&;

    void Shutdown(app::EngineContext& engine) noexcept;

    void SetInputCaptureState(EditorInputCaptureState state) noexcept;

    [[nodiscard]] auto Services() -> Result<editor_framework::EditorServices>;

    /// Resolve the editor grid floor overlay config from current workbench state
    /// and theme roles. Returns Err if the theme roles are unavailable; the grid
    /// must not render with hardcoded fallback colours.
    [[nodiscard]] auto BuildAnalyticGridOverlayConfig() const
        -> Result<render_overlays::AnalyticGridOverlayConfig>;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::editor
