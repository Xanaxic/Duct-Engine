#pragma once

#include "engine/ui/editor_documents/create_entity_command.h"

#include "editor-app/app/product/interaction/editor_scene_interaction_session.h"
#include "editor-app/app/product/interaction/editor_scene_lock_source.h"
#include "editor-app/app/product/interaction/editor_selection_controller.h"
#include "editor-app/app/product/projection/editor_inspector_projector.h"

#include "engine/core/error/result.h"
#include "engine/core/math/geometry.h"
#include "engine/core/math/vec3.h"
#include "engine/ui/editor_documents/instantiate_subtree_command.h"
#include "engine/ui/editor_documents/set_transform_command.h"
#include "engine/ui/editor_framework/editor_command_registry.h"
#include "engine/ui/editor_surfaces/editor_context_toolbar_surface.h"
#include "engine/ui/editor_surfaces/editor_inspector_surface.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <unordered_set>
#include <variant>
#include <vector>

namespace duct::editor_framework {
struct EditContext;
class IDocument;
class ReflectionContext;
} // namespace duct::editor_framework

namespace duct::editor {

struct GizmoObservation;
struct GizmoSettings;
class ToolManager;

struct SceneToolSettings {
    CoordinateSpace space = CoordinateSpace::World;
    PivotPoint pivotPoint = PivotPoint::Median;
    bool gridSnap = true;
    bool angleSnap = true;
    std::size_t gridSizeIndex = 1;
    std::size_t angleStepIndex = 3;
};

struct GizmoOwnerFacts {
    bool imageFocused = true;
    bool navigationCaptured = false;
    // Duct activation ownership for this frame; threaded into the native gizmo activation.
    bool activationAllowed = false;
};

struct BoxPlacementRequest {
    math::float3 worldPosition{};
};

struct MeshPlacementRequest {
    math::float3 worldPosition{};
    core::AssetId meshId;
    std::vector<core::AssetId> materialIds;
    std::string name;
};

class SceneEditCoordinator final {
  public:
    SceneEditCoordinator(editor_framework::EditContext& editContext,
                         SceneInteractionSession& interaction,
                         SelectionController& selection) noexcept;

    void SetToolManager(ToolManager* tools) noexcept;
    void SetActiveDocument(editor_framework::IDocument* document) noexcept;
    [[nodiscard]] auto ToolSettings() const noexcept -> const SceneToolSettings& {
        return toolSettings_;
    }
    [[nodiscard]] auto SetToolSettings(const SceneToolSettings& settings) -> Result<void>;
    [[nodiscard]] auto GizmoToolSettings() const noexcept -> GizmoSettings;

    [[nodiscard]] auto DocumentGeneration() const noexcept -> std::uint64_t;
    [[nodiscard]] auto SelectionGeneration() const noexcept -> std::uint64_t;
    [[nodiscard]] auto HasActiveInteraction() const noexcept -> bool;

    void BeginFrame();
    [[nodiscard]] auto EndFrame() -> Result<void>;
    [[nodiscard]] auto AbortFrame(InteractionCancelReason reason) -> Result<void>;

    [[nodiscard]] auto RequestSelection(const SelectionRequest& request) -> Result<void>;
    [[nodiscard]] auto PrimarySceneEntity() const -> std::optional<core::SceneEntityId>;
    [[nodiscard]] auto SelectedSceneIds() const -> std::vector<core::SceneEntityId>;
    [[nodiscard]] auto CanSelectSceneEntities() const -> bool;
    [[nodiscard]] auto CanDeselectAll() const noexcept -> bool;
    [[nodiscard]] auto SelectAll() -> Result<void>;
    [[nodiscard]] auto DeselectAll() -> Result<void>;
    [[nodiscard]] auto InvertSelection() -> Result<void>;
    [[nodiscard]] auto HiddenSceneIds() const noexcept
        -> const std::unordered_set<core::SceneEntityId, core::SceneEntityIdHash>&;
    [[nodiscard]] auto LockedSceneIds() const noexcept
        -> const std::unordered_set<core::SceneEntityId, core::SceneEntityIdHash>&;
    [[nodiscard]] auto EffectiveHiddenSceneIds() const
        -> const std::unordered_set<core::SceneEntityId, core::SceneEntityIdHash>&;
    [[nodiscard]] auto EffectiveHiddenSceneIds(const scene::World& world) const
        -> const std::unordered_set<core::SceneEntityId, core::SceneEntityIdHash>&;
    [[nodiscard]] auto EffectiveLockedSceneIds() const
        -> const std::unordered_set<core::SceneEntityId, core::SceneEntityIdHash>&;
    [[nodiscard]] auto FindLockSource(core::SceneEntityId id) const
        -> std::optional<SceneLockSource>;
    [[nodiscard]] auto FindSubtreeLockSource(std::span<const core::SceneEntityId> ids) const
        -> std::optional<SceneLockSource>;
    void PulseLockSource(core::SceneEntityId id);
    [[nodiscard]] auto TakeLockPulse() -> std::optional<SceneLockSource>;
    [[nodiscard]] auto CanTransformSelection() const -> bool;
    [[nodiscard]] auto SetEntitiesVisible(std::span<const core::SceneEntityId> ids, bool visible)
        -> Result<void>;
    [[nodiscard]] auto SetEntitiesLocked(std::span<const core::SceneEntityId> ids, bool locked)
        -> Result<void>;
    [[nodiscard]] auto DeleteSelected() -> Result<void>;
    [[nodiscard]] auto MoveHierarchyEntities(std::span<const core::SceneEntityId> ids,
                                             std::optional<core::SceneEntityId> parent,
                                             std::size_t index) -> Result<void>;
    [[nodiscard]] auto CreateLayer() -> Result<scene::SceneLayerId>;
    [[nodiscard]] auto CreateSelectionSetFromSelection() -> Result<scene::SelectionSetId>;
    [[nodiscard]] auto CreateLayer(std::string name, std::array<std::uint8_t, 3> colorSrgb)
        -> Result<scene::SceneLayerId>;
    [[nodiscard]] auto MoveGroup(std::variant<scene::SceneLayerId, scene::SelectionSetId> id,
                                 std::size_t index) -> Result<void>;
    [[nodiscard]] auto DeleteLayer(scene::SceneLayerId id) -> Result<void>;
    [[nodiscard]] auto RenameLayer(scene::SceneLayerId id, std::string name) -> Result<void>;
    [[nodiscard]] auto SetLayerColor(scene::SceneLayerId id, std::array<std::uint8_t, 3> colorSrgb)
        -> Result<void>;
    [[nodiscard]] auto SetLayerFlags(scene::SceneLayerId id, bool hidden, bool locked)
        -> Result<void>;
    [[nodiscard]] auto AssignEntitiesLayer(std::span<const core::SceneEntityId> entities,
                                           scene::SceneLayerId layer) -> Result<void>;
    [[nodiscard]] auto CreateSelectionSet(std::string name,
                                          std::span<const core::SceneEntityId> members)
        -> Result<scene::SelectionSetId>;
    [[nodiscard]] auto DeleteSelectionSet(scene::SelectionSetId id) -> Result<void>;
    [[nodiscard]] auto RenameSelectionSet(scene::SelectionSetId id, std::string name)
        -> Result<void>;
    [[nodiscard]] auto AddSelectionSetMembers(scene::SelectionSetId id,
                                              std::span<const core::SceneEntityId> members)
        -> Result<void>;
    [[nodiscard]] auto RemoveSelectionSetMembers(scene::SelectionSetId id,
                                                 std::span<const core::SceneEntityId> members)
        -> Result<void>;
    [[nodiscard]] auto UnhideAllLayers() -> Result<void>;
    [[nodiscard]] auto UnlockAllLayers() -> Result<void>;

    [[nodiscard]] auto HasSelectedSceneEntities() const -> bool;
    [[nodiscard]] auto CanUnhideAll() const -> bool;
    [[nodiscard]] auto Hide() -> Result<void>;
    [[nodiscard]] auto UnhideAll() -> Result<void>;
    void UnlockAll() noexcept;
    [[nodiscard]] auto Isolate() -> Result<void>;
    [[nodiscard]] auto ToggleLock() -> Result<void>;
    [[nodiscard]] auto SetEntityVisible(core::SceneEntityId id, bool visible) -> Result<void>;
    [[nodiscard]] auto SetEntityLocked(core::SceneEntityId id, bool locked) -> Result<void>;
    [[nodiscard]] auto RequestTool(ToolId tool) -> Result<void>;
    [[nodiscard]] auto PlaceMesh(const MeshPlacementRequest& request) -> Result<void>;
    [[nodiscard]] auto PlaceBox(const BoxPlacementRequest& request) -> Result<void>;
    [[nodiscard]] auto CanResetTransform() const -> bool;
    [[nodiscard]] auto CanSetParent() const -> bool;
    [[nodiscard]] auto CanClearParent() const -> bool;
    [[nodiscard]] auto CanCreateEmpty() const -> bool;
    [[nodiscard]] auto CanCreateEmptyChild() const -> bool;
    [[nodiscard]] auto CanCreateBox() const -> bool;
    [[nodiscard]] auto ResetPosition() -> Result<void>;
    [[nodiscard]] auto ResetRotation() -> Result<void>;
    [[nodiscard]] auto ResetScale() -> Result<void>;
    [[nodiscard]] auto SetParent() -> Result<void>;
    [[nodiscard]] auto ClearParent() -> Result<void>;
    [[nodiscard]] auto CreateEmpty() -> Result<void>;
    [[nodiscard]] auto CreateEmptyChild() -> Result<void>;
    [[nodiscard]] auto CreateBox() -> Result<void>;
    [[nodiscard]] auto CreateReflectionProbe() -> Result<void>;
    [[nodiscard]] auto AssignEnvironmentAsset(core::SceneEntityId entity, core::AssetId asset,
                                              const editor_framework::ReflectionContext& reflection)
        -> Result<void>;
    [[nodiscard]] auto CreateEnvironment() -> Result<void>;
    [[nodiscard]] auto CreateOcean() -> Result<void>;
    [[nodiscard]] auto SelectOrCreateEnvironment() -> Result<void>;
    [[nodiscard]] auto CreateIrradianceVolume() -> Result<void>;
    [[nodiscard]] auto FitIrradianceVolume(core::SceneEntityId id, const math::AABB& bounds)
        -> Result<void>;
    [[nodiscard]] auto CreateDirectionalLight(math::float3 position = {}) -> Result<void>;
    [[nodiscard]] auto CreateLocalLight(editor_documents::LocalLightKind kind,
                                        math::float3 position = {}, math::float3 axis = {0, -1, 0})
        -> Result<void>;
    [[nodiscard]] auto CopyAvailability() const -> editor_framework::CommandAvailability;
    [[nodiscard]] auto SelectedSceneEditAvailability() const
        -> editor_framework::CommandAvailability;
    [[nodiscard]] auto PasteAvailability() const -> editor_framework::CommandAvailability;
    [[nodiscard]] auto Copy() -> Result<void>;
    [[nodiscard]] auto Cut() -> Result<void>;
    [[nodiscard]] auto Duplicate() -> Result<void>;
    [[nodiscard]] auto Paste() -> Result<void>;
    [[nodiscard]] auto Paste(math::float3 at) -> Result<void>;
    [[nodiscard]] auto RenameEntity(core::SceneEntityId id, std::string name) -> Result<void>;
    [[nodiscard]] auto GizmoTransform() -> Result<scene::Transform>;
    [[nodiscard]] auto ReconcileSelection() -> Result<void>;
    [[nodiscard]] auto NotifyDocumentChanging() -> Result<void>;
    [[nodiscard]] auto NotifyModalOpening() -> Result<void>;
    [[nodiscard]] auto ObserveGizmo(const GizmoObservation& observation,
                                    GizmoOwnerFacts ownerFacts = {}) -> Result<void>;
    [[nodiscard]] auto ActiveInspectorKey() const noexcept -> const UiKey*;
    [[nodiscard]] auto InspectorInputGeneration() const noexcept -> std::uint64_t;
    [[nodiscard]] auto DispatchInspector(std::span<const inspector::Intent> intents,
                                         const inspector::OwnerObservation& observation,
                                         const InspectorProjection& projection,
                                         const editor_framework::ReflectionContext& reflection,
                                         const inspector::OwnerObservation& quickObservation = {})
        -> Result<void>;
    [[nodiscard]] auto CancelActive(InteractionCancelReason reason) -> Result<void>;

  private:
    [[nodiscard]] auto CanEditScene() const -> bool;
    [[nodiscard]] auto BlockLocked(core::SceneEntityId id) -> bool;
    mutable std::unordered_set<core::SceneEntityId, core::SceneEntityIdHash> effectiveHidden_;
    mutable std::unordered_set<core::SceneEntityId, core::SceneEntityIdHash> effectiveLocked_;
    [[nodiscard]] auto ExecuteGroupCommand(std::unique_ptr<editor_framework::ICommand> command,
                                           bool changesLayerLock = false) -> Result<void>;
    [[nodiscard]] auto ChangeSelectionSetMembers(scene::SelectionSetId id,
                                                 std::span<const core::SceneEntityId> candidates,
                                                 bool add) -> Result<void>;
    [[nodiscard]] auto ClearLayerFlag(bool scene::SceneLayer::* flag) -> Result<void>;
    std::optional<SceneLockSource> pendingLockPulse_;
    [[nodiscard]] auto Instantiate(editor_documents::InstantiatedEntities entities) -> Result<void>;
    [[nodiscard]] auto ExecuteSceneCommand(std::unique_ptr<editor_framework::ICommand> command)
        -> Result<void>;
    [[nodiscard]] auto ResetTransform(editor_documents::ResetTransformComponent component)
        -> Result<void>;
    [[nodiscard]] auto CreateEmptyEntity(std::optional<core::SceneEntityId> parent) -> Result<void>;
    [[nodiscard]] auto SelectSceneEntities(bool invert) -> Result<void>;

    editor_framework::EditContext* editContext_ = nullptr;
    SceneInteractionSession* interaction_ = nullptr;
    SelectionController* selection_ = nullptr;
    ToolManager* tools_ = nullptr;
    editor_framework::IDocument* activeDocument_ = nullptr;
    SceneToolSettings toolSettings_{};
    std::vector<editor_documents::ClipboardSubtree> clipboard_;
    std::unordered_set<core::SceneEntityId, core::SceneEntityIdHash> hidden_{};
    std::unordered_set<core::SceneEntityId, core::SceneEntityIdHash> locked_{};
    GizmoOwnerFacts lastOwnerFacts_{};
    bool ownerFactsObserved_ = false;
    std::uint64_t documentGeneration_ = 1;
};

} // namespace duct::editor
