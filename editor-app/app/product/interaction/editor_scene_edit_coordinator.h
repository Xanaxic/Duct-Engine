#pragma once

#include "editor-app/app/product/interaction/editor_scene_interaction_session.h"
#include "editor-app/app/product/interaction/editor_selection_controller.h"

#include "engine/core/error/result.h"

#include <cstdint>

namespace duct::editor_framework {
struct EditContext;
} // namespace duct::editor_framework

namespace duct::editor {

class EditorToolManager;

class EditorSceneEditCoordinator final {
  public:
    EditorSceneEditCoordinator(editor_framework::EditContext& editContext,
                               EditorSceneInteractionSession& interaction,
                               EditorSelectionController& selection) noexcept;

    void SetToolManager(EditorToolManager* tools) noexcept;

    [[nodiscard]] auto DocumentGeneration() const noexcept -> std::uint64_t;
    [[nodiscard]] auto SelectionGeneration() const noexcept -> std::uint64_t;
    [[nodiscard]] auto HasActiveInteraction() const noexcept -> bool;

    [[nodiscard]] auto BeginFrame() -> Result<void>;
    [[nodiscard]] auto EndFrame() -> Result<void>;
    [[nodiscard]] auto AbortFrame(EditorInteractionCancelReason reason) -> Result<void>;

    [[nodiscard]] auto RequestSelection(const EditorSelectionRequest& request) -> Result<void>;
    [[nodiscard]] auto RequestTool(EditorToolId tool) -> Result<void>;
    [[nodiscard]] auto ReconcileSelection() -> Result<void>;
    [[nodiscard]] auto NotifyDocumentChanging() -> Result<void>;
    [[nodiscard]] auto NotifyModalOpening() -> Result<void>;
    [[nodiscard]] auto CancelActive(EditorInteractionCancelReason reason) -> Result<void>;

  private:
    [[nodiscard]] auto CombineCancelResults(Result<void> sessionResult, Result<void> toolsResult,
                                            const char* context) -> Result<void>;

    editor_framework::EditContext* editContext_ = nullptr;
    EditorSceneInteractionSession* interaction_ = nullptr;
    EditorSelectionController* selection_ = nullptr;
    EditorToolManager* tools_ = nullptr;
    std::uint64_t documentGeneration_ = 1;
};

} // namespace duct::editor
