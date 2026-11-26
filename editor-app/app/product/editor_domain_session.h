#pragma once

#include "editor-app/app/product/interaction/editor_scene_edit_coordinator.h"
#include "editor-app/app/workbench/viewport/editor_viewport_picker.h"
#include "engine/core/error/result.h"
#include "engine/core/math/geometry.h"
#include "engine/rendering/render_runtime/render_view_request.h"
#include "engine/ui/editor_framework/editor_viewport_camera_tuning.h"
#include "engine/ui/editor_surfaces/editor_scene_viewport_surface.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>
#include <vector>

namespace duct::app {
struct EngineContext;
class StartupGateWriter;
class StartupTransaction;
} // namespace duct::app

namespace duct::dgui {
class Canvas;
class Context;
} // namespace duct::dgui

namespace duct::editor_framework {
class ActionRegistry;
class CommandRegistry;
class BindingRegistry;
class DocumentRegistry;
class InputSystem;
class ReflectionContext;
struct EditContext;
} // namespace duct::editor_framework

namespace duct::editor_widgets {
struct ViewportRect;
} // namespace duct::editor_widgets

namespace duct::shader {
class Library;
}

namespace duct::render_runtime {
class Instance;
}

namespace duct::platform {
class Input;
} // namespace duct::platform

namespace duct::scene {
class World;
} // namespace duct::scene

namespace duct::editor {

struct InspectorPropertyAddress;

struct InputOwnershipFacts;
class ProjectAssets;
class LightingBake;
class CommandRouter;
class DocumentController;
struct ProjectSession;
struct SceneBinding;
class ToolManager;
struct ViewportCameraTuning;
class ViewportController;

enum class PlayMode : std::uint8_t { Edit, Play, Simulate };

struct VolumeBoundsBox {
    math::AABB bounds;
    bool isBlend = false;
};

struct ViewportLightPlacement {
    std::size_t slot = 0;
    std::uint64_t slotGeneration = 0;
    std::uint64_t documentGeneration = 0;
    core::SceneEntityId targetId{};
    std::optional<ecs::EntityHandle> target{};
    math::float3 position{};
    std::optional<math::float3> surfaceNormal{};
};

struct ViewportContextSelection {
    std::optional<math::float3> pastePosition;
    std::optional<ViewportLightPlacement> lightPlacement;
};

// Product-domain owner for the live Editor session. The application still owns
// the SceneWorld lifetime; this session owns the active scene binding and every
// editor service that projects or mutates that world. It never draws UI.
class DomainSession final {
  public:
    DomainSession() noexcept;
    ~DomainSession();

    DomainSession(const DomainSession&) = delete;
    auto operator=(const DomainSession&) -> DomainSession& = delete;
    DomainSession(DomainSession&&) = delete;
    auto operator=(DomainSession&&) -> DomainSession& = delete;

    [[nodiscard]] auto Initialize(app::EngineContext& engine,
                                  app::StartupGateWriter* startupGates = nullptr) -> Result<void>;
    [[nodiscard]] auto Validate() const -> Result<void>;
    void Shutdown() noexcept;

    [[nodiscard]] auto BeginFrame(const app::EngineContext& engine) -> Result<std::uint64_t>;
    [[nodiscard]] auto EndFrame() -> Result<void>;
    [[nodiscard]] auto AbortFrame() -> Result<void>;
    [[nodiscard]] auto FrameSerial() const noexcept -> std::uint64_t;
    [[nodiscard]] auto IsFrameActive() const noexcept -> bool;

    void SetStartupTransaction(std::shared_ptr<const app::StartupTransaction> transaction);
    [[nodiscard]] auto SynchronizePlaySession(const app::EngineContext& engine) -> Result<void>;
    [[nodiscard]] auto RequestPlayMode(PlayMode mode) -> Result<void>;
    [[nodiscard]] auto CanRequestPlayMode(PlayMode mode) const noexcept -> bool;
    [[nodiscard]] auto CurrentPlayMode() const noexcept -> PlayMode;
    [[nodiscard]] auto HasPendingPlayRequest() const noexcept -> bool;
    [[nodiscard]] auto PlaySessionError() const noexcept -> const std::optional<Error>&;
    [[nodiscard]] auto PlaySessionErrorTitle() const noexcept -> std::string_view;
    void ReportPlaySessionError(Error error, PlayMode requestedMode);
    void DismissPlaySessionError() noexcept;
    [[nodiscard]] auto PlaySpectatorCamera() const noexcept
        -> const std::optional<ViewportCameraState>&;

    [[nodiscard]] auto ResolveInput(std::size_t navigationSlot, const platform::Input& input,
                                    const InputOwnershipFacts& ownership, bool viewportHovered,
                                    bool imguiWantsTextInput) -> Result<void>;
    [[nodiscard]] auto TickViewportNavigation(std::size_t slot, const platform::Input& input,
                                              float deltaSeconds, bool pointerCaptured = false)
        -> Result<void>;
    [[nodiscard]] auto DrawViewportOverlay(dgui::Canvas& canvas, const dgui::Context& dguiContext,
                                           const editor_widgets::ViewportRect& viewportRect,
                                           float dpiScale, float deltaSeconds,
                                           GizmoOwnerFacts ownerFacts) -> Result<void>;
    [[nodiscard]] auto ViewportNavigationCaptured() const noexcept -> bool;
    [[nodiscard]] auto ApplyViewportPointerSelection(const ViewportPointerSelectionRequest& request)
        -> Result<void>;
    // Selects the right-click target and freezes independent Paste and light placement data.
    [[nodiscard]] auto ApplyViewportContextSelection(const ViewportPointerSelectionRequest& request)
        -> Result<ViewportContextSelection>;
    [[nodiscard]] auto
    LocalLightPlacementAvailability(const std::optional<ViewportLightPlacement>& placement) const
        -> editor_framework::CommandAvailability;
    [[nodiscard]] auto PlaceLocalLight(editor_documents::LocalLightKind kind,
                                       const std::optional<ViewportLightPlacement>& placement)
        -> Result<void>;

    [[nodiscard]] auto AssignEnvironmentAsset(const InspectorPropertyAddress& target,
                                              core::AssetId asset,
                                              const std::optional<AssetDragPayload>& drop)
        -> Result<void>;
    [[nodiscard]] auto PlaceAsset(const AssetDragPayload& payload, math::float3 worldPosition)
        -> Result<void>;
    [[nodiscard]] auto PlaceAssetAtViewport(const scene_viewport::DropAssetIntoSceneIntent& drop)
        -> Result<void>;

    [[nodiscard]] auto EnsureLighting(app::EngineContext& engine,
                                      render_runtime::Instance& renderer,
                                      const shader::Library& shaders,
                                      std::optional<render_runtime::EnvironmentOverride> fallback)
        -> Result<void>;
    // Explicit callers may have edited the World directly. Periodic product frames use the
    // document's author-write sequence and interaction boundary.
    void AdvanceLighting(bool useTrackedEdits = false);
    [[nodiscard]] auto Lighting() noexcept -> LightingBake*;
    [[nodiscard]] auto Lighting() const noexcept -> const LightingBake*;
    [[nodiscard]] auto BakeIrradianceAvailability() const -> editor_framework::CommandAvailability;
    [[nodiscard]] auto BakeLightmapsAvailability() const -> editor_framework::CommandAvailability;
    [[nodiscard]] auto BakeAvailability() const -> editor_framework::CommandAvailability;
    [[nodiscard]] auto PreviewAvailability() const -> editor_framework::CommandAvailability;
    [[nodiscard]] auto ClearBakedAvailability() const -> editor_framework::CommandAvailability;
    [[nodiscard]] auto ClearBakedLighting() -> Result<void>;
    [[nodiscard]] auto FitIrradianceVolume(core::SceneEntityId id) -> Result<void>;
    [[nodiscard]] auto IrradianceVolumePreview(std::size_t slot) const -> core::SceneEntityId;
    [[nodiscard]] auto ReflectionProbePreviews(std::size_t slot)
        -> Result<std::vector<core::SceneEntityId>>;
    // Selected, visible GI/reflection boxes in the active semantic frame.
    [[nodiscard]] auto VolumeBounds(std::size_t slot) const -> std::vector<VolumeBoundsBox>;

    [[nodiscard]] auto Reflection() noexcept -> editor_framework::ReflectionContext*;
    [[nodiscard]] auto Reflection() const noexcept -> const editor_framework::ReflectionContext*;
    [[nodiscard]] auto EditContext() noexcept -> editor_framework::EditContext&;
    [[nodiscard]] auto EditContext() const noexcept -> const editor_framework::EditContext&;
    [[nodiscard]] auto Documents() noexcept -> editor_framework::DocumentRegistry&;
    [[nodiscard]] auto Documents() const noexcept -> const editor_framework::DocumentRegistry&;
    [[nodiscard]] auto DocumentController() noexcept -> ::duct::editor::DocumentController&;
    [[nodiscard]] auto DocumentController() const noexcept
        -> const ::duct::editor::DocumentController&;
    [[nodiscard]] auto ProjectAssets() noexcept -> ::duct::editor::ProjectAssets&;
    [[nodiscard]] auto ProjectAssets() const noexcept -> const ::duct::editor::ProjectAssets&;
    [[nodiscard]] auto ProjectSession() noexcept -> ::duct::editor::ProjectSession&;
    [[nodiscard]] auto ProjectSession() const noexcept -> const ::duct::editor::ProjectSession&;
    [[nodiscard]] auto SceneBinding() noexcept -> ::duct::editor::SceneBinding&;
    [[nodiscard]] auto SceneBinding() const noexcept -> const ::duct::editor::SceneBinding&;
    [[nodiscard]] auto CommandRouter() noexcept -> ::duct::editor::CommandRouter&;
    [[nodiscard]] auto CommandRouter() const noexcept -> const ::duct::editor::CommandRouter&;
    [[nodiscard]] auto Actions() const noexcept -> const editor_framework::ActionRegistry&;
    [[nodiscard]] auto Commands() const noexcept -> const editor_framework::CommandRegistry&;
    [[nodiscard]] auto Bindings() const noexcept -> const editor_framework::BindingRegistry&;
    [[nodiscard]] auto InputSystem() noexcept -> editor_framework::InputSystem*;
    [[nodiscard]] auto Tools() noexcept -> ToolManager&;
    [[nodiscard]] auto Tools() const noexcept -> const ToolManager&;
    [[nodiscard]] auto SceneEdit() noexcept -> SceneEditCoordinator&;
    [[nodiscard]] auto SceneEdit() const noexcept -> const SceneEditCoordinator&;
    [[nodiscard]] auto Viewport() noexcept -> ViewportController&;
    [[nodiscard]] auto Viewport() const noexcept -> const ViewportController&;
    [[nodiscard]] auto CameraTuning() noexcept -> ViewportCameraTuning&;
    [[nodiscard]] auto CameraTuning() const noexcept -> const ViewportCameraTuning&;
    [[nodiscard]] auto SceneWorld() noexcept -> scene::World*;
    [[nodiscard]] auto SceneWorld() const noexcept -> const scene::World*;

  private:
    [[nodiscard]] auto LightingAvailability(bool preview, bool lightmapsOnly = false,
                                            bool irradianceOnly = false) const
        -> editor_framework::CommandAvailability;
    void BeginPlaySpectator(std::size_t slot);
    void EndPlaySpectator() noexcept;
    [[nodiscard]] auto ViewportConstructionPoint(const ViewportPickRequest& request,
                                                 std::size_t slot)
        -> Result<std::optional<math::float3>>;
    [[nodiscard]] auto BuildViewportPickRequest(const ViewportPointerSelectionRequest& request)
        -> Result<ViewportPickRequest>;
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::editor
