#pragma once

#include "editor-app/app/product/interaction/editor_scene_interaction_session.h"
#include "editor-app/app/product/interaction/editor_selection_controller.h"
#include "editor-app/app/product/projection/editor_inspector_projector.h"

#include "engine/core/error/result.h"
#include "engine/core/math/vec3.h"
#include "engine/ui/editor_surfaces/editor_inspector_surface.h"

#include <cstdint>
#include <span>
#include <string>

namespace duct::editor_framework {
struct EditContext;
class IEditorDocument;
class EditorReflectionContext;
} // namespace duct::editor_framework

namespace duct::editor {

struct EditorGizmoObservation;
class EditorToolManager;

struct EditorGizmoOwnerFacts {
    bool imageFocused = true;
    bool navigationCaptured = false;
    // Duct activation ownership for this frame; threaded into the native gizmo activation.
    bool activationAllowed = false;
};

struct EditorBoxPlacementRequest {
    math::float3 worldPosition{};
};

struct EditorMeshPlacementRequest {
    math::float3 worldPosition{};
    core::AssetId meshId;
    core::AssetId materialId;
    std::string name;
};

class EditorSceneEditCoordinator final {
  public:
    EditorSceneEditCoordinator(editor_framework::EditContext& editContext,
                               EditorSceneInteractionSession& interaction,
                               EditorSelectionController& selection) noexcept;

    void SetToolManager(EditorToolManager* tools) noexcept;
    void SetActiveDocument(editor_framework::IEditorDocument* document) noexcept;

    [[nodiscard]] auto DocumentGeneration() const noexcept -> std::uint64_t;
    [[nodiscard]] auto SelectionGeneration() const noexcept -> std::uint64_t;
    [[nodiscard]] auto HasActiveInteraction() const noexcept -> bool;

    [[nodiscard]] auto BeginFrame() -> Result<void>;
    [[nodiscard]] auto EndFrame() -> Result<void>;
    [[nodiscard]] auto AbortFrame(EditorInteractionCancelReason reason) -> Result<void>;

    [[nodiscard]] auto RequestSelection(const EditorSelectionRequest& request) -> Result<void>;
    [[nodiscard]] auto RequestTool(EditorToolId tool) -> Result<void>;
    [[nodiscard]] auto PlaceMesh(const EditorMeshPlacementRequest& request) -> Result<void>;
    [[nodiscard]] auto PlaceBox(const EditorBoxPlacementRequest& request) -> Result<void>;
    [[nodiscard]] auto ReconcileSelection() -> Result<void>;
    [[nodiscard]] auto NotifyDocumentChanging() -> Result<void>;
    [[nodiscard]] auto NotifyModalOpening() -> Result<void>;
    [[nodiscard]] auto ObserveGizmo(const EditorGizmoObservation& observation,
                                    EditorGizmoOwnerFacts ownerFacts = {}) -> Result<void>;
    [[nodiscard]] auto ActiveInspectorKey() const noexcept -> const EditorUiKey*;
    [[nodiscard]] auto
    DispatchInspector(std::span<const EditorInspectorIntent> intents,
                      const EditorInspectorOwnerObservation& observation,
                      const EditorInspectorProjection& projection,
                      const editor_framework::EditorReflectionContext& reflection) -> Result<void>;
    [[nodiscard]] auto CancelActive(EditorInteractionCancelReason reason) -> Result<void>;

  private:
    editor_framework::EditContext* editContext_ = nullptr;
    EditorSceneInteractionSession* interaction_ = nullptr;
    EditorSelectionController* selection_ = nullptr;
    EditorToolManager* tools_ = nullptr;
    editor_framework::IEditorDocument* activeDocument_ = nullptr;
    EditorGizmoOwnerFacts lastOwnerFacts_{};
    bool ownerFactsObserved_ = false;
    std::uint64_t documentGeneration_ = 1;
};

} // namespace duct::editor
