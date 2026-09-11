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
class IDocument;
class ReflectionContext;
} // namespace duct::editor_framework

namespace duct::editor {

struct GizmoObservation;
class ToolManager;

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
    core::AssetId materialId;
    std::string name;
};

class SceneEditCoordinator final {
  public:
    SceneEditCoordinator(editor_framework::EditContext& editContext,
                               SceneInteractionSession& interaction,
                               SelectionController& selection) noexcept;

    void SetToolManager(ToolManager* tools) noexcept;
    void SetActiveDocument(editor_framework::IDocument* document) noexcept;

    [[nodiscard]] auto DocumentGeneration() const noexcept -> std::uint64_t;
    [[nodiscard]] auto SelectionGeneration() const noexcept -> std::uint64_t;
    [[nodiscard]] auto HasActiveInteraction() const noexcept -> bool;

    [[nodiscard]] auto BeginFrame() -> Result<void>;
    [[nodiscard]] auto EndFrame() -> Result<void>;
    [[nodiscard]] auto AbortFrame(InteractionCancelReason reason) -> Result<void>;

    [[nodiscard]] auto RequestSelection(const SelectionRequest& request) -> Result<void>;
    [[nodiscard]] auto RequestTool(ToolId tool) -> Result<void>;
    [[nodiscard]] auto PlaceMesh(const MeshPlacementRequest& request) -> Result<void>;
    [[nodiscard]] auto PlaceBox(const BoxPlacementRequest& request) -> Result<void>;
    [[nodiscard]] auto ReconcileSelection() -> Result<void>;
    [[nodiscard]] auto NotifyDocumentChanging() -> Result<void>;
    [[nodiscard]] auto NotifyModalOpening() -> Result<void>;
    [[nodiscard]] auto ObserveGizmo(const GizmoObservation& observation,
                                    GizmoOwnerFacts ownerFacts = {}) -> Result<void>;
    [[nodiscard]] auto ActiveInspectorKey() const noexcept -> const UiKey*;
    [[nodiscard]] auto DispatchInspector(std::span<const inspector::Intent> intents,
                                         const inspector::OwnerObservation& observation,
                                         const InspectorProjection& projection,
                                         const editor_framework::ReflectionContext& reflection)
        -> Result<void>;
    [[nodiscard]] auto CancelActive(InteractionCancelReason reason) -> Result<void>;

  private:
    editor_framework::EditContext* editContext_ = nullptr;
    SceneInteractionSession* interaction_ = nullptr;
    SelectionController* selection_ = nullptr;
    ToolManager* tools_ = nullptr;
    editor_framework::IDocument* activeDocument_ = nullptr;
    GizmoOwnerFacts lastOwnerFacts_{};
    bool ownerFactsObserved_ = false;
    std::uint64_t documentGeneration_ = 1;
};

} // namespace duct::editor
