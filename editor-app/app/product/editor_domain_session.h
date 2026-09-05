#pragma once

#include "editor-app/app/product/interaction/editor_scene_edit_coordinator.h"
#include "editor-app/app/workbench/viewport/editor_viewport_picker.h"
#include "engine/core/error/result.h"
#include "engine/ui/editor_surfaces/editor_scene_viewport_surface.h"

#include <cstdint>
#include <memory>

namespace duct::app {
struct EngineContext;
class StartupGateWriter;
} // namespace duct::app

namespace duct::dgui {
class DguiCanvas;
class DguiContext;
} // namespace duct::dgui

namespace duct::editor_framework {
class EditorActionRegistry;
class EditorDocumentRegistry;
class EditorInputSystem;
class EditorReflectionContext;
struct EditContext;
} // namespace duct::editor_framework

namespace duct::editor_widgets {
struct EditorViewportRect;
} // namespace duct::editor_widgets

namespace duct::platform {
class Input;
} // namespace duct::platform

namespace duct::scene {
class SceneWorld;
} // namespace duct::scene

namespace duct::editor {

struct EditorInputOwnershipFacts;
class EditorProjectAssets;
class EditorCommandRouter;
class EditorDocumentController;
struct EditorProjectSession;
struct EditorSceneBinding;
class EditorToolManager;
struct EditorViewportCameraTuning;
class EditorViewportController;

// Product-domain owner for the live Editor session. The application still owns
// the SceneWorld lifetime; this session owns the active scene binding and every
// editor service that projects or mutates that world. It never draws UI.
class EditorDomainSession final {
  public:
    EditorDomainSession() noexcept;
    ~EditorDomainSession();

    EditorDomainSession(const EditorDomainSession&) = delete;
    auto operator=(const EditorDomainSession&) -> EditorDomainSession& = delete;
    EditorDomainSession(EditorDomainSession&&) noexcept;
    auto operator=(EditorDomainSession&&) noexcept -> EditorDomainSession&;

    [[nodiscard]] auto Initialize(app::EngineContext& engine,
                                  app::StartupGateWriter* startupGates = nullptr) -> Result<void>;
    [[nodiscard]] auto Validate() const -> Result<void>;
    void Shutdown() noexcept;

    [[nodiscard]] auto BeginFrame(scene::SceneWorld& sceneWorld) -> Result<std::uint64_t>;
    [[nodiscard]] auto EndFrame() -> Result<void>;
    [[nodiscard]] auto AbortFrame() -> Result<void>;
    [[nodiscard]] auto FrameSerial() const noexcept -> std::uint64_t;
    [[nodiscard]] auto IsFrameActive() const noexcept -> bool;

    [[nodiscard]] auto ResolveEditorInput(const platform::Input& input,
                                          const EditorInputOwnershipFacts& ownership,
                                          bool viewportHovered, bool imguiWantsTextInput)
        -> Result<void>;
    [[nodiscard]] auto TickViewportNavigation(const platform::Input& input, float deltaSeconds)
        -> Result<void>;
    [[nodiscard]] auto DrawViewportOverlay(dgui::DguiCanvas& canvas,
                                           const dgui::DguiContext& dguiContext,
                                           const editor_widgets::EditorViewportRect& viewportRect,
                                           float dpiScale, float deltaSeconds,
                                           EditorGizmoOwnerFacts ownerFacts) -> Result<void>;
    [[nodiscard]] auto
    ApplyViewportPointerSelection(const EditorViewportPointerSelectionRequest& request)
        -> Result<void>;

    [[nodiscard]] auto PlaceAsset(const EditorAssetDragPayload& payload, math::float3 worldPosition)
        -> Result<void>;
    [[nodiscard]] auto PlaceAssetAtViewport(const EditorDropAssetIntoSceneIntent& drop)
        -> Result<void>;

    [[nodiscard]] auto Reflection() noexcept -> editor_framework::EditorReflectionContext*;
    [[nodiscard]] auto Reflection() const noexcept
        -> const editor_framework::EditorReflectionContext*;
    [[nodiscard]] auto EditContext() noexcept -> editor_framework::EditContext&;
    [[nodiscard]] auto EditContext() const noexcept -> const editor_framework::EditContext&;
    [[nodiscard]] auto Documents() noexcept -> editor_framework::EditorDocumentRegistry&;
    [[nodiscard]] auto Documents() const noexcept
        -> const editor_framework::EditorDocumentRegistry&;
    [[nodiscard]] auto DocumentController() noexcept -> EditorDocumentController&;
    [[nodiscard]] auto DocumentController() const noexcept -> const EditorDocumentController&;
    [[nodiscard]] auto ProjectAssets() noexcept -> EditorProjectAssets&;
    [[nodiscard]] auto ProjectAssets() const noexcept -> const EditorProjectAssets&;
    [[nodiscard]] auto ProjectSession() noexcept -> EditorProjectSession&;
    [[nodiscard]] auto ProjectSession() const noexcept -> const EditorProjectSession&;
    [[nodiscard]] auto SceneBinding() noexcept -> EditorSceneBinding&;
    [[nodiscard]] auto SceneBinding() const noexcept -> const EditorSceneBinding&;
    [[nodiscard]] auto CommandRouter() noexcept -> EditorCommandRouter&;
    [[nodiscard]] auto Actions() const noexcept -> const editor_framework::EditorActionRegistry&;
    [[nodiscard]] auto InputSystem() noexcept -> editor_framework::EditorInputSystem*;
    [[nodiscard]] auto Tools() noexcept -> EditorToolManager&;
    [[nodiscard]] auto Tools() const noexcept -> const EditorToolManager&;
    [[nodiscard]] auto SceneEdit() noexcept -> EditorSceneEditCoordinator&;
    [[nodiscard]] auto SceneEdit() const noexcept -> const EditorSceneEditCoordinator&;
    [[nodiscard]] auto Viewport() noexcept -> EditorViewportController&;
    [[nodiscard]] auto Viewport() const noexcept -> const EditorViewportController&;
    [[nodiscard]] auto CameraTuning() noexcept -> EditorViewportCameraTuning&;
    [[nodiscard]] auto CameraTuning() const noexcept -> const EditorViewportCameraTuning&;
    [[nodiscard]] auto SceneWorld() noexcept -> scene::SceneWorld*;
    [[nodiscard]] auto SceneWorld() const noexcept -> const scene::SceneWorld*;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::editor
